#requires -Version 7
# From the repo root. All executables need --bench-inputs and identical game assets.
# Each pair runs back to back. Reverse the next pair to balance warmup and drift.
param(
    [Parameter(Mandatory)][string]$Reference,
    [Parameter(Mandatory)][string]$Candidate,
    [string]$Inputs = 'build/selection',
    [int[]]$Players = @(16, 255, 1023),
    [ValidateRange(1, 20)][int]$Pairs = 2,
    [long[]]$AffinityMasks = @(0),
    [string]$Packages,
    [string]$ExpectedRun,
    [switch]$CheckIsolation,
    # Run the same binary twice. Only the candidate verifies the shadow scores.
    [switch]$ScoreShadow,
    # Optional four-build design. Reference and Candidate are A and B.
    [string]$IndexOnly,
    [string]$Both
)
$ErrorActionPreference = 'Stop'
if (!$IsWindows -and ($AffinityMasks.Count -gt 1 -or $AffinityMasks[0])) { throw 'ProcessorAffinity requires Windows' }
if ($CheckIsolation -and $IsWindows) { Add-Type -AssemblyName System.Windows.Forms }
$servers = @{ reference = (Resolve-Path -LiteralPath $Reference).Path; candidate = (Resolve-Path -LiteralPath $Candidate).Path }
if ($ScoreShadow -and ($IndexOnly -or $Both -or $servers.reference -ne $servers.candidate)) {
    throw 'Use one executable for both positions of a score shadow comparison'
}
if ($IndexOnly -or $Both) {
    if (!$IndexOnly -or !$Both -or $Pairs % 4) { throw 'Provide -IndexOnly and -Both with a multiple of four pairs (blocks)' }
    $servers.index = (Resolve-Path -LiteralPath $IndexOnly).Path
    $servers.both = (Resolve-Path -LiteralPath $Both).Path
    # Each build occupies each position once and follows every other build once.
    $orders = @(
        @('reference','candidate','both','index'),
        @('candidate','index','reference','both'),
        @('index','both','candidate','reference'),
        @('both','reference','index','candidate')
    )
}
$work = (New-Item -ItemType Directory -Path $Inputs -Force).FullName
$run = (New-Item -ItemType Directory -Path (Join-Path $work (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))).FullName
Write-Host "Logs and results in $run"
"affinity masks $AffinityMasks (0 inherits)" | Add-Content "$run/builds.txt"
if ($ScoreShadow) { 'candidate --mod-option deathmatch.score_shadow=1' | Add-Content "$run/builds.txt" }
foreach ($name in $servers.Keys) {
    "$name $((Get-FileHash -LiteralPath $servers[$name]).Hash)" | Add-Content "$run/builds.txt"
}

function Invoke-CrowdServer([string]$exe, [string[]]$arguments, [string]$log, [long]$ProcessorAffinity = 0) {
    if ($CheckIsolation) {
        if ($IsWindows -and [System.Windows.Forms.SystemInformation]::PowerStatus.PowerLineStatus -eq 'Offline') {
            throw 'Connect AC power before running benchmarks'
        }
        if (Get-Process -Name cb_server*,cb_net_tests,cb_tests,cb_replay,cmake,ninja,clang*,cb_factory* -ErrorAction SilentlyContinue) {
            throw 'Competing server, test or build'
        }
    }
    $start = [System.Diagnostics.ProcessStartInfo]::new($exe)
    $start.WorkingDirectory = $PWD.Path
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    foreach ($argument in $arguments) { $start.ArgumentList.Add($argument) }
    $process = [System.Diagnostics.Process]::Start($start)
    try {
        if ($IsWindows) {
            # Apply only to this server before the warmup, leaving the caller's mask alone.
            $desired = (Get-Process -Id $PID).ProcessorAffinity.ToInt64()
            if ($ProcessorAffinity) {
                $desired = $ProcessorAffinity
                $process.ProcessorAffinity = [IntPtr]$ProcessorAffinity
            }
            $process.Refresh()
            if ($process.ProcessorAffinity.ToInt64() -ne $desired) { throw 'Server affinity mismatch' }
        }
        $stdout = $process.StandardOutput.ReadToEndAsync()
        $stderr = $process.StandardError.ReadToEndAsync()
        $peak = 0L
        while (!$process.WaitForExit(250)) {
            $process.Refresh()
            $peak = [math]::Max($peak, $process.PeakWorkingSet64)
        }
        ($stdout.Result + $stderr.Result) | Set-Content -LiteralPath $log
        if ($process.ExitCode) { throw "Server exited with $($process.ExitCode). See $log" }
        return [math]::Round($peak / 1MB)
    }
    finally {
        if (!$process.HasExited) { $process.Kill(); $process.WaitForExit() }
        $process.Dispose()
    }
}

function Read-CrowdMetric([string]$report, [string]$label) {
    if ($report -match ($label + '\s+([0-9.]+)')) { return $Matches[1] }
    throw "Missing measurement $label"
}

foreach ($n in $Players) {
    $common = @('--character','mannequin','--fake-players',$n,'--fake-rtt',100,'--bench',15,'--state-threads',8,'--physics-threads',3)
    if ($Packages) { $common += @('--packages',$Packages) }
    $file = Join-Path $work "inputs-$n.cbr"
    if (!(Test-Path -LiteralPath $file)) {
        if ($ExpectedRun) { throw "Missing archived inputs $file" }
        $radius = if ($n -eq 1023) { 25 } else { 15 }
        $capture = $common + @('--fake-radius',$radius,'--fake-seed',42,'--fake-fight','--record',$file)
        Invoke-CrowdServer $servers.reference $capture "$run/capture-$n.log" | Out-Null
    }
    $identity = "inputs-$n $((Get-FileHash -LiteralPath $file).Hash)"
    $identity | Add-Content "$run/builds.txt"
    $expected = $null
    $expectedBytes = $null
    $pattern = '(?ms)^recorded inputs: 600 timed ticks, plan digest .*?(?=^server time)'
    if ($ExpectedRun) {
        if ((Get-Content -LiteralPath "$ExpectedRun/builds.txt") -cnotcontains $identity) { throw "Recording changed for $n" }
        $fileName = "$ExpectedRun/$n-1-default-reference.log"
        if (!(Test-Path -LiteralPath $fileName)) { $fileName = "$ExpectedRun/$n-1-reference.log" }
        $original = (Get-Content -LiteralPath $fileName -Raw).Replace("`r",'')
        $expected = [regex]::Match($original,$pattern).Value
        if (!$expected) { throw "Missing reference summary for $n" }
    }
    for ($pair = 1; $pair -le $Pairs; ++$pair) {
        # Balance build and schedule order independently over each four pairs.
        $masks = $AffinityMasks.Clone()
        if (($pair - 1) % 4 -in 1,2) { [array]::Reverse($masks) }
        foreach ($mask in $masks) {
            $order = if ($pair % 2) { 'reference','candidate' } else { 'candidate','reference' }
            if ($IndexOnly) {
                $block = ($pair - 1) % 4
                if ($mask) { $block = 3 - $block }
                $order = $orders[$block]
            }
            $schedule = if ($mask) { '0x{0:X}' -f $mask } else { 'default' }
            foreach ($name in $order) {
                $log = "$run/$n-$pair-$schedule-$name.log"
                Write-Host "$(Get-Date -Format HH:mm:ss) $n players, $schedule, pair $pair, $name"
                $arguments = $common + @('--bench-inputs',$file)
                if ($ScoreShadow -and $name -eq 'candidate') { $arguments += @('--mod-option','deathmatch.score_shadow=1') }
                $peak = Invoke-CrowdServer $servers[$name] $arguments $log $mask
                $report = (Get-Content -LiteralPath $log -Raw).Replace("`r",'')
                # Compare the choices, simulation and complete non-timing crowd report.
                $summary = [regex]::Match($report,$pattern).Value
                if (!$summary -or $summary -notmatch '; 0 started over' -or $report -notmatch "fake players' inputs 0\.00") {
                    throw "Invalid workload. See $log"
                }
                if ($null -eq $expected) { $expected = $summary }
                if ($summary -cne $expected) { throw "Simulation, plan or traffic mismatch. See $log" }
                $row = [pscustomobject]@{
                    players = $n; schedule = $schedule; pair = $pair; build = $name
                    tick = Read-CrowdMetric $report '(?m)^server tick'
                    p50 = Read-CrowdMetric $report 'p50'
                    p95 = Read-CrowdMetric $report 'p95'
                    p99 = Read-CrowdMetric $report 'p99'
                    mods = Read-CrowdMetric $report 'at most: mods'
                    motions = Read-CrowdMetric $report 'the characters: slots [0-9.]+, motions'
                    plan = Read-CrowdMetric $report 'planning states'
                    walkSum = Read-CrowdMetric $report 'the walk'
                    chooseSum = Read-CrowdMetric $report 'choosing'
                    nextSum = Read-CrowdMetric $report 'what each will have'
                    encode = Read-CrowdMetric $report 'encoding them'
                    wait = Read-CrowdMetric $report 'waited for them'
                    peakMiB = $peak
                }
                $modReport = [regex]::Match($report, '(?m)^  mods: (.*) ms').Groups[1].Value
                if ($ScoreShadow) {
                    $bytes = [regex]::Match($report, '(?m)^  crowd bytes: frames (\d+) states (\d+) other (\d+) estimated wire (\d+)$')
                    if (!$bytes.Success) { throw "Missing byte counts in $log" }
                    if ($null -eq $expectedBytes) { $expectedBytes = $bytes.Value }
                    if ($bytes.Value -cne $expectedBytes) { throw "Byte counts differ in $log" }
                    $stats = [regex]::Match($report, "(?m)^score shadow: ticks 900 joins $n leaves 0 awards (\d+) team changes (\d+) resets (\d+) errors 0 bytes (\d+)$")
                    if (($name -eq 'candidate' -and !$stats.Success) -or ($name -eq 'reference' -and $report -match 'score shadow')) {
                        throw "Unexpected or failed score shadow in $log"
                    }
                    $row | Add-Member -NotePropertyMembers @{
                        deathmatchMs = Read-CrowdMetric $modReport '\bdeathmatch'
                        frameBytes = $bytes.Groups[1].Value
                        stateBytes = $bytes.Groups[2].Value
                        otherBytes = $bytes.Groups[3].Value
                        wireBytes = $bytes.Groups[4].Value
                        awards = $stats.Groups[1].Value
                        teamChanges = $stats.Groups[2].Value
                        resets = $stats.Groups[3].Value
                        shadowBytes = $stats.Groups[4].Value
                        simulation = [regex]::Match($summary,'simulation ([a-f0-9]+)').Groups[1].Value
                        planDigest = [regex]::Match($summary,'plan digest ([a-f0-9]+)').Groups[1].Value
                    }
                }
                foreach ($mod in 'pickup', 'inventory', 'frag', 'expire') {
                    $value = [regex]::Match($modReport, "\b$mod ([0-9.]+)").Groups[1].Value
                    if ($IndexOnly -and !$value) { throw "Missing $mod timing in $log" }
                    $row | Add-Member -NotePropertyName $mod -NotePropertyValue $value
                }
                if ($IndexOnly) {
                    if ($report -notmatch '(?m)^holder index\s+(\d+) rebuilds, rebuild ([0-9.]+) ms/tick, observers ([0-9.]+) ms/tick') {
                        throw "Missing holder timings in $log"
                    }
                    $row | Add-Member -NotePropertyMembers @{
                        rebuilds = $Matches[1]
                        rebuildMs = $Matches[2]
                        observerMs = $Matches[3]
                        simulation = [regex]::Match($summary,'simulation ([a-f0-9]+)').Groups[1].Value
                        planDigest = [regex]::Match($summary,'plan digest ([a-f0-9]+)').Groups[1].Value
                    }
                }
                $row | Export-Csv "$run/results.csv" -Append -UseQuotes AsNeeded
                Write-Host "Tick $($row.tick) ms, p95 $($row.p95) ms, p99 $($row.p99) ms, pickup $($row.pickup) ms"
            }
        }
    }
}

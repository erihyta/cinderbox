#requires -Version 7
# From the repo root. Both executables need --bench-inputs and identical game assets.
# Each pair runs back to back. Reverse the next pair to balance warmup and drift.
param(
    [Parameter(Mandatory)][string]$Reference,
    [Parameter(Mandatory)][string]$Candidate,
    [string]$Inputs = 'build/selection',
    [int[]]$Players = @(16, 255, 1023),
    [ValidateRange(1, 20)][int]$Pairs = 2,
    [long]$ProcessorAffinity = 0
)
$ErrorActionPreference = 'Stop'
if ($ProcessorAffinity -and !$IsWindows) { throw 'ProcessorAffinity requires Windows' }
$servers = @{ reference = (Resolve-Path -LiteralPath $Reference).Path; candidate = (Resolve-Path -LiteralPath $Candidate).Path }
$work = (New-Item -ItemType Directory -Path $Inputs -Force).FullName
$run = (New-Item -ItemType Directory -Path (Join-Path $work (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))).FullName
Write-Host "Logs and results in $run"
"processor affinity $(if ($ProcessorAffinity) { '0x{0:X}' -f $ProcessorAffinity } else { 'inherited' })" | Add-Content "$run/builds.txt"
foreach ($name in 'reference', 'candidate') {
    "$name $((Get-FileHash -LiteralPath $servers[$name]).Hash)" | Add-Content "$run/builds.txt"
}

function Invoke-CrowdServer([string]$exe, [string[]]$arguments, [string]$log) {
    $start = [System.Diagnostics.ProcessStartInfo]::new($exe)
    $start.WorkingDirectory = $PWD.Path
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    foreach ($argument in $arguments) { $start.ArgumentList.Add($argument) }
    $process = [System.Diagnostics.Process]::Start($start)
    try {
        if ($ProcessorAffinity) {
            # Apply only to this server before the warmup, leaving the caller's mask alone.
            $process.ProcessorAffinity = [IntPtr]$ProcessorAffinity
            $process.Refresh()
            if ($process.ProcessorAffinity.ToInt64() -ne $ProcessorAffinity) { throw 'Server affinity mismatch' }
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
    $file = Join-Path $work "inputs-$n.cbr"
    if (!(Test-Path -LiteralPath $file)) {
        $radius = if ($n -eq 1023) { 25 } else { 15 }
        $capture = $common + @('--fake-radius',$radius,'--fake-seed',42,'--fake-fight','--record',$file)
        Invoke-CrowdServer $servers.reference $capture "$run/capture-$n.log" | Out-Null
    }
    "inputs-$n $((Get-FileHash -LiteralPath $file).Hash)" | Add-Content "$run/builds.txt"
    $expected = $null
    for ($pair = 1; $pair -le $Pairs; ++$pair) {
        $order = if ($pair % 2) { 'reference','candidate' } else { 'candidate','reference' }
        foreach ($name in $order) {
            $log = "$run/$n-$pair-$name.log"
            Write-Host "$(Get-Date -Format HH:mm:ss) $n players, pair $pair, $name"
            $peak = Invoke-CrowdServer $servers[$name] ($common + @('--bench-inputs',$file)) $log
            $report = Get-Content -LiteralPath $log -Raw
            # Compare the choices, simulation and complete non-timing crowd report.
            $summary = [regex]::Match($report, '(?ms)^recorded inputs: 600 timed ticks, plan digest .*?(?=^server time)').Value
            if (!$summary -or $summary -notmatch '; 0 started over' -or $report -notmatch "fake players' inputs 0\.00") {
                throw "Invalid workload. See $log"
            }
            if ($null -eq $expected) { $expected = $summary }
            if ($summary -cne $expected) { throw "Simulation, plan or traffic mismatch. See $log" }
            $row = [pscustomobject]@{
                players = $n; pair = $pair; build = $name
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
            foreach ($mod in 'inventory', 'frag', 'expire') {
                $value = [regex]::Match($modReport, "\b$mod ([0-9.]+)").Groups[1].Value
                $row | Add-Member -NotePropertyName $mod -NotePropertyValue $value
            }
            $row | Export-Csv "$run/results.csv" -Append -UseQuotes AsNeeded
            Write-Host "Tick $($row.tick) ms, motions $($row.motions) ms, planning $($row.plan) ms, selection $($row.chooseSum) worker ms, peak $peak MiB"
        }
    }
}

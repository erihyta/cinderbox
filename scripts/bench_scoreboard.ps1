#requires -Version 7
# From the repo root. One process at a time. The strict equivalent-build
# comparison remains in bench_crowd.ps1.
param(
    [Parameter(Mandatory)][string]$Server,
    [Parameter(Mandatory)][string]$Packages,
    [Parameter(Mandatory)][string]$Run,
    [string]$Inputs = 'build/selection',
    [string]$ExpectedRun,
    [switch]$IncludeAtomic,
    [switch]$IncludeSingle,
    [switch]$CompareRepair,
    [int[]]$Players = @(16,255,1023),
    [long[]]$AffinityMasks = @(0,65535),
    [ValidateSet('match','bulk')][string[]]$Workloads = @('match','bulk'),
    [ValidateRange(1,6)][int]$Blocks = 3
)
$ErrorActionPreference = 'Stop'
$CheckIsolation = $true
if ($IsWindows) { Add-Type -AssemblyName System.Windows.Forms }
elseif ($AffinityMasks.Where({ $_ -ne 0 }).Count) { throw 'Supply -AffinityMasks 0 outside Windows' }
. (Join-Path $PSScriptRoot 'crowd_process.ps1')
$exe = (Resolve-Path -LiteralPath $Server).Path
$packagesDir = (Resolve-Path -LiteralPath $Packages).Path
$dir = (New-Item -ItemType Directory -Force -Path $Run).FullName
$Inputs = (New-Item -ItemType Directory -Force -Path $Inputs).FullName
$csv = "$dir/results.csv"
function Save-Identity([string]$key, [string]$file) {
    $hash = (Get-FileHash -LiteralPath $file).Hash
    $stamp = "$dir/$key.sha256"
    if ((Test-Path $stamp) -and (Get-Content $stamp -Raw).Trim() -ne $hash) { throw "Changed $file" }
    Set-Content $stamp $hash
    return $hash
}
$serverHash = Save-Identity server $exe
$orders = @(
    @('legacy','results','shared'), @('results','shared','legacy'), @('shared','legacy','results'),
    @('shared','results','legacy'), @('legacy','shared','results'), @('results','legacy','shared')
)
if ($CompareRepair) {
    if ($IncludeSingle -or $IncludeAtomic) { throw 'Use -CompareRepair alone to compare single-copy repair policies' }
    $orders = @(
        @('single','selective'), @('selective','single'), @('single','selective'),
        @('selective','single'), @('single','selective'), @('selective','single')
    )
} elseif ($IncludeSingle) {
    $orders = @(
        @('legacy','results','shared','atomic','single'), @('results','shared','single','legacy','atomic'),
        @('shared','atomic','legacy','single','results'), @('atomic','single','results','shared','legacy'),
        @('single','legacy','atomic','results','shared'), @('legacy','single','atomic','shared','results')
    )
} elseif ($IncludeAtomic) {
    $orders = @(
        @('legacy','results','shared','atomic'), @('results','atomic','legacy','shared'),
        @('shared','legacy','atomic','results'), @('atomic','shared','results','legacy'),
        @('atomic','legacy','shared','results'), @('shared','results','legacy','atomic')
    )
}
$done = @()
if (Test-Path $csv) { $done = @(Import-Csv $csv) }
foreach ($n in $Players) {
    $base = @('--character','mannequin','--fake-players',$n,'--fake-rtt',100,'--bench',15,'--state-threads',8,'--physics-threads',3,'--packages',$packagesDir)
    foreach ($workload in $Workloads) {
        $common = $base.Clone()
        $bulk = $workload -eq 'bulk'
        $file = Join-Path $Inputs "inputs-$n.cbr"
        if ($bulk) {
            $common += @('--mods','deathmatch','--mod-option','deathmatch.kills=100000')
            $file = "$dir/bulk-$n.cbr"
        }
        if (!(Test-Path -LiteralPath $file)) {
            if (!$bulk -and $ExpectedRun) { throw "Missing archived inputs $file" }
            $radius = if ($n -eq 1023) { 25 } else { 15 }
            Write-Host "$(Get-Date -Format HH:mm:ss) capture $file"
            $capture = $common + @('--fake-radius',$radius,'--fake-seed',42)
            if (!$bulk) { $capture += '--fake-fight' }
            $capture += @('--record',$file)
            Invoke-CrowdServer $exe $capture "$dir/capture-$workload-$n.log" | Out-Null
        }
        if ($bulk) { $common += @('--mod-option','deathmatch.bench_bulk=1') }
        $hash = Save-Identity "$workload-$n" $file
        if (!$bulk -and $ExpectedRun -and (Get-Content "$ExpectedRun/builds.txt") -cnotcontains "inputs-$n $hash") {
            throw "Unmatched recording $file"
        }
        $common += @('--bench-inputs',$file,'--mod-option','deathmatch.bench_audit=1')
        for ($block = 1; $block -le $Blocks; ++$block) {
            $masks = $AffinityMasks.Clone()
            if (($block % 2 -eq 0) -xor $bulk) { [array]::Reverse($masks) }
            foreach ($mask in $masks) {
                $schedule = if ($mask) { '0x{0:X}' -f $mask } else { 'default' }
                $order = $orders[$block - 1].Clone()
                if ([bool]$mask -xor $bulk) { [array]::Reverse($order) }
                $position = 0
                foreach ($mode in $order) {
                    $position++
                    $key = "$workload-$n-$block-$schedule-$mode"
                    $existing = @($done.Where({ $_.key -eq $key }))
                    if ($existing.Count) {
                        if ($existing.Count -ne 1 -or $existing[0].serverHash -ne $serverHash -or
                            $existing[0].inputHash -ne $hash -or $existing[0].position -ne "$position") {
                            throw "Inconsistent existing result $key"
                        }
                        continue
                    }
                    $log = "$dir/$key.log"
                    $arguments = $common.Clone()
                    if ($mode -eq 'selective') {
                        $arguments += @('--mod-option','deathmatch.score_single=1','--selective-repair')
                    } elseif ($mode -ne 'legacy') { $arguments += @('--mod-option',"deathmatch.score_$mode=1") }
                    Write-Host "$(Get-Date -Format HH:mm:ss) $key"
                    $peak = Invoke-CrowdServer $exe $arguments $log $mask
                    $report = (Get-Content -LiteralPath $log -Raw).Replace([string][char]13,'')
                    $audit = [regex]::Match($report,'(?m)^score audit: scores (\w+) physics (\w+) changes (\d+) rows (\d+) ops (\d+) groups (\d+) burst ([0-9.]+)$')
                    $state = [regex]::Match($report,'recorded inputs: 600 timed ticks, plan digest (\w+), simulation (\w+)')
                    $bytes = [regex]::Match($report,'crowd bytes: frames (\d+) states (\d+) other (\d+) estimated wire (\d+)')
                    if (!$audit.Success -or !$state.Success -or !$bytes.Success -or $report -notmatch '; 0 started over' -or
                        $report -notmatch "fake players' inputs 0\.00" -or $report -match 'invalid public integer|score shadow mismatch') {
                        throw "Invalid workload $log"
                    }
                    $row = [pscustomobject]@{
                        key=$key; workload=$workload; players=$n; schedule=$schedule; block=$block; position=$position; mode=$mode
                        mean=Read-CrowdMetric $report '(?m)^server tick'
                        p50=Read-CrowdMetric $report 'p50'; p95=Read-CrowdMetric $report 'p95'; p99=Read-CrowdMetric $report 'p99'
                        awardMs=if ($bulk) { $audit.Groups[7].Value } else { '' }
                        callbackMs=Read-CrowdMetric ([regex]::Match($report,'(?m)^  mods: (.*) ms').Groups[1].Value) '\bdeathmatch'
                        peakMiB=$peak; frames=$bytes.Groups[1].Value; states=$bytes.Groups[2].Value
                        other=$bytes.Groups[3].Value; wire=$bytes.Groups[4].Value
                        scores=$audit.Groups[1].Value; physics=$audit.Groups[2].Value; changes=$audit.Groups[3].Value
                        rows=$audit.Groups[4].Value; ops=$audit.Groups[5].Value; groups=$audit.Groups[6].Value
                        plan=$state.Groups[1].Value; simulation=$state.Groups[2].Value; inputHash=$hash; serverHash=$serverHash
                    }
                    if ($bulk -and ([int]$row.changes -ne 10*$n -or
                        ($mode -eq 'shared' -and ($row.ops -ne '10' -or $row.groups -ne '10')) -or
                        ($mode -in 'results','atomic','single','selective' -and [int]$row.rows -ne 10*$n))) { throw "Incorrect bulk delivery $log" }
                    if (!$bulk -and $mode -eq 'legacy' -and $ExpectedRun) {
                        $old = Get-Content "$ExpectedRun/$n-1-default-reference.log" -Raw
                        if (!$old.Contains($state.Value) -or !$old.Contains($bytes.Value)) { throw "Legacy differs from archive $log" }
                    }
                    foreach ($prior in $done.Where({ $_.workload -eq $workload -and $_.players -eq $n })) {
                        $fields = @('scores','physics','changes')
                        if ($prior.mode -ne 'legacy' -and $mode -ne 'legacy') {
                            $fields += 'simulation'
                            # Filtering the compact state can change selection and encoded deltas.
                            if ($prior.mode -ne 'single' -and $mode -ne 'single') { $fields += @('plan','states') }
                            if ($prior.mode -in 'single','atomic' -and $mode -in 'single','atomic') {
                                $fields += @('frames','rows','ops','groups')
                            }
                        }
                        if ($prior.mode -eq $mode -or $CompareRepair) { $fields += @('simulation','plan','frames','states','other','wire','ops','rows','groups') }
                        foreach ($f in $fields) {
                            if ($prior.$f -cne $row.$f) { throw "$f mismatch $($prior.key) vs $key. See $log" }
                        }
                    }
                    $row | Export-Csv $csv -Append -UseQuotes AsNeeded
                    $done += $row
                    Write-Host "mean $($row.mean) p99 $($row.p99) wire $($row.wire)"
                }
            }
        }
    }
}

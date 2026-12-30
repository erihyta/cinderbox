#requires -Version 7
# Run from the repo root with the Godot extensions and local packages installed.
param(
    [Parameter(Mandatory)][string]$Godot,
    [Parameter(Mandatory)][string]$Server,
    [Parameter(Mandatory)][string]$Run,
    [ValidateSet('replay','live')][string[]]$Workloads = @('replay','live'),
    [ValidateRange(1,3)][int]$Blocks = 3,
    [ValidateRange(2,1023)][int]$Players = 16,
    [ValidateRange(6,300)][int]$Seconds = 18,
    [switch]$VerboseGodot
)
$ErrorActionPreference = 'Stop'
$Godot = (Resolve-Path -LiteralPath $Godot).Path
$Server = (Resolve-Path -LiteralPath $Server).Path
$dir = (New-Item -ItemType Directory -Force -Path $Run).FullName.Replace('\','/')
$packages = Join-Path (Split-Path $Server) 'packages'
$csv = "$dir/render.csv"
if (Test-Path $csv) { throw "Use a fresh output directory for each comparison" }
$CheckIsolation = $true
Add-Type -AssemblyName System.Windows.Forms
. (Join-Path $PSScriptRoot 'crowd_process.ps1')

function Invoke-ScoreClient([string[]]$arguments, [string]$key) {
    $start = [System.Diagnostics.ProcessStartInfo]::new($Godot)
    $start.WorkingDirectory = $PWD.Path
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    foreach ($arg in $arguments) { $start.ArgumentList.Add($arg) }
    $p = [System.Diagnostics.Process]::Start($start)
    try {
        $out = $p.StandardOutput.ReadToEndAsync()
        $err = $p.StandardError.ReadToEndAsync()
        $peak = 0L
        $limit = [DateTime]::UtcNow.AddSeconds($Seconds + 75)
        while (!$p.WaitForExit(200)) {
            if ([DateTime]::UtcNow -gt $limit) {
                $p.Kill($true)
                $p.WaitForExit()
                break
            }
            $p.Refresh()
            $peak = [math]::Max($peak,$p.PeakWorkingSet64)
        }
        $text = ($out.Result + $err.Result).Replace("`r",'')
        $text | Set-Content "$dir/$key.log"
        if ($p.ExitCode -or $text -match '(?m)^(SCRIPT ERROR:|ERROR:|WARNING: .*ObjectDB instances were leaked)' -or $text -notmatch '(?m)^score probe: (.+)$') {
            throw "Client failure, see $dir/$key.log"
        }
        $data = $Matches[1] | ConvertFrom-Json
        $data | Add-Member -NotePropertyName peakMiB -NotePropertyValue ([math]::Round($peak / 1MB))
        return $data
    }
    finally {
        if (!$p.HasExited) { $p.Kill($true); $p.WaitForExit() }
        $p.Dispose()
    }
}

$modes = 'legacy','results','shared'
$common = @('--character','mannequin','--fake-radius',3,'--fake-fight','--fake-seed',42,'--fake-rtt',100,'--mod-option','deathmatch.kills=100','--mod-option','combat.max_health=20')
$options = @{legacy=@(); results=@('--mod-option','deathmatch.score_results=1'); shared=@('--mod-option','deathmatch.score_shared=1')}
if ('replay' -in $Workloads) {
    foreach ($mode in $modes) {
        $capture = $common + $options[$mode] + @('--packages',$packages,'--fake-players',$Players,'--bench',$Seconds,'--record',"$dir/$mode.cbr")
        Invoke-CrowdServer $Server $capture "$dir/capture-$mode.log" | Out-Null
    }
}
$baseline = $null
foreach ($work in $Workloads) {
    for ($block = 0; $block -lt $Blocks; $block++) {
        for ($pos = 0; $pos -lt 3; $pos++) {
            if (Get-Process -Name cb_server*,cb_net_tests,cb_tests,cmake,ninja,clang* -ErrorAction SilentlyContinue) { throw 'Competing process' }
            $mode = $modes[($pos+$block)%3]
            $key = "$work-$($block+1)-$mode"
            $arguments = @('--path','godot','--windowed','--resolution','1600x900','--disable-vsync','--audio-driver','Dummy',
                '--','--score-probe',"--autoplay=$($Seconds+1)",'--measure-from=3',"--config=$dir/player.cfg","--cache=$dir/cache","--screenshot=$dir/$key.png")
            if ($VerboseGodot) { $arguments = @('--verbose') + $arguments }
            if ($work -eq 'replay') {
                $arguments += "--replay=$dir/$mode.cbr"
            } else {
                $serverArgs = $common + $options[$mode] + @('--fake-players',($Players-1))
                $arguments += @('--host-local',"--server-exe=$Server","--server-arg=$($serverArgs -join ' ')",'--name=Observer')
            }
            Write-Host "$(Get-Date -Format HH:mm:ss) $key"
            $r = Invoke-ScoreClient $arguments $key
            if ($r.desyncs -or !$r.checksums -or $r.rows.Count -ne $Players -or !$r.frames -or !(Test-Path "$dir/$key.png")) { throw "Bad run $key" }
            if ($work -eq 'live' -and ($r.welcomes -ne 1 -or $r.mismatches -or $r.failures -or $r.repairs -or
                ($r.checks -gt 0) -ne ($mode -ne 'legacy') -or ($r.operations -gt 0) -ne ($mode -eq 'shared'))) {
                throw "Wrong delivery mode or diverging totals in $key"
            }
            if ($r.width -ne 1600 -or $r.height -ne 900) { throw "Unexpected viewport $key" }
            $points = 0
            $last = [int]::MaxValue
            $names = @{}
            foreach ($entry in $r.rows) {
                if (!$entry[0] -or $names.ContainsKey($entry[0]) -or $entry[1] -notmatch '^-?[0-9]+$' -or !$entry[4] -or [int]$entry[1] -gt $last) {
                    throw "Missing, clipped or unsorted score in $key"
                }
                $names[$entry[0]] = $true
                $last = [int]$entry[1]
                $points += [math]::Abs($last)
            }
            if (!$points) { throw "No scoring in $key" }
            # Hybrid character state and confirmed totals may arrive separately.
            # Keep the live snapshot for inspection. Only require exact equality
            # across modes when replaying the same completed fight.
            $rows = ConvertTo-Json -InputObject $r.rows -Compress
            if ($work -eq 'replay') {
                if (!$r.ended -or $r.tick -ne $Seconds*60) { throw "Incomplete replay $key" }
                if ($null -eq $baseline) { $baseline = $rows }
                if ($rows -cne $baseline) { throw "Displayed scoreboard mismatch $key" }
            }
            $row = [pscustomobject]@{
                workload=$work; block=$block+1; position=$pos+1; mode=$mode; players=$Players
                frames=$r.frames; meanMs=$r.mean; p95Ms=$r.p95; p99Ms=$r.p99; clientMs=$r.client
                listsMs=$r.lists; labelsMs=$r.labels; peakMiB=$r.peakMiB; firstPlayingMs=$r.first_playing_ms
                tick=$r.tick; checksums=$r.checksums; desyncs=$r.desyncs; confirmed=$r.confirmed; welcomes=$r.welcomes
                checks=$r.checks; operations=$r.operations; mismatches=$r.mismatches; repairs=$r.repairs; failures=$r.failures
                scoreboard=$rows
            }
            foreach ($field in 'meanMs','p95Ms','p99Ms','clientMs','listsMs','labelsMs') {
                $row.$field = ([double]$row.$field).ToString('F6',[cultureinfo]::InvariantCulture)
            }
            $row | Export-Csv $csv -Append -UseQuotes AsNeeded
            Write-Host "  $($r.frames) frames, mean $($r.mean), p95 $($r.p95), $($r.peakMiB) MiB"
        }
    }
}

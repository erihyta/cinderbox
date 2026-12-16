# One isolated process per strategy and trace. Live runs are separate
# because socket waits and ENet polling would distort execution costs.
param(
    [Parameter(Mandatory)][string]$Build,
    [Parameter(Mandatory)][string]$Output,
    [ValidateRange(1,100)][int]$Rounds = 10,
    [long]$Affinity = 0,
    [switch]$Network
)
$ErrorActionPreference = 'Stop'
$exe = (Resolve-Path -LiteralPath (Join-Path $Build 'bin/cb_recovery.exe')).Path
$rules = (Resolve-Path -LiteralPath (Join-Path $Build 'tests/rules/dynamic.cbrules')).Path
if (Test-Path -LiteralPath $Output) { throw "Choose a fresh output path. Already exists $Output" }
$directory = Split-Path -Parent $Output
if ($directory) { New-Item -ItemType Directory -Force -Path $directory | Out-Null }
$runner = Get-Process -Id $PID
$original = $runner.ProcessorAffinity
$policies = 'full','original','block','replay2','replay8'
$count = 0
try {
    if ($Affinity) { $runner.ProcessorAffinity = [IntPtr]$Affinity }
    foreach ($round in 1..$Rounds) {
        $seed = 1000 + $round
        $profiles = if (!$Network) { 'offline' } elseif ($round % 2) { 'clean','loss' } else { 'loss','clean' }
        $reference = @{}
        foreach ($profile in $profiles) {
            for ($i = 0; $i -lt $policies.Count; ++$i) {
                $method = $policies[($round - 1 + $i) % $policies.Count]
                $busy = Get-Process -Name cb_*,clang*,ninja,cmake,ctest -ErrorAction SilentlyContinue
                if ($busy) { throw "Concurrent build or test detected $($busy.Name)" }
                $lines = if ($Network) { & $exe $rules $method $seed $profile }
                         else { & $exe $rules $method $seed }
                if ($LASTEXITCODE -or $lines.Count -ne 2) { throw "Failed $method $seed $profile" }
                $row = $lines | ConvertFrom-Csv
                if ($Affinity -and [long]$row.affinity -ne $Affinity) { throw 'Unexpected child affinity' }
                foreach ($field in 'trace_hash','view_hash','inputs','delivered','entry_bytes','frame_bytes','seconds','stale') {
                    if ($reference.ContainsKey($field) -and $reference[$field] -ne $row.$field) {
                        throw "Mismatch in $field for $method $seed $profile"
                    }
                    $reference[$field] = $row.$field
                }
                if ($profile -eq 'loss' -and ![int]$row.dropped) { throw 'No packet loss observed' }
                if ($profile -eq 'clean' -and ([int]$row.dropped -or [int]$row.duplicated)) { throw 'Unexpected interference' }
                ++$count
                if ($count -eq 1) { "run,profile,$($lines[0])" | Set-Content -Path $Output -Encoding ascii }
                "$count,$profile,$($lines[1])" | Add-Content -Path $Output -Encoding ascii
                Write-Output "$count $method $seed $profile, $($row.cpu_ms) ms process CPU, $($row.down_bytes) B repair down"
                Start-Sleep -Milliseconds 350
            }
        }
    }
} finally {
    if ($Affinity) { $runner.ProcessorAffinity = $original }
}

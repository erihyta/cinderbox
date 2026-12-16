# One foreground benchmark at a time. Build cb_factory or cb_chains first.
param(
    [Parameter(Mandatory)][string]$Build,
    [string]$Output = "build/factory/runs.csv",
    [ValidateRange(1,30)][int]$Rounds = 3,
    [long]$Affinity = 0,
    [switch]$Chains
)
$ErrorActionPreference = "Stop"
$fixture = if ($Chains) { 'chains' } else { 'factory' }
$exe = (Resolve-Path -LiteralPath (Join-Path $Build "bin/cb_$fixture.exe")).Path
$rules = (Resolve-Path -LiteralPath (Join-Path $Build "tests/rules/$fixture.cbrules")).Path
$fields = if ($Chains) { 'inputs','plates','strips','digest','final_hash' }
          else { 'units','join_hash','final_hash','event_bytes','events','join_bytes','definition_bytes','digest' }
if (Test-Path -LiteralPath $Output) { throw "Choose a fresh output file. Already exists: $Output" }
$directory = Split-Path -Parent $Output
if ($directory) { New-Item -ItemType Directory -Force -Path $directory | Out-Null }
$runner = Get-Process -Id $PID
$original = $runner.ProcessorAffinity
$reference = @{}
$methods = 'poll','scheduled','calculated'
$roles = 'server','observer'
$intervals = 3600,60
$run = 0
try {
    if ($Affinity) { $runner.ProcessorAffinity = [IntPtr]$Affinity }
    for ($round = 0; $round -lt $Rounds; ++$round) {
        foreach ($i in 0,1) {
            $interval = $intervals[($round + $i) % 2]
            foreach ($j in 0,1) {
                if ($Chains -and $j) { continue }
                $role = $roles[($i + $j + $round) % 2]
                if ($Chains) { $role = 'graph' }
                foreach ($k in 0,1,2) {
                    $method = $methods[($round + $k) % 3]
                    $busy = Get-Process -Name cb_*,clang*,ninja,cmake -ErrorAction SilentlyContinue
                    if ($busy) { throw "Concurrent build or test process detected: $($busy.Name)" }
                    $lines = if ($Chains) { & $exe $rules $method $interval }
                             else { & $exe $rules $method $role $interval }
                    if ($LASTEXITCODE -or $lines.Count -ne 2) { throw "Failed $method $role $interval" }
                    $row = $lines | ConvertFrom-Csv
                    if ($Affinity -and [long]$row.affinity -ne $Affinity) { throw "Unexpected child affinity" }
                    # Check the full digest within each read cadence and common
                    # invariants across all strategies, processes and cadences.
                    foreach ($field in $fields) {
                        $key = if ($field -eq 'digest') { "$field-$interval" } else { $field }
                        if ($reference.ContainsKey($key) -and $reference[$key] -ne $row.$field) {
                            throw "Mismatch in $key for $method $role $interval"
                        }
                        $reference[$key] = $row.$field
                    }
                    ++$run
                    if ($run -eq 1) { "run,round,$($lines[0])" | Set-Content -Path $Output -Encoding ascii }
                    "$run,$($round+1),$($lines[1])" | Add-Content -Path $Output -Encoding ascii
                    Write-Output "$run $method $role $interval ticks, $($row.work_ms) ms"
                    Start-Sleep -Milliseconds 350
                }
            }
        }
    }
} finally {
    if ($Affinity) { $runner.ProcessorAffinity = $original }
}

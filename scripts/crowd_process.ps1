# Shared by the strict crowd comparison and the cross-format scoreboard runner.
function Invoke-CrowdServer([string]$exe, [string[]]$arguments, [string]$log, [long]$ProcessorAffinity = 0) {
    if ($CheckIsolation) {
        if ($IsWindows -and [System.Windows.Forms.SystemInformation]::PowerStatus.PowerLineStatus -eq 'Offline') {
            throw 'Connect AC power before running benchmarks'
        }
        if (Get-Process -Name cb_server*,cb_score_server,cb_netsim,cb_net_tests,cb_tests,cb_replay,cmake,ninja,clang*,cb_factory* -ErrorAction SilentlyContinue) {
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

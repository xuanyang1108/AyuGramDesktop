# Continues a Release build of Telegram.exe.
# Killing the compiler as soon as C1060 appears makes the next attempt
# rebuild files that already compiled, and that rebuild misses the
# six-hour job limit. Let the attempt finish. Stop it only when the
# compiler has printed nothing for 15 minutes.
$ErrorActionPreference = 'Continue'

$out = if (Test-Path '..\out') { '..\out' } else { 'out' }
$heapPattern = 'error C1060|error C1076|error C3859'
$reader = {
    param($stream, $shared, $queue)
    try {
        while ($true) {
            $line = $stream.ReadLine()
            if ($null -eq $line) {
                break
            }
            [void]$queue.Enqueue($line)
            if ($line -match $shared.Pattern) {
                $shared.Heap = $true
            }
        }
    } catch {
    }
}

function Show-FreeMemory {
    $os = Get-CimInstance Win32_OperatingSystem
    $freeMb = [int]($os.FreePhysicalMemory / 1024)
    Write-Host "Free memory: $freeMb MB"
}

function Receive-Lines($queue) {
    $line = $null
    $got = $false
    while ($queue.TryDequeue([ref]$line)) {
        Write-Host $line
        $got = $true
    }
    if ($got) {
        $script:lastOutput = Get-Date
    }
}

for ($attempt = 1; $attempt -le 3; $attempt++) {
    Write-Host "Starting compile attempt $attempt"
    Show-FreeMemory
    $shared = @{ Heap = $false; Pattern = $heapPattern }
    $queue = New-Object 'System.Collections.Concurrent.ConcurrentQueue[string]'
    $stopped = $false
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = 'cmake'
    $psi.Arguments = "--build $out --config Release --target Telegram -- /m:1 /nodeReuse:false"
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.WorkingDirectory = (Get-Location).Path
    $proc = New-Object System.Diagnostics.Process
    $proc.StartInfo = $psi
    [void]$proc.Start()

    $outJob = [powershell]::Create()
    [void]$outJob.AddScript($reader.ToString()).AddArgument($proc.StandardOutput).AddArgument($shared).AddArgument($queue)
    $outHandle = $outJob.BeginInvoke()
    $errJob = [powershell]::Create()
    [void]$errJob.AddScript($reader.ToString()).AddArgument($proc.StandardError).AddArgument($shared).AddArgument($queue)
    $errHandle = $errJob.BeginInvoke()

    $script:lastOutput = Get-Date
    while (-not $proc.HasExited) {
        Receive-Lines $queue
        $silent = ((Get-Date) - $script:lastOutput).TotalMinutes
        if ($silent -ge 15) {
            Write-Host "No compiler output for 15 minutes on attempt $attempt. Stopping this attempt so the next one can continue."
            & taskkill.exe /F /T /PID $proc.Id | Out-Host
            $stopped = $true
            break
        }
        Start-Sleep -Seconds 2
    }
    if (-not $proc.HasExited) {
        try {
            [void]$proc.WaitForExit(30000)
        } catch {
        }
    }
    $deadline = (Get-Date).AddSeconds(20)
    while ((-not $outHandle.IsCompleted -or -not $errHandle.IsCompleted) -and (Get-Date) -lt $deadline) {
        Receive-Lines $queue
        Start-Sleep -Milliseconds 200
    }
    if (-not $outHandle.IsCompleted) {
        $outJob.Stop()
    }
    if (-not $errHandle.IsCompleted) {
        $errJob.Stop()
    }
    Receive-Lines $queue
    $outJob.Dispose()
    $errJob.Dispose()

    if (-not $stopped -and $proc.ExitCode -eq 0) {
        exit 0
    }
    if (-not $stopped -and -not $shared.Heap) {
        Write-Host "Compile attempt $attempt failed with exit code $($proc.ExitCode)."
        exit 1
    }
    Write-Host "Compile attempt $attempt stopped. Retrying files that did not finish."
    Start-Sleep -Seconds 15
}

Write-Host "Compile did not finish after 3 attempts."
exit 1

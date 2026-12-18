# Continues a Release build of Telegram.exe.
# A compiler heap error (C1060, C1076, C3859) makes cl.exe sit until the
# job's six-hour limit. Stop that attempt so the next one resumes from
# the object files that already compiled.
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
    while ($queue.TryDequeue([ref]$line)) {
        Write-Host $line
    }
}

for ($attempt = 1; $attempt -le 3; $attempt++) {
    Write-Host "Starting compile attempt $attempt"
    Show-FreeMemory
    $shared = @{ Heap = $false; Pattern = $heapPattern }
    $queue = New-Object 'System.Collections.Concurrent.ConcurrentQueue[string]'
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

    while (-not $proc.HasExited) {
        Receive-Lines $queue
        if ($shared.Heap) {
            Write-Host "Compiler heap error on attempt $attempt. Stopping this attempt so the next one can continue."
            & taskkill.exe /F /T /PID $proc.Id | Out-Host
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

    if (-not $shared.Heap -and $proc.ExitCode -eq 0) {
        exit 0
    }
    if (-not $shared.Heap) {
        Write-Host "Compile attempt $attempt failed with exit code $($proc.ExitCode)."
        exit 1
    }
    Write-Host "Compile attempt $attempt stopped. Retrying files that did not finish."
    Start-Sleep -Seconds 15
}

Write-Host "Compile did not finish after 3 attempts."
exit 1

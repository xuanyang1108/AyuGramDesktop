param(
	[Parameter(Mandatory = $true)]
	[string]$BuildDir,
	[int]$StallMinutes = 12
)

$ErrorActionPreference = 'Continue'
$log = Join-Path $env:RUNNER_TEMP ("telegram-build-" + [guid]::NewGuid().ToString('n') + ".log")
Write-Host "Build log: $log"
$cmd = "cmake --build `"$BuildDir`" --config Release --target Telegram -- /m:1 /nodeReuse:false > `"$log`" 2>&1"
$proc = Start-Process -FilePath 'cmd.exe' -ArgumentList @('/d', '/c', $cmd) -PassThru -WindowStyle Hidden
$lastLen = -1
$lastChange = Get-Date
while (-not $proc.HasExited) {
	Start-Sleep -Seconds 20
	$len = 0
	if (Test-Path -LiteralPath $log) {
		$len = (Get-Item -LiteralPath $log).Length
	}
	if ($len -ne $lastLen) {
		$lastLen = $len
		$lastChange = Get-Date
		Write-Host ("Build log bytes: {0}" -f $len)
	}
	$quiet = (Get-Date) - $lastChange
	if ($quiet.TotalMinutes -ge $StallMinutes) {
		Write-Host "No build output for $StallMinutes minutes. Stopping the compiler."
		& taskkill.exe /F /T /PID $proc.Id
		Get-Process -Name cl, MSBuild, cmake -ErrorAction SilentlyContinue | Stop-Process -Force
		if (Test-Path -LiteralPath $log) {
			Get-Content -LiteralPath $log -Tail 40 | ForEach-Object { Write-Host $_ }
		}
		exit 1
	}
}
$proc.Refresh()
$code = $proc.ExitCode
if ($null -eq $code) {
	$code = 1
}
if (Test-Path -LiteralPath $log) {
	Get-Content -LiteralPath $log -Tail 40 | ForEach-Object { Write-Host $_ }
}
Write-Host "Build exit code: $code"
exit $code

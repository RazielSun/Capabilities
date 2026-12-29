# Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.
# Single-player (standalone -game) smoke run of a host map with the Capabilities probe, from the editor binaries
# or a packaged build. Reports the probe's counters, capability warnings, ensures and crashes.
#   powershell -File Tools\probe_win64.ps1 -HostName MyHost [-Map /Game/...] [-Seconds 25] [-Packaged <dir>] [-Extra ""]
param(
	[Parameter(Mandatory = $true)][string]$HostName,
	[string]$Map = '',
	[int]$Seconds = 25,
	[string]$Packaged = '',
	[string]$Extra = '',
	[string]$ProjectsRoot = $env:CAP_HOSTS_ROOT,
	[string]$OutRoot = ''
)
. (Join-Path $PSScriptRoot 'hosts_common.ps1')
if (-not $OutRoot) { $OutRoot = Get-CapOutRoot 'probe' }
$Info = Get-HostInfo $HostName $ProjectsRoot
New-Item -ItemType Directory -Force $OutRoot | Out-Null
$Tag = '{0}_{1}{2}' -f (Get-Date -Format 'HHmmss'), $HostName, $(if ($Packaged) { '_packaged' } else { '' })
$Log = Join-Path $OutRoot "$Tag.log"
$NetLog = Join-Path $OutRoot "$Tag.netlog"
if ($Packaged) {
	$Exe = Get-ChildItem $Packaged -Recurse -Filter *.exe | Where-Object { $_.FullName -match 'Binaries\\Win64' -and $_.Name -notmatch 'CrashReport' } | Select-Object -First 1
	if (-not $Exe) { throw "No game executable under $Packaged" }
	$ArgList = @()
	if ($Map) { $ArgList += "-CapTravel=$Map" }
	$Exe = $Exe.FullName
} else {
	$Exe = Join-Path $Info.Engine 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
	$ArgList = @("`"$($Info.Uproject)`"")
	if ($Map) { $ArgList += $Map }
	$ArgList += '-game'
}
$ArgList += @('-nullrhi', '-nosound', '-unattended', '-nosplash', '-NoP4', '-CapProbe', '-CapTestHooks', "-CapQuitAfter=$Seconds", "-CapNetLog=`"$NetLog`"", '-log', "-abslog=`"$Log`"")
if ($Extra) { $ArgList += $Extra }
$Start = Get-Date
$Shipping = $Packaged -and ($Exe -match '-Shipping\.exe$')
if ($Shipping) {
	# Shipping: no test hooks (no -CapQuitAfter, no net log) and no log file. Check it stays up, then close it.
	# A packaged game keeps Saved\ under %LOCALAPPDATA%\<Project>.
	$CrashDir = Join-Path $env:LOCALAPPDATA ((Split-Path (Split-Path (Split-Path (Split-Path $Exe))) -Leaf) + '\Saved\Crashes')
	if ($HostName -match '56|57') { $ArgList += '-CapDemoBot' }
	$CrashesBefore = @(Get-ChildItem $CrashDir -Directory -ErrorAction SilentlyContinue).Count
	$Proc = Start-Process -FilePath $Exe -ArgumentList $ArgList -PassThru -WindowStyle Hidden
	$Exited = $Proc.WaitForExit(($Seconds + 5) * 1000)
	$Alive = -not $Exited
	if ($Alive) { Stop-Process -Id $Proc.Id -Force -ErrorAction SilentlyContinue }
	$CrashesAfter = @(Get-ChildItem $CrashDir -Directory -ErrorAction SilentlyContinue).Count
	"[$HostName] Shipping: alive after {0}s={1} exit={2} new crash reports={3} ($Exe)" -f ($Seconds + 5), $Alive, $(if ($Exited) { $Proc.ExitCode } else { 'killed by script' }), ($CrashesAfter - $CrashesBefore)
	"[$HostName] RESULT " + $(if ($Alive -and $CrashesAfter -eq $CrashesBefore) { 'OK' } else { 'FAIL' })
	if (-not ($Alive -and $CrashesAfter -eq $CrashesBefore)) { exit 1 }
	exit 0
}
$Proc = Start-Process -FilePath $Exe -ArgumentList $ArgList -PassThru -WindowStyle Hidden
if (-not $Proc.WaitForExit(($Seconds + 180) * 1000)) {
	Stop-Process -Id $Proc.Id -Force -ErrorAction SilentlyContinue
	"[$HostName] TIMEOUT (killed)"
}
$Elapsed = ((Get-Date) - $Start).TotalSeconds
"[$HostName] exit={0} ({1:n0}s) log=$Log" -f $Proc.ExitCode, $Elapsed
if (Test-Path $Log) {
	$Stats = Select-String -Path $Log -Pattern 'CapProbe stats:.*' | Select-Object -Last 1
	$Active = Select-String -Path $Log -Pattern 'CapProbe active in .*' | Select-Object -Last 1
	if ($Active) { "  " + $Active.Matches[0].Value }
	if ($Stats) { "  " + $Stats.Matches[0].Value } else { "  NO PROBE STATS" }
	Select-String -Path $Log -Pattern 'LogCapabilities: (Warning|Error)|Ensure condition failed|Critical error|Fatal error|Unhandled Exception' |
		ForEach-Object { $_.Line -replace '^\[[^\]]*\]\[[^\]]*\]', '' } | Group-Object | Select-Object -First 8 | ForEach-Object { "  {0}x {1}" -f $_.Count, $_.Name }
}
$Final = if (Test-Path $NetLog) { Select-String -Path $NetLog -Pattern 'ev=final.*' | Select-Object -Last 1 } else { $null }
if ($Final) { "  " + ($Final.Matches[0].Value) }
$Bad = (-not (Test-Path $Log)) -or -not (Select-String -Path $Log -Pattern 'CapProbe stats:' -Quiet) -or
	(Select-String -Path $Log -Pattern 'Ensure condition failed|Critical error|Fatal error|Unhandled Exception' -Quiet) -or $Proc.ExitCode -ne 0
if ($Packaged -and -not (Test-Path $Log)) { $Bad = $Proc.ExitCode -ne 0 } # Shipping writes no log: exit code only
"[$HostName] RESULT " + $(if ($Bad) { 'FAIL' } else { 'OK' })
if ($Bad) { exit 1 }

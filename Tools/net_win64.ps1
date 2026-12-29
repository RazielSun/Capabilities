# Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.
# Multi-process network run of a host map with the capability bot (or the CapabilitiesProbe with -Probe), then a
# crumb-trace comparison. Works for any host under ProjectsRoot (engine from the .uproject's EngineAssociation).
#   powershell -File Tools\net_win64.ps1 -HostName MyHost -Map /Game/Maps/MyMap
#       [-Mode listen|dedicated] [-Clients 2] [-Seconds 40] [-LagMs 0] [-LossPct 0] [-LateJoinAt 0]
#       [-Packaged <dir with Windows\<Host>.exe>] [-Label name] [-Extra "-foo -bar"] [-SkewSeconds 0]
# -SkewSeconds S gives every process its own control clock (server 0, client1 +S, client2 -S/2, client3 +2S, ...):
# machines with different uptimes. All processes stop deciding (quiesce) a few seconds before the end and log their
# crumb state, which net_compare.py requires to be identical everywhere.
# Every process writes <run>\<tag>.netlog (CapabilityNetLog) and <run>\<tag>.ue.log; Tools\net_compare.py checks
# that every sent crumb was applied on the other machines in order, and reports latency, schedule cost and bandwidth.
param(
	[Parameter(Mandatory = $true)][string]$HostName,
	[Parameter(Mandatory = $true)][string]$Map,
	[ValidateSet('listen', 'dedicated')][string]$Mode = 'listen',
	[int]$Clients = 2,
	[int]$Seconds = 40,
	[int]$LagMs = 0,
	[int]$LossPct = 0,
	[int]$LateJoinAt = 0,
	[string]$Packaged = '',
	[string]$Label = '',
	[string]$Extra = '',
	[double]$SkewSeconds = 0,
	[switch]$Probe,
	[int]$Port = 7777,
	# Extra seconds for slow process start (a loaded machine needs a minute per editor process): the server gets them
	# before clients start, and every process's end time moves by twice as much.
	[int]$Warmup = 0,
	[string]$ProjectsRoot = $env:CAP_HOSTS_ROOT,
	[string]$OutRoot = ''
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'hosts_common.ps1')
if (-not $OutRoot) { $OutRoot = Get-CapOutRoot 'net' }
$Info = Get-HostInfo $HostName $ProjectsRoot
if (-not $Label) { $Label = "{0}_{1}_{2}c_lag{3}_loss{4}" -f $HostName, $Mode, $Clients, $LagMs, $LossPct }
$Run = Join-Path $OutRoot ("{0}_{1}" -f (Get-Date -Format 'HHmmss'), $Label)
New-Item -ItemType Directory -Force $Run | Out-Null

if ($Packaged) {
	$Exe = Get-ChildItem $Packaged -Recurse -Filter *.exe | Where-Object { $_.FullName -match 'Binaries\\Win64' -and $_.Name -notmatch 'CrashReport' } | Select-Object -First 1
	if (-not $Exe) { throw "No game executable under $Packaged" }
	$Exe = $Exe.FullName
	$Base = @()
} else {
	$Exe = Join-Path $Info.Engine 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
	$Base = @("`"$($Info.Uproject)`"")
}

# Every process ends around the same wall time: quiesce 8 s before it, state dump 4 s before it, clients quit 3 s
# after it and the server 7 s after it (a server shutting down first would unpossess pawns while clients still log).
$T0 = Get-Date
$EndUtc = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds() + 8 + 2 * $Clients + $LateJoinAt + $Seconds + 2 * $Warmup
$QuiesceUtc = $EndUtc - 8
$Skews = @(0, 1, -0.5, 2, -1.5, 3)
$Emu = @()
if ($LagMs -gt 0) { $Emu += "NetEmulation.PktLag $LagMs" }
if ($LossPct -gt 0) { $Emu += "NetEmulation.PktLoss $LossPct" }
$ExecCmds = if ($Emu.Count) { '-ExecCmds="' + ($Emu -join ', ') + '"' } else { '' }
$Bot = if ($Probe) { '-CapProbe' } else { '-CapDemoBot' }
$Common = "-nullrhi -nosound -unattended -nosplash -NoP4 $Bot -log $ExecCmds $Extra"

function Start-Instance([string]$Tag, [string]$UrlAndMode, [int]$Margin, [int]$Index) {
	$QuitUtc = $EndUtc + $Margin
	$QuitAfter = [Math]::Max(10, $QuitUtc - [DateTimeOffset]::UtcNow.ToUnixTimeSeconds() + 60) # fallback only
	$Skew = $SkewSeconds * $Skews[[Math]::Min($Index, $Skews.Count - 1)]
	if ($Packaged) {
		# Shipping ignores a command-line map URL: travel through the plugin's -CapTravel hook instead.
		$Url = ($UrlAndMode -split ' ')[0]
		$UrlAndMode = "-CapTravel=$Url " + (($UrlAndMode -split ' ' | Select-Object -Skip 1) -join ' ')
	}
	$ArgList = @($Base) + @($UrlAndMode) + @("-CapTestHooks", "-CapNetLog=`"$Run\$Tag.netlog`"", "-CapNetTag=$Tag", "-CapQuitAfter=$QuitAfter", "-CapQuitUtc=$QuitUtc", "-CapQuiesceUtc=$QuiesceUtc", "-abslog=`"$Run\$Tag.ue.log`"") + @($Common)
	if ($Skew -ne 0) { $ArgList += "-CapClockSkew=$Skew" }
	$Proc = Start-Process -FilePath $Exe -ArgumentList $ArgList -PassThru -WindowStyle Hidden
	"{0,-8} pid={1} {2}" -f $Tag, $Proc.Id, $UrlAndMode | Tee-Object -Append "$Run\run.txt" | Out-Host
	return $Proc
}

$Procs = @()
if ($Mode -eq 'listen') {
	$Procs += Start-Instance 'server' ($Map + "?listen -game -port=$Port") 7 0
} else {
	$Procs += Start-Instance 'server' "$Map -server -port=$Port" 7 0
}
Start-Sleep -Seconds (8 + $Warmup)
for ($i = 1; $i -le $Clients; $i++) {
	$Procs += Start-Instance "client$i" "127.0.0.1:$Port -game" 3 $i
	Start-Sleep -Seconds 2
}
if ($LateJoinAt -gt 0) {
	Start-Sleep -Seconds $LateJoinAt
	$Procs += Start-Instance 'latejoin' "127.0.0.1:$Port -game" 3 ($Clients + 1)
}

$Deadline = (Get-Date).AddSeconds(($EndUtc - [DateTimeOffset]::UtcNow.ToUnixTimeSeconds()) + 150)
foreach ($P in $Procs) {
	$Left = [Math]::Max(1, ($Deadline - (Get-Date)).TotalMilliseconds)
	if (-not $P.WaitForExit([int]$Left)) { Stop-Process -Id $P.Id -Force -ErrorAction SilentlyContinue; "killed pid=$($P.Id) (timeout)" | Tee-Object -Append "$Run\run.txt" | Out-Host }
}
foreach ($P in $Procs) { "exit pid={0} code={1}" -f $P.Id, $P.ExitCode | Tee-Object -Append "$Run\run.txt" | Out-Host }

$Crash = Select-String -Path "$Run\*.ue.log" -Pattern 'Critical error|Fatal error|Unhandled Exception|Assertion failed' -ErrorAction SilentlyContinue
if ($Crash) { "CRASH:"; $Crash | Select-Object -First 5 | ForEach-Object { "  $($_.Filename): $($_.Line)" } }

& python -I (Join-Path $PSScriptRoot 'net_compare.py') $Run
$Code = $LASTEXITCODE
if ($Crash) { $Code = 2 }
"run dir: $Run"
exit $Code

# Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.
# Shared host lookup for the maintainer *_win64.ps1 scripts: engine root from the .uproject's EngineAssociation
# (UE_ROOT, else the launcher/source-build registry: Get-CapEngineRoot in lib\cap_env_win64.ps1), editor target and
# game executable name from Source\*.Target.cs.
#   CAP_HOSTS_ROOT  directory holding the host projects (<root>\<HostName>\*.uproject); required
#   CAP_OUT_ROOT    logs, traces and packages; default %TEMP%\Capabilities
. (Join-Path $PSScriptRoot 'lib\cap_env_win64.ps1')
# cap_env_win64.ps1 turns strict mode on for its own callers; these older scripts are not written for it.
Set-StrictMode -Off

function Get-CapOutRoot([string]$Name) {
	$Root = if ($env:CAP_OUT_ROOT) { $env:CAP_OUT_ROOT } else { Join-Path $env:TEMP 'Capabilities' }
	return Join-Path $Root $Name
}

function Get-HostInfo([string]$HostName, [string]$ProjectsRoot = $env:CAP_HOSTS_ROOT) {
	if (-not $ProjectsRoot) { throw 'Set CAP_HOSTS_ROOT (or pass -ProjectsRoot) to the directory holding the host projects.' }
	$Dir = Join-Path $ProjectsRoot $HostName
	$Uproject = Get-ChildItem $Dir -Filter *.uproject | Select-Object -First 1
	if (-not $Uproject) { throw "No .uproject in $Dir" }
	$Assoc = (Get-Content $Uproject.FullName -Raw | ConvertFrom-Json).EngineAssociation
	$Engine = Get-CapEngineRoot $Assoc
	if (-not $Engine) { throw "Unknown EngineAssociation '$Assoc' for $HostName" }
	$Targets = Get-ChildItem (Join-Path $Dir 'Source') -Filter *.Target.cs | Select-Object -ExpandProperty Name
	$Editor = ($Targets | Where-Object { $_ -match 'Editor\.Target\.cs$' } | Select-Object -First 1) -replace '\.Target\.cs$', ''
	$Game = ($Targets | Where-Object { $_ -notmatch '(Editor|Server|Client|EOS|Steam)' } | Select-Object -First 1) -replace '\.Target\.cs$', ''
	return [pscustomobject]@{ Name = $HostName; Dir = $Dir; Uproject = $Uproject.FullName; Engine = $Engine; EditorTarget = $Editor; GameTarget = $Game }
}

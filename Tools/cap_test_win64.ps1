<#
Tools/cap_test_win64.ps1 - run the Capabilities automation tests headlessly. The Win64 twin of Tools/cap_test.sh:
same filter, report directory, verdict script and exit codes.

    powershell -ExecutionPolicy Bypass -File Plugins\Capabilities\Tools\cap_test_win64.ps1
    powershell -ExecutionPolicy Bypass -File Plugins\Capabilities\Tools\cap_test_win64.ps1 Capabilities.Perf
    powershell -ExecutionPolicy Bypass -File Plugins\Capabilities\Tools\cap_test_win64.ps1 -Standalone -Project D:\MyGame

    <filter>      automation test path prefix, default "Capabilities."
    -EditorArgs   extra editor arguments
    -Standalone   skip the project's Tools\run_tests_win64.ps1 even when it exists

With a project Tools\run_tests_win64.ps1 this delegates to it and returns its exit code unchanged. Otherwise it
runs `Automation RunTests <filter>, Automation Quit,` in a fresh Saved\Capabilities\automation (deleted first so a
stale report never reads as a pass) and judges it with Tools\lib\cap_test_report.py, the file cap_test.sh runs.
Full output: Saved\Logs\cap_test.log. Build the editor target first.

The trailing comma in -ExecCmds is load-bearing: it splits on commas, so a filter may not contain one. The
editor may not exit after the tests: the run has a hard timeout (CAP_TEST_TIMEOUT, default 900 s); on expiry
the process tree is killed by PID and the result is exit 3, never a pass.

Exit codes: 0 every executed test passed; 1 a test failed or none ran; 2 usage, project or engine failure;
3 timeout, crash or an incomplete run.
#>
[CmdletBinding()]
param(
	[Parameter(Position = 0)]
	[string] $Filter = 'Capabilities.',
	[string] $Project,
	[switch] $Standalone,
	# Extra editor arguments.
	[string[]] $EditorArgs = @()
)

trap { [Console]::Error.WriteLine("ERROR: $($_.InvocationInfo.ScriptName):$($_.InvocationInfo.ScriptLineNumber): $_"); exit 2 }
. (Join-Path $PSScriptRoot 'lib\cap_env_win64.ps1')

if (-not $Filter) { Write-CapError 'empty filter.'; exit 2 }
if ($Filter.Contains(',')) { Write-CapError 'filter must not contain a comma: -ExecCmds splits on it.'; exit 2 }
if ($Filter -match '[\r\n"]') { Write-CapError 'filter must not contain a newline, carriage return or double quote.'; exit 2 }

$Ctx = Resolve-CapProject $Project
if (-not $Ctx) { exit 2 }

$ProjectRunner = Join-Path $Ctx.ProjectRoot 'Tools\run_tests_win64.ps1'
if (-not $Standalone -and (Test-Path -LiteralPath $ProjectRunner -PathType Leaf)) {
	& powershell -NoProfile -ExecutionPolicy Bypass -File $ProjectRunner $Filter
	exit $LASTEXITCODE
}
if (-not (Resolve-CapEngine $Ctx)) { exit 2 }

$ReportDir = Join-Path $Ctx.ProjectRoot 'Saved\Capabilities\automation'
$LogDir = Join-Path $Ctx.ProjectRoot 'Saved\Logs'
$Log = Join-Path $LogDir 'cap_test.log'
if (Test-Path -LiteralPath $ReportDir) {
	$Item = Get-Item -LiteralPath $ReportDir -Force
	if (-not $Item.PSIsContainer -or ($Item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
		Write-CapError "$ReportDir is a link or not a directory; refusing to delete it."; exit 2
	}
	Remove-Item -LiteralPath $ReportDir -Recurse -Force -ErrorAction SilentlyContinue
}
New-Item -ItemType Directory -Force -Path $ReportDir, $LogDir -ErrorAction SilentlyContinue | Out-Null
if ((Test-Path -LiteralPath (Join-Path $ReportDir '*')) -or -not (Test-Path -LiteralPath $LogDir -PathType Container)) {
	Write-CapError 'cannot prepare report and log directories.'; exit 2
}

$Python = Get-CapPython $Ctx.UERoot
if (-not $Python) { Write-CapError 'Python 3.8+ is required to read the report.'; exit 2 }

Write-Host "Running tests [$Filter]..."
$TimeoutSeconds = if ($env:CAP_TEST_TIMEOUT) { [int] $env:CAP_TEST_TIMEOUT } else { 900 }
# `powershell -File` reads a leading dash as a parameter name, so CAP_TEST_ARGS carries dashed editor arguments too.
if ($env:CAP_TEST_ARGS) { $EditorArgs += @($env:CAP_TEST_ARGS -split '\s+' | Where-Object { $_ }) }
# -stdout puts the completion markers the fallback verdict reads into the log on Windows.
$Run = Invoke-CapEditor $Ctx (@("-ReportExportPath=$ReportDir", '-unattended', '-nullrhi', '-nosplash', '-nopause', '-stdout',
	"-ExecCmds=Automation RunTests $Filter, Automation Quit,") + $EditorArgs) $Log $TimeoutSeconds

$PyArgs = $Python.Args
& $Python.Exe @PyArgs -I (Join-Path $PSScriptRoot 'lib\cap_test_report.py') (Join-Path $ReportDir 'index.json') $Log $Filter $Run.Status ([int] $Run.TimedOut)
exit $LASTEXITCODE

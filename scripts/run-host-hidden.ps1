param(
    [string]$Bind = "0.0.0.0",
    [int]$Port = 8787,
    [ValidateRange(60000, 86400000)]
    [int]$IntervalMs = 60000,
    [ValidateSet("wifi", "ble", "both", "auto")]
    [string]$Transport = "wifi",
    [string]$PlanLabel,
    [string]$BlePython
)

$ErrorActionPreference = "Stop"
$projectRoot = Split-Path -Parent $PSScriptRoot
$logDir = Join-Path $env:LOCALAPPDATA "CodexUsageMeter"
New-Item -ItemType Directory -Path $logDir -Force | Out-Null
$logPath = Join-Path $logDir "host.log"
$previousLogPath = Join-Path $logDir "host.previous.log"
$existingLog = Get-Item -LiteralPath $logPath -ErrorAction SilentlyContinue
if ($existingLog -and $existingLog.Length -gt 2MB) {
    Move-Item -LiteralPath $logPath -Destination $previousLogPath -Force
}

& (Join-Path $PSScriptRoot "start-host.ps1") `
    -Bind $Bind `
    -Port $Port `
    -IntervalMs $IntervalMs `
    -Transport $Transport `
    -PlanLabel $PlanLabel `
    -BlePython $BlePython *>> $logPath

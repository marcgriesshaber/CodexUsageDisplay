param(
    [switch]$Uninstall,
    [ValidateRange(60000, 86400000)]
    [int]$IntervalMs = 60000,
    [ValidateSet("wifi", "ble", "both", "auto")]
    [string]$Transport = "wifi",
    [string]$PlanLabel,
    [string]$BlePython
)

$ErrorActionPreference = "Stop"
$runKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"
$valueName = "CodexUsageMeter"

if ($Uninstall) {
    Remove-ItemProperty -LiteralPath $runKey -Name $valueName -ErrorAction SilentlyContinue
    Write-Output "CodexMeter autostart removed."
    exit 0
}

$runner = Join-Path $PSScriptRoot "run-host-hidden.ps1"
if ($null -ne $PlanLabel -and $PlanLabel.Length -gt 0) {
    $PlanLabel = $PlanLabel.Trim()
    if ($PlanLabel.Length -eq 0 -or $PlanLabel.Length -gt 20 -or
        $PlanLabel -notmatch '^[A-Za-z0-9](?:[A-Za-z0-9 +_-]*[A-Za-z0-9])?$') {
        throw "PlanLabel must be 1-20 ASCII letters, numbers, spaces, +, _, or -."
    }
}
# Prefer Windows PowerShell because its in-box path remains stable across Store updates.
$shell = Get-Command powershell -CommandType Application -ErrorAction SilentlyContinue
if (-not $shell) {
    $shell = Get-Command pwsh -CommandType Application -ErrorAction Stop
}
$command = "`"$($shell.Source)`" -NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -File `"$runner`" -IntervalMs $IntervalMs -Transport $Transport"
if ($PlanLabel) {
    $command += " -PlanLabel `"$PlanLabel`""
}
if ($BlePython) {
    $BlePython = (Resolve-Path -LiteralPath $BlePython -ErrorAction Stop).Path
    if (-not (Test-Path -LiteralPath $BlePython -PathType Leaf)) {
        throw "BlePython must point to an existing python.exe file."
    }
    $command += " -BlePython `"$BlePython`""
}
New-ItemProperty -LiteralPath $runKey -Name $valueName -Value $command -PropertyType String -Force |
    Out-Null

Write-Output "CodexMeter will start after Windows sign-in."

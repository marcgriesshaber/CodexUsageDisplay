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
# Prefer the explicit in-box Windows PowerShell path because it remains stable
# across Store updates. Get-Command can return multiple application matches
# (for example, the packaged pwsh.exe and its WindowsApps alias), so the
# fallback must deliberately select exactly one executable.
$inboxPowerShell = Join-Path $env:SystemRoot "System32\WindowsPowerShell\v1.0\powershell.exe"
if (Test-Path -LiteralPath $inboxPowerShell -PathType Leaf) {
    $shellPath = $inboxPowerShell
}
else {
    $shellPath = Get-Command pwsh -CommandType Application -ErrorAction Stop |
        Select-Object -First 1 -ExpandProperty Source
}
if (-not $shellPath -or -not (Test-Path -LiteralPath $shellPath -PathType Leaf)) {
    throw "Could not resolve a usable PowerShell executable for autostart."
}
$command = "`"$shellPath`" -NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -File `"$runner`" -IntervalMs $IntervalMs -Transport $Transport"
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

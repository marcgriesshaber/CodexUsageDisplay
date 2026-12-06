param(
    [string]$Bind = "127.0.0.1",

    [int]$Port = 8787,
    [ValidateRange(60000, 86400000)]
    [int]$IntervalMs = 60000,
    [ValidateSet("wifi", "ble", "both", "auto")]
    [string]$Transport = "wifi",
    [string]$PlanLabel,
    [string]$BlePython,
    [switch]$OwnerAuthOnly,
    [string]$NodePath
)

$ErrorActionPreference = "Stop"
$projectRoot = Split-Path -Parent $PSScriptRoot

if (-not $env:CODEX_EXECUTABLE -and (-not $env:CLAUDE_EXECUTABLE -or (Test-Path -LiteralPath (Join-Path $projectRoot '.runtime\codex.exe')))) {
    & (Join-Path $PSScriptRoot "prepare-windows.ps1") -CheckOnly:$OwnerAuthOnly
    $env:CODEX_EXECUTABLE = Join-Path $projectRoot '.runtime\codex.exe'
}

$node = if ($NodePath) { $NodePath } else { (Get-Command node -ErrorAction Stop).Source }
Push-Location $projectRoot
try {
    $daemonArguments = @(
        "scripts\companion-entry.mjs",
        "--bind=$Bind",
        "--port=$Port",
        "--interval-ms=$IntervalMs",
        "--transport=$Transport"
    )
    if ($PlanLabel) {
        $daemonArguments += "--plan-label=$PlanLabel"
    }
    if ($BlePython) {
        $daemonArguments += "--ble-python=$BlePython"
    }
    if ($OwnerAuthOnly) {
        $daemonArguments += "--owner-auth-only"
    }
    & $node @daemonArguments
    exit $LASTEXITCODE
}
finally {
    Pop-Location
}

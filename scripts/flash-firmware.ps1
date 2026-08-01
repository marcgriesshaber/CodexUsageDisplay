param(
    [Parameter(Mandatory = $true)]
    [string]$Port,
    [string]$IdfPath = $env:IDF_PATH,
    [string]$IdfToolsPath = $env:IDF_TOOLS_PATH,
    [string]$PythonPath = $env:METER_IDF_PYTHON_PATH
)

$ErrorActionPreference = "Stop"
$projectRoot = Split-Path -Parent $PSScriptRoot
$firmwareDir = Join-Path $projectRoot "firmware"

if (-not $IdfPath -or -not (Test-Path -LiteralPath (Join-Path $IdfPath "export.ps1"))) {
    throw "Set IDF_PATH to an ESP-IDF 5.5 or newer installation."
}
if (-not $IdfToolsPath) {
    throw "Set IDF_TOOLS_PATH to the matching ESP-IDF tools directory."
}

$env:IDF_PATH = $IdfPath
$env:IDF_TOOLS_PATH = $IdfToolsPath
$env:IDF_CCACHE_ENABLE = "1"
if ($PythonPath) {
    $env:Path = "$PythonPath;$env:Path"
}

. (Join-Path $IdfPath "export.ps1")
Push-Location $firmwareDir
try {
    if (-not (Test-Path -LiteralPath "sdkconfig")) {
        idf.py set-target esp32s3
        if ($LASTEXITCODE -ne 0) {
            exit $LASTEXITCODE
        }
    }
    idf.py -p $Port build flash monitor
    exit $LASTEXITCODE
}
finally {
    Pop-Location
}

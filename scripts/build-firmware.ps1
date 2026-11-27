param(
    [string]$IdfPath = $env:IDF_PATH,
    [string]$IdfToolsPath = $env:IDF_TOOLS_PATH,
    [string]$PythonPath = $env:METER_IDF_PYTHON_PATH
)

$ErrorActionPreference = "Stop"
$projectRoot = Split-Path -Parent $PSScriptRoot
$firmwareDir = Join-Path $projectRoot "firmware"

function Set-KconfigBoolean {
    param(
        [Parameter(Mandatory = $true)][AllowEmptyString()][string[]]$Lines,
        [Parameter(Mandatory = $true)][string]$Name,
        [Parameter(Mandatory = $true)][bool]$Enabled
    )

    $assignment = "$Name="
    $disabled = "# $Name is not set"
    [string[]]$updated = @(
        foreach ($line in $Lines) {
            if (-not $line.StartsWith($assignment) -and $line -ne $disabled) {
                $line
            }
        }
    )
    $updated += if ($Enabled) { "$Name=y" } else { $disabled }
    return $updated
}

function Update-LegacySdkconfig {
    param([Parameter(Mandatory = $true)][string]$Path)

    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        return
    }

    [string[]]$lines = [IO.File]::ReadAllLines($Path)
    $needsBluetoothMigration = $lines -contains "# CONFIG_BT_ENABLED is not set"
    $needsLvglMigration = $lines -contains "CONFIG_LV_DRAW_SW_SUPPORT_I1=y"
    if (-not $needsBluetoothMigration -and -not $needsLvglMigration) {
        return
    }

    # Preserve local Wi-Fi, pairing, display, and board settings. Only migrate
    # the two options required by the BLE-enabled firmware; Kconfig fills the
    # newly visible NimBLE options from sdkconfig.defaults on reconfigure.
    if ($needsBluetoothMigration) {
        $lines = Set-KconfigBoolean -Lines $lines -Name "CONFIG_BT_ENABLED" -Enabled $true
    }
    if ($needsLvglMigration) {
        $lines = Set-KconfigBoolean -Lines $lines -Name "CONFIG_LV_DRAW_SW_SUPPORT_I1" -Enabled $false
    }
    [IO.File]::WriteAllLines($Path, $lines, [Text.UTF8Encoding]::new($false))
    Write-Output "Migrated legacy sdkconfig for NimBLE and the RGB565-only LVGL renderer."
}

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
    $sdkconfigPath = Join-Path $firmwareDir "sdkconfig"
    Update-LegacySdkconfig -Path $sdkconfigPath

    $defaultFiles = @("sdkconfig.defaults")
    if (Test-Path -LiteralPath (Join-Path $firmwareDir "sdkconfig.local") -PathType Leaf) {
        $defaultFiles += "sdkconfig.local"
    }
    $defaultsArgument = "-DSDKCONFIG_DEFAULTS=$($defaultFiles -join ';')"

    if (-not (Test-Path -LiteralPath "sdkconfig")) {
        idf.py $defaultsArgument set-target esp32s3
        if ($LASTEXITCODE -ne 0) {
            exit $LASTEXITCODE
        }
    }
    idf.py $defaultsArgument build
    exit $LASTEXITCODE
}
finally {
    Pop-Location
}

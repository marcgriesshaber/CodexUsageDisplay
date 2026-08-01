param(
    [string]$HostAddress,
    [string]$HostId,
    [string]$PairingToken,
    [int]$Port = 8787
)

$ErrorActionPreference = "Stop"
$projectRoot = Split-Path -Parent $PSScriptRoot
$firmwareDir = Join-Path $projectRoot "firmware"
$localDefaults = Join-Path $firmwareDir "sdkconfig.local"
$generatedConfig = Join-Path $firmwareDir "sdkconfig"

function Escape-KconfigString([string]$Value) {
    return $Value.Replace("\", "\\").Replace('"', '\"')
}

function Set-SdkconfigValue([string[]]$Lines, [string]$Name, [string]$Value) {
    $prefix = "$Name="
    $found = $false
    [string[]]$result = @(
        foreach ($line in $Lines) {
            if ($line.StartsWith($prefix)) {
                if (-not $found) {
                    $found = $true
                    "$prefix$Value"
                }
            }
            else {
                $line
            }
        }
    )
    if (-not $found) {
        $result += "$prefix$Value"
    }
    return [string[]]$result
}

function Test-ManualHost([string]$Value) {
    if (-not $Value) {
        return $true
    }
    if ($Value.Length -gt 63) {
        return $false
    }
    foreach ($label in $Value.Split(".")) {
        if ($label.Length -lt 1 -or $label.Length -gt 63 -or
            $label -notmatch '^[A-Za-z0-9](?:[A-Za-z0-9-]*[A-Za-z0-9])?$') {
            return $false
        }
    }
    return $true
}

if ($Port -lt 1 -or $Port -gt 65535) {
    throw "Port must be between 1 and 65535."
}
if ([bool]$HostId -xor [bool]$PairingToken) {
    throw "Provide HostId and PairingToken together, or omit both to read the local host identity."
}
if (-not (Test-ManualHost $HostAddress)) {
    throw "HostAddress must be a hostname or IPv4 address without a scheme, path, or port."
}

$ssid = Read-Host "2.4 GHz Wi-Fi SSID"
$securePassword = Read-Host "Wi-Fi password (input is hidden)" -AsSecureString
$passwordPointer = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($securePassword)
try {
    $password = [Runtime.InteropServices.Marshal]::PtrToStringBSTR($passwordPointer)
}
finally {
    [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($passwordPointer)
}

if (-not $HostId -and -not $PairingToken) {
    try {
        $identity = Invoke-RestMethod -Uri "http://127.0.0.1:$Port/api/host" -Method Get
    }
    catch {
        throw "Start the host locally first so its host ID and pairing token can be read."
    }
    $HostId = $identity.hostId
    $PairingToken = $identity.pairingToken
}

if (-not $ssid -or -not $HostId -or -not $PairingToken) {
    throw "SSID, host ID, and pairing token are required."
}
if ($HostId -notmatch '^[A-Za-z0-9_-]{8,64}$') {
    throw "HostId must contain 8 to 64 base64url characters."
}
if ($PairingToken -notmatch '^[A-Za-z0-9_-]{32,64}$') {
    throw "PairingToken must contain 32 to 64 base64url characters."
}

$HostAddress = if ($HostAddress) { $HostAddress } else { "" }
$values = [ordered]@{
    CONFIG_METER_WIFI_SSID = '"' + (Escape-KconfigString $ssid) + '"'
    CONFIG_METER_WIFI_PASSWORD = '"' + (Escape-KconfigString $password) + '"'
    CONFIG_METER_HOST = '"' + (Escape-KconfigString $HostAddress) + '"'
    CONFIG_METER_HOST_ID = '"' + (Escape-KconfigString $HostId) + '"'
    CONFIG_METER_PAIRING_TOKEN = '"' + (Escape-KconfigString $PairingToken) + '"'
    CONFIG_METER_PORT = $Port.ToString()
}

$localLines = if (Test-Path -LiteralPath $localDefaults) {
    [IO.File]::ReadAllLines($localDefaults)
}
else {
    @()
}
foreach ($entry in $values.GetEnumerator()) {
    $localLines = Set-SdkconfigValue $localLines $entry.Key $entry.Value
}
[IO.File]::WriteAllLines($localDefaults, $localLines, [Text.UTF8Encoding]::new($false))

if (Test-Path -LiteralPath $generatedConfig) {
    $generatedLines = [IO.File]::ReadAllLines($generatedConfig)
    foreach ($entry in $values.GetEnumerator()) {
        $generatedLines = Set-SdkconfigValue $generatedLines $entry.Key $entry.Value
    }
    [IO.File]::WriteAllLines($generatedConfig, $generatedLines, [Text.UTF8Encoding]::new($false))
}

Write-Output "Firmware migration defaults saved locally. Wi-Fi and pairing secrets were not printed."

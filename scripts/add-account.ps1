[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidatePattern('^[A-Za-z0-9][A-Za-z0-9._-]{0,31}$')]
    [string]$Name,

    [ValidateLength(1, 32)]
    [string]$Label,

    [ValidatePattern('^[A-Za-z0-9](?:[A-Za-z0-9 +_-]*[A-Za-z0-9])?$')]
    [ValidateLength(1, 20)]
    [string]$PlanLabel,

    [string]$AccountsDirectory,
    [string]$CodexExecutable,
    [switch]$DeviceAuth
)

$ErrorActionPreference = 'Stop'

if ($Name.Contains('@')) {
    throw 'Profile names must be non-email slugs such as personal or work.'
}
if ($Label -and ($Label.ToCharArray() | Where-Object { [char]::IsControl($_) })) {
    throw 'Label must not contain control characters.'
}
if ($Label -and $Label.Contains('@')) {
    throw 'Label must be a short alias, not an email address.'
}
if ($Label -and -not $Label.Trim()) {
    throw 'Label must not contain only whitespace.'
}
if ($Label -and $Label.Trim() -notmatch '^[\x20-\x7e]+$') {
    throw 'Label must use printable ASCII characters supported by the device font.'
}

if (-not $AccountsDirectory) {
    if ($env:METER_ACCOUNTS_DIR) {
        $AccountsDirectory = $env:METER_ACCOUNTS_DIR
    }
    elseif ($env:METER_STATE_DIR) {
        $AccountsDirectory = Join-Path $env:METER_STATE_DIR 'accounts'
    }
    elseif ($env:LOCALAPPDATA) {
        $AccountsDirectory = Join-Path $env:LOCALAPPDATA 'CodexUsageMeter\accounts'
    }
    elseif ($env:XDG_STATE_HOME) {
        $AccountsDirectory = Join-Path $env:XDG_STATE_HOME 'codex-usage-meter\accounts'
    }
    else {
        $AccountsDirectory = Join-Path $HOME '.local\state\codex-usage-meter\accounts'
    }
}
$AccountsDirectory = [IO.Path]::GetFullPath($AccountsDirectory)
[void](New-Item -ItemType Directory -Path $AccountsDirectory -Force)

$profilePath = Join-Path $AccountsDirectory $Name
if (Test-Path -LiteralPath $profilePath) {
    throw "Account profile already exists: $Name"
}
$registered = @(
    Get-ChildItem -LiteralPath $AccountsDirectory -Directory -ErrorAction Stop |
        Where-Object { $_.Name -match '^[A-Za-z0-9][A-Za-z0-9._-]{0,31}$' }
)
if ($registered.Count -ge 4) {
    throw 'CodexMeter supports at most four registered account profiles.'
}

if (-not $CodexExecutable) {
    $CodexExecutable = $env:CODEX_EXECUTABLE
}
if (-not $CodexExecutable) {
    $bundled = Join-Path $PSScriptRoot '..\.runtime\codex.exe'
    if (Test-Path -LiteralPath $bundled -PathType Leaf) {
        $CodexExecutable = $bundled
    }
}
if (-not $CodexExecutable) {
    $command = Get-Command codex -CommandType Application -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if ($command) {
        $CodexExecutable = $command.Source
    }
}
if (-not $CodexExecutable -or -not (Test-Path -LiteralPath $CodexExecutable -PathType Leaf)) {
    throw 'Codex executable was not found. Run prepare-windows.ps1 or pass -CodexExecutable.'
}
$CodexExecutable = [IO.Path]::GetFullPath($CodexExecutable)

$pendingPath = Join-Path $AccountsDirectory ('.pending-' + [guid]::NewGuid().ToString('N'))
$accountsPrefix = $AccountsDirectory.TrimEnd(
    [IO.Path]::DirectorySeparatorChar,
    [IO.Path]::AltDirectorySeparatorChar
) + [IO.Path]::DirectorySeparatorChar
$pendingPath = [IO.Path]::GetFullPath($pendingPath)
if (-not $pendingPath.StartsWith($accountsPrefix, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Refusing to create a temporary profile outside the accounts directory.'
}
$codexHome = Join-Path $pendingPath 'codex-home'
$hadCodexHome = Test-Path Env:CODEX_HOME
$previousCodexHome = $env:CODEX_HOME
$credentialEnvironment = @{}
try {
    [void](New-Item -ItemType Directory -Path $codexHome -Force)
    $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    $configText = @(
        '# Isolated CodexMeter profile. Credentials remain inside this CODEX_HOME.'
        'cli_auth_credentials_store = "file"'
    ) -join [Environment]::NewLine
    [IO.File]::WriteAllText(
        (Join-Path $codexHome 'config.toml'),
        $configText + [Environment]::NewLine,
        $utf8NoBom
    )

    foreach ($variableName in @('OPENAI_API_KEY', 'CODEX_API_KEY', 'CODEX_ACCESS_TOKEN')) {
        $environmentPath = 'Env:' + $variableName
        if (Test-Path $environmentPath) {
            $credentialEnvironment[$variableName] = [Environment]::GetEnvironmentVariable($variableName, 'Process')
            Remove-Item $environmentPath
        }
    }
    $env:CODEX_HOME = $codexHome
    $loginArguments = @('login')
    if ($DeviceAuth) { $loginArguments += '--device-auth' }
    & $CodexExecutable @loginArguments
    if ($LASTEXITCODE -ne 0) {
        throw "codex login failed with exit code $LASTEXITCODE"
    }

    $metadata = [ordered]@{
        v = 1
        displayLabel = if ($Label) { $Label.Trim() } else { $null }
        planLabel = if ($PlanLabel) { $PlanLabel.Trim().ToUpperInvariant() } else { $null }
    }
    [IO.File]::WriteAllText(
        (Join-Path $pendingPath 'profile.json'),
        ($metadata | ConvertTo-Json) + [Environment]::NewLine,
        $utf8NoBom
    )
    Move-Item -LiteralPath $pendingPath -Destination $profilePath
}
finally {
    if ($hadCodexHome) {
        $env:CODEX_HOME = $previousCodexHome
    }
    else {
        Remove-Item Env:CODEX_HOME -ErrorAction SilentlyContinue
    }
    foreach ($variableName in $credentialEnvironment.Keys) {
        [Environment]::SetEnvironmentVariable(
            $variableName,
            $credentialEnvironment[$variableName],
            'Process'
        )
    }
    if (Test-Path -LiteralPath $pendingPath) {
        # pendingPath was normalized and containment-checked above. Never make
        # this cleanup target depend on CODEX_HOME or another mutable variable.
        Remove-Item -LiteralPath $pendingPath -Recurse -Force
    }
}

Write-Host "Registered CodexMeter account profile '$Name'."
Write-Host "The host service will discover it automatically at its next scheduling tick."

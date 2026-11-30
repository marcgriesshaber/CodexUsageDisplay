#Requires -Version 5.1
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
$expected = 'c0c37ca9f22bb0d3eef1fc7d7b0793c0300dc42004168bf16040bb68e178d336'
$raw = 'https://raw.githubusercontent.com/marcgriesshaber/CodexUsageDisplay'

if ($expected -cnotmatch '^[0-9a-f]{64}$') {
    throw 'Installer bootstrap SHA256 has not been pinned.'
}

# Python's Windows launchers can otherwise install a runtime during discovery.
$autoInstall = $env:PYTHON_MANAGER_AUTOMATIC_INSTALL
$allowInstall = $env:PYLAUNCHER_ALLOW_INSTALL
$alwaysInstall = $env:PYLAUNCHER_ALWAYS_INSTALL
$python = $null
try {
    $env:PYTHON_MANAGER_AUTOMATIC_INSTALL = 'false'
    $env:PYLAUNCHER_ALLOW_INSTALL = $null
    $env:PYLAUNCHER_ALWAYS_INSTALL = $null
    foreach ($candidate in 'py', 'python3', 'python') {
        $command = Get-Command $candidate -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
        if (-not $command) { continue }
        $selector = @()
        if ($candidate -eq 'py') { $selector = @('-3') }
        try {
            $probe = & $command.Source @selector -I -c 'import sys; sys.exit(1) if sys.version_info < (3, 10) else print(sys.executable)' 2>$null
        } catch {
            continue
        }
        if ($LASTEXITCODE -eq 0 -and $probe -is [string] -and (Test-Path -LiteralPath $probe -PathType Leaf)) {
            $python = $probe
            break
        }
    }
} finally {
    $env:PYTHON_MANAGER_AUTOMATIC_INSTALL = $autoInstall
    $env:PYLAUNCHER_ALLOW_INSTALL = $allowInstall
    $env:PYLAUNCHER_ALWAYS_INSTALL = $alwaysInstall
}
if (-not $python) { throw 'Python 3.10 or newer is required. Install it and run this launcher again.' }

$bootstrap = [IO.Path]::GetTempFileName()
try {
    $verified = $false
    # The feature ref also lets a reviewed launcher run before its bootstrap reaches main.
    foreach ($ref in 'main', 'feature/release-picker') {
        try {
            Invoke-WebRequest -UseBasicParsing -MaximumRedirection 0 -TimeoutSec 30 -OutFile $bootstrap -Uri "$raw/$ref/scripts/release-install.py"
        } catch {
            continue
        }
        if ((Get-FileHash -LiteralPath $bootstrap -Algorithm SHA256).Hash -eq $expected) {
            $verified = $true
            break
        }
    }
    if (-not $verified) { throw 'Could not download an installer bootstrap matching the pinned SHA256.' }

    & $python -I $bootstrap @args
    exit $LASTEXITCODE
} finally {
    Remove-Item -LiteralPath $bootstrap -Force
}

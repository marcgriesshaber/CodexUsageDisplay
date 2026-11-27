param(
    [string]$PythonPath,
    [string]$VenvPath,
    [switch]$Force,
    [switch]$CheckOnly
)

$ErrorActionPreference = "Stop"
$projectRoot = Split-Path -Parent $PSScriptRoot
if (-not $VenvPath) {
    $VenvPath = Join-Path $projectRoot ".runtime\ble-venv"
}
$VenvPath = if ([System.IO.Path]::IsPathRooted($VenvPath)) {
    [System.IO.Path]::GetFullPath($VenvPath)
}
else {
    [System.IO.Path]::GetFullPath((Join-Path $projectRoot $VenvPath))
}
$requirements = Join-Path $projectRoot "ble\requirements-windows.txt"

function Test-SamePath {
    param(
        [Parameter(Mandatory = $true)][string]$Left,
        [Parameter(Mandatory = $true)][string]$Right
    )

    $leftPath = [System.IO.Path]::GetFullPath($Left).TrimEnd('\', '/')
    $rightPath = [System.IO.Path]::GetFullPath($Right).TrimEnd('\', '/')
    return [System.StringComparer]::OrdinalIgnoreCase.Equals($leftPath, $rightPath)
}

function Test-PathIsSameOrChild {
    param(
        [Parameter(Mandatory = $true)][string]$Candidate,
        [Parameter(Mandatory = $true)][string]$Parent
    )

    $candidatePath = [System.IO.Path]::GetFullPath($Candidate).TrimEnd('\', '/')
    $parentPath = [System.IO.Path]::GetFullPath($Parent).TrimEnd('\', '/')
    if ([System.StringComparer]::OrdinalIgnoreCase.Equals($candidatePath, $parentPath)) {
        return $true
    }
    return $candidatePath.StartsWith(
        $parentPath + [System.IO.Path]::DirectorySeparatorChar,
        [System.StringComparison]::OrdinalIgnoreCase
    )
}

$venvRoot = [System.IO.Path]::GetPathRoot($VenvPath)
$userProfilePath = [Environment]::GetFolderPath([Environment+SpecialFolder]::UserProfile)
if ((Test-SamePath -Left $VenvPath -Right $venvRoot) -or
    (Test-PathIsSameOrChild -Candidate $projectRoot -Parent $VenvPath) -or
    ($userProfilePath -and (Test-PathIsSameOrChild -Candidate $userProfilePath -Parent $VenvPath))) {
    throw "Refusing unsafe BLE virtual-environment path: $VenvPath"
}

$existingVenv = Get-Item -LiteralPath $VenvPath -Force -ErrorAction SilentlyContinue
if ($existingVenv) {
    if (-not $existingVenv.PSIsContainer) {
        throw "The BLE virtual-environment path exists but is not a directory: $VenvPath"
    }
    if (($existingVenv.Attributes -band [System.IO.FileAttributes]::ReparsePoint) -ne 0) {
        throw "Refusing a reparse-point BLE virtual-environment path: $VenvPath"
    }
    if (-not (Test-Path -LiteralPath (Join-Path $VenvPath "pyvenv.cfg") -PathType Leaf)) {
        throw "The existing BLE virtual-environment directory has no pyvenv.cfg and will not be overwritten: $VenvPath"
    }
}

function Test-PythonCandidate {
    param(
        [Parameter(Mandatory = $true)][string]$Command,
        [string[]]$PrefixArguments = @()
    )

    try {
        $probe = & $Command @PrefixArguments -c "import json,sys; print(json.dumps({'platform':sys.platform,'version':list(sys.version_info[:3]),'executable':sys.executable}))" 2>$null
        if ($LASTEXITCODE -ne 0 -or -not $probe) {
            return $null
        }
        $info = $probe | Select-Object -Last 1 | ConvertFrom-Json
        if ($info.platform -ne "win32") {
            return $null
        }
        if ([int]$info.version[0] -lt 3 -or
            ([int]$info.version[0] -eq 3 -and [int]$info.version[1] -lt 11)) {
            return $null
        }

        & $Command @PrefixArguments -m pip --version *> $null
        if ($LASTEXITCODE -ne 0) {
            return $null
        }
        & $Command @PrefixArguments -m venv --help *> $null
        if ($LASTEXITCODE -ne 0) {
            return $null
        }
        return [PSCustomObject]@{
            Command = $Command
            PrefixArguments = $PrefixArguments
            Executable = [string]$info.executable
            Version = ($info.version -join ".")
        }
    }
    catch {
        return $null
    }
}

$selected = $null
if ($PythonPath) {
    $resolved = (Resolve-Path -LiteralPath $PythonPath -ErrorAction Stop).Path
    $selected = Test-PythonCandidate -Command $resolved
    if (-not $selected) {
        throw "The selected Python must be native Windows Python 3.11+ with pip and venv."
    }
}
else {
    $launcher = Get-Command py.exe -CommandType Application -ErrorAction SilentlyContinue
    if ($launcher) {
        $selected = Test-PythonCandidate -Command $launcher.Source -PrefixArguments @("-3")
    }

    if (-not $selected) {
        $seen = @{}
        $candidates = Get-Command python.exe -CommandType Application -All -ErrorAction SilentlyContinue
        foreach ($candidate in $candidates) {
            $candidatePath = $candidate.Source
            if (-not $candidatePath -or $seen.ContainsKey($candidatePath)) {
                continue
            }
            $seen[$candidatePath] = $true
            $selected = Test-PythonCandidate -Command $candidatePath
            if ($selected) {
                break
            }
        }
    }
}

if (-not $selected) {
    throw "No suitable native Windows Python 3.11+ with pip and venv was found. Use -PythonPath to select one explicitly."
}

if ($CheckOnly) {
    Write-Output "Compatible native Windows Python: $($selected.Executable) ($($selected.Version))"
    exit 0
}

$venvArguments = @("-m", "venv")
if ($Force -and $existingVenv) {
    $venvArguments += "--clear"
}
$venvArguments += $VenvPath
$pythonArguments = @($selected.PrefixArguments) + $venvArguments
& $selected.Command @pythonArguments
if ($LASTEXITCODE -ne 0) {
    throw "Failed to create the BLE Python virtual environment."
}

$venvPython = Join-Path $VenvPath "Scripts\python.exe"
if (-not (Test-Path -LiteralPath $venvPython -PathType Leaf)) {
    throw "The BLE virtual environment did not create a native Windows python.exe."
}

& $venvPython -m pip install --disable-pip-version-check --requirement $requirements
if ($LASTEXITCODE -ne 0) {
    throw "Failed to install the pinned BLE runtime dependency."
}
& $venvPython -c "import bleak,sys; assert sys.platform == 'win32'"
if ($LASTEXITCODE -ne 0) {
    throw "The BLE environment failed its native Windows import check."
}

Write-Output "BLE Python is ready: $venvPython"

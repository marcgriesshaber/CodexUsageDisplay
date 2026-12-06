param(
    [switch]$Force,
    [string]$RuntimePath,
    [switch]$CheckOnly,
    [switch]$ProbeOnly
)

$ErrorActionPreference = "Stop"
$projectRoot = Split-Path -Parent $PSScriptRoot
$runtimeDir = Join-Path $projectRoot ".runtime"
$destination = Join-Path $runtimeDir "codex.exe"

# PowerShell 7 prepends its own modules to PSModulePath. A Windows PowerShell
# child launched from that environment can otherwise discover the incompatible
# PowerShell 7 Security module before its in-box module and fail before startup.
$securityModule = Join-Path $PSHOME "Modules\Microsoft.PowerShell.Security\Microsoft.PowerShell.Security.psd1"
if (-not (Test-Path -LiteralPath $securityModule -PathType Leaf)) {
    throw "Could not locate the PowerShell Security module used to verify the Codex runtime."
}
Import-Module -Name $securityModule -ErrorAction Stop

function Test-OpenAIRuntime([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        return $false
    }
    $signature = Get-AuthenticodeSignature -LiteralPath $Path
    return $signature.Status -eq "Valid" -and
        $signature.SignerCertificate -and
        $signature.SignerCertificate.Subject -like '*O="OpenAI OpCo, LLC"*'
}

if ($RuntimePath) {
    $Force = $true
}

if ($CheckOnly -and ($Force -or -not (Test-Path -LiteralPath $destination -PathType Leaf))) {
    throw "The signed cached runtime is not ready. Run prepare-windows.ps1 before continuing."
}

if ((Test-Path -LiteralPath $destination) -and -not $Force) {
    if (-not (Test-OpenAIRuntime $destination)) {
        throw "The cached runtime is not signed by OpenAI. Re-run with -Force to replace it."
    }
    Write-Output "Codex runtime is ready: .runtime\codex.exe"
    exit 0
}

$source = $null
if ($RuntimePath) {
    $source = (Resolve-Path -LiteralPath $RuntimePath -ErrorAction Stop).Path
}
else {
    $knownPackageNames = @("OpenAI.Codex", "OpenAI.ChatGPT")
    $relativeRuntimePaths = @("app\resources\codex.exe", "resources\codex.exe")
    $packages = Get-AppxPackage |
        Where-Object { $_.Name -in $knownPackageNames } |
        Sort-Object Version -Descending

    foreach ($package in $packages) {
        foreach ($relativePath in $relativeRuntimePaths) {
            $candidate = Join-Path $package.InstallLocation $relativePath
            if ((Test-Path -LiteralPath $candidate) -and (Test-OpenAIRuntime $candidate)) {
                $source = $candidate
                break
            }
        }
        if ($source) {
            break
        }
    }
}

if (-not $source -and $env:LOCALAPPDATA) {
    $candidate = Join-Path $env:LOCALAPPDATA "Programs\OpenAI\Codex\bin\codex.exe"
    if (Test-OpenAIRuntime $candidate) { $source = $candidate }
}
if (-not $source) {
    if ($ProbeOnly) { exit 3 }
    throw "Could not locate a trusted Codex runtime in the installed ChatGPT/Codex package or the standard per-user Codex folder."
}
if (-not (Test-OpenAIRuntime $source)) {
    throw "The selected runtime does not have a valid OpenAI Authenticode signature."
}
if ($ProbeOnly) { exit 0 }

New-Item -ItemType Directory -Path $runtimeDir -Force | Out-Null
Copy-Item -LiteralPath $source -Destination $destination -Force

if (-not (Test-OpenAIRuntime $destination)) {
    Remove-Item -LiteralPath $destination -Force
    throw "The copied runtime failed signature verification."
}

$version = & $destination --version
Write-Output "Copied the signed Codex runtime: $version"

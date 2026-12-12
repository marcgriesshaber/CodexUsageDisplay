#Requires -Version 5.1
# Manual USB preview of PR 43, not a stable installer or companion update.
param([switch]$DryRun)
& {
    $ErrorActionPreference = 'Stop'
    $ProgressPreference = 'SilentlyContinue'
    $PSNativeCommandUseErrorActionPreference = $false
    $base = 'https://raw.githubusercontent.com/marcgriesshaber/CodexUsageDisplay/cff4ac931f23501d4cfb7e3c177d31708123ad0c/preview'
    $hash = '5207379afc43ffda862c956e658c91fce23eae3056b39ded3940413f31714bce'
    $setupHash = '31064b7a44c5ec3fef3b18c280694e8d88bacc45cbe7e3555e50cbc6be1023d1'
    $node = (Get-Command node -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
    if ((& $node --version) -notmatch '^v(\d+)\.' -or [int]$Matches[1] -lt 20) { throw 'Node.js 20+ is required.' }
    $work = Join-Path ([IO.Path]::GetTempPath()) ('CodexMeter-PR43-' + [Guid]::NewGuid().ToString('N'))
    New-Item -Path $work -ItemType Directory -ErrorAction Stop | Out-Null
    try {
        Write-Host 'CodexMeter PR #43 / 760aaa1: reinstall display firmware over USB. Your companion is not changed.'
        $display = Join-Path $work 'display.zip'; $setup = Join-Path $work 'setup.zip'
        foreach ($file in @(@('display.zip',$display,$hash), @('setup/CodexMeter-Setup.zip',$setup,$setupHash))) {
            Invoke-WebRequest -UseBasicParsing -Uri "$base/$($file[0])" -OutFile $file[1] -TimeoutSec 60 -MaximumRedirection 0
            if ((Get-FileHash -LiteralPath $file[1] -Algorithm SHA256).Hash -ne $file[2]) { throw 'Preview download failed its SHA-256 check. Nothing will run.' }
        }
        Expand-Archive -LiteralPath $setup -DestinationPath (Join-Path $work 'setup')
        $options = @('--flash-only','--bundle',$display,'--sha256',$hash)
        if ($DryRun) { $options += '--dry-run' }
        & $node (Join-Path $work 'setup/scripts/setup.mjs') @options
        if ($LASTEXITCODE -ne 0) { Write-Host 'Preview setup did not complete.' }
    } finally { Remove-Item -LiteralPath $work -Recurse -Force }
}

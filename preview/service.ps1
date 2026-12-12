#Requires -Version 5.1
# Manual PR 43 test. Never edits the signed release pointer or flashes a board.
param([switch]$Restore)
& {
    $ErrorActionPreference = 'Stop'; $ProgressPreference = 'SilentlyContinue'
    $sid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
    $name = "CodexUsageMeterCompanion-$sid"
    $key = "HKLM:\SYSTEM\CurrentControlSet\Services\$name"
    $dir = Join-Path $env:LOCALAPPDATA 'CodexMeter-Previews\PR43-760aaa1'
    $record = Join-Path $dir 'restore.json'
    $releases = Join-Path $HOME '.codex-meter-releases'
    $shell = Join-Path ([Environment]::GetFolderPath('System')) 'WindowsPowerShell\v1.0\powershell.exe'
    $node = (Get-Command node.exe -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
    if ((& $node --version) -notmatch '^v(\d+)\.' -or [int]$Matches[1] -lt 20) { throw 'Node.js 20+ required.' }
    function Assert-Manager($root) {
        foreach ($p in @(@('windows-service.ps1','9327ab864ba5417f0588ba93d533cec79a35e440f0aac594e9b93dead3ebec3f'),@('windows-service.cs','c53aa7babdcb13e70441f7b9a200ae2a02f157b399254c902c0774efff039c02'))) {
            if ((Get-FileHash -LiteralPath (Join-Path $root "scripts\$($p[0])") -Algorithm SHA256).Hash -ne $p[1]) { throw 'Unknown native service manager. No takeover.' }
        }
    }
    function Manager($root,$action,$exe) {
        Assert-Manager $root
        & $shell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'scripts\windows-service.ps1') -Action $action -NodePath $exe
        if ($LASTEXITCODE -ne 0) { throw "Windows service $action failed. No further changes." }
    }
    function Stable($r) {
        $state = Get-Content -Raw -LiteralPath (Join-Path $releases 'current.json') | ConvertFrom-Json
        if ($state.trial -or $state.anchor -notmatch '^slot-[A-Za-z0-9_~-]+$' -or $state.tag -ne '1.2.11' -or ($r -and $state.anchor -ne $r.anchor)) { throw 'Only an idle, managed Stable 1.2.11 installation is supported.' }
        $state
    }
    function Health($preview) {
        for ($i=0;$i -lt 25;$i++) { try {
            $req=[Net.HttpWebRequest]::Create('http://127.0.0.1:8787/healthz'); $req.Proxy=$null; $req.Timeout=2000; $req.AllowAutoRedirect=$false
            try { $resp=$req.GetResponse() } catch [Net.WebException] { $resp=$_.Exception.Response; if (!$resp -or [int]$resp.StatusCode -ne 503) { throw } }
            try { $reader=New-Object IO.StreamReader($resp.GetResponseStream()); try { $h=$reader.ReadToEnd() | ConvertFrom-Json } finally { $reader.Dispose() } } finally { $resp.Dispose() }
            if ($h.v -eq 1 -and $h.transport.wifi -eq 'listening') {
                if (!$preview -and $h.release -eq '1.2.11') { return }
                if ($preview -and !$h.release) {
                    $wc = New-Object Net.WebClient; try { $bytes = $wc.DownloadData('http://127.0.0.1:8787/settings.js') } finally { $wc.Dispose() }
                    $sha = [Security.Cryptography.SHA256]::Create(); try { $match = [BitConverter]::ToString($sha.ComputeHash($bytes)).Replace('-','') -eq 'd5800ae511f6276bc9a441f2f52dee3fb6ed598181d95591e805fbe96ca4afb4' } finally { $sha.Dispose() }
                    if ($match) { return }
                }
            }
        } catch { }; Start-Sleep -Milliseconds 500 }
        throw 'Could not verify the expected companion on port 8787.'
    }
    function Set-Paths($root) {
        $cfg = Get-Content -Raw -LiteralPath (Join-Path $root '.windows-service.json') | ConvertFrom-Json
        foreach ($k in @('CODEX_EXECUTABLE','CLAUDE_EXECUTABLE','CODEX_HOME','METER_STATE_DIR','METER_ACCOUNTS_DIR')) {
            [Environment]::SetEnvironmentVariable($k,$cfg.$k,'Process')
        }
    }
    function Undo($r) {
        $a = $null
        if ($r.anchor) { $s = Stable $r; $a = Join-Path $releases $s.anchor; Assert-Manager $a }
        if (Test-Path -LiteralPath $key) {
            $image = (Get-ItemProperty -LiteralPath $key).ImagePath
            if ($image.EndsWith((' "'+(Join-Path $r.preview 'scripts\companion-entry.mjs')+'" "'+(Join-Path $r.preview '.windows-service.json')+'"'),[StringComparison]::OrdinalIgnoreCase)) { Manager $r.preview Uninstall $node }
            elseif (!$a) { throw 'A different service is registered. Nothing removed.' }
        }
        if ($a) { Set-Paths $a; Manager $a Install $r.node; Health $false }
        Remove-Item -LiteralPath $record; Write-Host 'Preview removed; previous service state restored.'
    }
    $mutex = New-Object Threading.Mutex($false,"Local\CodexMeter-PR43-$sid")
    if (!$mutex.WaitOne(0)) { $mutex.Dispose(); throw 'Another preview operation is running.' }
    $saved=@{}; foreach ($k in @('CODEX_EXECUTABLE','CLAUDE_EXECUTABLE','CODEX_HOME','METER_STATE_DIR','METER_ACCOUNTS_DIR')) { $saved[$k]=[Environment]::GetEnvironmentVariable($k) }
    try {
        if (Test-Path -LiteralPath $record) {
            $r = Get-Content -Raw -LiteralPath $record | ConvertFrom-Json
            if ((Split-Path -Parent $r.preview) -ine $dir -or (Split-Path -Leaf $r.preview) -notmatch '^runtime-[0-9a-f]{32}$') { throw 'Invalid preview record.' }
            if (!$Restore) { $Restore = $Host.UI.PromptForChoice('PR #43 companion','A preview installation or recovery record exists.',@('&Keep unchanged','&Restore previous service'),0) -eq 1 }
            if ($Restore) { Undo $r }; return
        }
        if ($Restore) { Write-Host 'No preview installation to restore.'; return }
        $prior=$null; $oldNode=$null
        if (Test-Path -LiteralPath $key) {
            $prior=Stable $null; $a=Join-Path $releases $prior.anchor; Manager $a Status $node; Health $false
            $image=(Get-ItemProperty -LiteralPath $key).ImagePath
            if ($image -notmatch '^"[^"]+" "[^"]+" "[^"]+" "([^"]+)" ') { throw 'Unknown native service definition.' }; $oldNode=$Matches[1]
        } elseif ((Test-Path -LiteralPath (Join-Path $releases 'current.json')) -or (Get-ScheduledTask -TaskName $name -ErrorAction SilentlyContinue) -or (Get-NetTCPConnection -LocalPort 8787 -State Listen -ErrorAction SilentlyContinue)) { throw 'Existing installation or occupied port 8787: refusing takeover.' }
        if ($Host.UI.PromptForChoice('Install PR #43 Windows companion','Use only on a trusted LAN. Allow the PR service on TCP 8787? A running Stable 1.2.11 service will be replaced until you restore it. No USB.',@('&Cancel','&Install PR service'),0) -ne 1) { return }
        $runtime=Join-Path $dir ('runtime-'+[guid]::NewGuid().ToString('N')); $null=New-Item $runtime -ItemType Directory -Force
        $zip=Join-Path $runtime 'setup.zip'
        Invoke-WebRequest -UseBasicParsing -TimeoutSec 60 -MaximumRedirection 0 -Uri 'https://raw.githubusercontent.com/marcgriesshaber/CodexUsageDisplay/cff4ac931f23501d4cfb7e3c177d31708123ad0c/preview/setup/CodexMeter-Setup.zip' -OutFile $zip
        if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne '31064b7a44c5ec3fef3b18c280694e8d88bacc45cbe7e3555e50cbc6be1023d1') { throw 'PR package digest mismatch.' }
        Expand-Archive -LiteralPath $zip -DestinationPath $runtime; Remove-Item -LiteralPath $zip; Assert-Manager $runtime
        $r=@{preview=$runtime;anchor=$prior.anchor;node=$oldNode}; $r|ConvertTo-Json|Set-Content -LiteralPath "$record.new" -Encoding UTF8; Move-Item -LiteralPath "$record.new" -Destination $record
        try {
            if ($prior) { Set-Paths $a; Manager $a Uninstall $oldNode; Manager $runtime Install $node }
            else { & $node (Join-Path $runtime 'scripts/setup.mjs') --service-only; if ($LASTEXITCODE -notin @(0,2)) { throw 'Setup cancelled or failed.' } }
            Manager $runtime Status $node; Health $true
            Write-Host 'Verified: PR #43 companion / 760aaa1. Open http://127.0.0.1:8787/settings . Run this launcher again to restore.'
        } catch { $cause=$_; Write-Warning 'Preview not verified. Attempting to restore the previous service.'; Undo $r; throw $cause }
    } finally { foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k,$saved[$k],'Process') }; $mutex.ReleaseMutex(); $mutex.Dispose() }
}

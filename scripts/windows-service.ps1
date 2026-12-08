param(
    [ValidateSet('Install','Status','Restart','Uninstall','DryRun','CheckLegacy','SuspendLegacy','RestoreLegacy','RemoveLegacy')]
    [string]$Action = 'Install',
    [string]$NodePath,
    [string]$LegacyAnchor
)
$ErrorActionPreference = 'Stop'
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$sid = $identity.User.Value
$anchor = Split-Path -Parent $PSScriptRoot
$name = "CodexUsageMeterCompanion-$sid"
$system = [Environment]::GetFolderPath('System')
$sc = Join-Path $system 'sc.exe'
$shell = Join-Path $system 'WindowsPowerShell\v1.0\powershell.exe'
$folder = Join-Path ([Environment]::GetFolderPath('ProgramFiles')) "CodexMeter-$sid"
$hostExe = Join-Path $folder 'CompanionService.exe'
$compiler = Join-Path ([Runtime.InteropServices.RuntimeEnvironment]::GetRuntimeDirectory()) 'csc.exe'
$entry = Join-Path $PSScriptRoot 'companion-entry.mjs'
$config = Join-Path $anchor '.windows-service.json'
$serviceKey = "HKLM:\SYSTEM\CurrentControlSet\Services\$name"
$prefix = '"' + $hostExe + '" "' + $name + '" "' + $sid + '" '
$suffix = ' "' + $entry + '" "' + $config + '"'
$imagePattern = '^' + [regex]::Escape($prefix) + '"[A-Z]:\\[^"\r\n]+"' + [regex]::Escape($suffix) + '$'

function Get-OwnedService {
    if (-not (Test-Path -LiteralPath $serviceKey)) { return $null }
    $registered = Get-ItemProperty -LiteralPath $serviceKey
    if ($registered.ImagePath -inotmatch $imagePattern -or $registered.ObjectName -ine 'LocalSystem') {
        throw "A different Windows service already uses $name. No changes were made."
    }
    return Get-Service -Name $name
}

function Get-LegacyTask {
    $task = Get-ScheduledTask -TaskName $name -TaskPath '\' -ErrorAction SilentlyContinue
    if ($task) {
        $runner = Join-Path $LegacyAnchor 'scripts\run-host-hidden.ps1'
        if (-not $LegacyAnchor -or $task.Actions.Count -ne 1 -or $task.Actions[0].Execute -ine $shell -or
            -not $task.Actions[0].Arguments.Contains("-File `"$runner`"") -or
            -not $task.Actions[0].Arguments.Contains(' -OwnerAuthOnly')) {
            throw "A different task already uses $name. No task was changed."
        }
        $user = $task.Principal.UserId
        if ($user -ne $sid -and (New-Object Security.Principal.NTAccount($user)).Translate([Security.Principal.SecurityIdentifier]).Value -ne $sid) {
            throw 'Legacy task is not registered for this Windows owner.'
        }
    }
    return $task
}

if ($Action -eq 'DryRun') {
    if (-not [IO.File]::Exists($compiler)) { throw 'The Windows .NET Framework compiler is required for native service setup.' }
    Write-Output 'Windows Service Control Manager: automatic service; quota starts at owner sign-in. No writes or manager calls.'
    exit 0
}
if ($Action -in @('CheckLegacy','SuspendLegacy','RestoreLegacy','RemoveLegacy')) {
    $task = Get-LegacyTask
    if (-not $task) {
        if ($Action -ne 'RemoveLegacy') { throw 'The expected legacy task is not registered.' }
        exit 0
    }
    if ($Action -eq 'CheckLegacy') { exit 0 }
    if ($Action -eq 'SuspendLegacy') {
        $wasRunning = $task.State -eq 'Running'
        Disable-ScheduledTask -InputObject $task | Out-Null
        if ($wasRunning) { Stop-ScheduledTask -InputObject $task }
        $deadline = [Diagnostics.Stopwatch]::StartNew()
        while ((Get-ScheduledTask -TaskName $name -TaskPath '\').State -eq 'Running') {
            if ($deadline.Elapsed.TotalSeconds -ge 10) { throw 'Legacy task did not stop.' }
            Start-Sleep -Milliseconds 100
        }
    } elseif ($Action -eq 'RestoreLegacy') {
        Enable-ScheduledTask -InputObject $task | Out-Null
    } else {
        if ($task.State -ne 'Disabled') { throw 'Refusing to remove a legacy task that is not disabled.' }
        Unregister-ScheduledTask -InputObject $task -Confirm:$false
        if (Get-LegacyTask) { throw 'Legacy task removal could not be verified.' }
    }
    exit 0
}

$current = Get-OwnedService
if ($Action -eq 'Status' -or $Action -eq 'Restart') {
    if (-not $current) { throw 'The owner Windows service is not registered at this anchor.' }
    if ($Action -eq 'Restart') {
        if ($current.Status -ne 'Stopped') {
            Stop-Service -InputObject $current
            $current.WaitForStatus('Stopped', [TimeSpan]::FromSeconds(15))
        }
        Start-Service -InputObject $current
        $current.WaitForStatus('Running', [TimeSpan]::FromSeconds(15))
    }
    Write-Output "Windows service $name`: $($current.Status)."
    exit 0
}
if ($Action -eq 'Uninstall' -and -not $current) { exit 0 }
if ($Action -eq 'Install' -and $current) {
    if ($current.Status -ne 'Running') {
        Start-Service -InputObject $current
        $current.WaitForStatus('Running', [TimeSpan]::FromSeconds(15))
    }
    Write-Output 'The native Windows service is already registered for this owner.'
    exit 0
}

$source = Join-Path $PSScriptRoot 'windows-service.cs'
$image = ''
if ($Action -eq 'Install') {
    if ((Get-ItemProperty -LiteralPath 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' -ErrorAction SilentlyContinue).CodexUsageMeter) {
        throw 'An older Windows Run entry exists. Follow the documented legacy migration first.'
    }
    $task = Get-ScheduledTask -TaskName $name -TaskPath '\' -ErrorAction SilentlyContinue
    if ($task -and (-not $LegacyAnchor -or (Get-LegacyTask).State -ne 'Disabled')) {
        throw 'A sign-in task already exists. Use the signed companion update to migrate it.'
    }
    if (-not $NodePath -or -not [IO.Path]::IsPathRooted($NodePath)) { throw 'An absolute Node.exe path is required.' }
    $NodePath = (Resolve-Path -LiteralPath $NodePath).Path
    $image = $prefix + '"' + $NodePath + '"' + $suffix
    if ($image -inotmatch $imagePattern) { throw 'Unsupported native executable or installation path.' }
    $settings = @{}
    foreach ($key in @('CODEX_EXECUTABLE','CLAUDE_EXECUTABLE','CODEX_HOME','METER_STATE_DIR','METER_ACCOUNTS_DIR')) {
        $value = [Environment]::GetEnvironmentVariable($key)
        if ($value -and [IO.Path]::IsPathRooted($value)) { $settings[$key] = $value }
    }
    if ($LegacyAnchor) {
        $prior = (Get-LegacyTask).Actions[0].Arguments
        foreach ($pair in @(@('CodexPath','CODEX_EXECUTABLE'), @('ClaudePath','CLAUDE_EXECUTABLE'))) {
            if ($prior -match (' -' + $pair[0] + ' "([^"\r\n]+)"')) { $settings[$pair[1]] = $Matches[1] }
        }
        $cached = Join-Path $LegacyAnchor '.runtime\codex.exe'
        if (-not $settings.ContainsKey('CODEX_EXECUTABLE') -and [IO.File]::Exists($cached)) { $settings['CODEX_EXECUTABLE'] = $cached }
    }
    [IO.File]::WriteAllText($config, ($settings | ConvertTo-Json -Compress), (New-Object Text.UTF8Encoding($false)))
}

# The elevated invocation never runs Node or a PowerShell script from the owner's
# directory. It only compiles the hash-checked source inside Program Files and
# writes the SCM definition. No passwords, tokens or user environment are passed.
$hash = if ($Action -eq 'Install') { (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash } else { '' }
$payload = @{ name=$name; sid=$sid; action=$Action; image=$image; pattern=$imagePattern; source=$source; hash=$hash }
$b64 = [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes(($payload | ConvertTo-Json -Compress)))
$wrapper = '$d = [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String(''' + $b64 + ''')) | ConvertFrom-Json' + "`n" + @'
$ErrorActionPreference = 'Stop'
try {
    if ($d.sid -notmatch '^S-1-5-21-(?:[0-9]+-){3}[0-9]+$' -or $d.name -cne "CodexUsageMeterCompanion-$($d.sid)") { throw 'Invalid owner account.' }
    $folder = Join-Path ([Environment]::GetFolderPath('ProgramFiles')) "CodexMeter-$($d.sid)"
    $exe = Join-Path $folder 'CompanionService.exe'
    $sc = Join-Path ([Environment]::GetFolderPath('System')) 'sc.exe'
    $key = "HKLM:\SYSTEM\CurrentControlSet\Services\$($d.name)"
    function Scm([string[]]$arguments) {
        $output = & $sc @arguments
        if ($LASTEXITCODE -ne 0) { throw "Windows SCM rejected $($arguments[0]) ($LASTEXITCODE)." }
        return $output
    }
    if ($d.action -eq 'Uninstall') {
        if (-not (Test-Path -LiteralPath $key)) { exit 0 }
        $s = Get-ItemProperty -LiteralPath $key
        if ($s.ImagePath -inotmatch $d.pattern -or $s.ObjectName -ine 'LocalSystem') { throw 'Service ownership changed.' }
        $service = Get-Service -Name $d.name
        if ($service.Status -ne 'Stopped') { Stop-Service -InputObject $service; $service.WaitForStatus('Stopped', [TimeSpan]::FromSeconds(15)) }
        $service.Dispose()
        Scm @('delete', $d.name) | Out-Null
        if (Test-Path -LiteralPath $key) { throw 'Windows marked the service for deletion. Close Services and retry.' }
        if ([IO.File]::Exists($exe)) { [IO.File]::Delete($exe) }
        if ([IO.Directory]::Exists($folder)) { [IO.Directory]::Delete($folder) }
        exit 0
    }
    if ($d.action -ne 'Install' -or -not $d.image.StartsWith('"' + $exe + '" ', [StringComparison]::OrdinalIgnoreCase) -or
        (Test-Path -LiteralPath $key) -or (Test-Path -LiteralPath $folder)) { throw 'Service or protected installation directory already exists.' }
    $bytes = [IO.File]::ReadAllBytes($d.source)
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $actual = [BitConverter]::ToString($sha.ComputeHash($bytes)).Replace('-', '') } finally { $sha.Dispose() }
    if ($actual -cne $d.hash) { throw 'Service source changed before elevation.' }
    New-Item -ItemType Directory -Path $folder | Out-Null
    $src = Join-Path $folder 'service.cs'
    $registered = $false
    try {
        [IO.File]::WriteAllBytes($src, $bytes)
        $runtime = [Runtime.InteropServices.RuntimeEnvironment]::GetRuntimeDirectory()
        $env:TEMP = $env:TMP = $folder
        Push-Location -LiteralPath $folder
        try {
            & (Join-Path $runtime 'csc.exe') /nologo /noconfig /nostdlib+ /target:exe /optimize+ "/out:$exe" `
                "/r:$(Join-Path $runtime 'mscorlib.dll')" "/r:$(Join-Path $runtime 'System.dll')" `
                "/r:$(Join-Path $runtime 'System.ServiceProcess.dll')" $src
            if ($LASTEXITCODE -ne 0 -or -not [IO.File]::Exists($exe)) { throw 'Native service compilation failed.' }
        } finally { Pop-Location; [IO.File]::Delete($src) }
        New-Service -Name $d.name -DisplayName "CodexUsageDisplay Companion ($($d.sid))" `
            -BinaryPathName $d.image -StartupType Automatic | Out-Null
        $registered = $true
        $sddl = (Scm @('sdshow', $d.name) | Where-Object { $_ -match '^D:' } | Select-Object -First 1).Trim()
        $descriptor = New-Object Security.AccessControl.RawSecurityDescriptor($sddl)
        $owner = New-Object Security.Principal.SecurityIdentifier($d.sid)
        # Query/start/stop/interrogate only; no config, ACL mutation or deletion.
        $ace = New-Object Security.AccessControl.CommonAce('None','AccessAllowed',188,$owner,$false,$null)
        $descriptor.DiscretionaryAcl.InsertAce($descriptor.DiscretionaryAcl.Count, $ace)
        Scm @('sdset', $d.name, $descriptor.GetSddlForm('Access')) | Out-Null
        $definition = Get-ItemProperty -LiteralPath $key
        if ($definition.ImagePath -cne $d.image -or $definition.ObjectName -ine 'LocalSystem' -or $definition.Start -ne 2) {
            throw 'Service definition read-back did not match.'
        }
        Start-Service -Name $d.name
        (Get-Service -Name $d.name).WaitForStatus('Running', [TimeSpan]::FromSeconds(15))
    } catch {
        if ($registered) {
            Stop-Service -Name $d.name -ErrorAction SilentlyContinue
            Scm @('delete', $d.name) | Out-Null
        }
        if ([IO.File]::Exists($exe)) { [IO.File]::Delete($exe) }
        if ([IO.Directory]::Exists($folder)) { [IO.Directory]::Delete($folder) }
        throw
    }
} catch { [Console]::Error.WriteLine($_.Exception.Message); exit 1 }
'@
$encoded = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($wrapper))
$principal = New-Object Security.Principal.WindowsPrincipal($identity)
$argsForAdmin = @('-NoProfile','-NonInteractive','-ExecutionPolicy','Bypass','-EncodedCommand',$encoded)
if ($principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    & $shell @argsForAdmin
    if ($LASTEXITCODE -ne 0) { throw "Windows SCM $Action failed." }
} else {
    $result = Start-Process -FilePath $shell -ArgumentList $argsForAdmin -Verb RunAs -PassThru -Wait
    if ($result.ExitCode -ne 0) { throw "Windows SCM $Action failed." }
}
$actualService = Get-OwnedService
if ($Action -eq 'Install') {
    if (-not $actualService -or $actualService.Status -ne 'Running') { throw 'The SCM service was not verified running.' }
    Write-Output 'Native Windows service installed. Usage runs after the owner signs in; this window can close.'
} elseif ($actualService) { throw 'The Windows service is still registered.' }

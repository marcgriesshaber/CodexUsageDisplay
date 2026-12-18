param(
    [ValidateSet('Install','Start','Status','RecoveryStatus','Restart','Uninstall','DryRun','CheckLegacy','SuspendLegacy','RestoreLegacy','RemoveLegacy')]
    [string]$Action = 'Install',
    [string]$NodePath,
    [string]$LegacyAnchor
)
$ErrorActionPreference = 'Stop'
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$sid = $identity.User.Value
$anchor = Split-Path -Parent $PSScriptRoot
if ($Action -in @('Restart','RecoveryStatus') -and $LegacyAnchor) {
    if (-not [IO.Path]::IsPathRooted($LegacyAnchor)) { throw 'Expected an absolute service anchor.' }
    $anchor = (Resolve-Path -LiteralPath $LegacyAnchor).Path
}
$name = "CodexUsageMeterCompanion-$sid"
$system = [Environment]::GetFolderPath('System')
$sc = Join-Path $system 'sc.exe'
$shell = Join-Path $system 'WindowsPowerShell\v1.0\powershell.exe'
$folder = Join-Path ([Environment]::GetFolderPath('ProgramFiles')) "CodexMeter-$sid"
$hostExe = Join-Path $folder 'CompanionService.exe'
$compiler = Join-Path ([Runtime.InteropServices.RuntimeEnvironment]::GetRuntimeDirectory()) 'csc.exe'
$entry = Join-Path $anchor 'scripts\companion-entry.mjs'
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
if ($Action -eq 'RecoveryStatus') {
    if (-not $current) { throw 'No registered companion service.' }
    # Do not replace an existing policy chosen by an administrator.
    if ((Get-ItemProperty -LiteralPath $serviceKey).FailureActions) { 'configured' } else { 'missing' }
    exit 0
}
if ($Action -eq 'Status') {
    if (-not $current) { throw 'The owner Windows service is not registered at this anchor.' }
    Write-Output "Windows service $name`: $($current.Status)."
    exit 0
}
if ($Action -in @('Start','Restart') -and -not $current) { throw 'The owner Windows service is not registered at this anchor.' }
if ($Action -eq 'Restart' -and -not $LegacyAnchor) {
    # Routine signed updates must not prompt for admin rights.
    if ($current.Status -ne 'Stopped') {
        Stop-Service -InputObject $current
        $current.WaitForStatus('Stopped', [TimeSpan]::FromSeconds(15))
    }
    Start-Service -InputObject $current
    $current.WaitForStatus('Running', [TimeSpan]::FromSeconds(15))
    exit 0
}
if ($Action -eq 'Uninstall' -and -not $current) { exit 0 }
# Existing installs must also pass through elevation: owners can control service
# state, but deliberately cannot change SCM configuration themselves.

$source = Join-Path $PSScriptRoot 'windows-service.cs'
$image = ''
if ($Action -eq 'Install' -and -not $current) {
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
$hash = if ($Action -eq 'Install' -and -not $current) { (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash } else { '' }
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
    # Query buffers retain SCM's embedded pointers until rollback/disposal.
    # Use the API rather than localized sc.exe query output or registry writes
    # (SCM caches recovery settings). No non-crash/clean-stop recovery.
    function New-RecoveryPolicy {
        Add-Type -TypeDefinition @"
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
public sealed class CompanionRecovery : IDisposable {
    [DllImport("advapi32.dll", SetLastError=true, CharSet=CharSet.Unicode)]
    static extern IntPtr OpenSCManager(string machine, string database, uint access);
    [DllImport("advapi32.dll", SetLastError=true, CharSet=CharSet.Unicode)]
    static extern IntPtr OpenService(IntPtr manager, string name, uint access);
    [DllImport("advapi32.dll", SetLastError=true, CharSet=CharSet.Unicode)]
    static extern bool QueryServiceConfig2(IntPtr service, uint level, IntPtr buffer, uint size, out uint needed);
    [DllImport("advapi32.dll", SetLastError=true, CharSet=CharSet.Unicode)]
    static extern bool ChangeServiceConfig2(IntPtr service, uint level, IntPtr buffer);
    [DllImport("advapi32.dll")] static extern bool CloseServiceHandle(IntPtr handle);
    [StructLayout(LayoutKind.Sequential)] struct Actions {
        public uint reset; public IntPtr reboot; public IntPtr command;
        public uint count; public IntPtr actions;
    }
    IntPtr service, priorActions, priorFlag;
    static void Check(bool ok) { if (!ok) throw new Win32Exception(Marshal.GetLastWin32Error()); }
    IntPtr Read(uint level) {
        uint size;
        QueryServiceConfig2(service, level, IntPtr.Zero, 0, out size);
        if (size == 0) throw new Win32Exception(Marshal.GetLastWin32Error());
        IntPtr buffer = Marshal.AllocHGlobal(checked((int)size));
        try { Check(QueryServiceConfig2(service, level, buffer, size, out size)); return buffer; }
        catch { Marshal.FreeHGlobal(buffer); throw; }
    }
    public CompanionRecovery(string name) {
        IntPtr manager = OpenSCManager(null, null, 1);
        Check(manager != IntPtr.Zero);
        try { service = OpenService(manager, name, 0x13); Check(service != IntPtr.Zero); }
        finally { CloseServiceHandle(manager); }
        try { priorActions = Read(2); priorFlag = Read(4); }
        catch { Dispose(); throw; }
    }
    public void Apply() {
        IntPtr steps = Marshal.AllocHGlobal(24);
        IntPtr buffer = Marshal.AllocHGlobal(Marshal.SizeOf(typeof(Actions)));
        try {
            int[] delays = {5000, 30000, 60000};
            for (int i=0; i<3; i++) { Marshal.WriteInt32(steps, i*8, 1); Marshal.WriteInt32(steps, i*8+4, delays[i]); }
            Actions policy = new Actions { reset=86400, count=3, actions=steps };
            Marshal.StructureToPtr(policy, buffer, false);
            Check(ChangeServiceConfig2(service, 2, buffer));
            Marshal.WriteInt32(buffer, 0);
            Check(ChangeServiceConfig2(service, 4, buffer));
        } finally { Marshal.FreeHGlobal(buffer); Marshal.FreeHGlobal(steps); }
    }
    public void Restore() {
        // A non-null action pointer with count zero deletes the action list;
        // a null pointer would tell SCM to leave the new list unchanged.
        Actions old = (Actions)Marshal.PtrToStructure(priorActions, typeof(Actions));
        if (old.count == 0) {
            old.actions = priorFlag;
            Marshal.StructureToPtr(old, priorActions, false);
        }
        // Attempt both restores even if the first fails.
        bool actions = ChangeServiceConfig2(service, 2, priorActions);
        int error = Marshal.GetLastWin32Error();
        Check(ChangeServiceConfig2(service, 4, priorFlag));
        if (!actions) throw new Win32Exception(error);
    }
    public void Dispose() {
        if (priorActions != IntPtr.Zero) { Marshal.FreeHGlobal(priorActions); priorActions = IntPtr.Zero; }
        if (priorFlag != IntPtr.Zero) { Marshal.FreeHGlobal(priorFlag); priorFlag = IntPtr.Zero; }
        if (service != IntPtr.Zero) { CloseServiceHandle(service); service = IntPtr.Zero; }
    }
}
"@
        return New-Object CompanionRecovery($d.name)
    }
    if ($d.action -in @('Install','Start','Restart') -and (Test-Path -LiteralPath $key)) {
        $s = Get-ItemProperty -LiteralPath $key
        if ($s.ImagePath -inotmatch $d.pattern -or $s.ObjectName -ine 'LocalSystem') { throw 'Service ownership changed.' }
        $service = Get-Service -Name $d.name
        $recovery = New-RecoveryPolicy
        try {
            $recovery.Apply()
            if ($d.action -eq 'Restart' -and $service.Status -ne 'Stopped') {
                Stop-Service -InputObject $service
                $service.WaitForStatus('Stopped', [TimeSpan]::FromSeconds(15))
            }
            if ($d.action -eq 'Restart' -or $service.Status -ne 'Running') {
                Start-Service -InputObject $service
                $service.WaitForStatus('Running', [TimeSpan]::FromSeconds(15))
            }
        } catch { $recovery.Restore(); throw } finally { $recovery.Dispose() }
        exit 0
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
        $recovery = New-RecoveryPolicy
        try { $recovery.Apply() } finally { $recovery.Dispose() }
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
# Keep the elevated command within the Windows command line limit even with
# long Unicode installation paths. Compress the exact in-memory wrapper only.
if ($wrapper.Length -gt 11700) {
    $memory = New-Object IO.MemoryStream
    $gzip = New-Object IO.Compression.GZipStream($memory,[IO.Compression.CompressionMode]::Compress,$true)
    $raw = [Text.Encoding]::UTF8.GetBytes($wrapper)
    $gzip.Write($raw,0,$raw.Length); $gzip.Dispose()
    $packed = [Convert]::ToBase64String($memory.ToArray()); $memory.Dispose()
    $wrapper = '$bytes=[Convert]::FromBase64String(''' + $packed + '''); $s=New-Object IO.MemoryStream(,$bytes); $z=New-Object IO.Compression.GZipStream($s,[IO.Compression.CompressionMode]::Decompress); $r=New-Object IO.StreamReader($z); & ([scriptblock]::Create($r.ReadToEnd()))'
}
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
if ($Action -in @('Install','Start','Restart')) {
    if (-not $actualService -or $actualService.Status -ne 'Running') { throw 'The SCM service was not verified running.' }
    Write-Output 'Native Windows service installed. Usage runs after the owner signs in; this window can close.'
} elseif ($actualService) { throw 'The Windows service is still registered.' }

# Fixture only: run on a disposable elevated Windows CI runner.
param([Parameter(Mandatory=$true)][string]$Package)
$ErrorActionPreference = 'Stop'
$shell = Join-Path ([Environment]::GetFolderPath('System')) 'WindowsPowerShell\v1.0\powershell.exe'
$sid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
$name = "CodexUsageMeterCompanion-$sid"
$node = (Get-Command node.exe -CommandType Application | Select-Object -First 1).Source
$protectedFolder = Join-Path ([Environment]::GetFolderPath('ProgramFiles')) "CodexMeter-$sid"
$registry = "HKLM:\SYSTEM\CurrentControlSet\Services\$name"
if ((Test-Path -LiteralPath $registry) -or (Test-Path -LiteralPath $protectedFolder) -or
    (Get-ScheduledTask -TaskName $name -TaskPath '\' -ErrorAction SilentlyContinue)) {
    throw 'Existing owner service or task; do not run this fixture on a configured computer.'
}
$folder = Join-Path $env:RUNNER_TEMP ('service fixture ä ' + [Guid]::NewGuid().ToString('N'))
$fixture = Join-Path $folder 'scripts'
$null = New-Item -ItemType Directory -Path $fixture -Force
& (Join-Path ([Environment]::GetFolderPath('System')) 'icacls.exe') $folder /grant "*${sid}:(OI)(CI)M" | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'Could not grant the fixture owner access to its scratch directory.' }
$manager = Join-Path $fixture 'windows-service.ps1'
Copy-Item -LiteralPath (Join-Path $Package 'scripts\windows-service.ps1'), (Join-Path $Package 'scripts\windows-service.cs') -Destination $fixture
Copy-Item -LiteralPath (Join-Path $Package 'src\background-process.mjs') -Destination $fixture
Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Security.Principal;
public static class CompanionTokenProbe {
    [DllImport("kernel32.dll", SetLastError=true)] static extern IntPtr OpenProcess(uint rights, bool inherit, int pid);
    [DllImport("advapi32.dll", SetLastError=true)] static extern bool OpenProcessToken(IntPtr process, uint rights, out IntPtr token);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);
    public static bool MatchesLimitedOwner(int pid, string sid) {
        IntPtr process = OpenProcess(0x1000, false, pid);
        if (process == IntPtr.Zero) throw new Win32Exception();
        try {
            IntPtr token;
            if (!OpenProcessToken(process, 0xA, out token)) throw new Win32Exception();
            try {
                using (var identity = new WindowsIdentity(token)) {
                    return identity.User.Value == sid && !new WindowsPrincipal(identity).IsInRole(WindowsBuiltInRole.Administrator);
                }
            } finally { CloseHandle(token); }
        } finally { CloseHandle(process); }
    }
}
'@
# Exercise detached process/pipe startup in the actual SCM-owned job. No network
# listener or provider credentials are needed; inspect the live worker via Win32.
@'
import { spawnSync } from 'node:child_process';
import { renameSync, writeFileSync } from 'node:fs';
import { backgroundProcessOptions } from './background-process.mjs';
process.env.METER_NATIVE_WINDOWS_SERVICE = '1';
function run(file, args) {
    const result = spawnSync(file, args, {...backgroundProcessOptions(), encoding:'utf8', timeout:5000});
    if (result.status !== 0) throw Error(`Probe failed (${result.status}): ${result.error ?? result.stderr}`);
    return result.stdout.trim();
}
try {
    if (run(process.execPath, ['-e', 'process.stdout.write("detached child ready")']) !== 'detached child ready') {
        throw Error('A detached Node worker could not exchange data with its child');
    }
    const marker = new URL('../worker.json', import.meta.url);
    const temporary = new URL('../worker.tmp', import.meta.url);
    writeFileSync(temporary, JSON.stringify({pid:process.pid}));
    renameSync(temporary, marker);
    setInterval(() => {}, 1000);
} catch (error) {
    writeFileSync(new URL('../fixture-error.log', import.meta.url), error.stack);
    process.exitCode = 1;
}
'@ | Set-Content -LiteralPath (Join-Path $fixture 'companion-entry.mjs') -Encoding ascii
function Invoke-Manager($action) {
    & $shell -NoProfile -ExecutionPolicy Bypass -File $manager -Action $action -NodePath $node
    if ($LASTEXITCODE -ne 0) { throw "Native fixture action $action failed ($LASTEXITCODE)." }
}
try {
    Invoke-Manager DryRun
    if ((Test-Path -LiteralPath $registry) -or (Test-Path -LiteralPath $protectedFolder)) { throw 'Dry run modified machine state.' }
    Invoke-Manager Install
    Invoke-Manager Status
    $readback = & $shell -NoProfile -File $manager -Action RecoveryStatus -LegacyAnchor $folder
    if ($LASTEXITCODE -ne 0 -or $readback -ne 'configured') { throw 'Installer did not recognize the recovery policy.' }
    $policy = (& "$env:SystemRoot\System32\sc.exe" qfailure $name) -join "`n"
    if ($LASTEXITCODE -ne 0 -or $policy -notmatch '(?s)86400.*5000.*30000.*60000') {
        throw 'SCM recovery delays do not match the requested policy.'
    }
    $definition = Get-CimInstance Win32_Service -Filter "Name='$name'"
    $exe = Join-Path $protectedFolder 'CompanionService.exe'
    if ($definition.PathName -notlike ('"' + $exe + '"*') -or $definition.StartName -ne 'LocalSystem' -or
        $definition.StartMode -ne 'Auto' -or $definition.State -ne 'Running') { throw 'Native SCM read-back failed.' }
    if (Get-ScheduledTask -TaskName $name -TaskPath '\' -ErrorAction SilentlyContinue) { throw 'Setup registered a task instead of SCM.' }
    if ($env:GITHUB_ACTIONS -eq 'true') {
        Stop-Service -Name $name
        (Get-Service -Name $name).WaitForStatus('Stopped', [TimeSpan]::FromSeconds(15))
        python (Join-Path $PSScriptRoot 'windows-listener-proof.py') $folder $node
        if ($LASTEXITCODE -ne 0) { throw 'Windows listener verification failed.' }
        & $shell -NoProfile -File $manager -Action Restart -LegacyAnchor $folder
        if ($LASTEXITCODE -ne 0) { throw 'Could not retrofit crash recovery.' }
    }
    $previous = $definition.ProcessId
    Invoke-Manager Restart
    $definition = Get-CimInstance Win32_Service -Filter "Name='$name'"
    if ($definition.ProcessId -eq $previous -or $definition.State -ne 'Running') { throw 'SCM restart did not replace the service process.' }
    $marker = Join-Path $folder 'worker.json'
    if ((Get-Process -Id $PID).SessionId -ne 0) {
        $clock = [Diagnostics.Stopwatch]::StartNew()
        $worker = $null
        while ($clock.Elapsed.TotalSeconds -lt 15) {
            if (Test-Path -LiteralPath $marker) {
                $candidate = Get-Content -LiteralPath $marker -Raw | ConvertFrom-Json
                if (Get-Process -Id $candidate.pid -ErrorAction SilentlyContinue) { $worker = $candidate; break }
            }
            Start-Sleep -Milliseconds 250
        }
        if (-not $worker) {
            & (Join-Path ([Environment]::GetFolderPath('System')) 'query.exe') session
            $failure = Join-Path $folder 'fixture-error.log'
            if (Test-Path -LiteralPath $failure) { Get-Content -LiteralPath $failure }
            Get-WinEvent -FilterHashtable @{ LogName='Application'; ProviderName=$name } -MaxEvents 5 -ErrorAction SilentlyContinue |
                Select-Object -ExpandProperty Message | Write-Output
            throw 'No live worker marker from the interactive owner after restart.'
        }
    }
    if (Test-Path -LiteralPath $marker) {
        $worker = Get-Content -LiteralPath $marker -Raw | ConvertFrom-Json
        $handle = (Get-Process -Id $worker.pid).MainWindowHandle
        if (-not [CompanionTokenProbe]::MatchesLimitedOwner($worker.pid, $sid) -or $handle -ne [IntPtr]::Zero) {
            throw "Worker did not run in the background as the restricted owner (window=$handle)."
        }
        Write-Output 'Native SCM and owner-session worker verified.'
    } else { Write-Output 'Native SCM verified; runner has no interactive owner session to verify the worker.' }
} finally {
    if (Test-Path -LiteralPath $registry) { Invoke-Manager Uninstall }
    if ((Test-Path -LiteralPath $registry) -or (Test-Path -LiteralPath $protectedFolder)) { throw 'SCM fixture leaked state.' }
    Remove-Item -LiteralPath $folder -Recurse -Force
}

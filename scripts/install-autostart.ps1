param(
    [switch]$Uninstall,

    [ValidateRange(60000, 86400000)]
    [int]$IntervalMs = 60000,
    [ValidateSet("wifi", "ble", "both", "auto")]
    [string]$Transport = "wifi",
    [string]$PlanLabel,
    [string]$BlePython,
    [switch]$Status,
    [switch]$DryRun,
    [switch]$StartNow,
    [switch]$Restart,
    [switch]$OwnerAuthOnly,
    [ValidateSet("127.0.0.1", "0.0.0.0")]
    [string]$Bind,
    [string]$NodePath
)

$ErrorActionPreference = "Stop"
$runKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"
$valueName = "CodexUsageMeter"

if ($DryRun) {
    Write-Output "Windows user sign-in task plan: CodexUsageMeterCompanion. No task registered or process started."
    Get-Command Register-ScheduledTask -ErrorAction Stop | Out-Null
    if (-not (Test-Path -LiteralPath (Join-Path (Split-Path -Parent $PSScriptRoot) ".runtime\codex.exe") -PathType Leaf) -and -not $env:CODEX_EXECUTABLE) {
        Write-Output "The guided setup will ask before preparing the signed Codex runtime; install the Codex or ChatGPT Windows app first."
    }
    exit 0
}

if ($Uninstall -and -not $OwnerAuthOnly) {
    Remove-ItemProperty -LiteralPath $runKey -Name $valueName -ErrorAction SilentlyContinue
    Write-Output "CodexMeter autostart removed."
    exit 0
}

$runner = Join-Path $PSScriptRoot "run-host-hidden.ps1"
if ($null -ne $PlanLabel -and $PlanLabel.Length -gt 0) {
    $PlanLabel = $PlanLabel.Trim()
    if ($PlanLabel.Length -eq 0 -or $PlanLabel.Length -gt 20 -or
        $PlanLabel -notmatch '^[A-Za-z0-9](?:[A-Za-z0-9 +_-]*[A-Za-z0-9])?$') {
        throw "PlanLabel must be 1-20 ASCII letters, numbers, spaces, +, _, or -."
    }
}
# Prefer the explicit in-box Windows PowerShell path because it remains stable
# across Store updates. Get-Command can return multiple application matches
# (for example, the packaged pwsh.exe and its WindowsApps alias), so the
# fallback must deliberately select exactly one executable.
$inboxPowerShell = Join-Path $env:SystemRoot "System32\WindowsPowerShell\v1.0\powershell.exe"
if (Test-Path -LiteralPath $inboxPowerShell -PathType Leaf) {
    $shellPath = $inboxPowerShell
}
else {
    $shellPath = Get-Command pwsh -CommandType Application -ErrorAction Stop |
        Select-Object -First 1 -ExpandProperty Source
}
if (-not $shellPath -or -not (Test-Path -LiteralPath $shellPath -PathType Leaf)) {
    throw "Could not resolve a usable PowerShell executable for autostart."
}
$arguments = "-NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -File `"$runner`" -IntervalMs $IntervalMs -Transport $Transport"
if ($Bind) {
    $arguments += " -Bind $Bind"
}
if ($OwnerAuthOnly) {
    $arguments += " -OwnerAuthOnly"
    if ($env:CODEX_EXECUTABLE -and -not $Restart) {
        if (-not [IO.Path]::IsPathRooted($env:CODEX_EXECUTABLE)) { throw "CODEX_EXECUTABLE must be an absolute path for autostart." }
        $exe = (Resolve-Path -LiteralPath $env:CODEX_EXECUTABLE -ErrorAction Stop).Path
        $arguments += " -CodexPath `"$exe`""
    }
    if ($env:CLAUDE_EXECUTABLE -and -not $Restart) {
        if (-not [IO.Path]::IsPathRooted($env:CLAUDE_EXECUTABLE)) { throw "CLAUDE_EXECUTABLE must be absolute." }
        $exe = (Resolve-Path -LiteralPath $env:CLAUDE_EXECUTABLE -ErrorAction Stop).Path
        $arguments += " -ClaudePath `"$exe`""
    }
}
if ($NodePath) {
    $NodePath = (Resolve-Path -LiteralPath $NodePath -ErrorAction Stop).Path
    $arguments += " -NodePath `"$NodePath`""
}
if ($PlanLabel) {
    $arguments += " -PlanLabel `"$PlanLabel`""
}
if ($BlePython) {
    $BlePython = (Resolve-Path -LiteralPath $BlePython -ErrorAction Stop).Path
    if (-not (Test-Path -LiteralPath $BlePython -PathType Leaf)) {
        throw "BlePython must point to an existing python.exe file."
    }
    $arguments += " -BlePython `"$BlePython`""
}
$command = "`"$shellPath`" $arguments"
if ($OwnerAuthOnly) {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $taskName = "CodexUsageMeterCompanion-$($identity.User.Value)"
    $task = Get-ScheduledTask -TaskName $taskName -TaskPath "\" -ErrorAction SilentlyContinue
    $owned = $task -and $task.Actions.Count -eq 1 -and $task.Actions[0].Execute -ieq $shellPath -and
        $task.Actions[0].Arguments.Contains("-File `"$runner`"") -and $task.Actions[0].Arguments.Contains(" -OwnerAuthOnly")
    if ($task -and -not $owned) { throw "A different task already uses $taskName; no task was changed." }
    if ($Restart) {
        if (-not $owned) { throw "The owner's companion task is not registered at this anchor." }
        Stop-ScheduledTask -InputObject $task
        $clock = [Diagnostics.Stopwatch]::StartNew()
        while ((Get-ScheduledTask -TaskName $taskName -TaskPath "\").State -eq "Running") {
            if ($clock.Elapsed.TotalSeconds -ge 10) { throw "Task did not stop." }
            Start-Sleep -Milliseconds 100
        }
        Start-ScheduledTask -InputObject $task
        exit 0
    }
    if ($Uninstall) {
        if ($owned) {
            if ($task.State -eq "Running") { Stop-ScheduledTask -InputObject $task }
            Unregister-ScheduledTask -InputObject $task -Confirm:$false
        }
        if (Get-ScheduledTask -TaskName $taskName -TaskPath "\" -ErrorAction SilentlyContinue) { throw "Task removal verification failed." }
        Write-Output "Companion sign-in task removed. Pairing identity and account files were left intact."
        exit 0
    }
    if ($Status) {
        if (-not $owned) { throw "Companion sign-in task not registered." }
        Write-Output "Companion sign-in task: $($task.State). Log: $env:LOCALAPPDATA\CodexUsageMeter\host.log"
        exit 0
    }
    if (-not $Bind -or -not $NodePath) { throw "Companion installation requires Bind and NodePath." }
    if ((Get-ItemProperty -LiteralPath $runKey -ErrorAction SilentlyContinue).$valueName) {
        throw "Legacy CodexMeter autostart is registered. Review/remove it explicitly with install-autostart.ps1 -Uninstall before retrying."
    }
    if ($owned -and $task.Actions[0].Arguments -cne $arguments) {
        throw "Companion task settings differ. Review/remove it with install-autostart.ps1 -OwnerAuthOnly -Uninstall before retrying."
    }
    if (-not $owned) {
        $client = New-Object System.Net.Sockets.TcpClient
        try { $listening = $client.ConnectAsync("127.0.0.1", 8787).Wait(1000) }
        catch { $listening = $false }
        finally { $client.Dispose() }
        if ($listening) { throw "Port 8787 is occupied. Close the existing host or conflicting process, then retry." }
        $action = New-ScheduledTaskAction -Execute $shellPath -Argument $arguments
        $trigger = New-ScheduledTaskTrigger -AtLogOn -User $identity.Name
        $principal = New-ScheduledTaskPrincipal -UserId $identity.Name -LogonType Interactive -RunLevel Limited
        $settings = New-ScheduledTaskSettingsSet -ExecutionTimeLimit ([TimeSpan]::Zero) -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -MultipleInstances IgnoreNew
        Register-ScheduledTask -TaskName $taskName -TaskPath "\" -Action $action -Trigger $trigger -Principal $principal -Settings $settings | Out-Null
        $task = Get-ScheduledTask -TaskName $taskName -TaskPath "\"
        if ($task.Actions[0].Arguments -cne $arguments) { throw "Task registration verification failed." }
    }
    if ($StartNow -and $task.State -ne "Running") { Start-ScheduledTask -InputObject $task }
    Write-Output "CodexMeter companion starts at Windows sign-in for this user."
    exit 0
}

New-ItemProperty -LiteralPath $runKey -Name $valueName -Value $command -PropertyType String -Force | Out-Null
Write-Output "CodexMeter will start after Windows sign-in."

# Execute the actual restart branch with command doubles. Never register or stop a real task.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$folder = Join-Path ([IO.Path]::GetTempPath()) ([Guid]::NewGuid().ToString())
[IO.Directory]::CreateDirectory($folder) | Out-Null
try {
    $file = Join-Path $folder 'install-autostart.ps1'
    $source = [IO.File]::ReadAllText((Join-Path $root 'scripts/install-autostart.ps1'))
    $source = $source.Replace('[Security.Principal.WindowsIdentity]::GetCurrent()', "([pscustomobject]@{User=@{Value='fixture-SID'}; Name='fixture'})")
    [IO.File]::WriteAllText($file, $source)
    if (-not $env:SystemRoot) { $env:SystemRoot = $folder }
    $shell = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
    if (-not (Test-Path -LiteralPath $shell -PathType Leaf)) { $shell = (Get-Command pwsh -CommandType Application | Select-Object -First 1).Source }
    $runner = Join-Path $folder 'run-host-hidden.ps1'
    $global:fixtureTask = [pscustomobject]@{State='Running'; Actions=@([pscustomobject]@{Execute=$shell; Arguments="-File `"$runner`" -OwnerAuthOnly"})}
    $global:fixtureCalls = @()
    function Get-ScheduledTask($TaskName,$TaskPath) {
        if ($TaskName -cne 'CodexUsageMeterCompanion-fixture-SID' -or $TaskPath -cne '\') { throw 'Wrong task scope' }
        $global:fixtureTask
    }
    function Stop-ScheduledTask($InputObject) { $global:fixtureCalls += 'stop'; $InputObject.State = 'Ready' }
    function Start-ScheduledTask($InputObject) { $global:fixtureCalls += 'start'; $InputObject.State = 'Running' }
    function Register-ScheduledTask { throw 'Unexpected registration' }
    function Unregister-ScheduledTask { throw 'Unexpected removal' }
    & $file -OwnerAuthOnly -Restart
    if (($global:fixtureCalls -join ',') -cne 'stop,start') { throw 'Restart did not stop/start the owned task' }
    $global:fixtureTask.Actions[0].Arguments = '-File foreign.ps1'
    try { & $file -OwnerAuthOnly -Restart; throw 'Foreign task accepted' } catch { if ($_.Exception.Message -notlike 'A different task*') { throw } }
    if (($global:fixtureCalls -join ',') -cne 'stop,start') { throw 'Foreign task changed' }
    Write-Output 'Owner task restart and foreign-task refusal verified without Task Scheduler.'
} finally { Remove-Item -Recurse -Force -LiteralPath $folder }

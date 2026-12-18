# Synthetic only. No administrator rights, SCM calls, registry writes or services.
# Coordinator: powershell.exe -NoProfile -File test/windows-recovery-test.ps1
$ErrorActionPreference = 'Stop'
$source = Get-Content -LiteralPath (Join-Path $PSScriptRoot '../scripts/windows-service.ps1') -Raw
$tokens = $null; $errors = $null
$ast = [Management.Automation.Language.Parser]::ParseInput($source, [ref]$tokens, [ref]$errors)
if ($errors.Count) { throw "Manager parse errors: $errors" }
# Parse the actual elevated payload, without running the unelevated entry point.
$match = [regex]::Match($source, "(?s)\+ @'\r?\n(.*?)\r?\n'@")
if (-not $match.Success) { throw 'Elevated wrapper not found.' }
$wrapper = $match.Groups[1].Value
$tree = [Management.Automation.Language.Parser]::ParseInput($wrapper, [ref]$tokens, [ref]$errors)
if ($errors.Count) { throw "Wrapper parse errors: $errors" }
$factory = $tree.Find({param($n) $n -is [Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -eq 'New-RecoveryPolicy'}, $true)
if (-not $factory) { throw 'Missing recovery factory.' }
# Compile the production interop declarations on Windows, but never instantiate
# the type (its constructor opens SCM). Add-Type itself cannot change SCM.
$csharp = [regex]::Match($factory.Extent.Text, '(?s)@"\r?\n(.*?)\r?\n"@').Groups[1].Value
if (-not $csharp) { throw 'Missing native implementation.' }
Add-Type -TypeDefinition $csharp
foreach ($text in @('5000, 30000, 60000', 'reset=86400', 'count=3', 'Marshal.WriteInt32(buffer, 0)',
                    'ChangeServiceConfig2(service, 4, buffer)', 'OpenService(manager, name, 0x13)',
                    'ChangeServiceConfig2(service, 2, priorActions)', 'ChangeServiceConfig2(service, 4, priorFlag)')) {
    if (-not $csharp.Contains($text)) { throw "Missing recovery invariant: $text" }
}
$mockFactory = @'
function New-RecoveryPolicy {
    $script:events.Add('open')
    $r = New-Object PSObject
    $r | Add-Member ScriptMethod Apply { $script:events.Add('apply'); if ($script:failApply) { throw 'synthetic apply failure' } }
    $r | Add-Member ScriptMethod Restore { $script:events.Add('restore') }
    $r | Add-Member ScriptMethod Dispose { $script:events.Add('dispose') }
    return $r
}
'@
$wrapper = $wrapper.Remove($factory.Extent.StartOffset, $factory.Extent.EndOffset - $factory.Extent.StartOffset).Insert($factory.Extent.StartOffset, $mockFactory)
# Fail closed even if a future regression reaches a different wrapper branch:
# never leave its absolute-path native sc.exe dispatcher callable in this test.
$tree = [Management.Automation.Language.Parser]::ParseInput($wrapper, [ref]$tokens, [ref]$errors)
$scm = $tree.Find({param($n) $n -is [Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -eq 'Scm'}, $true)
if (-not $scm) { throw 'SCM dispatcher not found.' }
$wrapper = $wrapper.Remove($scm.Extent.StartOffset, $scm.Extent.EndOffset - $scm.Extent.StartOffset).Insert($scm.Extent.StartOffset, "function Scm { throw 'Unexpected SCM dispatch in synthetic test.' }")
# exit must return from the isolated scriptblock, not terminate the test runner.
$wrapper = $wrapper.Replace('exit 0', 'return').Replace('exit 1', "throw 'wrapper rejected operation'")
# All reachable host operations are shadowed, including elevated sc.exe dispatch.
function Test-Path { param($LiteralPath) return $true }
function Get-ItemProperty {
    param($LiteralPath)
    return [pscustomobject]@{ImagePath=$script:definition; ObjectName=$script:account}
}
function Get-Service { param($Name) return $script:service }
function Stop-Service { param($InputObject) $script:events.Add('stop'); $InputObject.Status='Stopped' }
function Start-Service {
    param($InputObject)
    $script:events.Add('start')
    if ($script:failStart) { throw 'synthetic start failure' }
    $InputObject.Status='Running'
}
function New-Service { throw 'Unexpected real service creation path.' }
function Start-Process { throw 'Unexpected process launch.' }
function Assert-Events($expected) {
    $actual = $script:events -join ','
    if ($actual -cne $expected) { throw "Expected [$expected], got [$actual]" }
}
function Reset-Fixture($action, $status) {
    $script:events = New-Object 'Collections.Generic.List[string]'
    $script:failApply = $false; $script:failStart = $false
    $script:definition='synthetic owned image'; $script:account='LocalSystem'
    $script:service = [pscustomobject]@{Status=$status}
    $script:service | Add-Member ScriptMethod WaitForStatus { param($status,$timeout) $script:events.Add("wait:$status") }
    $script:d = [pscustomobject]@{sid='S-1-5-21-1-2-3-1001'; name='CodexUsageMeterCompanion-S-1-5-21-1-2-3-1001'; action=$action; pattern='^synthetic owned image$'}
}
foreach ($action in @('Install','Start','Restart')) {
    Reset-Fixture $action 'Stopped'
    & ([scriptblock]::Create($wrapper))
    Assert-Events 'open,apply,start,wait:Running,dispose'
    Reset-Fixture $action 'Running'
    & ([scriptblock]::Create($wrapper))
    if ($action -eq 'Restart') { Assert-Events 'open,apply,stop,wait:Stopped,start,wait:Running,dispose' }
    else { Assert-Events 'open,apply,dispose' }
    foreach ($failure in @('apply','start')) {
        Reset-Fixture $action 'Stopped'
        if ($failure -eq 'apply') { $script:failApply=$true } else { $script:failStart=$true }
        $caught=$false
        try { & ([scriptblock]::Create($wrapper)) 2>$null } catch { $caught=$true }
        if (-not $caught) { throw 'Synthetic failure was swallowed.' }
        if ($failure -eq 'apply') { Assert-Events 'open,apply,restore,dispose' }
        else { Assert-Events 'open,apply,start,restore,dispose' }
    }
    foreach ($unrelated in @('image','account')) {
        Reset-Fixture $action 'Running'
        if ($unrelated -eq 'image') { $script:definition='unrelated' } else { $script:account='OtherAccount' }
        $caught=$false
        try { & ([scriptblock]::Create($wrapper)) 2>$null } catch { $caught=$true }
        if (-not $caught) { throw 'Unrelated service accepted.' }
        Assert-Events ''
    }
}
# Execute the actual fresh-install recovery/start sequence with the same mocks.
$fresh = [regex]::Match($wrapper, '(?s)        \$recovery = New-RecoveryPolicy\r?\n        try \{ \$recovery.Apply\(\) \} finally \{ \$recovery.Dispose\(\) \}\r?\n        Start-Service -Name \$d.name\r?\n        \(Get-Service -Name \$d.name\)\.WaitForStatus\([^\r\n]+')
if (-not $fresh.Success) { throw 'Fresh install must configure recovery before starting.' }
# The fresh-install fragment runs outside the existing-service script block.
. ([scriptblock]::Create($mockFactory))
# Adapt only the mocked Start-Service argument binder for the Name call.
function Start-Service {
    param($InputObject, $Name)
    $script:events.Add('start')
    if ($script:failStart) { throw 'synthetic start failure' }
    $script:service.Status='Running'
}
Reset-Fixture 'Install' 'Stopped'
& ([scriptblock]::Create($fresh.Value))
Assert-Events 'open,apply,dispose,start,wait:Running'
Reset-Fixture 'Install' 'Stopped'
$script:failApply=$true
$caught=$false
try { & ([scriptblock]::Create($fresh.Value)) } catch { $caught=$true }
if (-not $caught) { throw 'Fresh recovery failure was swallowed.' }
Assert-Events 'open,apply,dispose'
# Fresh failures enter the pre-existing registered-service deletion rollback.
if ($source -notmatch '(?s)catch \{\s+if \(\$registered\).*?Stop-Service.*?Scm @\(''delete'', \$d.name\)') { throw 'Fresh rollback missing.' }
Write-Output 'PASS: recovery compilation, existing Install/Start/Restart, ownership refusal, rollback, fresh ordering (synthetic; no SCM mutation).'

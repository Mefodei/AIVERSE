# Exercise the packaged startup state machine without starting UI Automation.
$ErrorActionPreference = 'Stop'
$source = Join-Path $PSScriptRoot 'windows_project_launch.ps1'
$tokens = $errors = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($source, [ref]$tokens, [ref]$errors)
if ($errors.Count) { throw 'Packaged launch script has a syntax error.' }
foreach ($name in 'Test-WorkspaceReady', 'Get-RequiredNativeModules', 'Get-StandaloneFailure') {
    $function = $ast.FindAll({param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst]}, $true) |
        Where-Object { $_.Name -eq $name } | Select-Object -First 1
    if (!$function) { throw "Packaged launch script lacks $name." }
    . ([scriptblock]::Create($function.Extent.Text))
}
$clicks = [System.Collections.Generic.List[string]]::new()
function Invoke-Control($Element) { $clicks.Add($Element.Name) }
function Find-NamedControl($Root, $Label) { return $Root[$Label] }
function Control($Name, $Hidden = $false, $Width = 100) {
    return @{Name=$Name; Current=@{IsOffscreen=$Hidden; IsEnabled=$true; BoundingRectangle=@{Width=$Width}}}
}
$ui = @{Project=(Control 'Project'); Skip=(Control 'Skip'); 'Dock dock-center'=(Control 'dock')}
$deferred = $false
function Check($Expected) {
    if ((Test-WorkspaceReady $ui 'Project' ([ref]$script:deferred)) -ne $Expected) { throw 'Unexpected startup state.' }
}
Check $false
$ui.Remove('Skip')
Check $false
$ui.Later = Control 'Later'
Check $false
Check $false
if (!$deferred -or ($clicks -join ',') -ne 'Skip,Later') { throw 'Unexpected modal actions.' }
$ui.Remove('Later')
$ui.Remove('Dock dock-center')
Check $false
$ui['Dock dock-center'] = Control 'dock' $true
Check $false
$ui['Dock dock-center'] = Control 'dock' $false 0
Check $false
$ui['Dock dock-center'] = Control 'dock'
Check $true
$ui.Project = Control 'Project' $true
Check $false

# The packaged player has no demo native modules. Studio refuses such a launch before AiverseGame starts.
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
if (((Get-RequiredNativeModules (Join-Path $repo 'demos/order-upgrade')) -join ',') -ne 'courtyard') { throw 'Native module detection missed courtyard.' }
$stageScript = Get-Content (Join-Path $PSScriptRoot 'stage_windows_launch.ps1') -Raw
if ($stageScript -notmatch '(?m)^Copy-Item (demos/[\w-]+) \$project -Recurse') { throw 'Launch fixture copy not found.' }
$fixture = Join-Path $repo $Matches[1]
if ((Get-RequiredNativeModules $fixture).Count) { throw "Launch fixture $($Matches[1]) needs a native module the package lacks." }
if ((Get-Content (Join-Path $fixture 'game.json') -Raw | ConvertFrom-Json).PSObject.Properties['format']) {
    throw "Launch fixture $($Matches[1]) no longer opens migration review."
}
if ((Get-StandaloneFailure $false $null @('This Studio build lacks project native module: courtyard')) -notmatch 'did not start.*courtyard') {
    throw 'Refused launch lost the Studio error.'
}
if ((Get-StandaloneFailure $true 3 @()) -notmatch 'exited with code 3') { throw 'Player exit code was not reported.' }
if ((Get-StandaloneFailure $true $null @()) -ne 'The packaged standalone player did not open a window.') { throw 'Unexpected windowless message.' }
Write-Output 'PASS Windows startup logic with delayed migration, duplicate title and dock visibility'
Write-Output 'PASS standalone fixture needs no native module and launch failures name their stage'

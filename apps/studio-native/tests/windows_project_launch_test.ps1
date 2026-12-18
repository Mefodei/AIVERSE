# Exercise the packaged startup state machine without starting UI Automation.
$ErrorActionPreference = 'Stop'
$source = Join-Path $PSScriptRoot 'windows_project_launch.ps1'
$tokens = $errors = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($source, [ref]$tokens, [ref]$errors)
if ($errors.Count) { throw 'Packaged launch script has a syntax error.' }
$function = $ast.Find({param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -eq 'Test-WorkspaceReady'}, $true)
. ([scriptblock]::Create($function.Extent.Text))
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
Write-Output 'PASS Windows startup logic with delayed migration, duplicate title and dock visibility'

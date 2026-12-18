param([Parameter(Mandatory)][string]$Package, [Parameter(Mandatory)][string]$Project)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
$projectDir = (Resolve-Path $Project).Path
$name = (Get-Content (Join-Path $projectDir 'game.json') -Raw | ConvertFrom-Json).name
$manifest = Join-Path $projectDir 'game.json'
$before = (Get-FileHash -LiteralPath $manifest).Hash
$deferred = $false
function Find-NamedControl($Parent, [string]$Label, $Type = $null) {
    $match = [System.Windows.Automation.PropertyCondition]::new(
        [System.Windows.Automation.AutomationElement]::NameProperty, $Label)
    if ($Type) { $match = [System.Windows.Automation.AndCondition]::new($match, [System.Windows.Automation.PropertyCondition]::new(
        [System.Windows.Automation.AutomationElement]::ControlTypeProperty, $Type)) }
    return $Parent.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $match)
}
function Wait-NamedControl($Parent, [string]$Label, $Type = $null) {
    $until = [DateTime]::UtcNow.AddSeconds(12)
    do {
        $element = Find-NamedControl $Parent $Label $Type
        if ($element -and !$element.Current.IsOffscreen) { return $element }
        Start-Sleep -Milliseconds 150
    } while ([DateTime]::UtcNow -lt $until)
    throw "Studio did not expose '$Label' in its visible controls."
}
function Invoke-Control($Element) {
    $Element.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
}
function Test-WorkspaceReady($Root, [string]$ProjectName, [ref]$Deferred) {
    # The format 4 launch fixture opens migration review after the welcome tour.
    # Its subtitle also contains ProjectName, even while the dock is inert.
    foreach ($label in 'Skip', 'Later') {
        $button = Find-NamedControl $Root $label
        if ($button -and !$button.Current.IsOffscreen) {
            if ($button.Current.IsEnabled -and ($label -ne 'Later' -or !$Deferred.Value)) {
                Invoke-Control $button
                if ($label -eq 'Later') { $Deferred.Value = $true }
            }
            return $false
        }
    }
    if (!$Deferred.Value) { return $false }
    $projectLabel = Find-NamedControl $Root $ProjectName
    $dock = Find-NamedControl $Root 'Dock dock-center'
    return ($projectLabel -and !$projectLabel.Current.IsOffscreen -and $dock -and
            !$dock.Current.IsOffscreen -and $dock.Current.BoundingRectangle.Width -gt 0)
}
function Test-SceneDock($Root) {
    $dock = Wait-NamedControl $Root 'Dock dock-center'
    $width = $dock.Current.BoundingRectangle.Width
    foreach ($action in 'Maximize','Restore') {
        Invoke-Control (Wait-NamedControl $dock 'Dock area menu')
        # The title bar also has a 'Maximize' button (window zoom); use the dock menu item.
        Invoke-Control (Wait-NamedControl $Root $action ([System.Windows.Automation.ControlType]::MenuItem))
        $until = [DateTime]::UtcNow.AddSeconds(12)
        do {
            $dock = Wait-NamedControl $Root 'Dock dock-center'
            $current = $dock.Current.BoundingRectangle.Width
            $matched = if ($action -eq 'Maximize') { $current -gt $width + 20 } else { [Math]::Abs($current - $width) -le 2 }
            if ($matched) { break }
            Start-Sleep -Milliseconds 150
        } while ([DateTime]::UtcNow -lt $until)
        if (!$matched) { throw "$action left Scene at width $current (initial width $width)." }
    }
    Write-Output "Scene dock expanded and returned to its original width."
}
function Get-RequiredNativeModules([string]$ProjectDir) {
    # studioGameLaunch refuses a project whose rules name a native module this build lacks, before AiverseGame starts.
    # The packaged Studio and AiverseGame carry only the modules of their build content, never a demo's native/ folder.
    $rules = Join-Path $ProjectDir 'rules.json'
    if (!(Test-Path -LiteralPath $rules)) { return @() }
    $list = (Get-Content -LiteralPath $rules -Raw | ConvertFrom-Json).nativeModules
    return @($list | ForEach-Object { if ($_ -is [string]) { $_ } else { $_.id } } | Where-Object { $_ })
}
function Get-StandaloneFailure([bool]$Started, $ExitCode, [string[]]$StudioErrors) {
    # Name the stage that failed: Studio refused the launch, the player exited, or it ran without a window.
    $errors = @($StudioErrors | Where-Object { $_ })
    $shown = if ($errors.Count) { " Studio reported: $($errors -join ' | ')" } else { '' }
    if (!$Started) { return "Studio did not start the packaged standalone player.$shown" }
    if ($null -ne $ExitCode) { return "The packaged standalone player exited with code $ExitCode before opening a window.$shown" }
    return "The packaged standalone player did not open a window.$shown"
}
function Get-GamePanelErrors($Root) {
    # The Game panel shows launch errors in a role=alert banner; its text nodes carry the message.
    $text = [System.Windows.Automation.PropertyCondition]::new(
        [System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::Text)
    $pattern = '(?i)AiverseGame|native module|Save changes|Project changed|could not start|exited with code|Open a project'
    try {
        return @($Root.FindAll([System.Windows.Automation.TreeScope]::Descendants, $text) |
            ForEach-Object { $_.Current.Name } | Where-Object { $_ -match $pattern } | Select-Object -Unique -First 3)
    } catch { return @() }
}
function Test-StandalonePlayer($Root, $Studio, [string]$ExpectedExe, [string]$ExpectedProject) {
    $dock = Wait-NamedControl $Root 'Dock dock-center'
    $tab = Wait-NamedControl $dock 'Game'
    $selection = $null
    if ($tab.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$selection)) {
        $selection.Select()
    } else {
        Invoke-Control $tab
    }
    $player = $null
    try {
        Invoke-Control (Wait-NamedControl $Root 'Standalone player')
        $until = [DateTime]::UtcNow.AddSeconds(20)
        do {
            if (!$player) {
                $child = Get-CimInstance Win32_Process -Filter "ParentProcessId = $($Studio.Id) AND Name = 'AiverseGame.exe'" | Select-Object -First 1
                if ($child) {
                    $player = Get-Process -Id $child.ProcessId -ErrorAction Stop
                    $null = $player.Handle   # keep the handle so ExitCode stays readable after a quick exit
                    if ($child.ExecutablePath -ne $ExpectedExe) { throw "Studio launched the wrong executable: $($child.ExecutablePath)" }
                    if ($child.CommandLine -notmatch '(?:^|\s)"?--project"?\s+"([^"]+)"' -or
                        [IO.Path]::GetFullPath($Matches[1]) -ne $ExpectedProject) { throw "Unexpected player arguments: $($child.CommandLine)" }
                }
            }
            if ($player) {
                if ($player.HasExited) { break }
                $player.Refresh()
                if ($player.MainWindowHandle -ne [IntPtr]::Zero) {
                    Write-Output "Standalone player opened its own window from the staged package."
                    return
                }
            }
            Start-Sleep -Milliseconds 200
        } while ([DateTime]::UtcNow -lt $until)
        $exitCode = if ($player -and $player.HasExited) { $player.ExitCode } else { $null }
        throw (Get-StandaloneFailure ([bool]$player) $exitCode (Get-GamePanelErrors $Root))
    } finally {
        if ($player -and !$player.HasExited) { $player.Kill(); $player.WaitForExit() }
    }
}
$native = Get-RequiredNativeModules $projectDir
if ($native.Count) { throw "The launch fixture needs native module '$($native -join "', '")'. The packaged player cannot run it; use a project without native modules." }
$exe = Join-Path (Resolve-Path $Package).Path 'AiverseStudio.exe'
$process = Start-Process -FilePath $exe -ArgumentList "--project `"$projectDir`"" -PassThru
try {
    $deadline = [DateTime]::UtcNow.AddSeconds(90)
    do {
        $process.Refresh()
        if ($process.HasExited) { throw "Studio exited with code $($process.ExitCode)" }
        if ($process.MainWindowHandle -ne [IntPtr]::Zero) {
            $root = [System.Windows.Automation.AutomationElement]::FromHandle($process.MainWindowHandle)
            if (Test-WorkspaceReady $root $name ([ref]$deferred)) {
                if ((Get-FileHash -LiteralPath $manifest).Hash -ne $before) { throw 'Deferring migration changed game.json.' }
                Write-Output "Packaged Studio displayed project '$name'."
                Test-SceneDock $root
                Test-StandalonePlayer $root $process (Join-Path (Split-Path $exe) 'AiverseGame.exe') $projectDir
                return
            }
        }
        Start-Sleep -Milliseconds 500
    } while ([DateTime]::UtcNow -lt $deadline)
    throw "Studio startup timed out before the visible project and Scene dock were ready (migration deferred=$deferred)."
} finally {
    if (!$process.HasExited) { $process.Kill(); $process.WaitForExit() }
}

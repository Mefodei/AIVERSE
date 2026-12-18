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
            $child = Get-CimInstance Win32_Process -Filter "ParentProcessId = $($Studio.Id) AND Name = 'AiverseGame.exe'" | Select-Object -First 1
            if ($child) {
                $player = Get-Process -Id $child.ProcessId -ErrorAction Stop
                if ($child.ExecutablePath -ne $ExpectedExe) { throw "Studio launched the wrong executable: $($child.ExecutablePath)" }
                if ($child.CommandLine -notmatch '(?:^|\s)"?--project"?\s+"([^"]+)"' -or
                    [IO.Path]::GetFullPath($Matches[1]) -ne $ExpectedProject) { throw "Unexpected player arguments: $($child.CommandLine)" }
                $player.Refresh()
                if ($player.MainWindowHandle -ne [IntPtr]::Zero) {
                    Write-Output "Standalone player opened its own window from the staged package."
                    return
                }
            }
            Start-Sleep -Milliseconds 200
        } while ([DateTime]::UtcNow -lt $until)
        throw "The packaged standalone player did not open a window."
    } finally {
        if ($player -and !$player.HasExited) { $player.Kill(); $player.WaitForExit() }
    }
}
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

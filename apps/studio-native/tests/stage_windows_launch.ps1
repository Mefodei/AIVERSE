param(
    [Parameter(Mandatory)][string]$OutputDirectory,
    [string]$SoftwareGL
)
$ErrorActionPreference = 'Stop'
$stage = New-Item -ItemType Directory -Path (Join-Path $env:RUNNER_TEMP 'Studio distribution')
foreach ($file in 'AiverseStudio.exe','AiverseGame.exe','content','aiversemcp.exe','aiversebuild.exe','WebView2Loader.dll','studio-web','engine','tools') {
    Copy-Item (Join-Path $OutputDirectory $file) $stage.FullName -Recurse
}
python -B tests/studio_plugins/bundle_tools.py --resources $stage.FullName
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
python -B apps/studio-native/tests/standalone_bundle.py --require-build-tool --require-windows-player $stage.FullName
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$project = Join-Path $env:RUNNER_TEMP 'Studio launch project'
Copy-Item demos/order-upgrade $project -Recurse
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = '--force-renderer-accessibility'
if ($SoftwareGL) {
    # Never add test DLLs to the checked package or artifact upload.
    $launch = Join-Path $env:RUNNER_TEMP 'Studio software GL test'
    Copy-Item $stage.FullName $launch -Recurse
    foreach ($dll in 'opengl32.dll','libgallium_wgl.dll') {
        Copy-Item (Join-Path $SoftwareGL $dll) $launch
    }
} else {
    $launch = $stage.FullName
}
& (Join-Path $PSScriptRoot 'windows_project_launch.ps1') -Package $launch -Project $project

# The main job stages software GL and installs the catalog templates.
# Each case creates its own profile, plugin fixtures and writable project copy.
if ($SoftwareGL) {
    if (!$env:AIVERSE_TEMPLATES_DIR) { throw 'Missing template directory for Studio acceptance.' }
    $studio = Join-Path $launch 'AiverseStudio.exe'
    $mcp = Join-Path $launch 'aiversemcp.exe'
    $env:PYTHONUTF8 = '1'
    foreach ($case in @(
        @{ Template = 'road_race'; Scenario = '--window-inventory' }
        @{ Template = 'road_race'; Scenario = '--hierarchy' }
        @{ Template = 'road_race'; Scenario = '--rules' }
        @{ Template = 'road_race'; Scenario = '--lua-inspector' }
        @{ Template = 'topdown_arena'; Scenario = '--play' }
    )) {
        $template = Join-Path $env:AIVERSE_TEMPLATES_DIR $case.Template
        $scenario = $case.Scenario
        $physical = @()
        if ($env:RUNNER_ENVIRONMENT -eq 'github-hosted' -and $scenario -in '--hierarchy','--play') {
            $physical = @('--windows-physical')
        }
        Write-Output "WebView2 acceptance $scenario $physical"
        python -B -u tests/studio_plugins/project_compatibility.py --packaged --studio $studio --mcp $mcp --template $template $scenario @physical
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    }
}

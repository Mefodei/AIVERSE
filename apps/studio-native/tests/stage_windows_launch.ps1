param(
    [Parameter(Mandatory)][string]$OutputDirectory,
    [string]$SoftwareGL,
    [string]$SoftwareVulkan
)
$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'windows_project_launch_test.ps1')
$stage = New-Item -ItemType Directory -Path (Join-Path $env:RUNNER_TEMP 'Studio distribution')
foreach ($file in 'AiverseStudio.exe','AiverseGame.exe','content','aiversemcp.exe','aiversebuild.exe','WebView2Loader.dll','studio-web','engine','tools') {
    Copy-Item (Join-Path $OutputDirectory $file) $stage.FullName -Recurse
}
python -B tests/studio_plugins/bundle_tools.py --resources $stage.FullName
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
python -B apps/studio-native/tests/standalone_bundle.py --require-build-tool --require-windows-player $stage.FullName
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$project = Join-Path $env:RUNNER_TEMP 'Studio launch project'
# A format 4 project (no "format" field) opens migration review. It must need no native module:
# the package carries only its build content's modules, and Studio refuses to launch a project without them.
Copy-Item demos/construction-preview $project -Recurse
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
    if (!$SoftwareVulkan) { throw 'Software Vulkan files are required for Play and FX.' }
    $vk = Join-Path $env:RUNNER_TEMP 'Studio isolated Vulkan'
    python -B tools/studio/validate_staged_vulkan.py $stage.FullName $SoftwareVulkan $vk
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $vkStudio = Join-Path $vk 'AiverseStudio.exe'
    $vkMcp = Join-Path $vk 'aiversemcp.exe'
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
        if ($env:RUNNER_ENVIRONMENT -eq 'github-hosted' -and $scenario -in '--window-inventory','--hierarchy','--lua-inspector','--play') {
            $physical = @('--windows-physical')
        }
        Write-Output "WebView2 acceptance $scenario $physical"
        if ($scenario -eq '--play') {
            python -B -u tests/studio_plugins/project_compatibility.py --packaged --studio $vkStudio --mcp $vkMcp --template $template $scenario --require-lavapipe @physical
        } else {
            python -B -u tests/studio_plugins/project_compatibility.py --packaged --studio $studio --mcp $mcp --template $template $scenario @physical
        }
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    }

    $road = Join-Path $env:AIVERSE_TEMPLATES_DIR 'road_race'
    foreach ($batch in 'one','two','three') {
        Write-Output "WebView2 panel actions $batch"
        python -B -u tests/studio_plugins/project_compatibility.py --packaged --studio $studio --mcp $mcp --template $road --panel-batch $batch
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    }

    if ($env:RUNNER_ENVIRONMENT -eq 'github-hosted') {
        python -B -u tests/studio_plugins/project_compatibility.py --packaged --studio $studio --mcp $mcp --template $road --panel-batch camera --windows-physical
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    }

    # Store only synthetic GPU viewport pixels in runner temp. No desktop or project-path capture.
    $arena = Join-Path $env:AIVERSE_TEMPLATES_DIR 'topdown_arena'
    $frames = Join-Path $env:RUNNER_TEMP 'Studio FX frames'
    $fxDesktop = @()
    if ($env:RUNNER_ENVIRONMENT -eq 'github-hosted') { $fxDesktop = @('--windows-physical') }
    python -B -u tests/studio_plugins/project_compatibility.py --packaged --studio $vkStudio --mcp $vkMcp --template $arena --fx --fx-frames $frames --require-lavapipe @fxDesktop
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

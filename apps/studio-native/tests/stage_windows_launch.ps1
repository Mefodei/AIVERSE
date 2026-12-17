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

"""Dependency-light source guards for the hosted Preview contract job."""
from pathlib import Path
import re
import unittest

from preview_acceptance import REQUIRED

ROOT = Path(__file__).resolve().parents[2]
WORKFLOW = ROOT / ".github/workflows/studio-html5-web.yml"


class PreviewWorkflowTests(unittest.TestCase):
    def setUp(self):
        self.source = WORKFLOW.read_text(encoding="utf-8")

    def test_jobs_are_unique_and_not_embedded_in_shell(self):
        jobs = re.findall(r"^  ([a-z-]+):$", self.source.split("\njobs:\n", 1)[1], re.M)
        self.assertCountEqual(jobs, ["web-build", "boundary", "macos-native", "windows-native"])
        self.assertEqual(self.source.count("name: Windows HTML5 + Vulkan native host (MSVC)"), 1)

    def test_preview_ctest_selector_and_gate_are_complete(self):
        mac = self.source.split("\n  macos-native:\n", 1)[1].split("\n  windows-native:\n", 1)[0]
        step = mac.split("- name: Run required non-GPU Preview contracts\n", 1)[1].split("\n      - ", 1)[0]
        selector = re.search(r"^\s+-R '\^\(([^\n']+)\)\$'$", step, re.M)
        self.assertIsNotNone(selector)
        self.assertCountEqual(selector.group(1).split("|"), [n for n in REQUIRED if n != "studio_preview_gpu"])
        self.assertEqual(step.count("--contracts-only"), 1)
        self.assertIn("--output-junit", step)
        self.assertIn("python3 tools/studio/preview_acceptance.py", step)

    def test_main_windows_job_uses_the_staged_studio_smoke(self):
        ci = (ROOT / ".github/workflows/ci.yml").read_text(encoding="utf-8")
        windows = ci.split("\n  windows-msvc:\n", 1)[1].split("\n  windows-mingw:\n", 1)[0]
        launch = "apps/studio-native/tests/stage_windows_launch.ps1"
        self.assertEqual(self.source.count(launch), 1)
        self.assertEqual(windows.count(launch), 1)
        self.assertLess(windows.index("npm run build"), windows.index("-DAIVERSE_BUILD_STUDIO_HTML5=ON"))
        self.assertLess(windows.index('sha256sum -c -'), windows.index(launch))
        self.assertLess(windows.index(launch), windows.index("Package (aiversebuild)"))
        self.assertIn('-SoftwareGL "$bin"', windows)
        self.assertNotIn("-SoftwareGL", self.source)
        script = (ROOT / launch).read_text(encoding="utf-8")
        self.assertLess(script.index("standalone_bundle.py"), script.index("if ($SoftwareGL)"))
        self.assertIn("Copy-Item $stage.FullName $launch -Recurse", script)
        self.assertIn("windows_project_launch.ps1", script)

    def test_main_studio_exercises_the_packaged_webview(self):
        script = (ROOT / "apps/studio-native/tests/stage_windows_launch.ps1").read_text(encoding="utf-8")
        checks = script.split("windows_project_launch.ps1", 1)[1]
        self.assertIn("if ($SoftwareGL)", checks)
        for exe in ("AiverseStudio.exe", "aiversemcp.exe"):
            self.assertIn("Join-Path $launch '" + exe + "'", checks)
        self.assertIn("Join-Path $env:AIVERSE_TEMPLATES_DIR", checks)
        for name, flag in (("road_race", "--window-inventory"), ("road_race", "--hierarchy"),
                           ("road_race", "--rules"), ("road_race", "--lua-inspector"),
                           ("topdown_arena", "--play")):
            self.assertIn(f"Template = '{name}'; Scenario = '{flag}'", checks)
        self.assertIn("project_compatibility.py --packaged --studio $studio --mcp $mcp --template $template $scenario", checks)
        self.assertIn("if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }", checks)

    def test_main_checks_panel_actions_and_local_particle_frames(self):
        script = (ROOT / 'apps/studio-native/tests/stage_windows_launch.ps1').read_text(encoding='utf-8')
        checks = script.split('windows_project_launch.ps1', 1)[1]
        self.assertIn("foreach ($batch in 'one','two','three')", checks)
        self.assertIn('--template $road --panel-batch $batch', checks)
        self.assertIn('--template $arena --fx --fx-frames $frames', checks)
        self.assertIn("Join-Path $env:RUNNER_TEMP 'Studio FX frames'", checks)

    def test_windows_physical_registers_observer_before_the_reviewer(self):
        import ast
        import types
        from unittest.mock import patch
        source = (ROOT / 'tests/studio_plugins/project_compatibility.py').read_text(encoding='utf-8')
        tree = ast.parse(source)
        run = next(n for n in tree.body if isinstance(n, ast.FunctionDef) and n.name == 'run')
        setup = next(n for n in run.body if isinstance(n, ast.If)
                     and isinstance(n.test, ast.Attribute) and n.test.attr == 'windows_physical')
        self.assertLess(setup.lineno, next(n.lineno for n in run.body if isinstance(n, ast.Expr)
                        and isinstance(n.value, ast.Call) and getattr(n.value.func, 'id', '') == 'package'))
        for active in (False, True):
            scope = {'args': types.SimpleNamespace(windows_physical=active),
                     'env': {'AIVERSE_NO_FOCUS': '1'}, 'widgets': 'controls'}
            with patch.dict('sys.modules', windows_physical=types.SimpleNamespace(WIDGETS='observer')):
                exec(compile(ast.Module(body=[setup], type_ignores=[]), '<observer setup>', 'exec'), scope)
            self.assertEqual('AIVERSE_NO_FOCUS' in scope['env'], not active)
            self.assertEqual(scope['widgets'], 'observercontrols' if active else 'controls')

    def test_windows_physical_scenarios(self):
        import runpy
        from unittest.mock import patch
        import os
        script = (ROOT / 'apps/studio-native/tests/stage_windows_launch.ps1').read_text(encoding='utf-8')
        self.assertIn("$scenario -in '--hierarchy','--play'", script)
        self.assertIn("@('--windows-physical')", script)
        self.assertIn('$scenario @physical', script)
        physical = runpy.run_path(str(ROOT / 'tests/studio_plugins/windows_physical.py'))
        with patch.dict(os.environ, {'RUNNER_ENVIRONMENT': 'self-hosted'}):
            self.assertFalse(physical['allowed']())
            with self.assertRaises(RuntimeError):
                physical['Desktop'](None, None)
        point = physical['row_point']
        state = {'width': 1440, 'height': 900, 'rows': [
            {'clear': True, 'x': 115, 'y': 148, 'h': 25},
            {'clear': True, 'x': 115, 'y': 173, 'h': 25}]}
        self.assertEqual(point(state, 0, 1440, 900), (115, 148))
        self.assertEqual(point(state, 1, 2160, 1350, True), (172, 269))
        state['rows'][0]['clear'] = False
        with self.assertRaises(AssertionError):
            point(state, 0, 1440, 900)
        island = physical['island']
        self.assertEqual(island(393, 852, True), (196, 30))
        self.assertEqual(island(852, 393, False), (30, 196))
        with self.assertRaises(AssertionError):
            island(852, 393, True)

    def test_windows_camera_uses_hosted_desktop_and_scaled_client_points(self):
        import runpy
        script = (ROOT / 'apps/studio-native/tests/stage_windows_launch.ps1').read_text()
        block = script.split("if ($env:RUNNER_ENVIRONMENT -eq 'github-hosted') {")[-1].split('\n    }')[0]
        self.assertIn('--panel-batch camera --windows-physical', block)
        camera = runpy.run_path(str(ROOT / 'tests/studio_plugins/windows_batch_camera.py'))
        state = {'width': 1440, 'height': 900, 'surface': [1142, 274]}
        self.assertEqual(camera['point'](state, 'surface', 2160, 1350), (1713, 411))
        with self.assertRaises(AssertionError):
            camera['point'](state, 'surface', 1440, 540)
        state['surface'] = [-1, 274]
        with self.assertRaises(AssertionError):
            camera['point'](state, 'surface', 1440, 900)

    def test_vulkan_stage_rejects_leaks_and_wgl_fallback(self):
        import tempfile
        from validate_staged_vulkan import check_host, clean_package, verify, LOADER, DRIVER, ICD
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            (folder / 'AiverseStudio.exe').write_bytes(b'test')
            clean_package(folder)
            for name in (LOADER, DRIVER, ICD):
                with self.assertRaises(ValueError):
                    verify(name, b'tampered')
                (folder / name).write_bytes(b'test')
                with self.assertRaises(ValueError):
                    clean_package(folder)
                (folder / name).unlink()
        check_host(b'Game Vulkan staged\r\n', True)
        check_host(b'Fx Vulkan staged\r\n', False)
        for log in (b'', b'Fx Vulkan staged', b'Game Vulkan staged\nGame unavailable'):
            with self.assertRaises(RuntimeError):
                check_host(log, True)
        ci = (ROOT / '.github/workflows/ci.yml').read_text(encoding='utf-8')
        self.assertIn('cmake --preset windows-msvc -DAIVERSE_VULKAN=ON', ci)
        self.assertIn('AIVERSE_WITH_VULKAN=1', ci)
        self.assertIn('-SoftwareVulkan "$mesa"', ci)
        stage = (ROOT / 'apps/studio-native/tests/stage_windows_launch.ps1').read_text(encoding='utf-8')
        self.assertIn('validate_staged_vulkan.py $stage.FullName $SoftwareVulkan $vk', stage)
        self.assertIn('--fx-frames $frames --require-lavapipe', stage)
        self.assertIn('$scenario --require-lavapipe @physical', stage)

    def test_feature_branch_runs_studio_workflow(self):
        push = self.source.split("\n  push:\n", 1)[1].split("\n  pull_request:\n", 1)[0]
        self.assertRegex(push, r"branches: \[[^\n]*feature/studio-preview-sessions(?:,|\])")


if __name__ == "__main__":
    unittest.main()

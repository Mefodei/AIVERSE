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

    def test_feature_branch_runs_studio_workflow(self):
        push = self.source.split("\n  push:\n", 1)[1].split("\n  pull_request:\n", 1)[0]
        self.assertRegex(push, r"branches: \[[^\n]*feature/studio-preview-sessions(?:,|\])")


if __name__ == "__main__":
    unittest.main()

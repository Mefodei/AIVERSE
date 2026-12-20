"""Run the actual Android smoke driver with deterministic launch/exit events."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

SCRIPT = Path(__file__).with_name('android-smoke.sh').resolve()
ADB = r"""#!/usr/bin/env bash
echo "$*" >>events
case "$*" in
  'shell getprop ro.kernel.qemu') echo 1 ;;
  'shell am wait-for-broadcast-idle') exit 0 ;;
  'shell am start -W '*)
    if [[ "$*" == *LAUNCHER* && "$MODE" == timeout ]]; then
      echo 'Status: timeout'
    else
      printf 'Status: ok\r\n'
    fi ;;
  'shell pidof org.fixture.game') [[ "$MODE" != dead ]] && echo 123 ;;
  'logcat -d') [[ "$MODE" != crash ]] || echo 'Fatal signal 11' ;;
  'exec-out screencap -p') echo image ;;
  'wait-for-device'|'logcat -c'|'install -r '*|'shell input '*|'logcat -d -b crash') ;;
  *) exit 2 ;;
esac
"""


class AndroidSmoke(unittest.TestCase):
    def exercise(self, mode):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / 'fixture.apk').touch()
            for name, body in [('adb', ADB), ('sleep', '#!/bin/sh\nexit 0\n'),
                               ('aapt', '#!/bin/sh\necho "package: name=\'org.fixture.game\' versionCode=\'1\'\nlaunchable-activity: name=\'org.engine.MainActivity\'"\n')]:
                tool = root / name
                tool.write_text(body)
                tool.chmod(0o755)
            result = subprocess.run(['bash', str(SCRIPT), '.'], cwd=root, capture_output=True,
                                    text=True, timeout=10,
                                    env=dict(os.environ, PATH=folder+os.pathsep+os.environ['PATH'], MODE=mode))
            events = (root / 'events').read_text().splitlines()
            self.assertEqual(result.returncode == 0, mode == 'ok', result.stdout)
            self.assertEqual(sum('category.LAUNCHER' in s for s in events), 3 if mode in ('ok','crash') else 1)
            if mode == 'ok':
                self.assertEqual(sum('screencap' in s for s in events), 3)
                starts = [s for s in events if 'am start -W' in s]
                self.assertIn('category.HOME', starts[0])
                self.assertLess(events.index('shell am wait-for-broadcast-idle'), events.index(starts[0]))
                self.assertTrue(all('-n org.fixture.game/org.engine.MainActivity' in s for s in starts[1:]))
                self.assertEqual(sum('pidof org.fixture.game' in s for s in events), 4)

    def test_driver(self):
        for mode in ('ok','timeout','dead','crash'):
            with self.subTest(mode=mode):
                self.exercise(mode)


if __name__ == '__main__':
    unittest.main()

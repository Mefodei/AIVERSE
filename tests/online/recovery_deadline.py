"""Measure regional Workshop recovery with unchanged gameplay impairment."""
import os
from pathlib import Path
import subprocess
import sys


def main(build):
    fixture = Path(__file__).with_name('graphical_recovery.py')
    env = dict(os.environ, AIVERSE_BACKGROUND='1', AIVERSE_AUDIO='off', AIVERSE_SHADOWS='off')
    failed = []
    for trial in (1, 2):
        for profile in ('direct', 'bad'):
            args = [sys.executable, '-B', str(fixture), build, '--workshop', '--max-seconds', '5']
            if profile == 'bad':
                args += ['--profile', profile, '--seed', '54000']
            print('Workshop recovery', trial, profile, flush=True)
            result = subprocess.run(args, env=env)
            if result.returncode:
                failed.append((trial, profile))
    if failed:
        raise SystemExit(f'Failed Workshop transfers {failed}')


if __name__ == '__main__':
    main(sys.argv[1])

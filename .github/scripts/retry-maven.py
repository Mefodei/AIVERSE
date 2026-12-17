"""Retry a Gradle build only on a Maven Central rate limit."""
import re
import subprocess
import sys
import time


RATE_LIMIT = re.compile(
    rb"Could not (?:GET|HEAD) 'https://repo[.]maven[.]apache[.]org/maven2/"
    rb"[^']+'[.] Received status code 429 from server"
)


def run(command):
    for delay in (60, 180, None):
        throttled = False
        with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as child:
            for line in child.stdout:
                sys.stdout.buffer.write(line)
                sys.stdout.buffer.flush()
                if RATE_LIMIT.search(line):
                    throttled = True
        if not child.returncode or not throttled or delay is None or child.returncode < 0:
            return child.returncode
        print(f"Maven Central HTTP 429. Retrying Android build in {delay}s.", flush=True)
        time.sleep(delay)


if __name__ == "__main__":
    sys.exit(run(sys.argv[1:]))

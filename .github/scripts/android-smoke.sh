#!/usr/bin/env bash
# Installs the APK on a running emulator/device, plays through launch → background → resume →
# back → relaunch, and fails on native crashes or a dead process. Screenshots and logcat go to
# ./android-smoke/ (uploaded by CI).
# Usage: android-smoke.sh <dir with the .apk>
set -uo pipefail
out=android-smoke; mkdir -p "$out"
apks=("$1"/*.apk)
apk=${apks[0]}
[ -f "$apk" ] || { echo "::error::no APK in build output"; exit 1; }

# Choose the installed build, even on an emulator with other user packages.
aapt=$(command -v aapt || true)
if [[ -z "$aapt" ]]; then
  sdk=${ANDROID_HOME:-${ANDROID_SDK_ROOT:-}}
  for tool in "$sdk"/build-tools/*/aapt; do
    if [[ -x "$tool" ]]; then aapt=$tool; fi
  done
fi
[[ -n "$aapt" ]] || { echo "::error::Android build-tools aapt unavailable"; exit 1; }
badging=$("$aapt" dump badging "$apk") || exit 1
pkg=$(sed -n "s/^package: name='\([^']*\)'.*/\1/p" <<< "$badging")
activity=$(sed -n "s/^launchable-activity: name='\([^']*\)'.*/\1/p" <<< "$badging")
[[ "$pkg" =~ ^[a-zA-Z][a-zA-Z0-9_]*(\.[a-zA-Z][a-zA-Z0-9_]*)+$ ]] || {
  echo "::error::invalid APK package"; exit 1;
}
[[ "$activity" =~ ^[a-zA-Z][a-zA-Z0-9_]*(\.[a-zA-Z][a-zA-Z0-9_]*)+$ ]] || {
  echo "::error::invalid launcher activity"; exit 1;
}
echo "package: $pkg"

alive() { adb shell pidof "$pkg" | tr -d '\r' | grep -Eq '^[0-9]+( [0-9]+)*$'; }
# A freshly booted emulator may still be replacing its temporary launcher.
# Wait for the HOME transition before requesting the first game surface.
start_activity() {
  local report
  report=$(adb shell am start -W -a android.intent.action.MAIN "$@" 2>&1 | tr -d '\r') || return 1
  grep -qx 'Status: ok' <<< "$report"
}
launch() {
  start_activity -c android.intent.category.LAUNCHER -f 0x10200000 -n "$pkg/$activity" ||
    fail "launcher did not confirm activity startup"
}
shot() { adb exec-out screencap -p > "$out/$1.png"; }
fail() {
  echo "::error::$1"
  adb logcat -d > "$out/logcat.txt"
  adb logcat -d -b crash > "$out/logcat-crash.txt" 2>/dev/null
  # The artifact is not always reachable: put the cause into the job log too.
  echo "--- crash buffer ---"; tail -n 80 "$out/logcat-crash.txt"
  echo "--- app and crash lines ---"
  grep -E "FATAL|Fatal signal|Abort message|backtrace|#[0-9]+ pc |AndroidRuntime|libc|aiverse|AIVERSE|\[(compute|gfx|init|boot)\]" "$out/logcat.txt" | tail -n 150
  exit 1
}

adb wait-for-device || exit 1
adb logcat -c || exit 1
adb install -r "$apk" || fail "adb install failed"
# sys.boot_completed can precede boot/package delivery and the switch
# from the temporary launcher. Do not start NativeActivity inside that transition.
if [[ $(adb shell getprop ro.kernel.qemu | tr -d '\r') == 1 ]]; then
  adb shell am wait-for-broadcast-idle >/dev/null || fail "emulator broadcasts did not settle"
fi
start_activity -c android.intent.category.HOME || fail "launcher not ready"
launch; sleep 20
alive || fail "app died after launch"
shot 1-launch
adb shell input tap 640 360; sleep 2                        # a touch reaches the game
alive || fail "app died after touch"

adb shell input keyevent KEYCODE_HOME; sleep 5             # background: surface destroyed
launch; sleep 8                                             # resume: surface recreated
alive || fail "app died after resume from background"
shot 2-resumed

adb shell input keyevent KEYCODE_BACK; sleep 5             # back finishes the activity
launch; sleep 15                                            # cold start again
alive || fail "app died on relaunch after back"
shot 3-relaunched

adb logcat -d > "$out/logcat.txt"
if grep -E "FATAL EXCEPTION|Fatal signal|Abort message|backtrace:" "$out/logcat.txt" | grep -v "^--"; then
  fail "native crash in logcat"
fi
echo "Android smoke test passed"

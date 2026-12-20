# The touch scroll test does not depend on machine load

Branch `fix/touch-scroll-test-timing`, base `main` at 4f8862a36c. Code commit 29003a7c46.

## Problem

`aiverse_ui_viewport_tests` failed once in the Windows MSVC job of CI run 50245079042 with "FAIL: touch scroll: fling
stops at the end of the list". The PR of that run does not touch UI code, and the test passed in 8 other runs. The
test moves the finger 8 times by 25 px with an 8 ms sleep between the moves. The list then has 380 px left to glide. A
fling travels its release speed divided by 2.6, so the flick needs about 1000 px/s, one move per 25 ms. When the
sleeps take longer on a busy machine, the list correctly stops before its end and the check fails.

## Change

The flick starts 260 px before the end. The finger covers 200 px and 60 px remain for the glide, which needs about 170
px/s.

## Evidence

Windows MSVC Release, local, 3 runs each, with the sleep in the flick changed temporarily. Before: 8 ms passes, 30 ms
fails 3 of 3 with the CI message. After: 8, 30 and 60 ms pass.

## Not run

Other platforms, the Mac quick gate.

## Next step

Review; squash into main.

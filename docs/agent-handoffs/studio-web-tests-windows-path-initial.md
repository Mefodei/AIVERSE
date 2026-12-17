# The Studio interface tests run to the end on Windows

Branch `fix/studio-test-windows-path`, base `main` at e281cf2f4e. Code commit 685fd7ed76.

## Problem

On Windows `npm run test:web` in `apps/studio-web` stops in its first group. The test "every catalogued slot and part
is placed in a built-in window" reads the folder `C:\C:\...\src`, because `URL.pathname` starts with a slash before
the drive letter. The groups after `test:dock` do not run.

## Change

The test uses `fileURLToPath()`.

## Evidence

Windows: `npm run test:web` fails without the change and passes with it, 539 tests in all groups.

## Not run

macOS, Linux, the Mac quick gate.

## Next step

Review; squash into main.

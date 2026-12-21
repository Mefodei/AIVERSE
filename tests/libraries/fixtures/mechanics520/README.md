# Workshop saves from 3c3272df40

The six files contain raw binary `Simulation::serialize()` outputs from the
Workshop action sequence at revision
`3c3272df409baab18add0cabddad1b748dc05a0f`. They contain only example data.
The test queued all 27 commands before stepping. The subsequent commands,
past actions and tick cursor are inside each archive. The new reader must
resume at the saved tick without submitting commands again.

| Tick | Live state |
| --- | --- |
| 8 | The magnet is guiding the runner after the earlier damage, oath, witness and glyph interactions. |
| 13 | Resonance and a shadow hold are active. |
| 31 | The source and double carry two CHRONOS clips. The broken panel and scaled board have not yet been restored. |

Fixed files use the AVS5 simulation format 10. Float files use format 15
with the Float mode tag. Both have native module `project_mechanics` version 1
and the 32 version-1 ECS component and resource schemas that the map activates.
These are the formats written by this example. Other maps may select different
archive layouts. No pre-Workshop format for these eleven mechanics is implied.

## Reproduce

Use the original revision for compilation, rules and map. Keep a copy of
`capture.py` from this folder. From that checkout, with a writable external
`$BUILD_ROOT`, run the following for each numeric mode.

```sh
python3 "$CAPTURE_SCRIPT" "$BUILD_ROOT/capture.cpp"
```

The helper reads the old driver from Git and inserts only a file write at
its existing disk save. Compile the generated source in place of
`tests/libraries/mechanics520_actions_tests.cpp` with that revision's
`aiverse_mechanics520_actions_tests` compile and link inputs. Keep its
includes, native module, GameCore libraries and numeric mode consistent.
Set `$CAPTURE_BINARY` to the external test executable and run in a new
empty directory so existing captures cannot be overwritten.

```sh
project="$PWD/examples/native/mechanics520"
out=$(mktemp -d "$BUILD_ROOT/captures.XXXXXX")
(cd "$out" && "$CAPTURE_BINARY" "$project")
```

Compare the resulting three files byte for byte with the fixtures for the
same mode. Preserve these files when changing the writer. New schema readers
must still load the genuine historical payload or reject it explicitly.

## Limits

Same-mode loads resume through tick 160. The reader checks state hashes and
the test compares every remaining tick to an uninterrupted current run.
Float can import these Fixed saves at ticks 8 and 13. At tick 31 the recorded
CHRONOS clips require the original numeric mode. A Fixed reader rejects all
Float archives. Cross-mode conversion does not check the original numeric
checksum. The test compares the converted match with its Float round trip.
No cross-machine Float determinism is assumed.

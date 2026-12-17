# The execution trace value field no longer trips the fixed-point check

Branch `fix/trace-value-field-name`, base `main` at e281cf2f4e. Code commit 65a5ce3108.

## Problem

`numeric_mode_debt` fails on `main` since d43151bdff: two new uses in engine/markup/MarkupCauses.h and one in
engine/sim/ExecutionTrace.h. They are not fixed-point code. `ExecutionTrace::Value::raw` is an array of inspector
values, but the check counts every `.raw`, and its own text asks to rename such a field.

## Change

The field is called `words`. No baseline change and no behavior change.

## Evidence

`numeric_mode_debt`, `markup_causes` and `markup_causes_game` pass on Linux gcc and clang at 65a5ce3108 in a fork run
(run 49920240328). Without the change `numeric_mode_debt` fails on Linux arm64 gcc in the CI
of #638, which does not touch this code.

## Not run

Windows, macOS, the Metal MARKUP test (it does not use the field), the Mac quick gate, iOS, Android, Web, the full
CTest.

## Next step

Review; squash into main.

# AX–07 sprite deformation

A painted sprite as a metal plate in a 3D scene. `render::makeSpriteDeformation` bends its grid from the same recipe that a game
uses. For this scene the plate also yields backwards by half of that push, so light shows the dent. A click or a touch on the
plate adds a dent, **Hit** does it from the keyboard. Resolution goes from 8 to 1824 triangles. Strength and radius apply to
every dent. The paint is drawn in code. There is no gameplay simulation, collision or saved state.

Build, check and publish: `demos/shared/README.md`.

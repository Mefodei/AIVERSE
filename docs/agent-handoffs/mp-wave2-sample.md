# Place harbour mill example

Implementation f0fcfe2022ca23b4e495e60803a0c6e151df8183 on
`codex/aiv510-wave2-sample`, based on `ed349ad757`.

- `examples/place/prefabs.json` adapts Arena to two replicated mill instances.
  Both request the Run clip with looping, 0.15 s fade and playback speeds
  1.0 and 0.59. The dynamic block was removed.
- `examples/content/network/mill.gltf` is an original faceted coastal mill
  with a stationary tower and rigid child rotor, embedded buffer and
  five-second quaternion rotation track. No external models or textures.
- `examples/content/network/sign.png` is an original 128 × 128 RGBA wheat
  emblem mounted on the tower door as a child sprite of part zero.

Static checks passed for scene references, accessor sizes, alignment,
index bounds, normal lengths and winding on all 3336 triangles, nine
ordered keyframes with unit quaternions and matching loop endpoints,
PNG CRC and decompression, staged whitespace and local path privacy.
No playback or rendered frame verified in this branch. Next integrate the
prefab loader, test both client views on Metal and verify that the rotors
advance at their authored rates while the door emblems remain stationary.

# TRANSMUTE — two interactive experiments

A 9 kg weight and a 1 kg coin exchange mass in an ECS world. The gate lifts while the coin on the plate meets a 5 kg threshold.
Each bead around a body is one kilogram. The other experiment swaps the velocity retention of the floor and the spring (20% and
90%) for 360 ticks and drops a ball from 3 m. The mark on the ruler is the best rebound. Repeat the drop after the exchange
expires, or reset to cancel it early.

`main.cpp` holds the simulation: BodyConfig and installBody of the authoring library, InputFlow for the buttons, a 60 Hz native
Simulation and stepProjectile against a SpatialWorld floor. The gate shows the signal of the plate and has no collider.
`View.cpp` shows that state with the engine's renderer. The plate comparison and dispatch are single-object control operations,
exempt from GPU/SIMD twins.

The logic test is `aiverse_transmute_demo_test` (CTest `transmute_demo`). `aiverse_transmute_native` saves frames of a scripted run:
`aiverse_transmute_native PREFIX 0=1 wait:20 shot:open`. Build, check and publish the page: `demos/shared/README.md`.

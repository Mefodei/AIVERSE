# Software Vulkan and GLES checks for the 5.0 GPU twins

Tested `b1ea4dcc49e327c3f594f60a60f6468332ac5771`. Evidence commit
`5f0f478b5396a11a73ce2006f3362a63d2d1d72c` on codex/a05s-scenes-50.
No device visible to ADB. No phone, camera, microphone, CI or publication.
No engine, test source, tolerance, driver or site edits.

## Reproduction and scope

Read docs/evidence/webgpu-mesa-50-b1ea.json and
docs/evidence/webgpu-mesa-additional-50-b1ea.json with their matching
.log.txt files. Both commands exited 1. The raw failure messages
retain five trailing spaces so the original log digests remain valid.

The first command names the Linux ARM64 image by digest. CHECK_NAME
identified a disposable, offline, one-CPU container with read-only root
and memory-backed build space. Copied the git archive scopes from the
first command into its working directory and verified against Git.
The three archives listed in the log came from GCC 13.5.0 at 7fdbc79d70.
Their compiler sources are unchanged. Only the two native test
executables and their required translation units were built. Both
software drivers were verified loaded. The container was removed after
the second command. Physical GPU behavior remains unknown.

## Results

* Mesa 22.3.6 lavapipe Vulkan passed integer noise, grid, BC and
  map generation. SDF cube max error 3.464101 exceeded 0.000006.
  Disabling the optional SPIR-V optimization reproduced the failure.
* Mesa 22.3.6 llvmpipe GLES passed the neural cases. SHATTER load paths
  failed at n=64, chunk 0. Levels and parents agreed, GPU load 1484720
  versus CPU 2968851. A separate softpipe attempt exited 139.
* In the independent --liqua-5 runs both APIs passed flood masks, D3Q19,
  mesh topology and 12 exact FLIP steps. Both failed the next deterministic
  APIC comparison at tick 1. The fixture prints the same FLIP error label
  for both transfers. See runLiquaFlip in the compute GPU flip fixture.
  Subsequent comparisons did not run.

docs/features/gpu-twins-webgpu.json now records platform failure.
Structural validation passed. Strict validation failed on platforms only.
Next repeat on a newer Mesa and hardware, then isolate the first failing
inputs before attributing these differences to either the driver or
the kernels. Existing Mac and browser results cover separate backends.

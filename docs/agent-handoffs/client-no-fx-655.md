# Optional FX client build, issue 655

The client-only portion of 893ef3999df2f1156eb02a03e16437e06b8038d6
and site update 0786d65015 from codex/webgpu655 are integrated separately
from WebGPU. apps/client/GameClient.cpp returns zero counters when FX is absent.
Apple Clang reproduced the missing particles() accessor with AIVERSE_CLIENT_NO_FX.
Both configurations then passed syntax checks. The new .github/workflows/ci.yml
step compiled the affected translation unit without FX in Emscripten.
The ordinary build passed two Chromium smoke tests in the same job.
https://github.com/chromealex/AIVERSE/actions/runs/50617299653/job/156186868786

The owner allowed existing SpectraFX acceptance items to remain open after
targeted checks and Mac quick. No release or no-FX runtime acceptance is implied.
Next check the main workflow and published bilingual build article.

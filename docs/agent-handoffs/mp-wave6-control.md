# Place client links

d26032c84c85477171124d9de2ef26d4b6a14eb8 — apps/place/StudioSession.cpp attaches a separate SimulatedPort to each secure dial. apps/studio-native/StudioHost.cpp and StudioPlaceGroup.h accept client 1 or 2 and expose both numerical telemetry samples. Link and prediction counters reset on redial. The private control files retain profile selections. Group transport composes with each client transport. GPU-TWIN: exempt — process control and transport I/O.

Python syntax, privacy and git diff --check passed. Next integrate with the prediction API and exercise apps/studio-native/tests/StudioSessionTests.cpp and tests/place/studio_group.py in the combined build.

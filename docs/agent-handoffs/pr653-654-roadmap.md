# Roadmap acceptance after 5.0.0

a5004c699e41b3220cbe3b64d57c17f109839515 on codex/pr653-654-51.
docs/agents/feature-policy.json links 29 manifests to their own planned
acceptanceOf items in docs/devlog/systems.json. The unassigned checks have no
release target. Existing release items, dates, text and manifest outcomes are
unchanged. Generated docs/devlog/live/site.json with tools/site/build.py feed.

Removing just these 29 new items in memory reproduces the previous systems
data exactly. All 29 features remain pending. The policy report has zero errors.
Site check passed (320 entries). tests/site_web_demos.py passed 11 tests with
the optional mobile sky demo skipped. check_feature.py --ready passed for
touch-scroll-test-timing. Three of 26 feature_gate_test.py cases failed because
the registry fixture predates studio_editor_ports and the device_list call.
Next update the test fixture, rerun the suite and continue the combined Mac gate.

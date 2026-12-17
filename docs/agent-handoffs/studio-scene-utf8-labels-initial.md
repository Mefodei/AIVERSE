# UTF-8 Scene labels in Studio 5.0

Owner HTML5 Studio on codex/50-world-processes-planet-perf at 1747cd4b49.
Existing studio-only-editor roadmap remains in progress under the integration owner.
No other agent owns the native Scene labels. StudioHost action permissions belong to Studio.
Plan to reuse StudioCaptionFont for extension and World Processes OverlayShape labels,
bound displayed Unicode code points to 64 and include text in frame invalidation.
Check Cyrillic, mixed UTF-8, boundary cases, ASCII, and actual Metal readback where available.
No simulation, input, editor mutation or serialization changes. Tests pending.

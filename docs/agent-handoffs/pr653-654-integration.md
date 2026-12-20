# Integration review for PR 653 and PR 654

Branch codex/pr653-654-51, tested df3a8c4f9bfeb68304d5f9f4af088d7575d1f537.
[Recorded repeat](../evidence/pr653-654-acceptance-df3a8c4f.json) covers the
updated site pages, feature gate, MCP registry, catalog, native mocap,
Metal and both 325-frame hand replays. Site validation passed for 320 entries.
See [platform review](pr653-654-platforms.md) for the owner's two explicit
pre-release checks. The MIMIC roadmap remains in progress until both pass.
The touch timing and worker recovery roadmap entries are complete.

Next verify the final combined Mac quick, squash the integration branch,
check the Site workflow and confirm the public Russian and English articles.

## Final Mac quick

Base b0723e838a0060c29691a10ad2c9c2a37d8172ea. Candidate
b1d59e6bfe40b46b35e2dcb2954add298f8ac78b passed the complete Mac quick
using the command in pr653-654-mac-quick.md. CTest took 1327.33 seconds.
1037 passed, zero failed and the same seven skipped (video_clip_ops,
museum_range_assets, material_technique_frame, model_triplanar_frame,
prisma_compositor_metal, quake3_bsp_frame and lens_metal_frame).
The hand MCP test passed in 19.29 seconds, native_project_build in 6.28,
online_backend in 55.68 and the serial Metal shadow test in 81.88.
All six manifests validated structurally. The only remaining strict readiness
dimension is video-mocap platforms, deferred by the owner as detailed above.
Only this Markdown result was added after the run. Both PR heads and the base
were unchanged on GitHub. Verify the public deployment after pushing main.

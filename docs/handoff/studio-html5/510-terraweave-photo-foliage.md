# Terrain → Vegetation → Plant from photo

Branch `feature/aiv510_photo_foliage`, commit `d24247db51d92ad394abea6b18ed4eae3fa3ce92`.
The existing Terrain panel owns the cutout preview, single-bloom split, tilt and
texture settings. Uses StudioField, StudioInput, StudioSelect and StudioButton,
existing tokens and the typed studio.op bridge. Refresh the image list after adding
files to Assets. Choose an existing pack for cross-project use. Weights occupy the
existing scatter type slots. No new physical bindings or browser project writes.

[Native, MCP, WebKit and web suite results](../../agent-handoffs/terraweave-photo-studio-510.md)
include exact paths and limits. Next check the native Metal preview and full desktop
integration. No claim of WKWebView or cross-platform acceptance at this checkpoint.

Follow-up `2e3540c8a91ffbf7971610ba3b98baca7677ab7f` corrected bloom material coverage.
[Metal scene results](../../agent-handoffs/terraweave-photo-studio-510.md#metal-verification-and-correction)
cover 35 instances. The WebKit form check and native session test are separate.

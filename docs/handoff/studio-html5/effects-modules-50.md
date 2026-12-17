# Studio Effects · module controls

Branch `codex/a05s-scenes-50`, base `1747cd4b49`, release item `studio-effects-modules-50`. Close the legacy FxModulesUi.h gaps in the current Effects window for noise, collision planes, trigger volumes, child effects, flipbook animation, lights and trails. Keep the existing native validation, expectedSource conflict check and preview. Verify syntax, JSONC preservation, controls and responsive layout before reporting parity. Shared release roadmap and manifests belong to the integration branch.

## Implementation · 6fe475e3218aab29ed0a01aa51af3751136315ee

- `apps/studio-web/src/panels/EffectEmitters.tsx` mounts `EffectModules.tsx` for the selected emitter. All seven groups use the same busy state, shared UI and normal form editing. No device mappings, camera actions, new bridge methods, global styles, gameplay systems or simulators.
- `EffectRangeEditor.tsx` exports the existing CurveKeys and translates range widgets. `EffectLifetimeColor.tsx` translates shared gradient controls. Reuse EffectVector, EffectNumber, EffectRangeValue, Gradient and ColorFields. Locale changes use the current Studio setting.
- `effectModuleEdit.ts` targets JSONC nodes, retains neighbouring comments and batches related edits into one draft. For legacy collision=true the first field edit creates an object. Clearing inherited color handles both inheritColor and the inherit array. Unknown siblings, including scene collision data, are left in the original document. Removing a module explicitly removes its authored settings.
- `apps/studio-web/tests/effectModules.test.mjs` exercises CRLF, comments, trailing commas, list and property removal, malformed drafts, mixed inheritance and legacy collision. `docs/features/studio-effects-modules-50.json` tracks this work independently.

### Use and replay

Open Effects, choose an effect file rather than the bindings file and select an emitter. A minimal starting point is

```jsonc
// preserve
{"emitters":[{"burst":5,"collision":true, // neighbor
 "texture":"builtin:soft",},]}
```

Add Noise with three octaves, scale 3.5 and a remap key. Set bounce to 0.8 and add a plane. Add a trigger with Enter → Sub-emitters, add a second sphere, then remove it. One volume must remain. Add a child on trigger with duration inheritance. Choose an 8 × 4 flipbook, fixed row 3, flip U 0.25 and one sprite. Add a light with radius curve and intensity 1.5. Select ribbon mode with three ribbons and add a width key and a gradient stop. Save and reload. The same file continues to support source editing and native warnings for missing referenced effects. The native JSON loader accepts // comments and trailing commas. A draft containing a block comment is preserved by the component but rejected by the current loader.

### Checks and limits

- Recorded `docs/evidence/studio-effects-modules-50-mac.json` and matching log. Mac Node 22, isolated offline dependencies, npm run typecheck, npm run build (existing chunk size warning), npm run test:web discovered 545, passed 540 and skipped five Collab interoperability cases because AIVERSE_COLLAB_WEB_HOST was unset. Five focused tests via `node --experimental-strip-types --test tests/effectModules.test.mjs`. Eight design checks via `python3 tools/studio/test_design_system.py`. Initial isolated runs lacked type-blocks.json, the branding mark and native Human Creator facade files read by other suites. Copying their repository-relative paths into the isolated checkout resolved those failures.
- Chrome loaded EffectsPanel and the Studio CSS via the development server. A local QA adapter forwarded only fx_list, fx_get and fx_set from studio.op to a copied native aiversemcp executable on a disposable Skirmish project. No editor connection, port 0. The Mac binary SHA-256 is `41b5ae2d356adbcae6e514a29762a40decd3c04b3c74fb798cbfc9a46df08c47` from an earlier Studio package. No changes in FxOps.cpp or FxEffect.cpp between 7fdbc79d70 and this base. Actual loader validation, successful byte-identical file and fx_get readback, rejected 100 ribbons (limit 16), source conflict, preserved draft and external content passed. Initial fixture with a block comment exposed the existing loader restriction. Final test used the native line-comment dialect shown above. The reported error on conflict is the expected negative test. Registry audit passed for the three operations with tools/mcp/audit_registry.py and this manifest.
- Checked English and Russian panels with no horizontal panel overflow or document scrolling at widths 320, 440 and 900. Screenshots `docs/evidence/studio-effects-modules-50-noise.png` and `docs/evidence/studio-effects-modules-50-trail.png` show actual 440 px panel content. The recorded browser script and test project were temporary fixtures. This did not exercise the native application bridge, packaged WKWebView, WebView2, GTK or render a GPU frame. No publication or CI. Next verify in the integrated packaged Studio, perform the merged Mac gate and publish through the release integrator.

## Mac desktop follow-up · 7fca69891e8d2653f85d61ed83fdc91f4b5a6d0b

Retested the six files from 6fe475e3218aab29ed0a01aa51af3751136315ee, unchanged at the first verification commit above. Receipt `docs/evidence/studio-effects-modules-50-wk.json`. Both this receipt and its log retain the exact SHA and checksums. The production web build ran inside a separate copy of the Studio package. All eight bundled web assets matched the production build. The isolated index added only a test automation script tag. No adapter or mock replaced the native bridge. The earlier Mac executable had SHA-256 `68b324aeae57226e5e1c726154057e3339bd2dd829231e5d00bae810eca6aac8`. No local installation was altered.

Actual Studio WKWebView opened Effects in a temporary Skirmish project. The test edited the seven forms, saved, reloaded and compared the full text. It rejected 100 ribbons, detected a subsequent external disk modification and preserved both the unsaved draft and the new disk version. An independent JSONC read verified octaves 3, one collision plane, trigger inside kill and one volume, sparks, frames [4,1], intensity 3, ribbon count 4, original burst 5 and all three comments. The test host was stopped after verification.

The release integrator supplied a separate collab_web_host executable from 0a52274acc. With AIVERSE_COLLAB_WEB_HOST set, npm run test:web passed 545/545, zero skips or failures. The previous five skipped cases have therefore been exercised. Pending Windows and Linux platform acceptance, merged-tree Mac gate and publishing remain with integration. The native executable itself was not rebuilt on this branch.

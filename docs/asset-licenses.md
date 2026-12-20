# Asset and model rights in Studio

Select **Build → Asset licences → Check declarations** to check the open project's
`asset-licenses.json`. The MCP operation `asset_license_check` returns the same
count, metadata issues (up to 50) and block decision. Studio checks metadata only.
A Release build through `aiversebuild` also reads the registered files and verifies
their SHA-256 digests. Debug builds skip the audit. Keep the ledger under version
control. Loose and packed project copies exclude it. Include any required public
credits and notices separately.

```json
{
  "schema": 1,
  "enforce": true,
  "assets": [{
    "path": "models/vase.glb",
    "author": "Example Studio",
    "source": "artwork-421",
    "license": "owned",
    "commercial": "approved",
    "evidence": "review-421",
    "sha256": "<64 lowercase hexadecimal digits>"
  }]
}
```

Use project-relative paths and public metadata or opaque evidence references.
For each neural model attach a `model` object to its asset with `id`, `source`,
`author`, `license`, `commercial` and `evidence`. Use `pending` until reviewed.
The author is responsible for documenting any third-party components and terms.
The checker validates declarations and file identity. It cannot authenticate grants
or infer rights from licence names.

* Projects without a ledger retain their existing behaviour. Only declared assets
  are checked. Strict mode additionally requires coverage of the flat
  `models/flito` export directory.
* With `enforce` omitted or false, issues are warnings unless an asset or model
  explicitly declares `commercial` as `denied`. Unreadable ledgers, symlinked
  ledgers and invalid enforcement flags block Release. Keep ledgers below 4 MiB.
* With `enforce` true, any issue blocks Release. This includes missing or changed
  files, links, incomplete metadata and unapproved rights.

## Externally authorized FLiTo exports

Apple's [model terms](https://github.com/apple-aiml-research/ml-flito/blob/main/LICENSE_MODEL)
restrict model use to research and exclude product development. The
[upstream demo](https://github.com/apple-aiml-research/ml-flito) also documents
separate terms for background removal. This importer does not run inference,
download models or supply rights. Use it only with independently authorized
exports after review of input, model, preprocessing and output permissions.

With Python 3.11+ and no concurrent project edits or builds, supply an original
image for provenance, a self-contained GLB mesh or Gaussian PLY/SPZ export,
and references to the actual approvals.

```sh
python3 tools/models/flito_import.py --project "$PROJECT" --name vase \
  --image "$IMAGE" --export "$EXPORT" --author "$AUTHOR" --source "$SOURCE_ID" \
  --license "$ASSET_LICENSE" --evidence "$ART_REVIEW" --grant "$MODEL_GRANT" \
  --approve-commercial
```

For PLY or SPZ put the trusted engine executable `splatconv` on PATH
or supply `--splatconv "$BUILD_ROOT/splatconv"`. The importer decodes the
staged scan with Studio's native reader. Empty scans, dropped points or a
failed decode stop registration. The temporary ASPL is discarded. GLB imports
check the embedded mesh references and buffer bounds without a scan tool.

The importer copies the original export under `models/flito`, records
image and export digests, and adds a model declaration with `separate-grant`.
An existing ledger keeps its policy. A new one uses strict mode. Refresh the
project and open the GLB with the model viewer, or use `splat_list` and
`splat_info` to validate a Gaussian scan. The engine's decoders determine final
compatibility. Verify the asset visually before committing it and the ledger.

GPU-TWIN: exempt — project metadata and file I/O.
SIMD: exempt — validation and incremental I/O through the existing digest owner.

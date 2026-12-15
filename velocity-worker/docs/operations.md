# Operations

## Capability reporting rule

An operation exists in this project only when it is **implemented and tested**. Declared-but-unimplemented operations appear in `capabilities` output with `implemented = no` and cause jobs to fail with `NOT_IMPLEMENTED`. There are no silent fallbacks and no simulated success for transforms.

Inspect the live table with:

```sh
./build/velocity-worker capabilities
./build/velocity-worker capabilities --platform ps5
```

## `inspect` (implemented)

**Purpose:** extract safely verifiable metadata from untrusted save inputs without save mutation.

**Adapters:** `sim` and `ps5`. The host CLI inspects host files. The payload inspects files it can already read.

**What it does:**

- Validates each input path (regular file or directory; no `..` traversal; no symlink roots; size guard).
- Stages a workspace copy, then inspects the copy.
- Computes SHA-256 for each regular file and records byte size.
- Classifies each file as SFO, ZIP, gzip, PS4 image, PS5 image, or unknown.
- Parses SFO safely, including UTF-8, UTF-8 special, and uint32 entries.
- For PS5/PS4 image headers, scans a bounded prefix for an embedded SFO and never claims the image was mounted.
- Lists ZIP member names from the central directory and flags unsafe paths. Members are not extracted.
- Walks directories recursively with bounded depth (8), bounded file count (256), skips symlinks, and records relative paths.
- Writes `<workspace>/inspect-report.json` and registers it as the `inspect-report` output artifact.
- Adds a diagnostic: host-side inspection completed, or payload inspection of readable files completed. Neither diagnostic claims a verified console load.

**What it does NOT do:**

- Inspect does not rewrite SFO fields or create save images.
- No PFS/chives rebuild.
- No claim that a file is a valid or playable PS4/PS5 save. Detection is heuristic and bounded.

**Report shape** (`report_type = "velocity.inspect.v2"`):

```json
{
  "report_type": "velocity.inspect.v2",
  "host_side_inspection": true,
  "console_processing_performed": false,
  "playable_claim": false,
  "container_kind": "sfo",
  "platform_hint": "unknown",
  "sfo_detected": true,
  "title_hint": "Test Game",
  "files": [],
  "sfo": {},
  "sfo_entries": [],
  "zip_members": [],
  "warnings": []
}
```

`title_hint` and `title_id_hint` are present only when those SFO keys were actually parsed. Image classification uses the first header byte (`0x01` PS4, `0x02` PS5) plus a minimum size. That is a hint, not a playability claim.

## `validate` (implemented)

**Purpose:** run integrity checks and write `validate-report.json`.

**What it checks:**

- Input presence, symlink rejection, size limits, and checksums.
- SFO parse success for SFO files.
- ZIP structure and member path safety.
- Directory walks, including `PARAM.SFO` when present.
- Encrypted images are recognized as containers. Host validate does not decrypt them, so `contents_verified` stays false.

A validate job can complete with `"valid": false`. That is an integrity result, not a transform. The worker still never claims playability.

## `decrypt`

**Host:** implemented for already-open save trees and SFO files. The worker copies the staged tree to the output. Encrypted images fail closed with `NOT_IMPLEMENTED` because the host has no console mount.

**Console worker / PPSA:** implemented. For a PS5 `sdimg`, the payload recovers the save key from the image, mounts it, copies the files out, and restores the real `param.sfo` from the PS5 header blob. A failed open returns the worker message. A failed `sceFsMountSaveData` call includes the mount return code. The in-image `sce_sys/param.sfo` is not treated as the real metadata. Decrypt also keeps the original image and writes geometry next to the tree: block size, block count, `fs_ext`, and image size. Already-open trees are copied. Hardware success is not claimed. `playable_claim` stays false.

## `encrypt`

**Host:** not implemented. Jobs fail with `NOT_IMPLEMENTED`.

**Console worker / PPSA:** implemented. A PS5 encrypt job takes the open tree, the original image, and the saved geometry. If `fs_ext` is present, it rebuilds from the original image and writes the new files into it. The output keeps the original image size. Optional `account_id` must be 16 hex characters and is written into the real PS5 param metadata, then read back from the image. Missing geometry or a missing original image is an error. A freshly sized image is not created. A zero key is never the default for a PS5 rebuild. PS4 encrypt still creates an image from the tree with the `.bin` key.

Done on the payload path means a job can take the decrypted SARC0006 tree plus its original image and geometry, write account ID `019c2adb75a6f988`, and produce an `8388608`-byte `sdimg`. That path is compiled into velocity-engine. The 2026-12-14 console run on build `20261214-234410` stopped earlier: PS5 sealed-key unwrap returned a zero key, so encrypt did not rebuild an image. Hardware success is not claimed.

## `resign`

**Host and console:** implemented for decrypted save trees. Requires option `account_id`. The worker copies the tree and patches `ACCOUNT_ID` in `PARAM.SFO` in place. An 8-byte account field stores the 16-hex id as little-endian bytes. A UTF-8 account field stores the hex text when it fits. The tree and a transform report are written after that.

On the console worker, an encrypted image can be mounted first. `output_image=true` writes a new image after the rewrite.

## `reregion`

**Host and console:** implemented for decrypted save trees. Requires option `title_id`. The worker copies the tree, patches `TITLE_ID` in `PARAM.SFO`, and optionally copies `keystone_path` to `sce_sys/keystone`.

The same console image rules as resign apply. Playability is not claimed.

## Simulation

The simulation adapter still implements only `inspect` and `validate`. Transform names remain `implemented = no` there so a simulated job cannot pretend a resign or decrypt happened.

## Adding a new operation

1. Add a bounded handler in `src/ops/` with a header under `include/velocity/`.
2. Add tests under `tests/` with untrusted/invalid inputs.
3. Declare the operation in each adapter's `v_op_spec` table with an honest `implemented` value.
4. Implement adapter `supports` / `validate_job` / `execute` branches.
5. Update `docs/job-contract.md` and this document.
6. Never flip `implemented` to yes merely because an interface exists.

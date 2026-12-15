# Velocity Worker — Internal Job Contract (v1)

## Purpose

This is a **versioned internal job contract** between the Velocity platform (or a local caller) and Velocity Worker. It is intentionally workspace-agnostic:

- The worker does **not** know about user accounts, billing, web sessions, or object-storage APIs.
- The caller owns authorization, persistence, and user-facing presentation.
- The worker receives a job, executes it through a platform adapter, and returns a structured result.

The contract is JSON on the wire and a C struct internally (`v_job` in `include/velocity/job.h`). Conversion lives in `src/core/job_io.c`.

## Contract version

Current: **`1.0.0`** (`VELOCITY_JOB_CONTRACT_VERSION`).

A job with any other `contract_version` is rejected with `INVALID_JOB`. The caller must translate between contract versions; the worker supports one version at a time.

## Lifecycle

```
queued → validating → running → completed
                  ↘            ↘ failed
                   ↘            ↘ cancelled
```

Rules enforced by `v_runner_run`:

1. A job must start in `queued`.
2. `queued → validating → running → completed|failed|cancelled` is the only success path.
3. `validating → failed|cancelled` is allowed (e.g. validation rejection or pre-execution cancellation).
4. `running → failed|cancelled` is allowed.
5. Terminal states (`completed`, `failed`, `cancelled`) cannot transition further.
6. Timestamps (`created_at_utc`, `started_at_utc`, `finished_at_utc`) are UTC ISO-8601 seconds.
7. Progress entries are appended (bounded to 32) with state, percent (`0–100`, or `UINT32_MAX` for unknown), message, and timestamp.

`v_runner_validate_only` performs adapter validation **without** executing the job or creating workspaces. It does not mutate lifecycle state beyond adding a diagnostic.

## Request fields

| Field | Type | Required | Description |
|---|---|---:|---|
| `job_id` | string | no | Caller-supplied ID. Generated (`vw-<epoch>-<counter>`) when absent. Must be safe for filesystem use in this milestone. |
| `contract_version` | string | no | Defaults to current version when absent. |
| `platform` | string | yes | Adapter key, e.g. `sim`, `ps5`. Future: `ps4`. |
| `operation` | string | yes | Operation name, e.g. `inspect`, `validate`, `decrypt`, `resign`, or `reregion`. Must be implemented by the selected adapter or the job fails explicitly. |
| `inputs` | array | yes | At least one input artifact. |
| `options` | object | no | String/number/bool options, flattened to key/value strings internally. |
| `timeout_seconds` | number | no | 1–86399. Defaults to `VELOCITY_TIMEOUT_SECONDS` or 120. |

### Input artifact

| Field | Type | Required | Description |
|---|---|---:|---|
| `id` | string | no | Caller reference; defaults to `input`. |
| `uri` | string | no | Opaque URI. Informational only in this milestone. |
| `local_path` | string | yes | Host path to a regular file or directory. Path traversal (`..`) is rejected. |
| `media_type` | string | no | Hint; defaults to `application/octet-stream`. |

Example request (`examples/job-sim.json`):

```json
{
  "platform": "sim",
  "operation": "inspect",
  "inputs": [
    {
      "id": "save-1",
      "local_path": "/absolute/path/to/save/PARAM.SFO",
      "media_type": "application/x-playstation-sfo"
    }
  ],
  "options": { "detail": "basic" }
}
```

## Result fields

The result is the full job object serialized by `v_job_to_json`:

| Field | Type | Description |
|---|---|---|
| `job_id` | string | Effective job ID. |
| `contract_version` | string | Effective contract version. |
| `platform`, `operation` | string | Echoed from request. |
| `state` | string | Final lifecycle state. |
| `cancel_requested` | bool | Whether cancellation was requested. |
| `timeout_seconds` | number | Effective timeout. |
| `created_at_utc`, `started_at_utc`, `finished_at_utc` | string\|null | UTC timestamps. |
| `inputs` | array | Inputs with computed `size_bytes` and `sha256`. |
| `outputs` | array | Output artifacts with IDs, paths, media types, sizes, checksums. |
| `progress` | array | Lifecycle progress entries. |
| `diagnostics` | array | Human-readable, non-secret diagnostics. |
| `error` | object | `{code, message, detail}`. `code = "OK"` on success. |

Error codes: `INVALID_ARGUMENT`, `INVALID_JOB`, `UNSUPPORTED_PLATFORM`, `UNSUPPORTED_OPERATION`, `NOT_IMPLEMENTED`, `IO_ERROR`, `NOT_FOUND`, `PERMISSION_DENIED`, `VALIDATION_FAILED`, `CHECKSUM_MISMATCH`, `TIMEOUT`, `CANCELLED`, `INTERNAL_ERROR`.

## Output artifacts

On success, temporary workspace contents are promoted into `<output_dir>/<job_id>/` and the temporary workspace is removed. Each output is registered with:

- `id`, `uri` (`file://…`), `local_path`, `media_type`, `role = output`, `read_only = true`
- computed `size_bytes` and `sha256`

For `inspect`, outputs are:

1. `inspect-report` — `application/json`, report type `velocity.inspect.v2`.
2. `simulation-notice` — present only for the simulation adapter, `text/plain`, explicitly states that no real console processing occurred.

For `validate`, outputs are:

1. `validate-report` — `application/json`, report type `velocity.validate.v1`.
2. `simulation-notice` — present only for the simulation adapter.

For `decrypt`, `resign`, and `reregion`, outputs are:

1. `save-tree`: staged decrypted or rewritten save files.
2. `transform-report`: `application/json`, report type `velocity.transform.v1`.
3. `save-image`: present only when a console worker created an image.

Transform options:

| Option | Used by | Meaning |
|---|---|---|
| `account_id` | `resign`, optional `encrypt` | New `ACCOUNT_ID` value. Encrypt requires 16 hex characters when this option is set. An 8-byte `ACCOUNT_ID` field stores that id as little-endian bytes. A UTF-8 field stores the hex text when it fits. A 16-character hex string does not fit an 8-byte field as text. |
| `title_id` | `reregion` | New `TITLE_ID` value that must fit the existing SFO field. |
| `keystone_path` | `reregion` | Optional regular file copied to `sce_sys/keystone`. |
| `key` | console image jobs | Optional 64-character hex save key. PS5 decrypt recovers the key from the image on the console. PS5 encrypt uses `PS5KEY` or the sealed key in the original image. A zero key is not the PS5 rebuild default. |
| `key_path` | console image jobs | Optional path to a PS4 `.bin` companion. PS4 images fail closed when no companion is present. |
| `output_image` | `resign`, `reregion` | `true` asks the console worker to write a new image after rewrite. |
| `image_format` | console image jobs | `ps5` by default, or `ps4`. |

## Security posture of the contract

- Unknown JSON fields are ignored; missing required fields are rejected.
- JSON parsing is bounded (depth 16, 64 array items, 64 object keys, 64 KiB strings).
- Artifacts are never modified in place. The runner copies inputs into the job workspace and inspects the copies.
- `..` in `local_path`, symlink input roots, and non-alphanumeric job IDs are rejected.
- Duplicate job IDs are rejected if a workspace or output directory already exists.
- CLI `run` executes under a supervisor process that enforces `timeout_seconds`.
- Secrets are never accepted as contract fields and are never logged.

## Non-goals for v1

- No user identity, tenancy, or auth in the contract.
- No billing/quota fields.
- No remote artifact fetching (object storage URIs are informational only).
- No streaming/progress callbacks; progress is recorded in the result.
- No cancellation channel; `cancel_requested` is checked between phases only.

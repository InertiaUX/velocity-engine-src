# Security and Integrity

## Threat model (host inspect/validate)

Inputs are untrusted. This includes job JSON, file paths, save files, directory trees, SFO bytes, and option values. The worker runs on a host during development and must not be tricked into:

- reading/writing outside its intended workspace,
- modifying original inputs,
- reporting false success,
- leaking secrets through logs/results,
- exhausting memory/disk through hostile inputs.

## Implemented controls

### Never modify originals

- Inspect, validate, and checksum paths only read inputs. The runner copies inputs into the job workspace first.
- All generated files are written inside the per-job workspace, which is isolated from input directories.
- On success, outputs are promoted to `<output_dir>/<job_id>`; on failure the workspace is deleted.

### Path and job-ID validation

- `v_path_is_safe_relative` rejects absolute paths, `..` components, and backslashes.
- Input `local_path` is checked for `..` before use.
- Input roots are checked with `lstat`. Symlink inputs are rejected.
- Workspace names use only alphanumerics, `-`, and `_`, with length limits.
- Nested symlinks encountered during directory inspection or staging are skipped and produce a warning.
- ZIP member names with `..`, absolute paths, or backslashes fail validation.

### Size and complexity bounds

- JSON parser: depth 16, 64 array items, 64 object keys, 64 KiB strings.
- SFO parser: max 64 entries, value length bounded to 256 bytes, all offsets/lengths bounds-checked against the input buffer.
- Inspect: max 8 directory levels, 256 files, per-file size guard (`VELOCITY_MAX_INPUT_BYTES`).
- Artifact lists, options, progress entries, diagnostics, and log fields have fixed caps.

### Integrity

- SHA-256 computed for every regular input file and every output artifact.
- Sizes and checksums are recorded in the result JSON and inspection report.
- Files that exceed the configured size guard are not hashed; a warning is emitted instead of silently reporting success on the checksum.
- Checksums are informational integrity evidence in this host build; the API/storage layer owns longer-term retention and verification policy.

### Explicit errors, no false success

- Unsupported platform → `UNSUPPORTED_PLATFORM`.
- Unsupported/unimplemented operation → `NOT_IMPLEMENTED` (never a simulated success).
- Invalid job/state/contract → `INVALID_JOB`.
- Validation failures → `VALIDATION_FAILED`; I/O problems → `IO_ERROR`.
- A job reaches `completed` only after the adapter returns success; the runner then verifies output promotion before finalizing.

### Secrets and logging

- The job contract has no secret-bearing fields in v1.
- Logs contain timestamps, component, event, job ID, and bounded messages. Structured logs escape string values.
- Diagnostic messages are non-secret and must not include file contents or sensitive paths beyond what the caller already supplied.
- Callers must not place secrets in `options`; options are echoed in result JSON.

### Cancellation and timeouts

- `timeout_seconds` is carried in the contract with validation bounds.
- CLI `run` forks a supervisor child and kills it if the timeout elapses, returning `TIMEOUT`.
- `cancel_requested` is checked between lifecycle phases and during inspect/validate.
- Cancellation produces `CANCELLED` (or a fail transition with an explicit cancelled error), not a partial success.

## Simulation safety

The simulation adapter is explicit and non-deceptive:

- `simulation = 1`, `kind = "simulation"`.
- Requires `VELOCITY_ALLOW_SIMULATION` to be enabled.
- Accepts only `platform = "sim"` and the `inspect` and `validate` operations.
- Emits `simulation-notice.txt` with "NO real PS4 or PS5 save processing occurred".
- Adds a diagnostic with the same clear statement.
- Transform operations are rejected even in simulation.

## Known limitations / future work

No OS-level sandbox (seccomp, containers, chroot) is applied yet. The host process relies on bounded parsers, path checks, workspace copies, and the CLI timeout supervisor. Production deployment should run the worker in a restricted runtime with minimal filesystem access and no network credentials.

Library callers of `v_runner_run` still execute in-process. CLI `run` uses `v_runner_run_supervised`, which enforces `timeout_seconds` by killing the child. Blocking I/O inside a library call can still exceed the timeout unless the caller uses the supervisor.

The PS5 payload also calls `v_runner_run` in-process. It does not use the host fork supervisor. Job timeout is currently advisory on that path.

Transform jobs still stage copies and never rewrite the original input path. Resign and reregion patch SFO fields only when the new value fits the existing field. Host encrypted-image decrypt and host encrypt fail closed. The HTTP worker binds to localhost on the host by default. Console worker bind is all interfaces on port 8090, so set `VELOCITY_WORKER_TOKEN` on a reachable console. Hardware transform success is not claimed.

No secrets/KMS integration, audit log export, or multi-tenant isolation exists in the worker; those belong to the Velocity API/platform layer.

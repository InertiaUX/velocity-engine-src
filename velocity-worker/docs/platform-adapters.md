# Platform Adapters

## Design rule

The shared core is platform-neutral. Every platform-specific behavior must sit behind a `v_adapter`. An adapter's existence is **not** a support claim: each operation carries an explicit `implemented` flag, and unsupported operations return `NOT_IMPLEMENTED` rather than silently succeeding.

## Interface

From `include/velocity/adapter.h`:

| Member | Purpose |
|---|---|
| `name` | Registry key used by `job.platform` (e.g. `ps5`, `sim`). |
| `kind` | `platform` or `simulation`. |
| `simulation` | 1 only for host-side simulation adapters. |
| `probe` | Reports environment/capability status without executing a job. |
| `list_ops` | Returns operation specs with `implemented` flags. |
| `supports` | True only when the named operation is actually implemented. |
| `validate_job` | Platform-specific preflight (config-aware). |
| `execute` | Runs a previously validated job with the runner's config. |

## PS5 adapter (`src/adapters/ps5_adapter.c`)

**Status: host inspect/validate plus tree decrypt, resign, and reregion. The console worker also compiles encrypt and save-image mount. Console load is not hardware-verified.**

Declared operations on the host:

| Operation | Implemented | Behavior |
|---|---:|---|
| `inspect` | yes | Read-only metadata inspection of staged inputs. Never claims playability or verified console load. |
| `validate` | yes | Integrity checks of staged inputs. Never claims playability or verified console load. |
| `decrypt` | yes | Copies already-open save trees. Encrypted images need the console worker. |
| `encrypt` | no | Rejected with `NOT_IMPLEMENTED` on the host. Payload encrypt rebuilds a PS5 image from the original image and saved geometry. |
| `resign` | yes | Rewrites `ACCOUNT_ID` on a decrypted save tree. |
| `reregion` | yes | Rewrites `TITLE_ID` on a decrypted save tree. |

Payload and PPSA builds mark decrypt, encrypt, resign, and reregion implemented. Those builds call the SDK save filesystem exports for image mount and create. A successful ELF build is still not a recorded console run.

Additional rules:

- Requires `platform == "ps5"`.
- Uses runner config limits (`max_input_bytes`) for input validation.
- Host `probe` checks `PS5_PAYLOAD_SDK/bin/prospero-clang` and whether `velocity-engine.elf` is present.
- If the toolchain is missing, host probe returns `NOT_IMPLEMENTED` with an explicit limitation message.
- If the toolchain is present, host probe can succeed while still stating that console load is not verified.
- Payload probe reports the payload runtime and that hardware validation has not been recorded.
- Every successful host job adds a diagnostic: host-side processing only.

### Documented PS5 external dependencies

- **PS5 SDK / payload toolchain**: external `ps5-payload-dev/sdk` with `prospero-clang`. Probe can detect this. An ELF build is not a console run.
- **Payload execution environment**: a payload loader that is already running. This project can build an ELF to load. It does not install or start that loader.
- **Home-screen title**: `PPSA11011` is a development package. Install and launch are not hardware-verified.
- **Firmware/keyset compatibility**: save mount/crypto behavior varies by firmware and keyset. No compatibility matrix is verified.
- **Filesystem save APIs**: payload and PPSA builds call the public SDK exports. Host builds stub those calls and fail closed for image encrypt/decrypt.
- **Legal/permission review**: no upstream code is imported. SDK files stay outside this repo. See `docs/decisions/002-ps5-payload-sdk.md`.

`VELOCITY_PS5_BUILD=ON` with the SDK toolchain produces `velocity-engine.elf`, the PPSA package, and the installer ELF. Those are build artifacts, not a recorded hardware success.

## Simulation adapter (`src/adapters/sim_adapter.c`)

**Status: implemented for host-side testing.**

- `name = "sim"`, `kind = "simulation"`, `simulation = 1`.
- Requires `platform == "sim"`.
- Requires `VELOCITY_ALLOW_SIMULATION != 0` (config).
- Implements `inspect` and `validate`. Transform operations remain unimplemented.
- Runs the same real host-side file inspection/validation as the PS5 adapter, but labels results as simulated at the job boundary.
- Writes a `simulation-notice` output artifact containing: "NO real PS4 or PS5 save processing occurred."
- Optional `delay_ms` (capped at 15000) exists so timeout tests can stall a simulation job.
- `probe` includes the word `SIMULATION` in its details.

This adapter exists so the shared worker can be executed and tested without a PS5 console or SDK, while making false success claims impossible.

## Future PS4 adapter

Not implemented. The intended shape:

- `name = "ps4"`, `kind = "platform"`, `simulation = 0`.
- Separate module and registration in callers.
- Its own operation table, dependencies, and research gates.
- No changes to the shared core or to the PS5 adapter.

PS4-specific assumptions (sealed keys, PS4 save formats, PS4 payload environments) must remain inside that adapter.

# velocity-engine

The downloadable PS5 worker payload is **velocity-engine**. Users download `velocity-engine.elf` and send that file to the console. This tree also keeps the host CLI and tests. The public website does not run jobs.

> **Current status:** host inspect/validate plus tree decrypt, resign, and reregion. velocity-engine and the home-screen `PPSA11011` package can be built with the external public SDK toolchain. The console worker can mount save images and encrypt when those console APIs work on hardware. Console load and home-screen launch are not hardware-verified. Nothing here depends on imported upstream code.

## What Velocity Worker is

Velocity Worker is the isolated processing engine for save inspection and transforms. The product caller is the local manager dashboard. The public website does not run jobs.

- The caller (manager, CLI, or later API broker) owns persistence and user-facing UX. There are no user accounts.
- The worker accepts a versioned job contract, executes it through a platform adapter, and returns a structured result.
- Platform-specific logic lives in adapters. The shared core has no PS4/PS5 implementation details.

## Current implementation status

| Area | Status |
|---|---|
| Shared core (job lifecycle, config, errors, logging, artifacts, checksums, workspaces, registry, runner, HTTP worker) | Implemented |
| Job contract v1 JSON I/O | Implemented |
| Simulation adapter (`sim`) | Implemented for host-side inspect and validate |
| PS5 adapter boundary | Inspect, validate, tree decrypt, resign, and reregion implemented on host; encrypt and image mount need the console worker |
| PS4 adapter | Not implemented; architecture reserves a separate adapter |
| `inspect` | Implemented, read-only (classification, hashes, SFO, ZIP member names) |
| `validate` | Implemented, integrity checks |
| `decrypt` | Host: already-open trees. Console worker: recover the PS5 key, mount, copy files, restore real `param.sfo`, keep the original image and geometry |
| `encrypt` | Console worker only. PS5 rebuilds from the original image and geometry and keeps the original size |
| `resign` / `reregion` | Implemented on decrypted trees; console worker can mount images first |
| Host CLI | Implemented for local jobs and `worker` |
| PS5 payload ELF | Builds with external SDK; starts the manager on port 8888 by default; console load not hardware-verified |
| Home-screen PPSA | `PPSA11011` package and installer ELF build. Stage 1 eboot writes a launch log and does not start the manager. Install and launch are not hardware-verified |

## Supported development environment

- macOS with AppleClang and CMake (verified here).
- Any C11 compiler + CMake ≥ 3.16 should work for the host build.
- Host tests do not need a PS5 SDK, console, proprietary headers, or database. The worker HTTP tests use local sockets.
- Payload and PPSA builds need the pinned external `ps5-payload-sdk` and `prospero-clang`.

`PS5_PAYLOAD_SDK` may be set in the environment. Probe reports whether `bin/prospero-clang` exists and whether `velocity-engine.elf` is present. That is a toolchain/artifact check, not a claim that a console ran the payload.

See `docs/decisions/001-language-and-toolchain.md`, `docs/decisions/002-ps5-payload-sdk.md`, `docs/payload.md`, `docs/worker.md`, `docs/ppsa.md`, and `docs/platform-adapters.md`.

## Build and test

Host:

```sh
cmake -S . -B "$HOME/Library/Caches/velocity-worker-build" -DCMAKE_BUILD_TYPE=Debug
cmake --build "$HOME/Library/Caches/velocity-worker-build" -j
cd "$HOME/Library/Caches/velocity-worker-build" && ctest --output-on-failure
```

velocity-engine payload and home-screen package:

```sh
export PS5_PAYLOAD_SDK="$HOME/ps5-payload-sdk"
./scripts/install-ps5-sdk.sh
./scripts/build-ps5-payload.sh
```

Compile on the Mac disk. The payload helper writes its CMake tree to `$HOME/Library/Caches/velocity-ps5-build` and copies the finished ELFs back into this checkout. Host CMake trees belong in a local cache too when this folder is on a network share.

## Quick start

```sh
WORKER="$HOME/Library/Caches/velocity-worker-build/velocity-worker"
"$WORKER" version
"$WORKER" capabilities
"$WORKER" capabilities --platform ps5
"$WORKER" probe --platform ps5
"$WORKER" validate examples/job-sim.json
"$WORKER" run examples/job-sim.json
"$WORKER" worker
```

`examples/job-sim.json` points at `/absolute/path/to/save/PARAM.SFO`; replace that with a real local file or directory before running.

A successful `run` prints the result JSON with final `state: "completed"`, `outputs`, `progress`, `diagnostics`, and `error.code: "OK"`. A simulation job also produces a `simulation-notice` output stating that no real console processing occurred.

Payload, worker, and PPSA steps are in `docs/payload.md`, `docs/worker.md`, and `docs/ppsa.md`.

## Architecture overview

```
Caller → CLI, HTTP worker, payload, or PPSA app → Shared Core → v_adapter → (sim | ps5 | future ps4) → inspect/validate/transforms → outputs
```

- **Shared core** (`src/core/`, `include/velocity/`): job model/lifecycle, registry, config, errors, logging, artifacts, SHA-256, safe workspaces, input staging, timeout supervisor, runner, HTTP worker, contract I/O.
- **Adapters** (`src/adapters/`): PS5 boundary and explicit simulation adapter.
- **Operations** (`src/ops/`): `inspect`, `validate`, `decrypt`, `encrypt`, `resign`, `reregion`.
- **Payload entry** (`src/payload/`): console ELF startup, resident manager, optional one-shot job file, result files, toast.
- **PPSA** (`src/ppsa/`, `app/PPSA11011/`): home-screen title. The packaged eboot is a freestanding launch stub. velocity-engine embeds the packaged title and installs it once. A separate installer ELF remains as a fallback.
- **Utilities** (`src/util/`): bounded JSON, SFO parse/patch, container classification, and ZIP member scanning.

Full detail: `docs/architecture.md`, `docs/job-contract.md`, `docs/platform-adapters.md`, `docs/operations.md`, `docs/security.md`, `docs/payload.md`, `docs/worker.md`, `docs/ppsa.md`.

## Known limitations

- Host encrypt is not implemented. Encrypted image decrypt on the host fails closed.
- Console save mount and encrypt are compiled into the payload and PPSA app. Hardware success is not claimed until a real console run is recorded.
- Host `probe` reports SDK/toolchain and payload ELF presence. Console load remains unverified until a real hardware run is recorded.
- Inspect still classifies encrypted images without mounting them.
- ZIP members are listed and path-checked; they are not extracted.
- No OS-level sandbox. Host CLI `run` uses a supervisor process for timeouts. The payload and HTTP worker run jobs in-process.
- Simulation must be explicitly enabled (`VELOCITY_ALLOW_SIMULATION`, default on for host development). The payload disables simulation.
- The payload ELF and PPSA package are local development artifacts until a distribution license review is recorded. See ADR 002.
- `PPSA11011` is a development title ID, not a PlayStation Store ID.

## Planned milestones

1. **Host core:** inspect, validate, honest capability reporting, fixtures/tests, timeout supervisor.
2. **SDK toolchain and payload ELF:** pinned external SDK, Velocity-owned ELF, readable-file inspect/validate on console paths.
3. **Console worker and transforms:** decrypt, encrypt, resign, reregion, resident HTTP worker, home-screen PPSA. Hardware gates remain until a console run is recorded.
4. **Hardware validation:** record real console inspect, mount, transform, manager, and home-screen launch results.
5. **Idle API help:** the manager can opt in to claim jobs for a broker with no accounts. Local-only stays the default.

## License and independence

This is Velocity-owned code. Upstream repositories were consulted only as technical references for format and toolchain context. No upstream source was copied and no upstream runtime dependency exists. The PS5 SDK stays outside this repo. Respect all third-party licenses and platform rules before distributing a payload binary or home-screen package.

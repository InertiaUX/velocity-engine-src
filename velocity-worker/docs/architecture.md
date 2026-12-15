# Velocity Worker: Architecture

## Scope

Velocity Worker is a standalone, independently developed save-processing engine. The default build is a **host-side C11 program**. An optional PS5 payload build produces a console ELF from the same core. Both paths share:

- a shared core that has no platform-specific logic,
- a PS5 adapter boundary that makes no unimplemented capability claims,
- a simulation adapter for host-side execution and tests,
- `inspect`, `validate`, and Velocity-owned transform handlers,
- a versioned internal job contract,
- an HTTP worker that uses that same contract.

The payload entrypoint is `src/payload/main.c`. It can run one job file or stay resident as the manager. The Stage 1 home-screen eboot does not start that worker. Console load is not verified by the build.

The worker is deliberately separate from the Velocity web platform. It does not import upstream source code and does not depend on `apps/web`.

## Component map

```
┌───────────────────────────────────────────────────────────────┐
│ Caller (Velocity API / CLI / local tool)                      │
│   owns auth, tenancy, persistence, user-facing presentation   │
└───────────────────────────┬───────────────────────────────────┘
                            │ versioned job JSON (contract 1.0.0)
                            ▼
┌───────────────────────────────────────────────────────────────┐
│ CLI, HTTP worker, PS5 payload, or PPSA app                    │
│   version | capabilities | probe | validate | run | worker    │
└───────────────────────────┬───────────────────────────────────┘
                            ▼
┌───────────────────────────────────────────────────────────────┐
│ Shared core (src/core/*), no PS5-specific code                │
│  • job model + lifecycle state machine                        │
│  • job contract JSON I/O                                      │
│  • runner (validation → execution → output promotion)         │
│  • adapter registry                                           │
│  • artifact model + checksums + path validation               │
│  • config (env-driven) + structured logging + errors          │
│  • safe temp workspace creation and cleanup                   │
└───────────────────────────┬───────────────────────────────────┘
                            │ v_adapter interface
          ┌─────────────────┼──────────────────┐
          ▼                 ▼                  ▼
   ┌─────────────┐   ┌─────────────┐   ┌─────────────────┐
   │ sim adapter │   │ PS5 adapter │   │ future PS4      │
   │ simulation  │   │ boundary    │   │ adapter (later) │
   │ = yes       │   │ = no        │   │ not implemented │
   └──────┬──────┘   └──────┬──────┘   └─────────────────┘
          │                 │
          └────────┬────────┘
                   ▼
        ┌──────────────────────┐
        │ inspect / validate   │
        │ decrypt / encrypt    │
        │ resign / reregion    │
        └──────────────────────┘
                   ▼
        ┌──────────────────────┐
        │ output artifacts     │
        │ temp workspace →     │
        │ <output_dir>/<job_id>│
        └──────────────────────┘
```

## Shared core responsibilities

Defined in `include/velocity/` and implemented in `src/core/`:

- **Job lifecycle and execution** (`job.c`, `runner.c`): queued → validating → running → completed/failed/cancelled, with timestamps and progress.
- **Operation registry and capability discovery** (`registry.c`, adapter `list_ops` / `supports`): callers ask what an adapter actually implements.
- **Input/output artifact abstractions** (`artifact.c`): bounded lists, stat/hash, path validation, roles.
- **Job validation** (`runner.c` + adapter `validate_job`): contract version, required fields, platform/operation support, input safety.
- **Structured errors and status** (`error.c`): typed `v_error` codes carried into job results.
- **Logging and diagnostics** (`log.c`): timestamped text or JSON lines, level-filtered, no secrets.
- **Configuration** (`config.c`): environment-driven, validated absolute paths and limits.
- **Timeouts and cancellation** (`job.h`, `runner.c`): CLI `run` uses a supervisor process; cancellation flag checked between phases.
- **Temporary file management** (`fsutil.c`, `runner.c`): per-job workspace created with safe job IDs, promoted on success, removed on failure.
- **Integrity verification** (`checksum.c`, `artifact.c`): SHA-256 of inputs and outputs, computed without modifying originals.
- **Consistent results** (`job_io.c`): every command returns the full job JSON.

The shared core contains no PS4/PS5 types, SDK includes, firmware constants, or save-format algorithms.

## Adapter boundary

`v_adapter` (`include/velocity/adapter.h`) exposes:

- `name` / `kind` / `simulation` identity,
- `probe` — environment/capability report,
- `list_ops` — operation specs with `implemented` flags,
- `supports` — single-operation capability check,
- `validate_job` — platform-specific preflight,
- `execute` — operation execution.

Adding PS4 later means implementing one new `v_adapter` (e.g. `v_ps4_adapter_create`) and registering it. No shared-core change is required.

## Processing model

The current implementation inspects, validates, and transforms saves under these rules:

1. Runner validates the job and creates an exclusive workspace.
2. Adapter validates inputs and operation support.
3. Runner copies inputs into the workspace and inspects or validates the copies.
4. `v_op_inspect` classifies containers, hashes files, parses SFO, lists ZIP members, and writes `inspect-report.json`.
5. `v_op_validate` writes `validate-report.json` with explicit integrity checks.
6. Runner promotes workspace outputs to `<output_dir>/<job_id>` and deletes the temporary workspace.
7. Result JSON describes the final state, artifacts, checksums, progress, diagnostics, and error.

Host decrypt copies already-open trees and fails closed on encrypted images. Host encrypt stays `implemented = 0`. The console worker compiles image mount, encrypt, resign, and reregion. Simulation still rejects transforms. Hardware success is not claimed.

## Build modes

| Mode | Command | Behavior |
|---|---|---|
| Host (default) | `cmake -S . -B "$HOME/Library/Caches/velocity-worker-build" && cmake --build "$HOME/Library/Caches/velocity-worker-build"` | Full core, CLI, tests. No SDK required. Compile on the local Mac disk. |
| PS5 payload | `./scripts/build-ps5-payload.sh` | Builds `velocity-engine.elf`, copies it to `dist/velocity-engine.elf`, and packages the PPSA app plus installer ELF. Host tests are not part of this build. **An ELF is not a verified console run.** |
| Tests off | `-DVELOCITY_BUILD_TESTS=OFF` | Library + CLI only. |
| CLI off | `-DVELOCITY_BUILD_CLI=OFF` | Library + tests only. |

## Relationship to product architecture

This worker implements the *worker runtime* slice of the proposed Velocity Save Engine. It does not implement the API Gateway, web platform, auth, object storage, device registry, or backup service. Those remain separate Velocity components and are documented in `../docs/architecture/velocity-architecture.md` at the workspace level.

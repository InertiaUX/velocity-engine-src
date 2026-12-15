# Development Setup

## Requirements (host milestone)

- CMake ≥ 3.16
- A C11 compiler (tested with AppleClang 17 on macOS; GCC/Clang on Linux should work)
- Host tests do not require a PS5 SDK, console, payload toolchain, or proprietary headers
- Payload builds require the pinned external SDK described in `docs/payload.md`

Verified available in the development environment: CMake 4.3.3, AppleClang 17, Python 3, Go, Rust, Node. The project deliberately uses only C + CMake for the milestone 1 deliverable (see `docs/decisions/001-language-and-toolchain.md`).

## Build

From the project directory:

```sh
cmake -S . -B "$HOME/Library/Caches/velocity-worker-build" -DCMAKE_BUILD_TYPE=Debug
cmake --build "$HOME/Library/Caches/velocity-worker-build" -j
```

Artifacts land in the local cache tree:

- `velocity-worker` CLI
- `libvelocity_core.a` static library for embedding/tests
- `test_core`, `test_inspect`, `test_validate`, `test_transform` test executables

Compile on the Mac disk. A CMake tree on the network share is slower and can fail with `Resource busy`.

## Test

```sh
cd "$HOME/Library/Caches/velocity-worker-build"
ctest --output-on-failure
```

Or run tests directly:

```sh
"$HOME/Library/Caches/velocity-worker-build/test_core"
"$HOME/Library/Caches/velocity-worker-build/test_inspect"
"$HOME/Library/Caches/velocity-worker-build/test_validate"
"$HOME/Library/Caches/velocity-worker-build/test_transform"
```

## CLI quick start

```sh
WORKER="$HOME/Library/Caches/velocity-worker-build/velocity-worker"
"$WORKER" version
"$WORKER" capabilities
"$WORKER" capabilities --platform ps5
"$WORKER" probe --platform sim
"$WORKER" probe --platform ps5
"$WORKER" validate examples/job-sim.json
"$WORKER" run examples/job-sim.json
"$WORKER" worker
```

`validate` runs adapter preflight only. `run` executes the job and prints the full result JSON with final state, error object, artifacts, checksums, progress, and diagnostics. `worker` stays resident and accepts the same job JSON over HTTP.

## Configuration

Configuration is environment-driven; see `include/velocity/config.h`.

| Variable | Default | Purpose |
|---|---|---|
| `VELOCITY_WORK_DIR` | `/tmp/velocity-worker` | Temporary per-job workspaces. Must be absolute. |
| `VELOCITY_OUTPUT_DIR` | `/tmp/velocity-worker-output` | Persistent promoted outputs. Must be absolute. |
| `VELOCITY_LOG_LEVEL` | `info` | `debug`, `info`, `warn`, `error`. |
| `VELOCITY_LOG_JSON` | `0` | `1` emits JSON log lines. |
| `VELOCITY_TIMEOUT_SECONDS` | `120` | Default job timeout (1–86399). |
| `VELOCITY_MAX_INPUT_BYTES` | `2147483648` | Per-file size guard. |
| `VELOCITY_ALLOW_SIMULATION` | `1` | `0` disables the simulation adapter. |

Example:

```sh
VELOCITY_WORK_DIR=/tmp/vw-work VELOCITY_OUTPUT_DIR=/tmp/vw-out \
VELOCITY_LOG_JSON=1 ./build/velocity-worker run examples/job-sim.json
```

## Project layout

```
velocity-worker/
├── CMakeLists.txt
├── README.md
├── include/velocity/         public headers (shared core + adapters)
├── src/
│   ├── core/                 platform-neutral core
│   ├── adapters/             sim + PS5 boundary
│   ├── ops/                  operation handlers (inspect, validate, transforms)
│   ├── payload/              PS5 payload entrypoint and toast helper
│   ├── ppsa/                 home-screen launch stub and installer payload
│   ├── ps5/                  console save filesystem wrappers
│   └── util/                 JSON, SFO, classification, ZIP scan
├── scripts/                  SDK install and payload build helpers
├── tests/                    unit + integration tests
├── fixtures/                 notes for synthetic test fixtures
├── examples/                 sample job requests
└── docs/                     architecture, contract, security, payload, ADRs
```

## Adding a test

Tests are standalone C executables linked to `velocity_core` and registered with CTest in `CMakeLists.txt`. They use a tiny `CHECK` macro and return non-zero on failure. Follow `tests/test_core.c` and `tests/test_inspect.c` as patterns.

## PS5 payload build

`VELOCITY_PS5_BUILD=ON` builds `velocity-engine.elf` only when CMake is configured with the external SDK toolchain file. The helper script also copies the download artifact to `dist/velocity-engine.elf`:

```sh
export PS5_PAYLOAD_SDK="$HOME/ps5-payload-sdk"
./scripts/build-ps5-payload.sh
```

The SDK is not stored in this repository. A successful ELF or PPSA build is not a hardware load result. See `docs/payload.md`, `docs/worker.md`, and `docs/ppsa.md`.

Host `VELOCITY_PS5_BUILD=ON` without `prospero-clang` fails at configure time. The default host build does not set this flag.

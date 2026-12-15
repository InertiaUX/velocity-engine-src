# ADR 001 — Language and Toolchain for Velocity Worker

- **Status:** accepted for milestone 1
- **Date:** 2026-12-14
- **Context:** Beginning implementation of the independent Velocity Worker. Need a language/build system for a shared core plus PS5/PS4 adapters, with host-side testability and no PS5 SDK dependency in the default build.

## Decision

Use **C11** with **CMake** (minimum 3.16) for the worker core and adapter boundary.

- Default build is **host-side**, requires only a standard C11 compiler and CMake.
- `VELOCITY_PS5_BUILD=ON` is an opt-in payload build. It requires the external SDK toolchain and produces `velocity-engine.elf`. The default host build stays SDK-free. See ADR 002.
- Platform-specific behavior lives behind a `v_adapter` interface in `include/velocity/adapter.h`; the shared core never includes PS5 headers or SDK types.

## Evaluation

We evaluated PS5 development requirements and the toolchains available in this workspace before choosing.

| Option | Compatibility | Performance | Maintainability | Future PS4 support | Verdict |
|---|---|---|---|---|---|
| **C11 + CMake** | Strong: matches low-level save-format/payload work; universal host compilers; PS5 payload SDKs and OpenOrbis-style toolchains are C-oriented | Predictable, no runtime GC; suitable for checksums and bounded parsing | Manageable with small modules, explicit structs, strict compiler warnings | Same language can back a separate PS4 adapter without changing core | **Chosen** |
| C++17/20 | Similar compatibility and performance | Similar | Richer abstractions, but larger binary/runtime surface and more complex SDK interop | Viable | Not chosen for milestone 1; unnecessary for a small core |
| Rust | Host builds excellent; console-side support would need separate verification | Strong | Strong safety story | Requires independent PS4/PS5 target validation | Deferred: would add target-toolchain uncertainty |
| Go | Host-friendly; console/payload targets not appropriate for this work | Adequate | Simple | Poor fit for low-level console adapters | Rejected |
| Python | Host-only scripting; not suitable for future console-side execution | Interpreted | Easy | Would need a rewrite for adapters | Rejected as primary implementation language |

## Relationship to upstream references

Upstream references use C, Nim, and C++ in their console-side work. **This ADR does not adopt a language because upstream uses it.** The choice is based on:

1. Host-side testability without a console or SDK.
2. A clear FFI-friendly boundary for any future SDK-backed adapter.
3. Low-level, bounded parsing of untrusted binary save data.
4. A single language that can plausibly back both PS5 and future PS4 adapters through separate modules.

No upstream source code was copied. Only publicly observable toolchain/format context was considered.

## Consequences

- The default build produces a host executable and static library that anyone with a C11 compiler can build and test.
- Readable-file inspect/validate can run on the host without the SDK. A payload ELF can run the same handlers after it is loaded. Save mount, transforms, and hardware load remain unclaimed until later gates and a recorded console run.
- The adapter interface is intentionally small; adding PS4 means adding a new adapter module, not modifying the core.
- If future research shows Rust has verified target support and meaningful safety benefit for adapters, a separate ADR can revisit this decision without changing the job contract.

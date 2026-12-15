# ADR 002: External PS5 payload SDK and console ELF

- **Status:** accepted for the first payload build
- **Date:** 2026-12-14
- **Context:** The host worker can inspect and validate save files. Putting that worker on a console requires a payload toolchain. The public `ps5-payload-dev/sdk` is the current payload compiler/sysroot used for this work.

## Decision

Use the official public `ps5-payload-sdk` as an **external toolchain only**.

- Pin release `v0.50` and SHA-256 `2993a69e52fea04a32bf1753318fc60b3f918ab635bdf946870e7d1849557bb2`.
- Install the SDK outside the Velocity tree, typically `$HOME/ps5-payload-sdk` or `$PS5_PAYLOAD_SDK`.
- Configure CMake with the SDK's `toolchain/prospero.cmake`.
- Compile Velocity-owned sources into `velocity-engine.elf`.
- Do not copy SDK samples, scripts, headers, or libraries into this repository.
- Do not copy upstream payload sources.

The payload and home-screen app may inspect, validate, and run Velocity-owned transform handlers. Image mount and encrypt call public SDK filesystem exports from Velocity-owned wrappers. SDK sample sources are not copied.

A successful ELF or PPSA build is not a hardware validation.

## License notes

The public SDK is distributed under GPLv3 or later, with some included headers under BSD-style terms. Velocity does not vendor those files. Linking a distributed ELF against SDK runtime libraries can create license obligations. Treat `velocity-engine.elf` as a local development artifact until a distribution license review is recorded.

## Consequences

- Default `cmake` builds remain host-only and SDK-free.
- `VELOCITY_PS5_BUILD=ON` now requires the SDK toolchain and produces a payload ELF.
- Probe, docs, and status JSON must keep saying that console load is unverified until a real console run is recorded.
- Console save APIs, worker listen, PPSA install, and home-screen launch still need a recorded hardware run before any success claim.

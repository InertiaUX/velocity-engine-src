# velocity-engine

Open-source source for Velocity Engine, the PS5 payload that manages and processes PlayStation saves.

Prebuilt `velocity-engine.elf` releases live at [InertiaUX/velocity-engine](https://github.com/InertiaUX/velocity-engine). This repository is the source used to build that file.

## About

Velocity Engine is a payload for PS5s that manages and processes PlayStation saves. After it is running, a computer on the same network opens the dashboard. You browse saves on the console or USB, drop a save image, and run jobs from that page. Engine does the work on the PS5.

The jobs it can take are:

- **Inspect** reads a save and reports what it is, including hashes and SFO details.
- **Validate** checks that the save is intact.
- **Decrypt** produces a decrypted copy of a mounted save image.
- **Encrypt** rebuilds an encrypted image from a decrypted tree.
- **Resign** rewrites the account identity on a decrypted save.
- **Reregion** updates region fields when the new values fit.

Jobs run on copies. The original save stays as it was. Velocity has no accounts. Saves stay on the console, USB, or a folder you already control.

Velocity is not affiliated with PlayStation or SIE.

## What is not in this repo

- No enroll tokens, device tokens, API keys, or other secrets
- No PS5 payload SDK (install it separately)
- No private Desktop or website source

Optional idle API help can talk to `https://api.vty.dev`. That is opt-in. Local-only stays the default. Release ELFs are built without a baked-in enroll token unless you set `VELOCITY_API_ENROLL_TOKEN` yourself at configure time.

## Layout

- `velocity-worker/` builds the host CLI and `velocity-engine.elf`
- `integrations/velocity-savemgr/` is the local manager the payload starts on port `8888`
- `scripts/deploy-payload.sh` sends a built ELF to a payload loader that is already running
- `scripts/publish-engine-release.sh` publishes a built ELF to the public release repo

## Build

Host worker:

```sh
cmake -S velocity-worker -B "$HOME/Library/Caches/velocity-worker-build" -DCMAKE_BUILD_TYPE=Debug
cmake --build "$HOME/Library/Caches/velocity-worker-build" -j
```

Payload:

```sh
export PS5_PAYLOAD_SDK="$HOME/ps5-payload-sdk"
./velocity-worker/scripts/install-ps5-sdk.sh
./velocity-worker/scripts/build-ps5-payload.sh
```

Compile on a local disk when you can. The payload helper writes its CMake tree under `$HOME/Library/Caches/velocity-ps5-build` and copies finished ELFs back into the checkout. A built ELF is a build artifact. Console load is not hardware-verified until a real console run is recorded.

## License

MIT. See [LICENSE](LICENSE). BearSSL under `integrations/velocity-savemgr/third_party/bearssl` keeps its own license.

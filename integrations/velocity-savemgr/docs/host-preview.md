# Host preview

This runbook starts the manager process on the development machine.

## Build and test

```sh
cd integrations/velocity-savemgr
cmake -S . -B "$HOME/Library/Caches/velocity-savemgr-build" -DCMAKE_BUILD_TYPE=Debug
cmake --build "$HOME/Library/Caches/velocity-savemgr-build" -j
cd "$HOME/Library/Caches/velocity-savemgr-build" && ctest --output-on-failure
```

## Preview

```sh
./scripts/preview-ui.sh
```

The script builds if needed, then starts the host server. It prints the local URL.

Open the URL, browse the saves that are actually there, drop a file, and run a job. There is no pairing code. Host preview starts with an empty save list unless `--fixtures` is passed.

Default bind is `127.0.0.1:8888`.

While the preview is listening, the manager also sends a UDP presence beacon on port 8798. Velocity Desktop can find that loopback process from the beacon or from `GET /v1/status`. Host preview is not a LAN console result.

## Idle API help

Local-only is the default. To smoke the opt-in claim loop:

```sh
./scripts/idle-api-smoke.sh
```

That starts the queue broker on `127.0.0.1:8790`, enrolls the host manager, and waits for an inspect job to complete. Set `VELOCITY_API_PORT` and `VELOCITY_MGR_PORT` if those ports are already in use.

HTTPS transfer rehearsal, still local:

```sh
./scripts/secure-transfer-smoke.sh
```

That starts a local TLS broker, enrolls the host manager over HTTPS, and checks that a local dashboard job and status request stay responsive. The claimed API job must finish with a completed worker result. A leftover output directory for the same job id does not count as success.

Console payloads enroll with `https://api.vty.dev` and no shared secret. Host preview does not enroll on its own. Host preview still refuses encrypted-image decrypt and encrypt. A compiled console TLS client is not a recorded console HTTPS run.

## What this preview proves

- The local API contract can list users, saves, and USB presence without a session.
- Tests and smoke scripts still load the fixture catalog with `--fixtures`.
- The host manager can run worker jobs the host actually supports.
- Uploaded fixture PARAM.SFO files report PPSA/title ID and ACCOUNT_ID.
- A fixture PlayStation username resolves to the matching local account ID.
- Drop and detect work. Encrypted-image decrypt, mount, import, USB export, and encrypt stay console-only.
- Local backup packaging can write a ZIP.
- API help stays off until it is enabled.

It does not prove that a PS5 loaded a payload, listed console saves, mounted an image, or served the dashboard on a LAN.

# velocity-engine payload runtime

The downloadable PS5 worker payload is **velocity-engine**. Users download `velocity-engine.elf` and send that file to the console. The ELF is Velocity-owned code compiled with the external public `ps5-payload-sdk` toolchain. The SDK is not vendored in this repository.

This document describes how to build and place that ELF. It does not describe how to modify a console or how to install a payload loader.

## What the payload does

When the ELF starts on a console filesystem it can read, it:

1. Creates `/data/velocity`, `/data/save_files`, `/data/mount_sd`, `/data/velocity/work`, and `/data/velocity/out`.
2. If launched with `--oneshot` or a job-file path, looks for a job file in this order:
   - the first command-line argument, if that path is readable
   - `VELOCITY_JOB_FILE`
   - `/data/velocity/job.json`
   - `/mnt/usb0/velocity/job.json`
   - `/mnt/usb1/velocity/job.json`
3. In one-shot mode, if no job is found, writes `/data/velocity/status.json` with `"state": "idle"` and exits.
4. In one-shot mode, if a job is found, runs the shared worker core in-process.
5. By default, checks whether `PPSA11011` is already on the console. If both `/user/app/PPSA11011/eboot.bin` and `/user/appmeta/PPSA11011/param.json` exist, it skips copy and registration. Otherwise it writes the embedded title package and registers the title once. A title failure is logged and toasted, and the manager still starts. Then it starts the resident manager on port 8888, a local Velocity key helper on port 8887, toasts `Open http://<ip>:8888 on your computer`, and announces presence on UDP port 8798. The resident manager can claim Velocity API jobs over HTTPS with BearSSL. After the console worker is enrolled, it claims `pairing-keys` jobs for its own address, derives the session keys, and posts the result. Desktop pairing uses that API job. The local key helper still listens on 8887. It is not a save job. Host preview does not start it. The manager also serves `/tv`. It does not open the console browser on start. The computer dashboard can request that open. The resident payload does not open raw worker HTTP on 8090. See `docs/worker.md` for the raw worker CLI path on 8090. `--oneshot` does not install the title or start the key helper.
6. Writes `result.json` under `/data/velocity/out/<job_id>/` and copies the same JSON to `/data/velocity/last-result.json` for one-shot jobs.
7. Updates `/data/velocity/status.json`. The resident path writes `starting`, then `listening` after the manager binds, or `stopped` if the server exits. It also appends `/data/velocity/manager.log`. A fatal signal appends the signal number to `/data/velocity/crash.log`.

Implemented operations on this path are inspect, validate, decrypt, encrypt, resign, and reregion. Image mount uses the console save filesystem exports compiled into the payload. A payload encrypt job can take a decrypted SARC0006 tree plus its original image and geometry, write account ID `019c2adb75a6f988`, and produce an `8388608`-byte `sdimg`. Hardware success is not claimed until a real console run is recorded.

Inspect reports still set `"console_processing_performed": false` and `"playable_claim": false` until a hardware validation record exists.

The home-screen title is a separate package. In Stage 1 its eboot is a freestanding launch stub. It does not start the manager. See `docs/ppsa.md`.

## What this build does not prove

A successful ELF build means the SDK toolchain produced a PS5 binary. It does not prove:

- that the ELF was loaded on a console
- that `/data/velocity` was writable on that console
- that a real save was inspected, mounted, or transformed on hardware
- that firmware-specific save APIs work
- that the home-screen title installed or launched

Record hardware results only after a real console run.

## SDK

Pinned toolchain:

| Field | Value |
|---|---|
| Source | `https://github.com/ps5-payload-dev/sdk` |
| Release | `v0.50` |
| Asset | `ps5-payload-sdk.zip` |
| SHA-256 | `2993a69e52fea04a32bf1753318fc60b3f918ab635bdf946870e7d1849557bb2` |

Install outside the repo:

```sh
export PS5_PAYLOAD_SDK="$HOME/ps5-payload-sdk"
./scripts/install-ps5-sdk.sh
```

The default host build does not need this SDK.

## Build

```sh
export PS5_PAYLOAD_SDK="$HOME/ps5-payload-sdk"
./scripts/build-ps5-payload.sh
```

Equivalent CMake:

```sh
cmake -S . -B build-ps5 \
  -DCMAKE_TOOLCHAIN_FILE="$PS5_PAYLOAD_SDK/toolchain/prospero.cmake" \
  -DVELOCITY_PS5_BUILD=ON \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-ps5 -j4
```

The helper script writes `build-ps5/velocity-engine.elf` and copies the download artifact to `dist/velocity-engine.elf`. It also packages `build-ps5/app/PPSA11011`, builds the freestanding `velocity-ppsa-eboot.elf`, and builds `velocity-ppsa-install.elf`. Set `VELOCITY_PS5_HTTP_PORT` to change the manager port in that build. The product default is 8888. If CMake cannot configure on the workspace filesystem, the script retries in a local cache and copies the ELFs back to `build-ps5`. Host tests stay in the normal `build/` directory.

## Job file

Use the same job contract as the host worker. Input paths must be absolute paths the payload process can read on the console.

Example: `examples/job-ps5-payload-inspect.json`.

For one-shot runs, copy that file to `/data/velocity/job.json`, or to `velocity/job.json` on a mounted USB path the payload already searches. Replace the example input path with a real readable file or directory. Launch with `--oneshot` if the payload would otherwise stay resident as a worker.

## Send velocity-engine to the PS5

Send `velocity-engine.elf` with a payload loader that is already running. Set `PS5_HOST` to the console address first. Use the repo helper. It copies the ELF to a temporary path, checks that the loader port is open and that another save manager is not answering on 8082, then waits until `http://<console>:8888/v1/status` reports a new `instance_id`. A manager that answers without an `instance_id` predates replace support: restart the console before sending again. The SDK helper `prospero-deploy` can also send the file, but that helper does not quote a payload path that contains spaces, and it does not check which process answered.

On the resident path, the new payload first asks a Velocity manager already on port 8888 to stop. The title step and the `starting` status write happen only after that. If the running manager is busy, or the port is held by something else, the new payload logs the reason and exits. It does not rewrite `status.json`.

```sh
export PS5_HOST=<console-address>
./scripts/deploy-payload.sh dist/velocity-engine.elf
```

CMake also provides `payload-deploy` after a payload configure. That target only sends the file. It does not start a loader.

After a run, collect:

- `/data/velocity/status.json`
- `/data/velocity/manager.log`
- `/data/velocity/crash.log`
- `/data/velocity/last-result.json`
- `/data/velocity/out/<job_id>/`

A toast may appear if the console notification call succeeds. Missing toast is not a job failure.

## Console observation

### 2026-12-14: users, game names, and TV page request

Same development console. The firmware version was not recorded. This send used a test build with the manager on 8889 (`velocity-engine.elf` 437928 bytes, SHA-256 `269de008804e9f46ebffc58676a338532a31456d7864714556eb7e4b7765ab92`, build `20261214-232625`). The product default port is still 8888. The loader on 9021 was already running. The four other folders under `/user/app` were left in place, so title registration was skipped.

Observed in `/data/velocity/manager.log`:

```
manager stop requested
manager stopped by request
title registration exports: handle=yes init=nid title_dir=missing install_all=nid
title registration skipped: install-all would also register FAKE00000 FAKE10101 RLPS10002 RLPS10004
title registration skipped: other staged titles
manager starting
account lookup resolved 1 of 2 users
manager HTTP server listening on 8889
console browser open requested
```

- The new manager instance was `ed3e01a7c532b7b6`. `hardware_verified` stayed false. No `crash.log`.
- `GET /v1/users` returned 2 users. Both usernames differed from the folder ids. One user had a 16-character account ID with source `console`, 15 saves, and 1 title. The other user had an empty account ID, source empty, and 0 saves.
- All 15 saves had a title name different from the title ID, a non-zero size, and a modified time. One save size matched the file size on disk.
- `GET /tv`, `/tv.css`, and `/tv.js` returned 200. The computer dashboard HTML included the Show on TV button. `tv_open` was true.
- `POST /v1/tv/open` with `X-Velocity-Confirm: tv` returned 200 and `{"opened":true,"path":"/tv"}`. The manager kept answering afterward.
- The console owner later saw the console web browser come up.

Not confirmed: whether that browser loaded `/tv`, or whether the controller could move through the page. Those stay unclaimed.

After that, the console owner opened the Velocity home-screen icon again. The screen went blank, the same result as the earlier Stage 1 open. This send skipped title registration, so the installed `eboot.bin` was still the Stage 1 stub (17133 bytes, SHA-256 `a06fd35ba38d41991f8061fd3ca4124743a3f2d91723b52f229a33aeca54885c`). `app.db` recorded a later last access at 23:44:49 for that user. `/data/velocity/launch.log` was still missing. The manager instance stayed `ed3e01a7c532b7b6`. `hardware_verified` stayed false. The blank icon is the unfinished home-screen launch. It is separate from the browser open.

### 2026-12-14: decrypt, resign, reregion, and encrypt

Same development console. This send used the repaired 8889 build (`velocity-engine.elf` 438096 bytes, SHA-256 `a91c24298c22d50ef079feda40593b33148a0a795f2c91dc196e5ee8d6275a86`, build `20261214-234410`). The loader on 9021 was already running. Title registration was skipped again. The new manager instance was `135f0e93dab88fb4`. `hardware_verified` stayed false. No `crash.log`.

The desktop image `sdimg_SAVEDATASARC0006` was uploaded as `upl-da15bcd1cfebb3c0`. That upload stays on the manager's staged copy. The live catalog save `18cd4210_PPSA38500_sdimg_SAVEDATASARC0006` was only read. No import ran.

Upload auto-decrypt, `POST /v1/saves/{id}/decrypt`, and the decrypt, resign, reregion, and encrypt jobs all stopped before a save tree existed. The worker error was `IO_ERROR`, message `PS5 sealed save key unwrap failed`, detail `pfsmgr unwrap returned a zero key`. `POST` decrypt returned HTTP 500 with that same sentence. Job bodies were non-empty. `GET /v1/jobs` listed the same error fields. Resign used account id `aaaaaaaaaaaaaaaa`. Reregion used title id `PPSA99999`. Neither rewrite ran, so the 8-byte `ACCOUNT_ID` patch and the `TITLE_ID` patch were not checked on this console. Encrypt never reached the zero-key rebuild check because the image did not open.

The same unwrap failure also happened on the catalog copies of `SAVEDATASARC0006` and `SAVEDATA00`. The catalog `SAVEDATASARC0006` file is 17301504 bytes. The desktop file is 8388608 bytes. Both files start with header `02 00 00 00` and a sealed-key blob at `0x800` that begins with `pfsSKKey`. The two sealed blobs are different. A failed open left `needs_decrypt` true and no file list.

This run shows the repaired error path. It does not show a successful decrypt, resign, reregion, or encrypt. `playable_claim` stays false.

## Host probe

Host `probe --platform ps5` reports toolchain presence, payload ELF presence, and that console load is not verified. Finding the ELF on disk is not a hardware result.

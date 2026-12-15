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

Equivalent CMake, using a local Mac cache tree:

```sh
cmake -S . -B "$HOME/Library/Caches/velocity-ps5-build" \
  -DCMAKE_TOOLCHAIN_FILE="$PS5_PAYLOAD_SDK/toolchain/prospero.cmake" \
  -DVELOCITY_PS5_BUILD=ON \
  -DCMAKE_BUILD_TYPE=Release
cmake --build "$HOME/Library/Caches/velocity-ps5-build" -j
```

The helper script compiles in `$HOME/Library/Caches/velocity-ps5-build`, copies `build-ps5/velocity-engine.elf`, and writes the download artifact to `dist/velocity-engine.elf`. It also packages `build-ps5/app/PPSA11011`, builds the freestanding `velocity-ppsa-eboot.elf`, and builds `velocity-ppsa-install.elf`. Set `VELOCITY_PS5_HTTP_PORT` to change the manager port in that build. The product default is 8888. `VELOCITY_PS5_BUILD_DIR` overrides the local compile tree. Host tests stay in a local `build/` cache when this checkout is on a network share.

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

### 2026-12-14: BearSSL payload send

Same development console. This send used the 8890 build with the BearSSL client (`velocity-engine.elf` 640520 bytes, SHA-256 `9005b75c6df206cae692c9e77a9d236180a7d7b2edd37167fb301747858eed20`, build `20261215-024540`). The loader on 9021 was already running. Title registration was skipped again. The new manager instance was `ae4a2d17cbe2f591`. `hardware_verified` stayed false. No `crash.log`.

`GET /v1/api-help` reported `api_help_enabled` false, `enrolled` false, and `enroll_token_set` false. `/data/velocity` had no `enroll-token` or `device-token`. `manager.log` from this start included `api help waiting for enroll token`.

This run shows the payload started on 8890. It does not show a console HTTPS enroll, claim, or pairing-key result.

### 2026-12-14: param header read on 8890

Same development console. The manager was instance `1c4fcddc937d5971`, build `20261215-030517`, listening on 8890. Port 8888 was a different server. The key helper on 8887 was listening and could derive keys. `hardware_verified` stayed false. No `crash.log`.

The live jobs used catalog save `18cd4210_PPSA38500_sdimg_SAVEDATASARC0006`. That catalog file stayed 17301504 bytes. Resign, reregion, and encrypt failed in about a second. The worker error was `IO_ERROR`, message `real PS5 param.sfo could not be read from the staged image`, detail `param read ioctl rc=-1 errno=45; read2 rc=-1 errno=45`. The image was copied under `/data`. `/dev/pfsctldev` opened. Both header commands were rejected with errno 45, operation not supported. Nothing mounted.

That catalog image's param region at `0xC00` starts with zeros. A desktop file with the same name is a different 8388608-byte image. The failed jobs used the catalog save.

This run shows unwrap got past the earlier zero-key failure. It does not show a successful decrypt, resign, reregion, or encrypt. A later payload, build `20261215-032422`, was compiled on the Mac for port 8890. That build was not sent in this record. `playable_claim` stays false.

### 2026-12-14: dashboard decrypt, reregion, and encrypt

Same development console. The manager was instance `44d08445938bad82`, build `20261215-035148`, listening on 8890. Port 8888 was a different server. `hardware_verified` stayed false. The dashboard at `http://<ps5-ip>:8890/` reported `ps5-unverified` and `hardware verified: no`.

The catalog save `18cd4210_PPSA38500_sdimg_SAVEDATASARC0006` stayed 17301504 bytes with SHA-256 `9fd70e9f5c11fcc9e27f72b345b3502af1e2d4f82149c2e2255d48af9c7a5d1e`. No import ran.

Decrypt from the Decrypt tab copied the save tree. The staged files included `SARC0006`, `sce_sys/param.sfo`, and `PARAM.SFO`. The decrypt note said the console save mount copied decrypted files and playability is not claimed.

Reregion from the Jobs tab used title id `PPSA99999`. Job `vw-1797309397-000005` completed. The output tree `param.sfo` had `TITLE_ID` `PPSA99999`. The rewritten image was 17301504 bytes.

Encrypt from the Encrypt tab completed as job `vw-1797309420-000006`. The output image was 17301504 bytes with SHA-256 `3685ae5ee6180af41877defdf51292081e81915b6bfd109d75349cf6696c70b3`. The transform report set `console_mount_used` true and `playable_claim` false.

This run shows the dashboard can decrypt, reregion, and encrypt that catalog save on this console. It does not claim the rewritten or rebuilt save is playable. `hardware_verified` stays false.

### 2026-12-14: staged chain payload comparison prep

Same development console. The first send of build `20261215-043759` did not replace the running manager. Shutdown returned `409` because a save mount was still marked active. After unmount, that build started as instance `800e5c28cb511ee9`. Decrypt used the staged tree. Reregion then failed with `PARAM.SFO parse failed` because a 1024-byte `PARAMS` field does not fit the SFO report buffer. The parser now skips a field that is in bounds and too large to report. Title id and account id stay readable and patchable.

The follow-up payload is `velocity-engine.elf` 673760 bytes, SHA-256 `e0a861cdd3884f41dc759ce5b8da2a5e135e7b3b9f3d4aa400e2e5ba55821b3a`, build `20261215-044747`, manager port 8890. The loader on 9021 was already running. The new manager instance was `da0303c352434910`. `hardware_verified` stayed false. No `crash.log`. Port 8888 was still zftpd. Another save manager was not answering on 8082.

The same catalog save was used. Decrypt copied the tree. Reregion job `vw-1797311305-000001` used `/data/save_files/staged/18cd4210_PPSA38500_sdimg_SAVEDATASARC0006/save` and completed. Browse `sce_sys/param.sfo` then had `TITLE_ID` `PPSA99999`. Resign job `vw-1797311308-000002` kept that title id and wrote the test account id into `sce_sys/param.sfo`. Encrypt job `vw-1797311310-000003` used the same staged tree and wrote a 17301504-byte image with SHA-256 `fa2773918bbab76fd2e9115bf9f867bf0ae3c3693c1adcd3afc10616a841c2b1`. The catalog image hash stayed `9fd70e9f5c11fcc9e27f72b345b3502af1e2d4f82149c2e2255d48af9c7a5d1e`. The tree-root `PARAM.SFO` copy still had the original title id. `sce_sys/param.sfo` is the rewritten file.

### 2026-12-14: side-by-side check on the same save

Same development console and the same catalog save. Velocity was stopped, then the other local save-manager payload from `~/PS5-live/payloads` was sent to the already-running loader on 9021. That ELF is 1866856 bytes, SHA-256 `b1d8c2b4f8f3f97273a774e4efeda32273ede6217de1be171c816224b98ac277`. It answered on 8082. No API key was used. This was that local payload only.

Mount of the live catalog save, then unmount, changed the catalog image hash to `ad681dbd3731aa74546bf02552ae8592f9256d84af114d2867b7127ab2df3a62`. The original image was restored from the earlier FTP copy, SHA-256 `9fd70e9f5c11fcc9e27f72b345b3502af1e2d4f82149c2e2255d48af9c7a5d1e`. Later work used upload temp copies under `/data/save_files`, not the live catalog path.

Decrypt matched Velocity on the shared content files from that source image:

| File | Match |
| --- | --- |
| `sce_sys/param.sfo` | yes |
| `SARC0006` | yes |
| `chives.dat` | yes |
| `sce_sys/keystone` | yes |
| `sce_sys/icon0.png` | yes |

`chives.json` did not match on that run. The other download zip also did not include Velocity's root `PARAM.SFO`, `PS5IMAGE`, or `PS5KEY` helpers.

The other local save manager has no reregion job. Resign (`POST /api/resign`) and encrypt (`POST /api/encrypt_upload`) both returned `Zero fs_ext does not match the source-bound physical-SFO profile; output withheld; output was not published or installed`. Its logs showed the same PS5PARAM ioctl errno 45 path Velocity hit before its fallback. Velocity had already completed resign, reregion, and encrypt on the staged tree for this save. It did not publish a resign or encrypt image to compare byte-for-byte.

The other save manager was shut down with `/api/shutdown`. Velocity build `20261215-044747` was sent again. New instance `7ef66689152de327`. Catalog hash stayed the restored original. `hardware_verified` stayed false. `playable_claim` stays false.

### 2026-12-14: chives.json schema alignment

Velocity now writes this chives geometry schema: `title_id`, `save_directory`, `save_format`, `encrypted_name`, nested `pfs` (logical block count from the image header at `0x38`, `fs_ext` from `0x368`), nested `sfo` block counts, and an `ownership` list. Older flat chives.json files still load for encrypt. `SAVEDATA_BLOCKS` / `SYSTEM_BLOCKS` format `0x0004` values decode as integers, and SFO keys longer than 15 characters (such as `SAVEDATA_DIRECTORY`) stay readable. Ownership is collected from the live mount before unmount. Velocity still keeps `PARAM.SFO` / `PS5IMAGE` / `PS5KEY` / `PS5PARAM_SIZE` sidecars for its own encrypt path.

### 2026-12-14: console side-by-side after chives update

Build `20261215-051335` was loaded on the development console (later instance `67f2679a9bf4f01d` after the ownership-from-mount fix). Same catalog save as before. Velocity decrypt content files matched the other save manager byte-for-byte (`param.sfo`, `SARC0006`, `chives.dat`, `keystone`, `icon0.png`). After the mount-ownership fix, `chives.json` matched on `pfs`, `sfo`, ownership, and core fields. Velocity sets `encrypted_name` to `sdimg_SAVEDATASARC0006`. The other upload decrypt left that field blank on this path. Velocity reregion (`PPSA99999`), resign (test account id), and encrypt all completed. Encrypt image SHA-256 `7ba4bee000c332af2e1f6eefa7ed8ac2f6fe7ff54f99184aa062f9445347d84a` (17301504 bytes). The other resign and encrypt_upload again withheld with `Zero fs_ext does not match the source-bound physical-SFO profile`. That other manager has no reregion job. Catalog was not imported. `hardware_verified` stayed false. `playable_claim` stays false.

## Host probe

Host `probe --platform ps5` reports toolchain presence, payload ELF presence, and that console load is not verified. Finding the ELF on disk is not a hardware result.

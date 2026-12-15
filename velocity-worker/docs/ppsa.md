# Home-screen PPSA app

Velocity can build a development title, `PPSA11011`, so the worker can be started from the console home screen. `PPSA11011` is a development title ID, not a Store listing.

This document covers packaging and install artifacts. It does not describe how to modify a console or how to install a payload loader.

## What gets built

`./scripts/build-ps5-payload.sh` produces:

| Artifact | Role |
|---|---|
| `dist/velocity-engine.elf` | Downloadable payload users send to the PS5. It embeds the packaged title and installs it on first resident start |
| `build-ps5/app/PPSA11011/` | Home-screen package |
| `build-ps5/velocity-ppsa-eboot.elf` | Freestanding home-screen executable before fake SELF signing |
| `build-ps5/velocity-ppsa-install.elf` | Fallback installer payload that registers a staged title |

The package contains:

- `eboot.bin`: fake-signed freestanding home-screen executable. In Stage 1 it writes `/data/velocity/launch.log` and exits. It does not start the manager
- `sce_sys/param.json`: title metadata for `/user/app`, display name `Velocity`, `applicationCategoryType` 0
- `sce_sys/param.json.system`: the same title fields with `applicationCategoryType` 33554432. This file is written to `/system_ex/app/PPSA11011/sce_sys/param.json` after registration
- `sce_sys/icon0.png`: Velocity icon

The home-screen executable is Velocity-owned. It has its own start code, uses raw syscalls, and is linked with a Velocity linker script that emits a `PT_SCE_PROCPARAM` segment. It is not the SDK payload runtime, and it does not copy SDK sample sources. The fake SELF step uses the external SDK tool `samples/install_app/make_fself.py`. That tool is not copied into this repository.

The older manager entry in `src/ppsa/app_main.c` is not the packaged eboot. A launchable home-screen process cannot use the payload start code. How a later launch brings the manager up is recorded in `docs/decisions/003-home-screen-engine-handoff.md`.

## Install from velocity-engine

Send `velocity-engine.elf` to a payload loader that is already running. On the resident path, the payload checks for an existing title:

- `/user/app/PPSA11011/eboot.bin`
- `/user/appmeta/PPSA11011/param.json`

If both files exist, it logs `title already installed` and does not copy or register again. If the title is missing, it writes the embedded package to `/data/velocity/app/PPSA11011`, copies it into the console app directories, and calls the public `sceAppInstUtil` entry points already used by this project. The user `param.json` goes under `/user/app`. The system param is not copied before registration. After a successful register, the payload writes `param.json.system` to the system-side `param.json`. If that install fails, the manager still starts. The product default port is 8888.

The payload does not link `libSceAppInstUtil.sprx` at startup. That library depends on `libSceIpmi.sprx`, and the console runtime linker does not load that dependency on its own, so a startup link can stop the payload before it runs. The install step opens `libSceIpmi.sprx` and then `libSceAppInstUtil.sprx` at runtime. A load or registration failure is written to `/data/velocity/manager.log` with its error code.

Each install function is resolved through the kernel by NID first, then by name. The SDK name lookup skips exports with no recorded symbol size, so it can miss functions the module does export. The log line `title registration exports:` shows how each one was found.

If `sceAppInstUtilAppInstallTitleDir` cannot be found, the payload can fall back to `sceAppInstUtilAppInstallAll`. That call registers every staged folder under `/user/app`, not only Velocity, so the payload uses it only when `PPSA11011` is the one folder there without a `/user/appmeta` entry. Otherwise it skips registration and logs the other titles that would have been registered.

The home-screen executable itself does not install anything. In Stage 1 it also does not start the manager.

## Fallback installer

Copy `build-ps5/app/PPSA11011` to one of:

- `/data/velocity/app/PPSA11011`
- `/mnt/usb0/velocity/app/PPSA11011`
- `/mnt/usb1/velocity/app/PPSA11011`

Then load `velocity-ppsa-install.elf` with a payload loader that is already running. The installer uses the same skip check. If the title is already present, it does not register it again.

After a successful install, opening Velocity from the home screen should write `/data/velocity/launch.log`. That launch path is not hardware-verified until a real console run is recorded. A title directory on disk is not proof that the home-screen icon appeared. Starting the manager from that launch is Stage 2 and is not in this package yet.

## Console observations

### 2026-12-14: registration skipped, title not added

One send of `velocity-engine.elf` (698680 bytes, SHA-256 `f069fae25c4c800d324b1fefcfdd4e40666fddaf387b25da2cf5841ac0f17393`) to one development console. The firmware version was not recorded.

Observed in `/data/velocity/manager.log`:

```
title registration exports: handle=yes init=nid title_dir=missing install_all=nid
title registration skipped: install-all would also register <four other title IDs>
title registration skipped: other staged titles
```

- `libSceIpmi.sprx` and `libSceAppInstUtil.sprx` both opened at runtime.
- `sceAppInstUtilInitialize` resolved by NID and returned 0 from the payload process.
- `sceAppInstUtilAppInstallAll` resolved by NID. It was not called.
- `sceAppInstUtilAppInstallTitleDir` was not found by NID or by name. A copy of this console's `libSceAppInstUtil.sprx` read back over FTP contains the NIDs for `sceAppInstUtilInitialize` and `sceAppInstUtilAppInstallAll`, and does not contain `Wudg3Xe3heE`. This console's library does not export that function.
- Four other folders under `/user/app` had no `/user/appmeta` entry, so the payload skipped registration. The `/user/appmeta` listing was the same before and after the send.
- The package files were staged under `/user/app/PPSA11011`. The loadable contents of the staged `eboot.bin` matched the built home-screen app.

Not observed: a `/user/appmeta/PPSA11011` entry, a home-screen icon, or a launch from the home screen.

This send went to a console where an earlier Velocity manager was still listening on 8888. The manager has no shutdown route. The new process ran the title step, failed to bind 8888, wrote `"state": "stopped"` to `status.json`, and exited, while the earlier manager kept answering. After a second send like this, `status.json` does not describe the manager that is serving.

### 2026-12-14, later run: icon registered, launch failed, replace worked

Same development console, after a restart. The firmware version was not recorded. Another program on the console held port 8888, so this run used a test build with the manager on 8889 (`-DVELOCITY_PS5_HTTP_PORT=8889`, 699072 bytes, SHA-256 `b19c406fb49ff62435818f11fff5eb389f719f066c72025700bcfbf7137214cd`). The product default is still 8888.

Before the send, the four other folders under `/user/app` that had no `/user/appmeta` entry were moved to `/user/velocity-hold/` over FTP, so `PPSA11011` was the only folder the install-all guard would count. They were moved back after the send and their file lists matched the saved listings. An empty `/user/velocity-hold` folder is still on the console.

First send, console clock 22:41. Observed in `/data/velocity/manager.log`:

```
title registration exports: handle=yes init=nid title_dir=missing install_all=nid
title registration using install-all
title installed
manager starting
manager HTTP server listening on 8889
```

- `sceAppInstUtilAppInstallAll` was called and returned success.
- The console's `app.db` has a `tbl_contentinfo` row for `PPSA11011` (name `Velocity`, metadata path `/user/app/PPSA11011/sce_sys`) and a visible icon row for each user.
- The console owner confirmed a Velocity icon on the home screen.
- No `/user/appmeta/PPSA11011` folder was created. The four other folders are registered in `app.db` too and also have no `/user/appmeta` entry. On this console a missing `/user/appmeta` entry does not mean a title is unregistered.

Launch from the home screen failed. The console recorded `CE-100008-9` ("Can't start the game or app") at 22:43. No lines were added to `manager.log` and no `crash.log` was written, so the app's `main` did not run. The cause is not established. What is known about the package:

- `eboot.bin` is built as an SDK payload executable with only its ELF type changed before the fake SELF step. Its start code comes from the SDK `crt1.o`, which expects arguments from a payload loader. It has three `PT_LOAD` segments (the first one read, write, and execute) and a `PT_DYNAMIC` segment. It has no `PT_SCE_PROCPARAM` segment.
- `/system_ex/app/PPSA11011/sce_sys/param.json` is the same file as the `/user/app` copy, with `applicationCategoryType` 0.
- Reading `eboot.bin` back over FTP returns a 344364-byte plain ELF, not the 306368-byte fake SELF that was packaged. The FTP server on this console advertises a SELF feature, so the readback does not show what is stored on disk.
- Whether the console could start a fake-signed executable at that moment was not checked.

Second send of the same file, to test replacing a running manager:

```
manager stop requested
manager stopped by request
title registration exports: handle=yes init=nid title_dir=missing install_all=nid
title registration skipped: install-all would also register <four other title IDs>
title registration skipped: other staged titles
manager starting
manager HTTP server listening on 8889
```

- The running manager stopped on request and the new one bound the same port. `instance_id` in `/v1/status` changed from `ce8aa313b4bc9ce0` to `b24a4e3356c7069f`, and `status.json` showed `listening` with the new id.
- `title already installed` was not logged. The skip check looks for `/user/appmeta/PPSA11011/param.json`, which does not exist on this console even though the title is registered. The payload tried to register again and was stopped only by the install-all guard.
- `/user/app` and `/user/appmeta` listings were unchanged by the second send.

### 2026-12-14, Stage 1 launch stub: title opened, stub did not finish

Same development console. The firmware version was not recorded. This send used a test build with the manager on 8889 (`VELOCITY_PS5_HTTP_PORT=8889`, `velocity-engine.elf` 420728 bytes, SHA-256 `65d92ee6f4443c8d8a3fbf71facf35f1488bfbe125fc6218066ad945c7583418`). The packaged `eboot.bin` is the freestanding stub, 1984 bytes, SHA-256 `96edf8c64b4b654502444fd1590369b771c37a88608c46ba226c2747833cf867`. The product default port is still 8888.

Before the send, `FAKE00000`, `FAKE10101`, `RLPS10002`, and `RLPS10004` were moved to `/user/velocity-hold/` so install-all could run. They were restored afterward. Their `sce_sys` file lists matched the earlier restore. `/user/velocity-hold` is empty again.

Observed in `/data/velocity/manager.log` after the send, console clock 23:10:

```
manager stop requested
manager stopped by request
title registration exports: handle=yes init=nid title_dir=missing install_all=nid
title registration using install-all
title installed
manager starting
manager HTTP server listening on 8889
```

- The new manager instance was `2011601e8d002e6e`, build `20261214-225458`. `hardware_verified` stayed false.
- `/system_ex/app/PPSA11011/sce_sys/param.json` then contained `applicationCategoryType` 33554432. The user-side `param.json` stayed at 0. `app.db` still recorded `categoryType` 0 for `PPSA11011`.
- Reading `eboot.bin` back over FTP returned a 17133-byte plain ELF. The loadable segments matched the built stub. The `PT_SCE_PROCPARAM` segment was present and empty (`filesz` 0, `vaddr` 0).

The console owner opened the Velocity icon. The screen stayed blank and showed no error. `app.db` recorded a last access at 23:13:25 for that user. `/data/velocity/launch.log` was not created. No new `CE-100008-9` was recorded. The newest error file, `0000003D.json` at 23:13, is `WV-109145-0` ("Can't connect to the internet") for `NPXS40087`, not a Velocity start failure. The manager instance did not change, which is expected because this stub does not start the manager.

A blank screen that stays up means the title process did not exit. The stub is written to write the log and then exit. Neither happened. The cause is not established. Two facts from this run are known: the empty process-parameter segment did not stop the shell from opening the title, and the stub's marker never appeared. A later check still has to tell those apart: the process never reached `_start`, or `_start` ran and its direct syscalls did not complete.

### 2026-12-14: icon opened again after the TV browser request

A later manager send on the same console skipped title registration, so `/user/app/PPSA11011/eboot.bin` stayed the Stage 1 stub (17133 bytes, SHA-256 `a06fd35ba38d41991f8061fd3ca4124743a3f2d91723b52f229a33aeca54885c`). After the console browser was asked to open, the console owner opened the Velocity icon again. The screen went blank, the same way as the earlier open. `app.db` recorded a last access at 23:44:49 for that user. `/data/velocity/launch.log` was still missing. The manager instance on 8889 stayed `ed3e01a7c532b7b6`. `hardware_verified` stayed false.

## Limits

- Title registration succeeded on this console and the icon appeared. The Stage 1 stub opened to a blank screen that stayed up, including a later open after the TV browser request. The launch log was not written, so a successful home-screen launch has not been recorded.
- The `title already installed` check and the install-all guard both read `/user/appmeta`. On the console above that folder does not track registration, so the check misses an installed Velocity title and the guard counts titles that are already registered.
- Replacing a running manager by sending the payload again has been seen once, on port 8889.
- A successful Stage 1 launch would only prove the freestanding eboot started and wrote its log. It would not start the manager. That has not happened yet.
- The worker started by the payload has the same capability table as the payload ELF.
- Encrypted save mount still depends on console filesystem APIs and remains unverified here.

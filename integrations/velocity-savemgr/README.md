# Velocity manager

Local PS5 save manager for Velocity. The manager is the product worker. A computer on the same network opens the dashboard URL and runs save work from that page. There is no pairing code and no Velocity account.

Host preview serves that dashboard on `http://127.0.0.1:8888`. The console target binds `0.0.0.0:8888` and toasts `Open http://<ip>:8888 on your computer`. Hardware success is not claimed until a recorded console run.

This tree is a clean-room rewrite. See `docs/decisions/0003-velocity-savemgr-product.md`, `0004-savemgr-clean-room.md`, `0005-savemgr-runtime.md`, `0006-local-first-manager.md`, and `0012-lan-open-manager.md`.

## Current status

| Area | Status |
| --- | --- |
| Host HTTP server and LAN-open dashboard | Implemented |
| UDP presence beacon on port 8798 | Implemented. No save data in the beacon. |
| Fixture users, saves, and USB listing | Implemented |
| Jobs screen and worker jobs | Implemented on host for inspect, validate, tree decrypt, resign, reregion. Encrypt, resign, and reregion use the staged tree. Resign and reregion write that tree back. |
| Save upload, drop zone, and identity detect | Implemented. Headers, PPSA/title ID, and ACCOUNT_ID are read from the uploaded or listed save. |
| Username to account ID | Local catalog lookup. No remote PSN dependency. |
| Host encrypt and encrypted-image decrypt | Unavailable. Console-only. |
| Browse files, staged edit, backup ZIP | Implemented on host for fixture trees and local ZIP packaging |
| Mount, import, USB export | Console process only. Host preview reports them unavailable. |
| Idle API help | Opt-in, off by default. Host HTTPS client. Local jobs stay first. |
| PS5 adapter | Lists readable console save trees and image files when `/user/home` is readable. Scans `/mnt/usb0` and `/mnt/usb1`. |
| Hardware load | Not claimed |

## Build and test

```sh
cd integrations/velocity-savemgr
cmake -S . -B "$HOME/Library/Caches/velocity-savemgr-build" -DCMAKE_BUILD_TYPE=Debug
cmake --build "$HOME/Library/Caches/velocity-savemgr-build" -j
cd "$HOME/Library/Caches/velocity-savemgr-build" && ctest --output-on-failure
```

The default build needs a C11 compiler, CMake, and Python 3 for the dashboard embed. It does not need a PS5 SDK or a console.

## Preview

```sh
./scripts/preview-ui.sh
```

Open `http://127.0.0.1:8888/`, browse the saves that are actually there, drop a file, and run a job.

Manual start:

```sh
./build/velocity-savemgr --bind 127.0.0.1 --port 8888
```

## Docs

- `docs/local-api.md`: local `/v1` contract
- `docs/security.md`: trust boundary
- `docs/host-preview.md`: host runbook
- `docs/discovery.md`: UDP presence beacon for Velocity Desktop

## Later

A payload ELF or home-screen launch is not a hardware result. Console claims need a recorded hardware run.

# Velocity manager local API

Version: `v1`  
Contract status: local-first manager  
Audience: manager dashboard, later companion clients

This is a Velocity-owned local contract.

## Transport

- HTTP/1.1
- JSON request and response bodies
- Host preview binds `127.0.0.1` by default
- Console manager binds `0.0.0.0:8888`
- `Content-Type: application/json` on API responses
- File downloads stream the requested bytes

## Auth

The dashboard and local API are open on the local network. There is no pairing code, session token, or Velocity account.

Idle API help stays opt-in. Broker device tokens stay on that outbound path only.

## Error model

```json
{
  "error": {
    "code": "INVALID_REQUEST",
    "message": "save_id is required."
  }
}
```

| HTTP | code | When |
| --- | --- | --- |
| 400 | `INVALID_REQUEST` | Malformed JSON, missing fields, bad query, unsafe id |
| 404 | `NOT_FOUND` | Unknown route, save id, or job id |
| 405 | `METHOD_NOT_ALLOWED` | Wrong method |
| 409 | `CONFLICT` | Shutdown refused because a job is running or a save is mounted |
| 413 | `PAYLOAD_TOO_LARGE` | Request exceeds size bounds |
| 501 | `NOT_IMPLEMENTED` | Operation this process cannot run |

`NOT_IMPLEMENTED` is an honest capability result. It is not a simulated success.

## Capabilities

`GET /v1/capabilities` reports what this process can actually do.

Host preview:

| Capability | Implemented |
| --- | --- |
| `status` | true |
| `list_users` | true |
| `list_saves` | true |
| `save_detail` | true |
| `list_usb` | true |
| `jobs` | true |
| `inspect` | true |
| `validate` | true |
| `decrypt` | true for already-open trees |
| `encrypt` | false |
| `resign` | true |
| `reregion` | true |
| `mount` | false |
| `usb_export` | false |
| `backup` | true for local ZIP packaging |
| `import` | false |
| `detect` | true |
| `upload` | true |
| `account_lookup` | true |
| `browse_files` | true for already-open trees |
| `edit_files` | true on staged copies |
| `api_help` | true, opt-in |
| `tv_open` | false |

Console encrypt, mount, import, USB export, and `tv_open` are reported true only on the PS5 manager build. Hardware success is still unverified.

The UI must hide runnable controls for false capabilities, or show them disabled.

## Routes

### `GET /v1/status`

```json
{
  "product": "velocity-savemgr",
  "version": "0.3.0",
  "contract": "v1",
  "environment": "host-preview",
  "hardware_verified": false,
  "adapter": "host-fixture",
  "session_required": false,
  "http_port": 8888,
  "discovery": "udp-beacon",
  "discovery_port": 8798,
  "key_helper_port": 0,
  "key_helper_listening": false,
  "key_helper_derive": false,
  "instance_id": "9f3c1a07d2b84e61",
  "build_id": "20261214-220500"
}
```

`instance_id` is random for each manager process start. `build_id` is the UTC stamp from the build that produced this manager. A send script uses `instance_id` to confirm a new process is the one answering.

On the resident PS5 manager, `key_helper_listening` is true when the local Velocity key helper is bound. The helper port is `8887`. `key_helper_derive` is true only when that process could reach the console derivation call. Host preview keeps all three values false or zero. Desktop pairing uses the Velocity API `pairing-keys` job instead of this helper. `hardware_verified` stays false.

Discovery details are in `docs/discovery.md`.

### `POST /v1/shutdown`

Stops this manager so a newer payload can bind the same port. Requires the header `X-Velocity-Confirm: shutdown`. A missing or different value returns `400`.

```json
{ "stopping": true }
```

The response is sent before the listen socket closes. A job in `running` or `queued`, or a mounted save, returns `409` and the manager keeps serving. `GET` returns `405`.

A newly started resident payload or home-screen app asks the current manager on `127.0.0.1:8888` to stop before it binds the port. If the port is held by something else, or the running manager refuses, the new process logs the reason and exits without rewriting `status.json`.

### `POST /v1/tv/open`

Asks the console manager to open `http://127.0.0.1:<port>/tv` in the console browser. Requires the header `X-Velocity-Confirm: tv`. A missing or different value returns `400`. The route never accepts a URL from the caller. Host preview returns `501`. A failed open is logged and reported. The manager keeps running.

### `GET /v1/capabilities`

### `GET /v1/users`

Each user may include `account_id` when a matching local save PARAM.SFO has one, or when the console user service returns one. `account_source` is `console`, `save`, or empty. `save_count` and `title_count` count that user's catalog saves and distinct title IDs. On a console build the username comes from `username.dat` when that file is readable. Game names come from `/user/appmeta/<title_id>/param.json` when that file has a title name.

### `GET /tv`

Serves the controller page. It uses the same local API as the computer dashboard.

### `GET /v1/saves`

Optional query:

- `uid`: filter by user
- `platform`: `ps5` or `ps4`

Save records include detected `title_id`, `account_id`, `container_kind`, and `header_hex` when PARAM.SFO or a save header can be read.

### `GET /v1/saves/{id}`

`{id}` must match `[A-Za-z0-9_-]+`. Path traversal is rejected with `INVALID_REQUEST`. Detail includes the same detected identity fields.

### `GET /v1/saves/{id}/archive`

Downloads the save as a ZIP. A single encrypted image is stored as that file, with a PS4 `.bin` key when one is present. A save directory is stored as its files.

### `GET /v1/saves/{id}/files`

Lists files in the open save tree. Encrypted images that are not yet decrypted return `needs_decrypt: true`.

### `GET /v1/saves/{id}/files/{path}`

Downloads one file from the open or staged tree.

### `POST /v1/saves/{id}/files/{path}`

Writes a replacement or new file into the staged tree. Original console saves stay untouched until import.

### `POST /v1/uploads`

Body is the raw save bytes. Optional header `X-Filename` is the original file name and must be a safe basename.

The manager streams the file under the process save-files directory, then reads headers and PARAM.SFO. The response is that identity record plus an `upl-...` id that jobs can use as `save_id`. Encrypted images decrypt immediately on a console build. PS4 images without a matching `.bin` fail closed and report `needs_bin_key`.

### `GET /v1/uploads` and `GET /v1/uploads/{id}`

Lists or returns uploaded saves and their detected identity.

### `POST /v1/accounts/lookup`

```json
{ "username": "preview-a" }
```

Matches a local PlayStation username or uid and returns that user's account ID. A 16-character hex string is treated as an account ID. Unknown names return `404`. This lookup stays on the local catalog. It does not call a remote PSN service.

### `GET /v1/usb`

Lists USB presence. Console scans `/mnt/usb0` and `/mnt/usb1`.

### `POST /v1/jobs`

Submits a local worker job.

```json
{
  "operation": "inspect",
  "save_id": "sav-ps5-alpha-1"
}
```

`save_id` may be a catalog save or an upload id. Resign accepts `username` or `account_id`. A username is resolved from the local catalog. Reregion still needs the new `title_id`. Detected PPSA is the current title, not the rewrite target.

Encrypt, resign, and reregion run against the staged save tree. If that tree is missing, the manager decrypts or copies the save there first. After a completed resign or reregion, the rewritten tree is copied back to the staged folder, so Browse shows the new `TITLE_ID` or `ACCOUNT_ID`. Encrypt then rebuilds from that staged tree. Original catalog files stay untouched until import.

The manager maps the save to an absolute path and runs the Velocity Worker job contract in-process. The response is the worker result JSON.

### `GET /v1/jobs`

Lists recent jobs. Each item includes `job_id`, `operation`, `save_id`, `state`, and `error` with `code`, `message`, and `detail`.

### `GET /v1/jobs/{id}` and `GET /v1/jobs/{id}/result`

Returns the stored worker result. A failed job body keeps the worker `error.code`, `error.message`, and `error.detail`. An empty body is not a successful result.

### `POST /v1/jobs/{id}/cancel`

Marks a non-terminal job cancelled. Host preview jobs currently finish before the response, so cancel is mostly a contract route.

### `GET /v1/manager`

Reports `idle`, `local`, or `api`, plus API help state. Device tokens are not returned.

### `GET /v1/api-help` and `POST /v1/api-help`

Local-only is the default.

```json
{
  "enabled": true,
  "broker_url": "https://api.vty.dev",
  "enroll_token": "enroll-token"
}
```

`enroll_token` is an optional broker enroll token. The console payload enrolls against `https://api.vty.dev` with no shared secret and stores only its device token. A pasted token is stored with mode `0600` and sent only when enrolling. `GET /v1/api-help` reports `enroll_token_set` and never returns a token. Loopback HTTP is accepted for the local fixture. Any other broker URL must be `https://`. If the broker is unreachable or the certificate fails, local jobs keep working.

### `POST /v1/saves/{id}/decrypt`, `/mount`, `/unmount`

Decrypt stages a readable tree. Host decrypt of already-open trees copies files. Encrypted-image decrypt and mount stay console-only. Later encrypt, resign, and reregion jobs use that staged tree.

### `POST /v1/usb/export`

```json
{ "save_id": "sav-ps5-alpha-1", "usb_id": "usb0", "mode": "encrypted" }
```

Console-only. PS4 encrypted export includes the `.bin` companion when present.

### `POST /v1/import`

```json
{ "save_id": "sav-ps5-alpha-1", "uid": "10000001", "overwrite": false }
```

Console-only. Writes into the chosen user after an overwrite check. Hardware success is not claimed.

### `POST /v1/backup`

```json
{ "save_id": "sav-ps5-alpha-1", "destination": "local" }
```

`destination` is `local`, `usb`, `ftp`, or `drive`. A whole title uses `title_id`. Drive stages a ZIP for browser upload.

### `GET /v1/backup/settings` and `POST /v1/backup/settings`

Stores local, USB, FTP, Drive folder, and `keep_last` values in `backup.json` under the manager data folder. FTP passwords are not returned.

### `GET /v1/backup/drive`, `GET /v1/backup/{id}/archive`, `POST /v1/backup/{id}/drive-done`

Browser-mediated Drive upload queue.

## Compatibility routes

`POST /v1/decrypt`, `POST /v1/encrypt`, and `POST /v1/resign` accept `{ "save_id": "..." }` and run the same job path. Resign also accepts `username`. Host encrypt returns `NOT_IMPLEMENTED`.

## Bounds

- JSON requests, headers included: 64 KiB
- Upload body: 256 MiB, streamed to disk
- JSON strings used by this contract: 4096 bytes
- Save ids: 64 bytes, `[A-Za-z0-9_-]`
- Query values: 64 bytes
- Upload filename: 95 bytes, no `/`, `\`, `..`, or `%`

## Out of this contract version

- Velocity accounts
- Recorded console HTTPS claim of a pairing-key job
- Auto-backup watcher

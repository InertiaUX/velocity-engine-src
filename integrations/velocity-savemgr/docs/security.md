# Velocity manager security notes

The manager is a local process. It does not keep a cloud vault.

## Trust boundary

- Host preview binds `127.0.0.1` by default.
- Console manager binds the LAN on port 8888.
- Any client that can reach the manager can use the dashboard and local API. There is no pairing code and no Velocity account.
- Fixture data is synthetic. Do not point the host preview at real player saves.
- Device tokens stay out of request logs.
- The UDP presence beacon on port 8798 does not include save data.
- Desktop discovery confirms a beacon with `GET /v1/status` and only accepts local, loopback, or link-local addresses.
- `POST /v1/shutdown` stops the manager only when the request carries `X-Velocity-Confirm: shutdown`. A page on another site cannot add that header from a browser without a preflight the manager does not allow. The route is still reachable by any client on the local network, the same as the rest of the API. Shutdown is refused while a job is running or a save is mounted.
- `POST /v1/tv/open` needs `X-Velocity-Confirm: tv`. It opens only this manager's loopback `/tv` address. The request body cannot choose the URL. Account IDs are not written to the manager log. The log records how many user lookups resolved.

## Input handling

- Save ids accept only `[A-Za-z0-9_-]`.
- Paths containing `..`, `\`, or encoded traversal are rejected.
- JSON parsing is bounded by depth, key count, item count, and string length.
- JSON request size is capped at 64 KiB.
- Uploads need a safe filename. Large images stream to disk under the process save-files directory. The original filename is not used as a path outside that folder.
- Staged edits write copies. Original console saves stay untouched until an explicit import.

## Jobs

- Original save paths are staged by the worker. The manager does not rewrite originals in place as the first step.
- Capability flags stay honest. Host encrypt and encrypted-image decrypt are unavailable.
- Save identity is read from local PARAM.SFO and file headers. Username lookup uses the local user catalog and save ACCOUNT_ID values.
- PS4 images need a matching `.bin` companion. Missing keys fail closed.
- A successful host preview is not a console result.

## Backups

- Local and USB ZIPs can prune with `keep_last`.
- FTP uses user-supplied host, port, credentials, and remote path. TLS FTP is not in this slice.
- Google Drive uses the computer browser. Console-side Drive HTTPS stays closed.

## API help

- Off by default.
- Outbound only.
- If the broker is unreachable, local mode keeps working.
- Loopback HTTP is allowed for the local broker fixture.
- Any other broker URL must be HTTPS. The host manager verifies the certificate.
- API help status never returns a device token. Console workers enroll with no shared secret. The submit token stays with operator tools that queue save jobs and download results. Desktop pairing does not use that token.
- Artifact download and upload check SHA-256.
- API help runs off the dashboard loop so local save jobs stay first.
- The console payload uses BearSSL for HTTPS. A compiled client is not a recorded console HTTPS run. Each console enrolls itself on startup with no shared secret, stores its own device token, and does not log that token.

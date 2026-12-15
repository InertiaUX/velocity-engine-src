# Console discovery

Velocity managers announce that they are running so Velocity Desktop can notice them on the local network.

This is a Velocity-owned contract. It is not an upstream search protocol.

## Ports

- HTTP dashboard and local API: `8888`
- UDP presence beacon: `8798`

The product URL stays `http://<host>:8888`.

## Beacon

After the manager HTTP server is listening, it sends a JSON datagram about every two seconds.

Host preview bound to loopback announces only to `127.0.0.1:8798`. A console manager bound to the LAN also announces to:

- `255.255.255.255:8798`
- the local `/24` broadcast address when a LAN IPv4 address is known

Example:

```json
{
  "product": "velocity-engine",
  "service": "velocity-savemgr",
  "payload": "velocity-engine",
  "version": "0.3.0",
  "contract": "v1",
  "environment": "ps5-unverified",
  "http_port": 8888,
  "discovery_port": 8798,
  "hardware_verified": false
}
```

Host preview uses `"product": "velocity-savemgr"` and `"payload": "host-preview"`.

The beacon never includes save data.

Desktop uses the UDP source address as the console address, then confirms with `GET /v1/status`. A beacon without a matching Velocity status is not treated as a running engine.

## What discovery can prove

- A process answered as Velocity SaveMgr on a local address.
- The reported environment, adapter, and version.

It cannot prove:

- that a stock console without Velocity is present
- that hardware save APIs work
- that a client opened the dashboard

Host preview is a development process. It is not a hardware result.

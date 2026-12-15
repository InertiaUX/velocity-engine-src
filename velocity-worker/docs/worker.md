# Worker HTTP runtime

Velocity Worker can stay resident and accept the same job contract over HTTP. This is the console worker path. It is Velocity-owned and does not speak another product's routes.

## Listen address

| Runtime | Default bind | Default port |
|---|---|---|
| Host CLI `worker` | `127.0.0.1` | `8090` |
| PS5 payload or PPSA app | `0.0.0.0` | `8090` |

Override with:

- `VELOCITY_WORKER_BIND`
- `VELOCITY_WORKER_PORT`
- `VELOCITY_WORKER_TOKEN`

If a token is set, every route except `GET /v1/health` requires `Authorization: Bearer <token>`.

## Routes

| Method | Path | Result |
|---|---|---|
| `GET` | `/v1/health` | Worker version and job contract |
| `GET` | `/v1/capabilities` | Adapter operations and `implemented` flags |
| `POST` | `/v1/jobs` | Runs one job and returns the contract result JSON |

Jobs run one at a time. The body is the same JSON accepted by `velocity-worker run`.

Host:

```sh
./build/velocity-worker worker
curl -s http://127.0.0.1:8090/v1/health
```

## Console behavior

The payload ELF starts the manager on port 8888 unless it is launched with `--oneshot` or a job-file path. The Stage 1 home-screen eboot does not start the manager. Raw worker HTTP on 8090 remains a development path for the worker CLI.

A listening worker is not a verified hardware result until a real console run is recorded.

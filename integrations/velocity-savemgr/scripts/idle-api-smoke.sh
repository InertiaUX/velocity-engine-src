#!/bin/sh
set -eu

ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
REPO="$(CDPATH= cd -- "$ROOT/../.." && pwd)"
MGR="${VELOCITY_MGR_BIN:-$ROOT/build/velocity-savemgr}"
API="${VELOCITY_API_BIN:-$REPO/services/velocity-api/build/velocity-api}"
CACHE_MGR="$HOME/Library/Caches/velocity-savemgr-build/velocity-savemgr"
CACHE_API="$HOME/Library/Caches/velocity-api-build/velocity-api"
FIXTURE="$ROOT/fixtures/saves/sav-ps5-alpha-1"

usable() {
  [ -f "$1" ]
}

if ! usable "$MGR" && usable "$CACHE_MGR"; then
  MGR="$CACHE_MGR"
fi
if ! usable "$API" && usable "$CACHE_API"; then
  API="$CACHE_API"
fi
if ! usable "$MGR"; then
  cmake -S "$ROOT" -B "$HOME/Library/Caches/velocity-savemgr-build" -G Ninja -DCMAKE_BUILD_TYPE=Debug
  cmake --build "$HOME/Library/Caches/velocity-savemgr-build" -j4
  MGR="$CACHE_MGR"
fi
if ! usable "$API"; then
  cmake -S "$REPO/services/velocity-api" -B "$HOME/Library/Caches/velocity-api-build" -G Ninja -DCMAKE_BUILD_TYPE=Debug
  cmake --build "$HOME/Library/Caches/velocity-api-build" -j4
  API="$CACHE_API"
fi

API_PORT="${VELOCITY_API_PORT:-8790}"
MGR_PORT="${VELOCITY_MGR_PORT:-8888}"
"$API" --bind 127.0.0.1 --port "$API_PORT" --data-dir "${VELOCITY_API_DATA_DIR:-/tmp/velocity-api-idle-smoke}" >/tmp/velocity-api-smoke.log 2>&1 &
API_PID=$!
"$MGR" --bind 127.0.0.1 --port "$MGR_PORT" --fixtures "$ROOT/fixtures" >/tmp/velocity-mgr-smoke.log 2>&1 &
MGR_PID=$!
cleanup() {
  kill "$API_PID" "$MGR_PID" 2>/dev/null || true
}
trap cleanup EXIT

i=0
while [ "$i" -lt 40 ]; do
  if curl -sf "http://127.0.0.1:$MGR_PORT/v1/status" | grep -q '0.3.0'; then
    break
  fi
  i=$((i + 1))
  sleep 0.25
done
if ! curl -sf "http://127.0.0.1:$MGR_PORT/v1/status" | grep -q '0.3.0'; then
  echo "manager 0.3.0 is not listening on $MGR_PORT" >&2
  cat /tmp/velocity-mgr-smoke.log >&2 || true
  exit 1
fi
curl -s -X POST "http://127.0.0.1:$MGR_PORT/v1/api-help" \
  -H 'Content-Type: application/json' \
  -d "{\"enabled\":true,\"broker_url\":\"http://127.0.0.1:$API_PORT\"}" >/tmp/velocity-api-help.json

JOB="$(curl -s -X POST "http://127.0.0.1:$API_PORT/v1/jobs" -H 'Content-Type: application/json' -d "{\"platform\":\"ps5\",\"operation\":\"inspect\",\"inputs\":[{\"id\":\"fixture\",\"local_path\":\"$FIXTURE\"}]}")"
JOB_ID="$(printf '%s' "$JOB" | python3 -c 'import json,sys; print(json.load(sys.stdin)["job_id"])')"

i=0
while [ "$i" -lt 20 ]; do
  JOB_JSON="$(curl -s "http://127.0.0.1:$API_PORT/v1/jobs/$JOB_ID")"
  STATE="$(printf '%s' "$JOB_JSON" | python3 -c 'import json,sys; print(json.load(sys.stdin).get("state",""))')"
  RESULT_STATE="$(printf '%s' "$JOB_JSON" | python3 -c 'import json,sys; d=json.load(sys.stdin); r=d.get("result") or {}; print(r.get("state",""))')"
  if [ "$STATE" = "completed" ] && [ "$RESULT_STATE" = "completed" ]; then
    echo "idle API help claimed $JOB_ID"
    exit 0
  fi
  if [ "$STATE" = "failed" ] || [ "$STATE" = "completed" ]; then
    echo "idle API help finished $JOB_ID without a completed result" >&2
    printf '%s\n' "$JOB_JSON" >&2
    exit 1
  fi
  i=$((i + 1))
  sleep 1
done

echo "idle API help did not complete $JOB_ID" >&2
curl -s "http://127.0.0.1:$API_PORT/v1/jobs/$JOB_ID" >&2 || true
exit 1

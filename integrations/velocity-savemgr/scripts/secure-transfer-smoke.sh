#!/bin/sh
set -eu

ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
REPO="$(CDPATH= cd -- "$ROOT/../.." && pwd)"
MGR="${VELOCITY_MGR_BIN:-$ROOT/build/velocity-savemgr}"
API="${VELOCITY_API_BIN:-$REPO/services/velocity-api/build/velocity-api}"
CACHE_MGR="$HOME/Library/Caches/velocity-savemgr-build/velocity-savemgr"
CACHE_API="$HOME/Library/Caches/velocity-api-build/velocity-api"
FIXTURE="$ROOT/fixtures/saves/sav-ps5-alpha-1"
API_PORT="${VELOCITY_API_TLS_PORT:-18796}"
MGR_PORT="${VELOCITY_MGR_TLS_PORT:-18797}"
DATA="$(mktemp -d /tmp/velocity-secure-xfer.XXXXXX)"
CERT="$DATA/cert.pem"
KEY="$DATA/key.pem"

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

openssl req -x509 -newkey rsa:2048 -sha256 -days 2 -nodes \
  -keyout "$KEY" -out "$CERT" \
  -subj "/CN=127.0.0.1" \
  -addext "subjectAltName=IP:127.0.0.1,DNS:localhost" >/dev/null 2>&1

"$API" --bind 127.0.0.1 --port "$API_PORT" --data-dir "$DATA/api" --tls-cert "$CERT" --tls-key "$KEY" \
  >"$DATA/api.log" 2>&1 &
API_PID=$!
VELOCITY_API_CA="$CERT" "$MGR" --bind 127.0.0.1 --port "$MGR_PORT" --fixtures "$ROOT/fixtures" \
  >"$DATA/mgr.log" 2>&1 &
MGR_PID=$!
cleanup() {
  kill "$API_PID" "$MGR_PID" 2>/dev/null || true
  rm -rf "$DATA"
}
trap cleanup EXIT

i=0
while [ "$i" -lt 30 ]; do
  if curl -sf "http://127.0.0.1:$MGR_PORT/v1/status" | grep -q '0.3.0' &&
     curl -sf --cacert "$CERT" "https://127.0.0.1:$API_PORT/v1/health" | grep -q '"tls":true'; then
    break
  fi
  i=$((i + 1))
  sleep 0.1
done

if curl -s -X POST "http://127.0.0.1:$MGR_PORT/v1/api-help" \
  -H 'Content-Type: application/json' \
  -d '{"enabled":true,"broker_url":"http://example.invalid:8790"}' | grep -q '"api_help_enabled":true'; then
  echo "non-loopback HTTP broker URL should be rejected" >&2
  exit 1
fi

curl -s -X POST "http://127.0.0.1:$MGR_PORT/v1/api-help" \
  -H 'Content-Type: application/json' \
  -d "{\"enabled\":true,\"broker_url\":\"https://127.0.0.1:$API_PORT\"}" >/dev/null

SHA="$(printf 'artifact-bytes-for-transfer' | shasum -a 256 | awk '{print $1}')"
ART="$(curl -s --cacert "$CERT" -X POST "https://127.0.0.1:$API_PORT/v1/artifacts" \
  -H 'X-Velocity-Name: PARAM.SFO' -H "X-Velocity-Sha256: $SHA" --data-binary 'artifact-bytes-for-transfer')"
ART_ID="$(printf '%s' "$ART" | python3 -c 'import json,sys; print(json.load(sys.stdin)["artifact_id"])')"
mkdir -p /tmp/velocity-savemgr/out/api-1
JOB="$(curl -s --cacert "$CERT" -X POST "https://127.0.0.1:$API_PORT/v1/jobs" -H 'Content-Type: application/json' \
  -d "{\"platform\":\"ps5\",\"operation\":\"inspect\",\"inputs\":[{\"id\":\"fixture\",\"artifact_id\":\"$ART_ID\"}]}")"
JOB_ID="$(printf '%s' "$JOB" | python3 -c 'import json,sys; print(json.load(sys.stdin)["job_id"])')"

START="$(python3 -c 'import time; print(time.time())')"
curl -s -X POST "http://127.0.0.1:$MGR_PORT/v1/jobs" \
  -H 'Content-Type: application/json' \
  -d '{"operation":"inspect","save_id":"sav-ps5-alpha-1"}' >/dev/null
STATUS_MS="$(python3 -c "import time,urllib.request; t=time.time(); urllib.request.urlopen('http://127.0.0.1:$MGR_PORT/v1/status').read(); print(int((time.time()-t)*1000))")"
LOCAL_MS="$(python3 -c "import time; print(int((time.time()-float('$START'))*1000))")"

i=0
while [ "$i" -lt 25 ]; do
  JOB_JSON="$(curl -s --cacert "$CERT" "https://127.0.0.1:$API_PORT/v1/jobs/$JOB_ID")"
  STATE="$(printf '%s' "$JOB_JSON" | python3 -c 'import json,sys; print(json.load(sys.stdin).get("state",""))')"
  RESULT_STATE="$(printf '%s' "$JOB_JSON" | python3 -c 'import json,sys; d=json.load(sys.stdin); r=d.get("result") or {}; print(r.get("state",""))')"
  if [ "$STATE" = "completed" ] || [ "$STATE" = "failed" ]; then
    echo "https transfer claimed $JOB_ID state=$STATE result=$RESULT_STATE local_job_ms=$LOCAL_MS status_ms=$STATUS_MS"
    if [ "$STATE" != "completed" ] || [ "$RESULT_STATE" != "completed" ]; then
      echo "API help did not finish the claimed job" >&2
      printf '%s\n' "$JOB_JSON" >&2
      exit 1
    fi
    if [ "$STATUS_MS" -gt 1000 ]; then
      echo "dashboard status stalled during API transfer" >&2
      exit 1
    fi
    exit 0
  fi
  i=$((i + 1))
  sleep 0.2
done

echo "https API help did not finish $JOB_ID" >&2
curl -s --cacert "$CERT" "https://127.0.0.1:$API_PORT/v1/jobs/$JOB_ID" >&2 || true
cat "$DATA/mgr.log" >&2 || true
exit 1

#!/usr/bin/env bash
# Send velocity-engine.elf to a payload loader that is already running.
# Copies the ELF to a path without spaces because some send helpers do not
# quote the payload path. This script does not install or start a loader.
#
# Success means the manager that answers on the dashboard port is a new
# process: /v1/status must report an instance_id different from the one seen
# before the send. A manager that answers without an instance_id predates
# replace support and needs a console restart before a resend.
# PS5_MANAGER_PORT selects the dashboard port. The product default is 8888.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
HOST="${PS5_HOST:-}"
PORT="${PS5_PORT:-9021}"
MANAGER_PORT="${PS5_MANAGER_PORT:-8888}"
ELF="${1:-$ROOT/dist/velocity-engine.elf}"
TMP=""
LOG_BEFORE=""

cleanup() {
  if [[ -n "$TMP" ]]; then
    rm -f "$TMP"
  fi
  if [[ -n "$LOG_BEFORE" ]]; then
    rm -f "$LOG_BEFORE"
  fi
}
trap cleanup EXIT

if [[ -z "$HOST" ]]; then
  echo "Set PS5_HOST to the console address." >&2
  exit 2
fi
if [[ ! -f "$ELF" ]]; then
  echo "Payload ELF not found: $ELF" >&2
  exit 1
fi

port_open() {
  if command -v nc >/dev/null 2>&1; then
    nc -z -w 2 "$1" "$2" >/dev/null 2>&1
  else
    (exec 3<>"/dev/tcp/$1/$2") >/dev/null 2>&1
  fi
}

json_field() {
  # json_field <json> <field>
  printf '%s' "$1" | sed -n "s/.*\"$2\"[[:space:]]*:[[:space:]]*\"\([^\"]*\)\".*/\1/p"
}

fetch_log() {
  curl -sS -m 8 --user anonymous: "ftp://${HOST}:2121/data/velocity/manager.log" 2>/dev/null || true
}

if ! port_open "$HOST" "$PORT"; then
  echo "Loader port ${PORT} is closed on ${HOST}." >&2
  exit 1
fi

if curl -fsS -m 2 "http://${HOST}:8082/api/status" >/dev/null 2>&1 || port_open "$HOST" 8082; then
  echo "Another save manager is answering on port 8082. Stop it before sending Velocity." >&2
  exit 1
fi

PREV_INSTANCE=""
if port_open "$HOST" "$MANAGER_PORT"; then
  PREV_STATUS="$(curl -fsS -m 3 "http://${HOST}:${MANAGER_PORT}/v1/status" 2>/dev/null || true)"
  PREV_INSTANCE="$(json_field "$PREV_STATUS" instance_id)"
  PREV_PRODUCT="$(json_field "$PREV_STATUS" product)"
  if [[ "$PREV_PRODUCT" != "velocity-savemgr" ]]; then
    echo "Port ${MANAGER_PORT} is open but is not a Velocity manager. Not sending." >&2
    exit 1
  fi
  if [[ -z "$PREV_INSTANCE" ]]; then
    echo "The manager on port ${MANAGER_PORT} predates replace support. Restart the console, then send again." >&2
    exit 1
  fi
  echo "Replacing manager instance ${PREV_INSTANCE}"
fi

LOG_BEFORE="$(mktemp "${TMPDIR:-/tmp}/velocity-manager-log.XXXXXX")"
fetch_log > "$LOG_BEFORE" || true

TMP="$(mktemp "${TMPDIR:-/tmp}/velocity-engine.XXXXXX.elf")"
cp "$ELF" "$TMP"

set +e
if command -v socat >/dev/null 2>&1; then
  socat -t 8 - "TCP:${HOST}:${PORT}" < "$TMP"
  send_rc=$?
elif command -v nc >/dev/null 2>&1; then
  nc -w 8 "$HOST" "$PORT" < "$TMP"
  send_rc=$?
else
  echo "Need socat or nc to send the payload." >&2
  exit 1
fi
set -e
if [[ "$send_rc" -ne 0 ]]; then
  echo "Send helper exited ${send_rc}. Checking whether a new manager answered anyway." >&2
fi

echo "Waiting for a new manager on http://${HOST}:${MANAGER_PORT}/v1/status"
for _ in $(seq 1 30); do
  STATUS="$(curl -fsS -m 2 "http://${HOST}:${MANAGER_PORT}/v1/status" 2>/dev/null || true)"
  INSTANCE="$(json_field "$STATUS" instance_id)"
  if [[ -n "$INSTANCE" && "$INSTANCE" != "$PREV_INSTANCE" ]]; then
    echo "$STATUS"
    echo "build_id: $(json_field "$STATUS" build_id)"
    echo "instance_id: $INSTANCE"
    echo "manager.log from this start:"
    fetch_log | awk -v before="$(wc -l < "$LOG_BEFORE" | tr -d ' ')" 'NR > before'
    exit 0
  fi
  sleep 0.5
done

echo "No new manager instance answered on port ${MANAGER_PORT}." >&2
if [[ -n "$PREV_INSTANCE" ]]; then
  echo "The previous manager (${PREV_INSTANCE}) may still be the one answering." >&2
fi
exit 1

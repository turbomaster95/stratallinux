#!/usr/bin/env bash
set -Eeuo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
for command in "$ROOT/stratbd" "$ROOT/strat" "$ROOT/strata-ctl"; do [[ -x "$command" ]] || { printf 'Missing executable: %s\n' "$command" >&2; exit 1; }; done
command -v fusermount3 >/dev/null || { printf 'fusermount3 is required\n' >&2; exit 1; }
[[ -c /dev/fuse ]] || { printf '/dev/fuse is unavailable\n' >&2; exit 1; }
TEMP="$(mktemp -d /tmp/strata-fuse-test.XXXXXX)"
PID=""
cleanup() { if mountpoint -q "$TEMP/mnt"; then fusermount3 -u "$TEMP/mnt" || true; fi; if [[ -n "$PID" ]]; then kill "$PID" 2>/dev/null || true; wait "$PID" 2>/dev/null || true; fi; rm -rf "$TEMP"; }
trap cleanup EXIT
mkdir -p "$TEMP/root/test/bin" "$TEMP/root/second/bin" "$TEMP/mnt"
printf '#!/bin/sh\necho strata-fuse-priority-10\n' > "$TEMP/root/test/strata-smoke-command"
printf '#!/bin/sh\necho strata-fuse-priority-20\n' > "$TEMP/root/second/strata-smoke-command"
chmod 0755 "$TEMP/root/test/strata-smoke-command" "$TEMP/root/second/strata-smoke-command"
for root in test second; do cp -L /bin/sh "$TEMP/root/$root/bin/sh"; while IFS= read -r lib; do [[ -n "$lib" ]] || continue; mkdir -p "$TEMP/root/$root$(dirname "$lib")"; cp -L "$lib" "$TEMP/root/$root$lib"; done < <(ldd /bin/sh | sed -nE 's/.*=> (\/[^ ]+).*/\1/p; s/^[[:space:]]*(\/[^ ]+).*/\1/p'); done
cat > "$TEMP/strata.conf" <<CONFIG
[global]
socket=$TEMP/stratbd.sock
runtime=$TEMP

[stratum test]
enabled=true
priority=10
root=$TEMP/root/test

[stratum second]
enabled=true
priority=20
root=$TEMP/root/second
CONFIG
export STRATA_CONFIG="$TEMP/strata.conf" STRATA_STRAT_PATH="$ROOT/strat" STRATA_BIN_PATH="$TEMP/mnt"
"$ROOT/stratbd" -f "$TEMP/mnt" &
PID=$!
for _ in $(seq 1 100); do mountpoint -q "$TEMP/mnt" && break; kill -0 "$PID" 2>/dev/null || { printf 'stratbd exited before mounting\n' >&2; exit 1; }; sleep 0.05; done
mountpoint -q "$TEMP/mnt" || { printf 'stratbd did not mount in time\n' >&2; exit 1; }
[[ -L "$TEMP/mnt/strata-smoke-command" ]] || { printf 'expected command stub is missing\n' >&2; exit 1; }
[[ "$(readlink "$TEMP/mnt/strata-smoke-command")" == "$ROOT/strat" ]] || { printf 'command stub points to an unexpected target\n' >&2; exit 1; }
OUTPUT="$("$TEMP/mnt/strata-smoke-command")"
[[ "$OUTPUT" == "strata-fuse-priority-10" ]] || { printf 'priority resolution failed: %s\n' "$OUTPUT" >&2; exit 1; }
STRATA_CONFIG="$TEMP/strata.conf" "$ROOT/strata-ctl" disable test
sleep 0.1
OUTPUT="$("$TEMP/mnt/strata-smoke-command")"
[[ "$OUTPUT" == "strata-fuse-priority-20" ]] || { printf 'configuration reload failed: %s\n' "$OUTPUT" >&2; exit 1; }
printf 'FUSE smoke test passed: stub discovery, strat dispatch, priority resolution, and live configuration reload.\n'

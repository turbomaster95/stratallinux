#!/usr/bin/env bash
set -Eeuo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
if (( EUID != 0 )); then printf 'dispatch smoke test skipped: chroot execution requires root.\n'; exit 0; fi
TMP="$(mktemp -d /tmp/strata-dispatch-test.XXXXXX)"
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$TMP/root1/bin" "$TMP/root2/bin" "$TMP/bin"
printf '#!/bin/sh\necho priority-one\n' > "$TMP/root1/dispatch-test"
printf '#!/bin/sh\necho priority-two\n' > "$TMP/root2/dispatch-test"
chmod 0755 "$TMP/root1/dispatch-test" "$TMP/root2/dispatch-test"
for root in root1 root2; do cp -L /bin/sh "$TMP/$root/bin/sh"; while IFS= read -r lib; do [[ -n "$lib" ]] || continue; mkdir -p "$TMP/$root$(dirname "$lib")"; cp -L "$lib" "$TMP/$root$lib"; done < <(ldd /bin/sh | sed -nE 's/.*=> (\/[^ ]+).*/\1/p; s/^[[:space:]]*(\/[^ ]+).*/\1/p'); done
ln -s "$ROOT/strat" "$TMP/bin/dispatch-test"
ln -s /bin/sh "$TMP/root1/escaped-command"
cat > "$TMP/strata.conf" <<CONFIG
[global]
socket=$TMP/socket
runtime=$TMP

[stratum first]
enabled=true
priority=10
root=$TMP/root1

[stratum second]
enabled=true
priority=20
root=$TMP/root2
CONFIG
if STRATA_CONFIG="$TMP/strata.conf" "$ROOT/strat" verify escaped-command >/dev/null 2>&1; then printf 'resolver accepted a symlink escaping the stratum root\n' >&2; exit 1; fi
OUTPUT="$(STRATA_CONFIG="$TMP/strata.conf" STRATA_BIN_PATH="$TMP/bin" "$TMP/bin/dispatch-test")"
[[ "$OUTPUT" == priority-one ]] || { printf 'unexpected dispatch result: %s\n' "$OUTPUT" >&2; exit 1; }
printf 'dispatch smoke test passed: symlink invocation, chroot execution, and priority selection.\n'

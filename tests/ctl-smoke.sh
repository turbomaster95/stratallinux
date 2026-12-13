#!/usr/bin/env bash
set -Eeuo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
TMP="$(mktemp -d /tmp/strata-ctl-test.XXXXXX)"
trap 'rm -rf "$TMP"' EXIT
cp "$ROOT/tests/strata.conf" "$TMP/strata.conf"
STRATA_CONFIG="$TMP/strata.conf" "$ROOT/strata-ctl" disable test
grep -q '^enabled=false$' "$TMP/strata.conf"
STRATA_CONFIG="$TMP/strata.conf" "$ROOT/strata-ctl" enable test
grep -q '^enabled=true$' "$TMP/strata.conf"
mkdir -p "$TMP/source/bin"
printf '#!/bin/sh\nexit 0\n' > "$TMP/source/bin/example"
chmod 0755 "$TMP/source/bin/example"
ln -s example "$TMP/source/bin/example-link"
STRATA_STATE_DIR="$TMP/state" "$ROOT/strata-ctl" fetch imported "$TMP/source"
test -x "$TMP/state/ro/imported/bin/example"
test "$(readlink "$TMP/state/ro/imported/bin/example-link")" = example
STRATA_CONFIG="$TMP/strata.conf" "$ROOT/strata-ctl" check-config >/dev/null
printf 'strata-ctl smoke test passed: enable, disable, local fetch, and config validation.\n'

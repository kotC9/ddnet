#!/bin/bash
# Run a client against the dev server (client.cfg). With no DISPLAY it runs
# headless under xvfb, like the smoke tests. "mini" as the first word runs
# the scripted mini test client instead of the real one.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"

if [ "${1:-}" = mini ]; then
	shift
	exec ./build/minetee_client 192.168.1.127:8303 --name minicli --seconds 15 "$@"
fi

# prefer the Release build when build_client_release.sh has produced one
BIN=./build-cli/DDNet
[ -x ./build-cli-rel/DDNet ] && BIN=./build-cli-rel/DDNet

if [ -z "${DISPLAY:-}" ] && command -v xvfb-run >/dev/null; then
	exec xvfb-run -a "$BIN" -f "$ROOT/scripts/minetee/client.cfg" "$@"
else
	exec "$BIN" -f "$ROOT/scripts/minetee/client.cfg" "$@"
fi

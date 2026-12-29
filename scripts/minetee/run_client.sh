#!/bin/bash
# Run a client against the dev server (client.cfg). With no DISPLAY it runs
# headless under xvfb, like the smoke tests. "mini" as the first word runs
# the scripted mini test client instead of the real one.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"

if [ "${1:-}" = mini ]; then
	shift
	exec ./build/minetee_client localhost:8303 --name minicli --seconds 15 "$@"
fi

if [ -z "${DISPLAY:-}" ] && command -v xvfb-run >/dev/null; then
	exec xvfb-run -a ./build-cli/DDNet -d . -h -f "$ROOT/scripts/minetee/client.cfg" "$@"
else
	exec ./build-cli/DDNet -d . -f "$ROOT/scripts/minetee/client.cfg" "$@"
fi

#!/bin/bash
# Run the MineTee dev server on :8303 (server.cfg), generating the map if it
# is missing. REGEN=1 deletes the saved map first so it gets regenerated from
# the seed. Extra args go to DDNet-Server as-is.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"
# no -d: modern DDNet parses data itself; unknown args become console commands
[ "${REGEN:-0}" = 1 ] && rm -f maps/mtest.map mtest.map
exec ./build/DDNet-Server -f "$ROOT/scripts/minetee/server.cfg" "$@"

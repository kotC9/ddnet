#!/bin/bash
# Build the real DDNet client in Release (fast, fit for actually playing)
# into build-cli-rel/. Debug stays in build-cli/ via build_client.sh.
set -euo pipefail
cd "$(dirname "$0")/../.."

# configure once; tweak flags only on a fresh build dir
[ -f build-cli-rel/build.ninja ] || cmake -G Ninja -B build-cli-rel \
	-DCMAKE_BUILD_TYPE=Release -DCLIENT=ON -DTOOLS=OFF \
	-DDOWNLOAD_GTEST=OFF -DVULKAN=OFF -DVIDEORECORDER=OFF

ninja -C build-cli-rel DDNet
echo "OK: build-cli-rel/DDNet"

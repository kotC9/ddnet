#!/bin/bash
# Build the real DDNet client (with the minetee game code) into build-cli/.
set -euo pipefail
cd "$(dirname "$0")/../.."

# configure once; tweak flags only on a fresh build dir
[ -f build-cli/build.ninja ] || cmake -G Ninja -B build-cli \
	-DCMAKE_BUILD_TYPE=Debug -DCLIENT=ON -DTOOLS=OFF \
	-DDOWNLOAD_GTEST=OFF -DVULKAN=OFF -DVIDEORECORDER=OFF

ninja -C build-cli DDNet
echo "OK: build-cli/DDNet"

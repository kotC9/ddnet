#!/bin/bash
# Build the MineTee server (DDNet-Server + the mini test client) into build/.
set -euo pipefail
cd "$(dirname "$0")/../.."

# configure once; tweak flags only on a fresh build dir
[ -f build/build.ninja ] || cmake -G Ninja -B build \
	-DCMAKE_BUILD_TYPE=Debug -DCLIENT=OFF -DTOOLS=ON \
	-DDOWNLOAD_GTEST=ON -DDEV=ON

ninja -C build DDNet-Server minetee_client
echo "OK: build/DDNet-Server, build/minetee_client"

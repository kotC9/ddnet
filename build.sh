#!/usr/bin/env bash
# Сборка MineTee (форк ddnet, ветка minetee).
#
#   ./build.sh            # инкрементальная сборка (client + server + miniclient)
#   ./build.sh client     # только клиент (DDNet)
#   ./build.sh release    # отдельная конфигурация в build-release (оптимизированная)
#   ./build.sh clean      # полная пересборка с нуля
#
# Результат (по умолчанию): build/{DDNet,DDNet-Server,miniclient}
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
MODE="${1:-}"

export PATH="$HOME/.cargo/bin:$PATH"

TARGETS="DDNet DDNet-Server miniclient"

case "$MODE" in
	clean)
		rm -rf "$ROOT/build"
		BUILD_DIR="$ROOT/build"
		BUILD_TYPE=Debug
		;;
	client)
		# Только клиентская бинарка; сервер/miniclient не трогаем
		BUILD_DIR="$ROOT/build"
		BUILD_TYPE=Debug
		TARGETS="DDNet"
		;;
	release)
		# Отдельный каталог, чтобы не переконфигурировать Debug-сборку
		BUILD_DIR="$ROOT/build-release"
		BUILD_TYPE=Release
		;;
	"")
		# Обычная инкрементальная сборка
		BUILD_DIR="$ROOT/build"
		BUILD_TYPE=Debug
		;;
	*)
		echo "Использование: $0 [client|clean|release]" >&2
		exit 1
		;;
esac

# Конфигурируем, если каталог сборки пустой или его нет (в т.ч. после clean)
if [[ ! -f "$BUILD_DIR/build.ninja" ]]; then
	command -v cmake >/dev/null || { echo "Нужен cmake (macOS: brew install cmake; Debian: apt install cmake)" >&2; exit 1; }
	command -v ninja >/dev/null || { echo "Нужен ninja (macOS: brew install ninja; Debian: apt install ninja-build)" >&2; exit 1; }
	echo "==> Конфигурация $BUILD_DIR ($BUILD_TYPE)"
	# MineTee: минимальная конфигурация dev-окружения —
	#   VULKAN=OFF: разработка идёт под OpenGL-бэкендом, не нужен glslangValidator;
	#   VIDEORECORDER=OFF: не нужны dev-заголовки FFmpeg/x264 (в окружении только runtime).
	cmake -S "$ROOT" -B "$BUILD_DIR" -G Ninja \
		-DCMAKE_BUILD_TYPE="$BUILD_TYPE" -DVULKAN=OFF -DVIDEORECORDER=OFF
fi

echo "==> Сборка в $BUILD_DIR: $TARGETS"
# shellcheck disable=SC2086 # TARGETS намеренно без кавычек (несколько целей)
ninja -C "$BUILD_DIR" $TARGETS

echo
echo "Готово:"
for t in $TARGETS; do
	ls -la "$BUILD_DIR/$t"
done
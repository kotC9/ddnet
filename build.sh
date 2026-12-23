#!/usr/bin/env bash
# Сборка MineTee (форк ddnet, ветка minetee).
#
#   ./build.sh            # инкрементальная сборка (client + server + miniclient)
#   ./build.sh release    # отдельная конфигурация в build-release (оптимизированная)
#   ./build.sh clean      # полная пересборка с нуля
#
# Результат (по умолчанию): build/{DDNet,DDNet-Server,miniclient}
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
MODE="${1:-}"

export PATH="$HOME/.cargo/bin:$PATH"

case "$MODE" in
	clean)
		rm -rf "$ROOT/build"
		BUILD_DIR="$ROOT/build"
		;;
	release)
		# Отдельный каталог, чтобы не переконфигурировать Debug-сборку
		if [[ ! -f "$ROOT/build-release/build.ninja" ]]; then
			cmake -S "$ROOT" -B "$ROOT/build-release" -G Ninja \
				-DCMAKE_BUILD_TYPE=Release
		fi
		BUILD_DIR="$ROOT/build-release"
		;;
	"")
		# Обычная инкрементальная сборка; конфигурируем только если нужно
		BUILD_DIR="$ROOT/build"
		if [[ ! -f "$BUILD_DIR/build.ninja" ]]; then
			cmake -S "$ROOT" -B "$BUILD_DIR" -G Ninja \
				-DCMAKE_BUILD_TYPE=Debug
		fi
		;;
	*)
		echo "Использование: $0 [clean|release]" >&2
		exit 1
		;;
esac

echo "==> Сборка в $BUILD_DIR"
ninja -C "$BUILD_DIR" DDNet DDNet-Server miniclient

echo
echo "Готово:"
ls -la "$BUILD_DIR/DDNet" "$BUILD_DIR/DDNet-Server" "$BUILD_DIR/miniclient"
#!/usr/bin/env bash
set -euo pipefail

# Rebuilds the C++ daemon binary (using Ninja) and updates the copy packaged
# inside Quantariat.app/Contents/Helpers/quantariat (plus re-signs the app).

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
CODE_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
ENGINE_DIR="$CODE_ROOT/engine"
APP_DIR="$SCRIPT_DIR/build/Quantariat.app"
PRESET="${1:-ninja-debug}"

echo "Building engine with preset '$PRESET'..."
cd "$ENGINE_DIR"
cmake --preset "$PRESET"
cmake --build --preset "$PRESET"

if [ "$PRESET" = "ninja-release" ]; then
    BIN_SRC="$ENGINE_DIR/build/release/quantariat"
else
    BIN_SRC="$ENGINE_DIR/build/debug/quantariat"
fi

if [ ! -f "$APP_DIR/Contents/MacOS/QuantariatApp" ]; then
    echo "Quantariat.app not built yet; running build-app.sh..."
    exec "$SCRIPT_DIR/build-app.sh"
fi

echo "Updating bundled daemon in Quantariat.app/Contents/Helpers/quantariat..."
mkdir -p "$APP_DIR/Contents/Helpers" "$APP_DIR/Contents/Resources/runtime"
cp "$BIN_SRC" "$APP_DIR/Contents/Helpers/quantariat"
chmod +x "$APP_DIR/Contents/Helpers/quantariat"

rm -rf "$APP_DIR/Contents/Resources/runtime/configs" \
       "$APP_DIR/Contents/Resources/runtime/algos" \
       "$APP_DIR/Contents/Resources/runtime/web"
cp -R "$CODE_ROOT/configs" "$APP_DIR/Contents/Resources/runtime/configs"
cp -R "$CODE_ROOT/algos" "$APP_DIR/Contents/Resources/runtime/algos"
cp -R "$CODE_ROOT/web" "$APP_DIR/Contents/Resources/runtime/web"
if [ -f "$CODE_ROOT/default_tickers.csv" ]; then
    cp "$CODE_ROOT/default_tickers.csv" "$APP_DIR/Contents/Resources/runtime/default_tickers.csv"
fi
if [ -f "$CODE_ROOT/full_list.csv" ]; then
    cp "$CODE_ROOT/full_list.csv" "$APP_DIR/Contents/Resources/runtime/full_list.csv"
fi

codesign --force --deep --sign - "$APP_DIR"
touch "$APP_DIR"

echo "Updated bundled daemon from: $BIN_SRC"

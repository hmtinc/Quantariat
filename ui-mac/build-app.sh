#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
CODE_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
APP_DIR="$SCRIPT_DIR/build/Quantariat.app"
CONTENTS="$APP_DIR/Contents"
MACOS_DIR="$CONTENTS/MacOS"
HELPERS_DIR="$CONTENTS/Helpers"
RES_DIR="$CONTENTS/Resources"
RUNTIME_DIR="$RES_DIR/runtime"
ICON_SRC="$SCRIPT_DIR/Sources/QuantariatApp/Resources/quantariat-icon-1024.png"
ICONSET_DIR="$SCRIPT_DIR/build/AppIcon.iconset"

# Pick newest compiled local engine binary across debug, default build/, and release
ENGINE_BIN=""
for cand in \
    "$CODE_ROOT/engine/build/debug/quantariat" \
    "$CODE_ROOT/engine/build/quantariat" \
    "$CODE_ROOT/engine/build/release/quantariat"; do
    if [ -x "$cand" ]; then
        if [ -z "$ENGINE_BIN" ] || [ "$cand" -nt "$ENGINE_BIN" ]; then
            ENGINE_BIN="$cand"
        fi
    fi
done

echo "Building QuantariatApp (release)..."
cd "$SCRIPT_DIR"
swift build -c release

echo "Assembling Quantariat.app bundle..."
rm -rf "$APP_DIR" "$ICONSET_DIR"
mkdir -p "$MACOS_DIR" "$HELPERS_DIR" "$RES_DIR" "$RUNTIME_DIR" "$ICONSET_DIR"

cp "$SCRIPT_DIR/.build/release/QuantariatApp" "$MACOS_DIR/QuantariatApp"
chmod +x "$MACOS_DIR/QuantariatApp"

# Package daemon binary & runtime assets (configs, algos, web dashboard)
if [ -n "$ENGINE_BIN" ]; then
    echo "Packaging daemon binary: $ENGINE_BIN"
    cp "$ENGINE_BIN" "$HELPERS_DIR/quantariat"
    chmod +x "$HELPERS_DIR/quantariat"
fi
cp -R "$CODE_ROOT/configs" "$RUNTIME_DIR/configs"
cp -R "$CODE_ROOT/algos" "$RUNTIME_DIR/algos"
cp -R "$CODE_ROOT/web" "$RUNTIME_DIR/web"
if [ -f "$CODE_ROOT/default_tickers.csv" ]; then
    cp "$CODE_ROOT/default_tickers.csv" "$RUNTIME_DIR/default_tickers.csv"
fi
if [ -f "$CODE_ROOT/full_list.csv" ]; then
    cp "$CODE_ROOT/full_list.csv" "$RUNTIME_DIR/full_list.csv"
fi

# Generate unique Build ID & Eastern build timestamp on every app build
GIT_SHA="$(git -C "$CODE_ROOT" rev-parse --short HEAD 2>/dev/null || echo dev)"
BUILD_STAMP="$(date +%Y%m%d-%H%M%S)"
BUILD_ID="${GIT_SHA}-${BUILD_STAMP}"
BUILD_TIME="$(TZ=America/New_York date '+%b %d, %Y, %I:%M:%S %p %Z')"
cat > "$RUNTIME_DIR/build_info.json" << EOF
{
  "build_id": "${BUILD_ID}",
  "build_time": "${BUILD_TIME}"
}
EOF
echo "Build ID: ${BUILD_ID} (${BUILD_TIME})"

# Copy SwiftPM resource bundle & raw PNG for UI icon
if [ -d "$SCRIPT_DIR/.build/release/QuantariatApp_QuantariatApp.bundle" ]; then
    cp -R "$SCRIPT_DIR/.build/release/QuantariatApp_QuantariatApp.bundle" "$RES_DIR/"
fi
cp "$ICON_SRC" "$RES_DIR/quantariat-icon-1024.png"

# Build macOS .icns for Dock & Finder
for sz in 16 32 128 256 512; do
    sips -z "$sz" "$sz" "$ICON_SRC" --out "$ICONSET_DIR/icon_${sz}x${sz}.png" >/dev/null
    sz2=$((sz * 2))
    sips -z "$sz2" "$sz2" "$ICON_SRC" --out "$ICONSET_DIR/icon_${sz}x${sz}@2x.png" >/dev/null
done
iconutil -c icns "$ICONSET_DIR" -o "$RES_DIR/AppIcon.icns"
rm -rf "$ICONSET_DIR"

cat > "$CONTENTS/Info.plist" << 'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleDevelopmentRegion</key>
    <string>en</string>
    <key>CFBundleExecutable</key>
    <string>QuantariatApp</string>
    <key>CFBundleIconFile</key>
    <string>AppIcon.icns</string>
    <key>CFBundleIdentifier</key>
    <string>com.quantariat.app</string>
    <key>CFBundleInfoDictionaryVersion</key>
    <string>6.0</string>
    <key>CFBundleName</key>
    <string>Quantariat</string>
    <key>CFBundleDisplayName</key>
    <string>Quantariat</string>
    <key>CFBundlePackageType</key>
    <string>APPL</string>
    <key>CFBundleShortVersionString</key>
    <string>0.7.0</string>
    <key>CFBundleVersion</key>
    <string>1</string>
    <key>LSMinimumSystemVersion</key>
    <string>14.0</string>
    <key>NSHighResolutionCapable</key>
    <true/>
</dict>
</plist>
PLIST

echo "Signing app bundle (ad-hoc, sealing Info.plist, helper daemon & resources)..."
codesign --force --deep --sign - "$APP_DIR"
touch "$APP_DIR"

echo "Created: $APP_DIR"

if [[ "${1:-}" == "--relaunch" ]]; then
    echo "Relaunching Quantariat.app (testing auto-start daemon + LM Studio if enabled)..."
    pkill -x QuantariatApp 2>/dev/null || true
    pkill -f "quantariat daemon" 2>/dev/null || true
    sleep 1
    open "$APP_DIR" --args --auto-start-daemon --auto-start-lmstudio
fi

#!/usr/bin/env bash
set -euo pipefail

# Build and package a minimal, single-architecture, ad-hoc signed macOS .app + LZMA .dmg for GameMaker-Qt.
# Usage:
#   ./scripts/package_macos.sh [--arch arm64|x86_64] [--build-dir build-release-macos-arm64]
#                              [--out-dir dist/macos-arm64] [--qt-dir /path/to/Qt/6.x.x/macos]
#                              [--skip-build] [--no-archive] [--all-platforms]

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
cd "$REPO_ROOT"

ARCH="$(uname -m)"
BUILD_DIR=""
OUT_DIR=""
QT_DIR="${Qt6_DIR:-${QT_ROOT_DIR:-}}"
SKIP_BUILD=0
NO_ARCHIVE=0
ALL_PLATFORMS=0

while [[ $# -gt 0 ]]; do
    case "$1" in
        --arch) ARCH="$2"; shift 2 ;;
        --build-dir) BUILD_DIR="$2"; shift 2 ;;
        --out-dir) OUT_DIR="$2"; shift 2 ;;
        --qt-dir) QT_DIR="$2"; shift 2 ;;
        --skip-build) SKIP_BUILD=1; shift ;;
        --no-archive) NO_ARCHIVE=1; shift ;;
        --all-platforms) ALL_PLATFORMS=1; shift ;;
        -h|--help)
            sed -n '3,8p' "$0"
            exit 0
            ;;
        *) echo "Unknown argument: $1" >&2; exit 1 ;;
    esac
done

BUILD_DIR="${BUILD_DIR:-build-release-macos-${ARCH}}"
OUT_DIR="${OUT_DIR:-dist/macos-${ARCH}}"

# Normalize QT_DIR if it points to lib/cmake/Qt6
if [[ -n "$QT_DIR" && -d "$QT_DIR/../../.." && -d "$QT_DIR/../../../bin" && ! -d "$QT_DIR/bin" ]]; then
    QT_DIR="$(cd "$QT_DIR/../../.." && pwd)"
fi

# Locate macdeployqt
MACDEPLOYQT=""
if [[ -n "$QT_DIR" && -x "$QT_DIR/bin/macdeployqt" ]]; then
    MACDEPLOYQT="$QT_DIR/bin/macdeployqt"
elif command -v macdeployqt >/dev/null 2>&1; then
    MACDEPLOYQT="$(command -v macdeployqt)"
    QT_DIR="$(cd "$(dirname "$MACDEPLOYQT")/.." && pwd)"
else
    echo "ERROR: Unable to locate macdeployqt. Pass --qt-dir /path/to/Qt/6.x.x/macos." >&2
    exit 1
fi
echo "Using Qt6: $QT_DIR (target arch: $ARCH)"

# 1. Configure & build Release + LTO single-architecture binaries
if [[ "$SKIP_BUILD" -eq 0 ]]; then
    echo "Configuring & building Release + LTO ($ARCH) into '$BUILD_DIR'..."
    cmake -S "$REPO_ROOT" -B "$BUILD_DIR" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DGMIDE_ENABLE_LTCG=ON \
        -DCMAKE_OSX_ARCHITECTURES="$ARCH" \
        -DCMAKE_OSX_DEPLOYMENT_TARGET="12.0" \
        -DCMAKE_PREFIX_PATH="$QT_DIR"
    cmake --build "$BUILD_DIR" --target GameMakerQt gm_compiler -j"$(sysctl -n hw.ncpu)"
fi

SRC_APP="$BUILD_DIR/GameMaker-Qt.app"
CLI_BIN="$BUILD_DIR/gm-compiler"
[[ -d "$SRC_APP" ]] || { echo "Missing $SRC_APP" >&2; exit 1; }
[[ -f "$CLI_BIN" ]] || { echo "Missing $CLI_BIN" >&2; exit 1; }

# 2. Assemble clean GameMaker-Qt.app bundle
rm -rf "$OUT_DIR"
mkdir -p "$OUT_DIR"
APP_BUNDLE="$OUT_DIR/GameMaker-Qt.app"
cp -a "$SRC_APP" "$APP_BUNDLE"

# Co-locate gm-compiler inside Contents/MacOS so both executables share the exact same Qt frameworks
cp "$CLI_BIN" "$APP_BUNDLE/Contents/MacOS/gm-compiler"
chmod +x "$APP_BUNDLE/Contents/MacOS/GameMaker-Qt" "$APP_BUNDLE/Contents/MacOS/gm-compiler"
strip -x "$APP_BUNDLE/Contents/MacOS/GameMaker-Qt" "$APP_BUNDLE/Contents/MacOS/gm-compiler"

# Keep Contents/MacOS strictly executable-only (Apple codesign requirement); put all data in Contents/Resources
rm -rf "$APP_BUNDLE/Contents/MacOS/resources" "$APP_BUNDLE/Contents/MacOS/runtime"
RES_DIR="$APP_BUNDLE/Contents/Resources"
rm -rf "$RES_DIR/resources" "$RES_DIR/runtime" "$RES_DIR/extensions"
mkdir -p "$RES_DIR/extensions"
cp -a "$REPO_ROOT/resources" "$RES_DIR/resources"

if [[ "$ALL_PLATFORMS" -eq 1 && -d "$REPO_ROOT/runtime" ]]; then
    cp -a "$REPO_ROOT/runtime" "$RES_DIR/runtime"
else
    if [[ -d "$REPO_ROOT/runtime/gm8/windows" ]]; then
        mkdir -p "$RES_DIR/runtime/gm8"
        cp -a "$REPO_ROOT/runtime/gm8/windows" "$RES_DIR/runtime/gm8/windows"
    fi
    if [[ -d "$REPO_ROOT/runtime/gms/macos" ]]; then
        mkdir -p "$RES_DIR/runtime/gms"
        cp -a "$REPO_ROOT/runtime/gms/macos" "$RES_DIR/runtime/gms/macos"
        chmod +x "$RES_DIR/runtime/gms/macos/YoYoRunner.app/Contents/MacOS/Mac_Runner"
    fi
fi

# Generate GameMaker-Qt.icns from resources/icons/app_gms.png via built-in sips + iconutil
ICON_SRC="$REPO_ROOT/resources/icons/app_gms.png"
if [[ -f "$ICON_SRC" ]] && command -v iconutil >/dev/null 2>&1; then
    ICONSET_TMP="$(mktemp -d)/GameMaker-Qt.iconset"
    mkdir -p "$ICONSET_TMP"
    for sz in 16 32 128 256 512; do
        sips -z "$sz" "$sz" "$ICON_SRC" --out "$ICONSET_TMP/icon_${sz}x${sz}.png" >/dev/null
        dbl=$((sz * 2))
        sips -z "$dbl" "$dbl" "$ICON_SRC" --out "$ICONSET_TMP/icon_${sz}x${sz}@2x.png" >/dev/null
    done
    iconutil -c icns "$ICONSET_TMP" -o "$RES_DIR/GameMaker-Qt.icns"
    rm -rf "$(dirname "$ICONSET_TMP")"
fi

# 3. Deploy Qt frameworks & plugins for both GameMaker-Qt and gm-compiler
echo "Running macdeployqt..."
"$MACDEPLOYQT" "$APP_BUNDLE" -executable="$APP_BUNDLE/Contents/MacOS/gm-compiler" -no-strip

# Also copy libqoffscreen.dylib if available so gm-compiler works headless on macOS CI/SSH
if [[ -f "$QT_DIR/plugins/platforms/libqoffscreen.dylib" && ! -f "$APP_BUNDLE/Contents/PlugIns/platforms/libqoffscreen.dylib" ]]; then
    mkdir -p "$APP_BUNDLE/Contents/PlugIns/platforms"
    cp "$QT_DIR/plugins/platforms/libqoffscreen.dylib" "$APP_BUNDLE/Contents/PlugIns/platforms/"
    # Fix Qt install names on copied offscreen plugin
    for fw in QtCore QtGui QtWidgets; do
        install_name_tool -change "@rpath/${fw}.framework/Versions/A/${fw}" \
            "@executable_path/../Frameworks/${fw}.framework/Versions/A/${fw}" \
            "$APP_BUNDLE/Contents/PlugIns/platforms/libqoffscreen.dylib" 2>/dev/null || true
    done
fi

# 4. Prune unused Qt plugins & frameworks not required by pure 2D Qt Widgets + miniaudio
echo "Pruning unused Qt plugins & frameworks..."
for dir in tls networkinformation iconengines generic sqldrivers printsupport qmltooling multimedia position sensors virtualkeyboard; do
    rm -rf "$APP_BUNDLE/Contents/PlugIns/$dir"
done

if [[ -d "$APP_BUNDLE/Contents/PlugIns/imageformats" ]]; then
    for f in "$APP_BUNDLE/Contents/PlugIns/imageformats"/*.dylib; do
        [[ -f "$f" ]] || continue
        case "$(basename "$f")" in
            libqico.dylib|libqjpeg.dylib|libqgif.dylib) ;;
            *) rm -f "$f" ;;
        esac
    done
fi

# Remove any Qt frameworks not referenced by our executables, remaining plugins, or QtCore/Gui/Widgets
for fw_dir in "$APP_BUNDLE/Contents/Frameworks"/*.framework; do
    [[ -d "$fw_dir" ]] || continue
    fw_name="$(basename "$fw_dir" .framework)"
    case "$fw_name" in
        QtCore|QtGui|QtWidgets) ;;
        *)
            # Keep only if actually referenced by remaining binaries/plugins/core frameworks
            if ! otool -L \
                "$APP_BUNDLE/Contents/MacOS/GameMaker-Qt" \
                "$APP_BUNDLE/Contents/MacOS/gm-compiler" \
                "$APP_BUNDLE/Contents/Frameworks/QtCore.framework/QtCore" \
                "$APP_BUNDLE/Contents/Frameworks/QtGui.framework/QtGui" \
                "$APP_BUNDLE/Contents/Frameworks/QtWidgets.framework/QtWidgets" \
                "$APP_BUNDLE"/Contents/PlugIns/*/*.dylib 2>/dev/null | grep -q "${fw_name}.framework"; then
                echo "  Removing unused framework: ${fw_name}.framework"
                rm -rf "$fw_dir"
            fi
            ;;
    esac
done

# Strip headers/prl/debug metadata inside Frameworks
find "$APP_BUNDLE/Contents/Frameworks" \( -name "Headers" -o -name "*.prl" -o -name "*.dSYM" \) -exec rm -rf {} + 2>/dev/null || true

# 5. Thin universal Qt frameworks & plugins to target architecture (cuts Qt size in HALF!)
echo "Thinning universal Mach-O binaries to '$ARCH'..."
while IFS= read -r -d '' bin; do
    if lipo -info "$bin" 2>/dev/null | grep -q "Architectures in the fat file"; then
        chmod u+w "$bin"
        lipo -thin "$ARCH" "$bin" -output "${bin}.thin"
        mv "${bin}.thin" "$bin"
    fi
done < <(find "$APP_BUNDLE/Contents/Frameworks" "$APP_BUNDLE/Contents/PlugIns" -type f \( -perm +111 -o -name "*.dylib" \) -print0)

# 6. Ad-hoc code sign (required on Apple Silicon so macOS does not SIGKILL the app)
echo "Applying ad-hoc code signature..."
if [[ -d "$RES_DIR/runtime/gms/macos/YoYoRunner.app" ]]; then
    codesign --force --deep --sign - "$RES_DIR/runtime/gms/macos/YoYoRunner.app"
fi

while IFS= read -r -d '' dylib; do
    codesign --force --sign - "$dylib"
done < <(find "$APP_BUNDLE/Contents/PlugIns" -type f -name "*.dylib" -print0)

for fw in "$APP_BUNDLE/Contents/Frameworks"/*.framework; do
    [[ -d "$fw" ]] || continue
    codesign --force --sign - "$fw"
done

codesign --force --sign - "$APP_BUNDLE/Contents/MacOS/gm-compiler"
codesign --force --sign - "$APP_BUNDLE"
codesign --verify --verbose=1 "$APP_BUNDLE"

# 7. Print unpacked size breakdown
echo ""
echo "=== macOS ($ARCH) App Bundle Breakdown ==="
du -sh "$APP_BUNDLE/Contents"/* 2>/dev/null | sort -hr
du -sh "$APP_BUNDLE"

# 8. Pack LZMA-compressed .dmg (ULMO format)
if [[ "$NO_ARCHIVE" -eq 0 ]]; then
    DMG_PATH="dist/GameMaker-Qt-macos-${ARCH}.dmg"
    DMG_STAGE="$(mktemp -d)"
    cp -a "$APP_BUNDLE" "$DMG_STAGE/"
    ln -s /Applications "$DMG_STAGE/Applications"
    rm -f "$DMG_PATH"
    echo ""
    echo "Creating LZMA-compressed DMG (ULMO): $DMG_PATH"
    hdiutil create -volname "GameMaker-Qt" -srcfolder "$DMG_STAGE" -ov -format ULMO "$DMG_PATH"
    rm -rf "$DMG_STAGE"
    ls -lh "$DMG_PATH"
fi

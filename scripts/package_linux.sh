#!/usr/bin/env bash
set -euo pipefail

# Build and package a minimal, self-contained portable Linux x86_64 release of GameMaker-Qt.
# Usage:
#   ./scripts/package_linux.sh [--build-dir build-release] [--out-dir dist/GameMaker-Qt-linux-x86_64]
#                              [--qt-dir /path/to/Qt/6.x.x/gcc_64] [--skip-build] [--no-archive]
#                              [--no-bundle-qt] [--all-platforms]

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
cd "$REPO_ROOT"

BUILD_DIR="build-release-linux"
OUT_DIR="dist/GameMaker-Qt-linux-x86_64"
QT_DIR="${Qt6_DIR:-${QT_ROOT_DIR:-}}"
SKIP_BUILD=0
NO_ARCHIVE=0
BUNDLE_QT=1
ALL_PLATFORMS=0

while [[ $# -gt 0 ]]; do
    case "$1" in
        --build-dir) BUILD_DIR="$2"; shift 2 ;;
        --out-dir) OUT_DIR="$2"; shift 2 ;;
        --qt-dir) QT_DIR="$2"; shift 2 ;;
        --skip-build) SKIP_BUILD=1; shift ;;
        --no-archive) NO_ARCHIVE=1; shift ;;
        --no-bundle-qt) BUNDLE_QT=0; shift ;;
        --all-platforms) ALL_PLATFORMS=1; shift ;;
        -h|--help)
            sed -n '3,8p' "$0"
            exit 0
            ;;
        *) echo "Unknown argument: $1" >&2; exit 1 ;;
    esac
done

# Normalize QT_DIR if it points to lib/cmake/Qt6
if [[ -n "$QT_DIR" && -d "$QT_DIR/../../.." && -d "$QT_DIR/../../../lib" && ! -d "$QT_DIR/lib" ]]; then
    QT_DIR="$(cd "$QT_DIR/../../.." && pwd)"
fi

# 1. Configure & build Release + LTO binaries
if [[ "$SKIP_BUILD" -eq 0 ]]; then
    CMAKE_ARGS=(
        -S "$REPO_ROOT"
        -B "$BUILD_DIR"
        -G Ninja
        -DCMAKE_BUILD_TYPE=Release
        -DGMIDE_ENABLE_LTCG=ON
    )
    if [[ -n "$QT_DIR" ]]; then
        CMAKE_ARGS+=(-DCMAKE_PREFIX_PATH="$QT_DIR")
    fi
    echo "Configuring & building Release + LTO into '$BUILD_DIR'..."
    cmake "${CMAKE_ARGS[@]}"
    cmake --build "$BUILD_DIR" --target GameMakerQt gm_compiler -j"$(nproc)"
fi

IDE_BIN="$BUILD_DIR/GameMaker-Qt"
CLI_BIN="$BUILD_DIR/gm-compiler"
[[ -f "$IDE_BIN" ]] || { echo "Missing $IDE_BIN" >&2; exit 1; }
[[ -f "$CLI_BIN" ]] || { echo "Missing $CLI_BIN" >&2; exit 1; }

# 2. Populate clean staging directory
rm -rf "$OUT_DIR"
mkdir -p "$OUT_DIR/extensions"

cp "$IDE_BIN" "$OUT_DIR/GameMaker-Qt"
cp "$CLI_BIN" "$OUT_DIR/gm-compiler"
chmod +x "$OUT_DIR/GameMaker-Qt" "$OUT_DIR/gm-compiler"
strip --strip-all "$OUT_DIR/GameMaker-Qt" "$OUT_DIR/gm-compiler"

cp -a "$REPO_ROOT/resources" "$OUT_DIR/resources"

if [[ "$ALL_PLATFORMS" -eq 1 && -d "$REPO_ROOT/runtime" ]]; then
    cp -a "$REPO_ROOT/runtime" "$OUT_DIR/runtime"
else
    if [[ -d "$REPO_ROOT/runtime/gm8/windows" ]]; then
        mkdir -p "$OUT_DIR/runtime/gm8"
        cp -a "$REPO_ROOT/runtime/gm8/windows" "$OUT_DIR/runtime/gm8/windows"
    fi
    if [[ -d "$REPO_ROOT/runtime/gms/linux" ]]; then
        mkdir -p "$OUT_DIR/runtime/gms"
        cp -a "$REPO_ROOT/runtime/gms/linux" "$OUT_DIR/runtime/gms/linux"
        chmod +x "$OUT_DIR/runtime/gms/linux/runner"
    fi
fi

# 3. Bundle minimal Qt6 runtime & plugins (when using standalone Qt SDK or --bundle-qt)
if [[ "$BUNDLE_QT" -eq 1 ]]; then
    QT_LIB_DIR=""
    QT_PLUGINS_DIR=""
    if [[ -n "$QT_DIR" && -d "$QT_DIR/lib" ]]; then
        QT_LIB_DIR="$QT_DIR/lib"
        QT_PLUGINS_DIR="$QT_DIR/plugins"
    else
        # Detect from linked libQt6Core path
        QTCORE_PATH="$(ldd "$OUT_DIR/GameMaker-Qt" | awk '/libQt6Core\.so/{print $3; exit}')"
        if [[ -n "$QTCORE_PATH" ]]; then
            QT_LIB_DIR="$(dirname "$(readlink -f "$QTCORE_PATH")")"
        fi
        for cand in "${QT_LIB_DIR}/../plugins" "${QT_LIB_DIR}/qt6/plugins" "/usr/lib/x86_64-linux-gnu/qt6/plugins"; do
            if [[ -d "$cand/platforms" ]]; then
                QT_PLUGINS_DIR="$(cd "$cand" && pwd)"
                break
            fi
        done
    fi

    if [[ -n "$QT_LIB_DIR" && -d "$QT_PLUGINS_DIR" ]]; then
        echo "Bundling minimal Qt6 libs from: $QT_LIB_DIR"
        echo "Bundling minimal Qt6 plugins from: $QT_PLUGINS_DIR"
        mkdir -p "$OUT_DIR/lib" \
                 "$OUT_DIR/plugins/platforms" \
                 "$OUT_DIR/plugins/imageformats" \
                 "$OUT_DIR/plugins/xcbglintegrations" \
                 "$OUT_DIR/plugins/platforminputcontexts"

        # Minimal plugins: XCB GUI + offscreen headless CLI + ICO/JPEG/GIF (PNG/BMP built into Qt6Gui)
        for p in \
            "platforms/libqxcb.so" \
            "platforms/libqoffscreen.so" \
            "imageformats/libqico.so" \
            "imageformats/libqjpeg.so" \
            "imageformats/libqgif.so" \
            "xcbglintegrations/libqxcb-glx-integration.so" \
            "platforminputcontexts/libcomposeplatforminputcontextplugin.so"; do
            if [[ -f "$QT_PLUGINS_DIR/$p" ]]; then
                cp -L "$QT_PLUGINS_DIR/$p" "$OUT_DIR/plugins/$p"
            fi
        done
        # Remove empty optional plugin subdirs
        find "$OUT_DIR/plugins" -type d -empty -delete

        cat > "$OUT_DIR/qt.conf" <<'EOF'
[Paths]
Plugins = plugins
EOF

        # Iteratively collect transitive shared libs residing inside QT_LIB_DIR (Qt6 + Qt-bundled ICU),
        # plus libxcb-cursor.so.0 (required by Qt 6.5+ libqxcb.so, missing by default on Ubuntu 22.04).
        DEPS_ADDED=0
        copy_matching_deps() {
            local target="$1"
            while IFS= read -r line; do
                local soname path real_path
                soname="$(echo "$line" | awk '{print $1}')"
                path="$(echo "$line" | awk '{print $3}')"
                [[ -n "$path" && -f "$path" ]] || continue
                real_path="$(readlink -f "$path")"

                local should_copy=0
                if [[ "$QT_LIB_DIR" != "/lib/x86_64-linux-gnu" && "$QT_LIB_DIR" != "/usr/lib/x86_64-linux-gnu" ]]; then
                    # Standalone Qt SDK (e.g. install-qt-action): bundle all libs from QT_LIB_DIR
                    if [[ "$path" == "$QT_LIB_DIR"* || "$real_path" == "$QT_LIB_DIR"* ]]; then
                        should_copy=1
                    fi
                else
                    # Distro Qt fallback (e.g. local Ubuntu test): bundle Qt6 libs only
                    if [[ "$soname" == libQt6*.so* ]]; then
                        should_copy=1
                    fi
                fi
                if [[ "$soname" == libxcb-cursor.so* ]]; then
                    should_copy=1
                fi

                if [[ "$should_copy" -eq 1 && ! -f "$OUT_DIR/lib/$soname" ]]; then
                    cp -L "$path" "$OUT_DIR/lib/$soname"
                    DEPS_ADDED=1
                fi
            done < <(LD_LIBRARY_PATH="$QT_LIB_DIR:$OUT_DIR/lib:${LD_LIBRARY_PATH:-}" ldd "$target" 2>/dev/null | grep '=> /')
        }

        # Fixpoint loop over binaries, plugins, and newly copied libs
        for _pass in 1 2 3 4 5; do
            DEPS_ADDED=0
            for bin in "$OUT_DIR/GameMaker-Qt" "$OUT_DIR/gm-compiler" "$OUT_DIR"/plugins/*/*.so "$OUT_DIR"/lib/*.so*; do
                [[ -f "$bin" ]] || continue
                copy_matching_deps "$bin"
            done
            [[ "$DEPS_ADDED" -eq 0 ]] && break
        done

        # Strip bundled libs & plugins (ignore errors on data-only libs like libicudata)
        for f in "$OUT_DIR"/lib/*.so* "$OUT_DIR"/plugins/*/*.so; do
            [[ -f "$f" ]] || continue
            chmod u+w "$f"
            strip --strip-unneeded "$f" 2>/dev/null || true
        done

        # Patch RPATH so binaries and plugins find $ORIGIN/lib without wrapper scripts
        if command -v patchelf >/dev/null 2>&1; then
            patchelf --set-rpath '$ORIGIN/lib' "$OUT_DIR/GameMaker-Qt"
            patchelf --set-rpath '$ORIGIN/lib' "$OUT_DIR/gm-compiler"
            for f in "$OUT_DIR"/lib/*.so*; do
                [[ -f "$f" ]] || continue
                patchelf --set-rpath '$ORIGIN' "$f" 2>/dev/null || true
            done
            for f in "$OUT_DIR"/plugins/*/*.so; do
                [[ -f "$f" ]] || continue
                patchelf --set-rpath '$ORIGIN/../../lib' "$f" 2>/dev/null || true
            done
        else
            echo "Warning: patchelf not installed; skipping RPATH rewrite." >&2
        fi

        # Sanity-check zero unresolved shared libraries
        echo "Verifying dynamic library resolution..."
        MISSING="$(LD_LIBRARY_PATH="" ldd "$OUT_DIR/GameMaker-Qt" "$OUT_DIR/gm-compiler" "$OUT_DIR/plugins/platforms/libqxcb.so" 2>&1 | grep 'not found' || true)"
        if [[ -n "$MISSING" ]]; then
            echo "ERROR: Unresolved shared libraries detected:" >&2
            echo "$MISSING" >&2
            exit 1
        fi
    else
        echo "Warning: Could not locate Qt6 lib/plugins directory; skipping Qt bundling." >&2
    fi
fi

# 4. Print unpacked size breakdown
echo ""
echo "=== Linux Release Package Breakdown ($OUT_DIR) ==="
du -sh "$OUT_DIR"/* 2>/dev/null | sort -hr
du -sh "$OUT_DIR"

# 5. Create solid .tar.xz archive
if [[ "$NO_ARCHIVE" -eq 0 ]]; then
    PARENT_DIR="$(dirname "$OUT_DIR")"
    PKG_NAME="$(basename "$OUT_DIR")"
    ARCHIVE_PATH="${PARENT_DIR}/${PKG_NAME}.tar.xz"
    rm -f "$ARCHIVE_PATH"
    echo ""
    echo "Creating solid xz archive: $ARCHIVE_PATH"
    XZ_OPT="-9e -T0" tar -cJf "$ARCHIVE_PATH" -C "$PARENT_DIR" "$PKG_NAME"
    ls -lh "$ARCHIVE_PATH"
fi

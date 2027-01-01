# GameMaker-Qt

[![Build & Release](https://github.com/GameMaker-Reconstruction/GameMaker-Qt/actions/workflows/release.yml/badge.svg)](https://github.com/GameMaker-Reconstruction/GameMaker-Qt/actions/workflows/release.yml)

A modern, lightweight, cross-platform **C++20 + Qt6 Widgets** 1:1 recreation of the classic **GameMaker 8 / GameMaker: Studio 1.4** IDE, complete with a built-in native compiler and debugger.

> [!TIP]
> **Download Latest Builds**: Prebuilt packages for **Windows**, **Linux**, and **macOS** can be downloaded directly from [GitHub Actions](https://github.com/GameMaker-Reconstruction/GameMaker-Qt/actions/workflows/release.yml) — open the latest successful workflow run and download the artifact for your platform.

## Preview

| GMS 1.4 Dark Theme (`GMGreen`) | Classic GM 8 Light Theme (`GM8`) |
| :---: | :---: |
| ![GMS 1.4 Dark Theme Preview](docs/images/preview_gms_dark.png) | ![Classic GM 8 Light Theme Preview](docs/images/preview_gm8_light.png) |

## Overview

**GameMaker-Qt** aims to be a fast, faithful, drop-in modern replacement for classic GameMaker workflows. Instead of relying on legacy Delphi binaries or external `.NET` toolchains, it brings resource editing, compilation, debugging, and packaging together into a single native Qt6 application while preserving the familiar layout, shortcuts, and behavior of classic GameMaker.

## Key Features

- **Full Project Format Support (GM 8.0 – GMS 1.4)**
  - Losslessly open, edit, incrementally save, convert, and compile all classic project formats in one IDE:
    - **Game Maker 8.0** (`.gmk`)
    - **GameMaker 8.1** (`.gm81`)
    - **GameMaker 8.2** (`.gm82`)
    - **GameMaker: Studio 1.4** (`.project.gmx`)
- **Faster Native Compilation**
  - Built-in multi-threaded C++20 compiler (`gmide_compiler`) plus a standalone `gm-compiler` CLI for command-line and CI builds.
  - Features in-process texture packing, OGG/WAV audio transcoding, GLSL ES → HLSL9 shader transpilation, hash-based asset caching, and live in-memory snapshot builds (running without overwriting your project on disk).
- **Built-in Debugger**
  - Native Qt6 GMS 1.4 debugger with live breakpoints, step into/over/out, call stack, profiler, and real-time inspection of locals, globals, instances, arrays, and DS data structures.
- **Authentic Skin Support**
  - Supports classic GMS dark skins (`GMGreen`, `GMHTML5`) and the classic GM 8 light skin (`GM8`) via 9-slice VCLSkin rendering, `.col` syntax highlighting palettes, and classic icon packs.
  - Supports both classic MDI child windows and independent Pop-Out windows.
- **Cross-Platform**
  - Native builds for **Windows**, **Linux**, and **macOS** with portable bundled runtimes and minimal Qt6 dependencies (`Core`, `Gui`, `Widgets`).

## Notes & Limitations

- **Linux / macOS Project Execution**: Direct running and debugging on **Linux** and **macOS** is currently supported for **GameMaker: Studio 1.4 (`.project.gmx`)** projects only. GM 8.0 / 8.1 / 8.2 projects can still be edited and compiled to Windows `.exe` files on Linux/macOS, but running them requires Windows (or Wine).
- **GM 8.2 Extension Packages**: Because GM 8.2 extension packages are updated frequently, GameMaker-Qt does **not** bundle GM 8.2 extension packages. Please import `.gex` or `.ged` + `.dat` packages manually via **Resources → Select Extension Packages → Install** (or place them in the `extensions/` directory).

## Building from Source

Requires a C++20 compiler, **CMake ≥ 3.24**, **Ninja**, and **Qt 6** (`Core`, `Gui`, `Widgets`).

```bash
git clone --recursive https://github.com/GameMaker-Reconstruction/GameMaker-Qt.git
cd GameMaker-Qt
```

### Windows (MSVC)

```powershell
# Run inside a Visual Studio x64 Developer Command Prompt
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:/Qt/6.8.3/msvc2022_64
cmake --build build -j 8
```

### Linux / macOS

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/<kit>
cmake --build build -j $(nproc)
```

Release packaging scripts for all three platforms are available in `scripts/` (`package_release.ps1`, `package_linux.sh`, `package_macos.sh`).

## Repository Layout

- `src/app/` — `GameMaker-Qt` GUI entry point and `gm-compiler` CLI entry point.
- `src/core/` — Project model, dialect profiles, settings, localization, extension manager, and build/packaging runner.
- `src/compiler/` — Native C++20 GM 8.x & GMS 1.4 compiler frontend, bytecode generator, texture packer, audio transcoder, and shader transpiler.
- `src/debugger/` — Native GMS 1.4 TCP debugger client and debug session controller.
- `src/formats/` — Lossless `.gmk`, `.gm81`, `.gm82`, `.project.gmx`, `.gmez`, and `.gex` readers/writers.
- `src/skin/` — VCLSkin 9-slice style engine, window chrome, and `.col` syntax palette loader.
- `src/ui/` — Main window, resource tree, MDI/Pop-Out workspace, GML code editor, sprite/image/room/resource editors, and debugger UI.
- `resources/` — Skins, icon packs, cursors, native `.lib` action libraries, GML metadata, and default shaders.
- `runtime/` — Portable runtimes for GM 8.x and GMS 1.4 (Windows, Linux, macOS).
- `scripts/` — Cross-platform release packaging scripts.
- `third_party/` — Third-party submodules (`glslang`, `miniaudio`, `ogg`, `vorbis`, `lzma`).

## Acknowledgements

- [GM82Project](https://github.com/GM82Project) — for GameMaker 8.2 project format specifications, runtime work, and ecosystem references.

# GameMaker-Qt

Cross-platform **C++20 + Qt6 Widgets** 1:1 recreation of the classic GameMaker IDE supporting:

- **Game Maker 8.0** (`.gmk`, binary v800)
- **GameMaker 8.1** (`.gm81`, binary v810 UTF-8)
- **GameMaker 8.2** (`.gm82`, text directory project)
- **GameMaker: Studio 1.4** (`.project.gmx`, XML directory project)

## Key Features

- **Authentic GMS Skin Engine**: Supports `GMGreen`, `GMHTML5`, and `GM8` skins powered by unpacked VCLSkin 9-slice bitmaps, `.col` syntax palettes, and original icon packs (`iconresources.dll` / `GM8.dll`).
- **Dialect-Adaptive UI**: Dynamically adapts menus, toolbars, resource tree roots, and editor controls to match the active project format.
- **Dual Windowing Modes**: Supports both classic MDI child windows (`QMdiArea`) and GMS Pop-Out independent top-level windows (`Preferences -> General -> Enable Pop Out Windows`).
- **Explicit OK Transaction Model**: Resource editors operate on a working clone and commit changes on OK with save/discard prompts on close.
- **Separate External Toolchains**: Independently configurable external compilers and runners for GMS 1.4 and GM 8.x.
- **Localization Ready**: All user-facing strings use Qt `tr()` with runtime `.qm` translation loading (`resources/translations/`).

## Repository Layout

- `tools/` — Offline Python extractors for original icons, cursors, VCLSkin packages, and Delphi DFM blueprints.
- `resources/` — Extracted icons, skins, cursors, native `.lib` action libraries, `fnames`, `snippets.txt`, `KeyBindings.xml`, and shaders.
- `src/core/` — Core application settings, localization manager, project dialect profile, domain model, and external toolchain runner (`.h` and `.cpp` co-located).
- `src/formats/` — 4-format lossless project persistence backends (`.gmk`, `.gm81`, `.gm82`, `.project.gmx`) and single-resource `.XXX.gmx` importers.
- `src/skin/` — `SkinManager`, `GmProxyStyle` (9-slice VCLSkin renderer), `VclWindowFrame`, and `.col` palette loader.
- `src/ui/` — Main window, resource tree, MDI/Pop-Out workspace manager, compile dock, dialogs, GML editor, built-in sprite/image editor, room editor, and all resource editors.
- `src/app/` — Application entry point (`GameMaker-Qt.exe`).
- `third_party/` — Git submodules for any external dependencies.

## Building (Windows / MSVC + Qt6 + Ninja)

```powershell
# 1. Extract original assets and DFM layout blueprints (requires analysis/ directory & Python Pillow)
python tools/extract_assets.py
python tools/dump_dfm.py

# 2. Configure and build (inside Visual Studio x64 Developer Command Prompt)
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:/Qt/6.11.3/msvc2022_64
cmake --build build
```

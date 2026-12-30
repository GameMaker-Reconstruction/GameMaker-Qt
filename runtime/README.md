# GameMaker-Qt Portable Runtimes

This directory holds the self-contained runtime binaries bundled with GameMaker-Qt, organized by engine family and target platform:

```text
runtime/
├── gm8/
│   └── windows/             # Unified GM 8.2 Win32 PE runner (rundata + dxdata)
└── gms/
    ├── windows/             # GMS 1.4 Windows runner (Runner.exe, d3dx9_43.dll)
    ├── linux/               # GMS 1.4 Linux x86 ELF runner (runner + lib/ OpenSSL 1.0 i386 compat libs)
    └── macos/               # GMS 1.4 macOS x86_64 runner bundle (YoYoRunner.app/)
```

## Build & Packaging Behavior

- **CMake `POST_BUILD`** and `scripts/package_release.ps1` automatically copy:
  - `runtime/gm8/windows/` on all host OSes (enabling GM 8.0/8.1/8.2 Windows PE compilation everywhere), and
  - `runtime/gms/<host-os>/` matching the host build platform (`windows`, `linux`, or `macos`), so single-platform release bundles stay compact.
- At runtime, `GameMaker-Qt` and `gm-compiler` resolve runners relative to their executable directory (`<AppDir>/runtime/...`) with backwards-compatible fallback to flat `<AppDir>/runtime/gm8/` and `<AppDir>/runtime/gms/`, unless overridden in **File -> Preferences -> Runtime**.
- On Linux, `runtime/gms/linux/runner` should retain executable permissions (`chmod +x`).

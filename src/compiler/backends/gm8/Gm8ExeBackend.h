#pragma once

#include "compiler/ICompilerBackend.h"

namespace gmide::compiler {

// Native C++20 GameMaker 8.0 / 8.1 / 8.2 standalone Windows executable backend.
// Packages project resources directly into a runnable GM 8.1 / 8.2 PE executable
// using the official rundata + dxdata runner binaries (exact forExe=1 binary stream,
// pre-baked sprite collision masks, baked 256-glyph alpha font atlases, GM 8.1
// extension packages, WriteStreamE permutation/diffusion cipher, IEEE CRC-32, and
// DecryptWad Marsaglia MWC XOR encryption).
class Gm8ExeBackend final : public ICompilerBackend {
public:
    QString backendName() const override {
        return QStringLiteral("GM 8.x Standalone Executable (Native C++)");
    }

    bool supportsDialect(ProjectDialect dialect) const override {
        return dialect == ProjectDialect::GM80 ||
               dialect == ProjectDialect::GM81 ||
               dialect == ProjectDialect::GM82;
    }

    CompileResult compile(const Project& project, const CompileOptions& options) override;
};

} // namespace gmide::compiler

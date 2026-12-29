#pragma once

#include "compiler/ICompilerBackend.h"

namespace gmide::compiler {

// High-performance C++20 compiler backend targeting GameMaker: Studio 1.4.1763 IFF FORM (data.win).
// Phase C1 emits all 24 canonical IFF chunks, MaxRects texture pages, collision bitmasks,
// baked font atlases, audio payloads, options.ini, and datafiles/extension runtime payloads.
class Gms14IffBackend final : public ICompilerBackend {
public:
    QString backendName() const override { return QStringLiteral("GMS 1.4 IFF (data.win)"); }
    bool supportsDialect(ProjectDialect dialect) const override;
    CompileResult compile(const Project& project, const CompileOptions& options) override;
};

} // namespace gmide::compiler

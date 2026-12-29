#pragma once

#include "compiler/CompilerTypes.h"
#include "core/ProjectModel.h"

namespace gmide::compiler {

// Pluggable compiler backend interface.
// Currently implemented by Gms14IffBackend (GMS 1.4 IFF FORM data.win + VM bytecode);
// designed for future Gm8RunnerBackend (GM 8.0/8.1/8.2 Runner packager) and native targets.
class ICompilerBackend {
public:
    virtual ~ICompilerBackend() = default;

    virtual QString backendName() const = 0;
    virtual bool supportsDialect(ProjectDialect dialect) const = 0;
    virtual CompileResult compile(const Project& project, const CompileOptions& options) = 0;
};

} // namespace gmide::compiler

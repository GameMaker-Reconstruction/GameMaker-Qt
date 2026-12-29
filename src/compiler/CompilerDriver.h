#pragma once

#include "compiler/CompilerTypes.h"
#include "core/ProjectModel.h"

namespace gmide::compiler {

// High-level compiler entry point used by both gm-compiler CLI and in-process callers.
class CompilerDriver {
public:
    static CompileResult compileProjectFile(const CompileOptions& options);
    static CompileResult compileProject(const Project& project, const CompileOptions& options);
};

} // namespace gmide::compiler

#pragma once

#include "compiler/CompilerTypes.h"
#include "compiler/frontend/GmlAst.h"
#include "compiler/backends/gms14/VmBytecode.h"

#include <QVector>
#include <cstdint>
#include <string>
#include <vector>

namespace gmide::compiler {

struct VmVarPatch {
    std::string name;
    VmVarScope scope = VmVarScope::Instance;
    int32_t byteOffset = -1; // Offset of instruction word inside CompiledCodeUnit::bytecode (-1 = sentinel only)
};

struct VmFuncPatch {
    std::string name;
    uint32_t byteOffset = 0; // Offset of `call` instruction word inside CompiledCodeUnit::bytecode
};

struct VmStringPatch {
    std::string value;
    uint32_t operandOffset = 0; // Offset of 4-byte STRG index operand inside CompiledCodeUnit::bytecode
};

struct CompiledCodeUnit {
    std::string name;
    std::vector<uint8_t> bytecode;
    std::vector<std::string> localVars;
    std::vector<VmVarPatch> varPatches;
    std::vector<VmFuncPatch> funcPatches;
    std::vector<VmStringPatch> stringPatches;
    // Flat pairs of [bytecodeOffset, utf16SourceCharOffset] for GMS 1.4 .yydebug DBGI chunk
    std::vector<int32_t> debugInfo;
    int32_t numArguments = 0;
};

// Compiles a parsed GmlProgram AST into GMS 1.4.1763 VM Bytecode v16.
// Stateless across calls -> thread-safe for parallel script/event compilation.
class GmlVmCodegen {
public:
    static bool compile(const GmlProgram& program,
                        const std::string& codeEntryName,
                        const QString& resourceName,
                        const CompileSymbolTable& symbols,
                        bool shortCircuit,
                        CompiledCodeUnit& outUnit,
                        QVector<CompileDiagnostic>& diagnostics);
};

} // namespace gmide::compiler

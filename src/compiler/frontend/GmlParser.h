#pragma once

#include "compiler/CompilerTypes.h"
#include "compiler/frontend/GmlAst.h"
#include "compiler/frontend/GmlToken.h"

#include <QVector>
#include <string>
#include <string_view>
#include <vector>

namespace gmide::compiler {

// Complete GMS 1.4 GML recursive-descent + precedence-climbing parser.
// Populates a compact arena-backed GmlProgram AST, expands user macros inline,
// registers `var` locals and project-wide `globalvar`/`enum` declarations.
class GmlParser {
public:
    static bool parse(std::string_view source,
                      const QString& resourceName,
                      const CompileSymbolTable& symbols,
                      GmlProgram& outProgram,
                      QVector<CompileDiagnostic>& diagnostics);

    // Evaluates a constant integer GML expression (used for `enum` member initializers).
    // Resolves macros, built-in constants, cross-enum `Enum.Member`, and same-enum members.
    static bool evalConstantIntExpr(std::string_view exprSource,
                                    const CompileSymbolTable& symbols,
                                    const std::string& activeEnumName,
                                    int64_t& outValue);
};

// Multi-pass project-wide pre-scanner for `globalvar` and `enum` declarations so
// enums resolve regardless of script/event order and support arbitrary constant expressions.
class GmlGlobalPrescanner {
public:
    void scanSource(std::string_view sourceUtf8, CompileSymbolTable& symbols);
    void resolveEnums(CompileSymbolTable& symbols);

private:
    struct PendingMember {
        std::string name;
        std::string initExpr;
    };
    struct PendingEnum {
        std::string name;
        std::vector<PendingMember> members;
    };
    std::vector<PendingEnum> m_pendingEnums;
};

} // namespace gmide::compiler

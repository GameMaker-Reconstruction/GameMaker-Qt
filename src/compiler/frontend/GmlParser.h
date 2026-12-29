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
};

} // namespace gmide::compiler

#pragma once

#include "compiler/CompilerTypes.h"
#include "compiler/frontend/GmlToken.h"

#include <QVector>
#include <string>
#include <string_view>
#include <vector>

namespace gmide::compiler {

// High-speed single-pass GML 1.4 lexer.
// Supports:
// - '...' and "..." literal strings (GMS 1.4 non-escaped literal strings; no backslash escaping)
// - Decimal, fractional (.5, 1.25), hex ($FF00, 0xFF00) numbers
// - // line comments, /* ... */ block comments
// - #line, #region, #endregion, #define directives
// - DS & array accessors: [|, [?, [#, [@
// - Classic GML aliases: begin/end, :=, <>, div, mod, and, or, xor, not, then
class GmlLexer {
public:
    static std::vector<GmlToken> tokenize(std::string_view source,
                                          const QString& resourceName,
                                          QVector<CompileDiagnostic>& diagnostics);
};

} // namespace gmide::compiler

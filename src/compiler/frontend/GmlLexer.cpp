#include "compiler/frontend/GmlLexer.h"

#include <charconv>
#include <cmath>
#include <cstdlib>
#if defined(__APPLE__)
#include <QByteArray>
#endif

namespace gmide::compiler {

namespace {

inline bool isIdentStart(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

inline bool isIdentCont(char c) noexcept {
    return isIdentStart(c) || (c >= '0' && c <= '9');
}

inline bool isDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

inline bool isHexDigit(char c) noexcept {
    return isDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

TokenKind classifyKeyword(std::string_view s) noexcept {
    switch (s.size()) {
    case 2:
        if (s == "if") return TokenKind::KwIf;
        if (s == "do") return TokenKind::KwDo;
        if (s == "or") return TokenKind::KwOr;
        break;
    case 3:
        if (s == "for") return TokenKind::KwFor;
        if (s == "var") return TokenKind::KwVar;
        if (s == "end") return TokenKind::KwEnd;
        if (s == "div") return TokenKind::KwDiv;
        if (s == "mod") return TokenKind::KwMod;
        if (s == "and") return TokenKind::KwAnd;
        if (s == "xor") return TokenKind::KwXor;
        if (s == "not") return TokenKind::KwNot;
        break;
    case 4:
        if (s == "else") return TokenKind::KwElse;
        if (s == "then") return TokenKind::KwThen;
        if (s == "case") return TokenKind::KwCase;
        if (s == "exit") return TokenKind::KwExit;
        if (s == "with") return TokenKind::KwWith;
        if (s == "enum") return TokenKind::KwEnum;
        break;
    case 5:
        if (s == "while") return TokenKind::KwWhile;
        if (s == "until") return TokenKind::KwUntil;
        if (s == "break") return TokenKind::KwBreak;
        if (s == "begin") return TokenKind::KwBegin;
        break;
    case 6:
        if (s == "repeat") return TokenKind::KwRepeat;
        if (s == "switch") return TokenKind::KwSwitch;
        if (s == "return") return TokenKind::KwReturn;
        break;
    case 7:
        if (s == "default") return TokenKind::KwDefault;
        break;
    case 8:
        if (s == "continue") return TokenKind::KwContinue;
        break;
    case 9:
        if (s == "globalvar") return TokenKind::KwGlobalVar;
        break;
    default:
        break;
    }
    return TokenKind::Identifier;
}

} // namespace

std::vector<GmlToken> GmlLexer::tokenize(std::string_view source,
                                         const QString& resourceName,
                                         QVector<CompileDiagnostic>& diagnostics) {
    std::vector<GmlToken> tokens;
    tokens.reserve(source.size() / 4 + 16);

    const size_t n = source.size();
    size_t i = 0;
    int line = 1;
    int col = 1;
    int32_t utf16Off = 0;

    auto advance = [&]() -> char {
        const char c = source[i++];
        const uint8_t b = static_cast<uint8_t>(c);
        if (b < 0x80u) {
            ++utf16Off;
        } else if ((b & 0xC0u) != 0x80u) {
            // UTF-8 lead byte: 4-byte sequence maps to surrogate pair (2 UTF-16 units), 2/3-byte to 1
            utf16Off += ((b & 0xF8u) == 0xF0u) ? 2 : 1;
        }
        if (c == '\n') {
            ++line;
            col = 1;
        } else {
            ++col;
        }
        return c;
    };

    auto peek = [&](size_t off = 0) -> char {
        return (i + off < n) ? source[i + off] : '\0';
    };

    // Skip UTF-8 BOM if present
    if (n >= 3 && static_cast<uint8_t>(source[0]) == 0xEF &&
        static_cast<uint8_t>(source[1]) == 0xBB &&
        static_cast<uint8_t>(source[2]) == 0xBF) {
        i = 3;
    }

    while (i < n) {
        const char c = peek();

        // Whitespace
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f') {
            advance();
            continue;
        }

        // Comments
        if (c == '/' && peek(1) == '/') {
            while (i < n && peek() != '\n') advance();
            continue;
        }
        if (c == '/' && peek(1) == '*') {
            advance();
            advance();
            while (i < n) {
                if (peek() == '*' && peek(1) == '/') {
                    advance();
                    advance();
                    break;
                }
                advance();
            }
            continue;
        }

        // Preprocessor-like directives (#line, #region, #endregion, #define)
        if (c == '#') {
            const size_t start = i;
            advance();
            while (i < n && isIdentCont(peek())) advance();
            const std::string_view dir = source.substr(start, i - start);
            // Skip remainder of directive line
            while (i < n && peek() != '\n') advance();
            if (dir == "#line" || dir == "#region" || dir == "#endregion" || dir == "#define" || dir == "#macro") {
                continue;
            }
            // Unknown # directive — skip silently (GMS 1.4 allows #region/#line/etc.)
            continue;
        }

        const int tokLine = line;
        const int tokCol = col;
        const int32_t tokOff = utf16Off;
        const size_t start = i;

        // Strings: GMS 1.4 uses raw '...' or "..." strings (no backslash escaping!)
        if (c == '"' || c == '\'') {
            const char quote = advance();
            const size_t contentStart = i;
            while (i < n && peek() != quote) {
                advance();
            }
            const size_t contentEnd = i;
            if (i < n && peek() == quote) {
                advance();
            } else {
                diagnostics.append({DiagnosticSeverity::Error, resourceName, tokLine, tokCol,
                                    QStringLiteral("Unterminated string literal")});
            }
            GmlToken tok;
            tok.kind = TokenKind::String;
            tok.lexeme = source.substr(start, i - start);
            tok.stringValue.assign(source.substr(contentStart, contentEnd - contentStart));
            tok.line = tokLine;
            tok.column = tokCol;
            tok.charOffset = tokOff;
            tokens.push_back(std::move(tok));
            continue;
        }

        // Hex literal: $XXXX
        if (c == '$') {
            advance();
            const size_t hexStart = i;
            while (i < n && isHexDigit(peek())) advance();
            uint64_t val = 0;
            const std::string_view hexStr = source.substr(hexStart, i - hexStart);
            if (!hexStr.empty()) {
                std::from_chars(hexStr.data(), hexStr.data() + hexStr.size(), val, 16);
            }
            GmlToken tok;
            tok.kind = TokenKind::Number;
            tok.lexeme = source.substr(start, i - start);
            tok.numberValue = static_cast<double>(val);
            tok.int64Value = static_cast<int64_t>(val);
            tok.isInt64 = (val > 0x7FFFFFFFull);
            tok.line = tokLine;
            tok.column = tokCol;
            tok.charOffset = tokOff;
            tokens.push_back(std::move(tok));
            continue;
        }

        // Numeric literal: 0xHEX, integer, or float (including leading .5)
        if (isDigit(c) || (c == '.' && isDigit(peek(1)))) {
            if (c == '0' && (peek(1) == 'x' || peek(1) == 'X')) {
                advance();
                advance();
                const size_t hexStart = i;
                while (i < n && isHexDigit(peek())) advance();
                uint64_t val = 0;
                const std::string_view hexStr = source.substr(hexStart, i - hexStart);
                if (!hexStr.empty()) {
                    std::from_chars(hexStr.data(), hexStr.data() + hexStr.size(), val, 16);
                }
                GmlToken tok;
                tok.kind = TokenKind::Number;
                tok.lexeme = source.substr(start, i - start);
                tok.numberValue = static_cast<double>(val);
                tok.int64Value = static_cast<int64_t>(val);
                tok.isInt64 = (val > 0x7FFFFFFFull);
                tok.line = tokLine;
                tok.column = tokCol;
                tok.charOffset = tokOff;
                tokens.push_back(std::move(tok));
                continue;
            }

            bool hasDot = false;
            while (i < n && isDigit(peek())) advance();
            if (peek() == '.' && isDigit(peek(1))) {
                hasDot = true;
                advance();
                while (i < n && isDigit(peek())) advance();
            } else if (peek() == '.' && !isIdentStart(peek(1))) {
                // Trailing dot float like `1.`
                hasDot = true;
                advance();
            }

            const std::string_view numStr = source.substr(start, i - start);
            double dval = 0.0;
#if defined(__APPLE__)
            // Apple libc++ gates floating-point std::from_chars to macOS 26.0+;
            // QByteArray::toDouble is locale-independent (C locale) and zero-copy with fromRawData.
            dval = QByteArray::fromRawData(numStr.data(), static_cast<qsizetype>(numStr.size())).toDouble();
#else
            std::from_chars(numStr.data(), numStr.data() + numStr.size(), dval);
#endif
            GmlToken tok;
            tok.kind = TokenKind::Number;
            tok.lexeme = numStr;
            tok.numberValue = dval;
            if (!hasDot) {
                int64_t iv = 0;
                auto res = std::from_chars(numStr.data(), numStr.data() + numStr.size(), iv);
                if (res.ec == std::errc{}) {
                    tok.int64Value = iv;
                    tok.isInt64 = (iv > 2147483647LL || iv < -2147483648LL);
                }
            }
            tok.line = tokLine;
            tok.column = tokCol;
            tok.charOffset = tokOff;
            tokens.push_back(std::move(tok));
            continue;
        }

        // Identifiers & Keywords
        if (isIdentStart(c)) {
            while (i < n && isIdentCont(peek())) advance();
            const std::string_view ident = source.substr(start, i - start);
            GmlToken tok;
            tok.kind = classifyKeyword(ident);
            tok.lexeme = ident;
            tok.line = tokLine;
            tok.column = tokCol;
            tok.charOffset = tokOff;
            tokens.push_back(std::move(tok));
            continue;
        }

        // Operators & Punctuation
        auto emitTok = [&](TokenKind kind, size_t count) {
            for (size_t k = 0; k < count; ++k) advance();
            GmlToken tok;
            tok.kind = kind;
            tok.lexeme = source.substr(start, count);
            tok.line = tokLine;
            tok.column = tokCol;
            tok.charOffset = tokOff;
            tokens.push_back(std::move(tok));
        };

        const char c2 = peek(1);
        switch (c) {
        case '(': emitTok(TokenKind::LParen, 1); break;
        case ')': emitTok(TokenKind::RParen, 1); break;
        case '{': emitTok(TokenKind::LBrace, 1); break;
        case '}': emitTok(TokenKind::RBrace, 1); break;
        case ']': emitTok(TokenKind::RBracket, 1); break;
        case '[':
            if (c2 == '|') emitTok(TokenKind::LBracketBar, 2);
            else if (c2 == '?') emitTok(TokenKind::LBracketQ, 2);
            else if (c2 == '#') emitTok(TokenKind::LBracketHash, 2);
            else if (c2 == '@') emitTok(TokenKind::LBracketAt, 2);
            else emitTok(TokenKind::LBracket, 1);
            break;
        case ',': emitTok(TokenKind::Comma, 1); break;
        case ';': emitTok(TokenKind::Semicolon, 1); break;
        case '.': emitTok(TokenKind::Dot, 1); break;
        case '?': emitTok(TokenKind::Question, 1); break;
        case '~': emitTok(TokenKind::BitNot, 1); break;
        case ':':
            if (c2 == '=') emitTok(TokenKind::Assign, 2);
            else emitTok(TokenKind::Colon, 1);
            break;
        case '+':
            if (c2 == '+') emitTok(TokenKind::PlusPlus, 2);
            else if (c2 == '=') emitTok(TokenKind::PlusAssign, 2);
            else emitTok(TokenKind::Plus, 1);
            break;
        case '-':
            if (c2 == '-') emitTok(TokenKind::MinusMinus, 2);
            else if (c2 == '=') emitTok(TokenKind::MinusAssign, 2);
            else emitTok(TokenKind::Minus, 1);
            break;
        case '*':
            if (c2 == '=') emitTok(TokenKind::StarAssign, 2);
            else emitTok(TokenKind::Star, 1);
            break;
        case '/':
            if (c2 == '=') emitTok(TokenKind::SlashAssign, 2);
            else emitTok(TokenKind::Slash, 1);
            break;
        case '%':
            if (c2 == '=') emitTok(TokenKind::PercentAssign, 2);
            else emitTok(TokenKind::Percent, 1);
            break;
        case '&':
            if (c2 == '&') emitTok(TokenKind::LogAnd, 2);
            else if (c2 == '=') emitTok(TokenKind::AndAssign, 2);
            else emitTok(TokenKind::BitAnd, 1);
            break;
        case '|':
            if (c2 == '|') emitTok(TokenKind::LogOr, 2);
            else if (c2 == '=') emitTok(TokenKind::OrAssign, 2);
            else emitTok(TokenKind::BitOr, 1);
            break;
        case '^':
            if (c2 == '^') emitTok(TokenKind::LogXor, 2);
            else if (c2 == '=') emitTok(TokenKind::XorAssign, 2);
            else emitTok(TokenKind::BitXor, 1);
            break;
        case '!':
            if (c2 == '=') emitTok(TokenKind::NotEq, 2);
            else emitTok(TokenKind::Bang, 1);
            break;
        case '=':
            if (c2 == '=') emitTok(TokenKind::EqEq, 2);
            else emitTok(TokenKind::Assign, 1);
            break;
        case '<':
            if (c2 == '=') emitTok(TokenKind::Le, 2);
            else if (c2 == '>') emitTok(TokenKind::NotEq, 2);
            else if (c2 == '<') emitTok(TokenKind::Shl, 2);
            else emitTok(TokenKind::Lt, 1);
            break;
        case '>':
            if (c2 == '=') emitTok(TokenKind::Ge, 2);
            else if (c2 == '>') emitTok(TokenKind::Shr, 2);
            else emitTok(TokenKind::Gt, 1);
            break;
        default:
            advance();
            diagnostics.append({DiagnosticSeverity::Error, resourceName, tokLine, tokCol,
                                QStringLiteral("Unexpected character '%1'").arg(QChar::fromLatin1(c))});
            break;
        }
    }

    GmlToken eof;
    eof.kind = TokenKind::Eof;
    eof.line = line;
    eof.column = col;
    eof.charOffset = utf16Off;
    tokens.push_back(std::move(eof));
    return tokens;
}

} // namespace gmide::compiler

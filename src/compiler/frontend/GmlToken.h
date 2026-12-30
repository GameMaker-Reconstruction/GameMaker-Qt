#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace gmide::compiler {

enum class TokenKind : uint8_t {
    Eof = 0,
    Error,

    // Literals & identifiers
    Identifier,
    Number,       // Real/integer/hex literal (numericValue / int64Value)
    String,       // Unquoted string literal content (in stringValue)

    // Keywords
    KwIf,
    KwThen,
    KwElse,
    KwWhile,
    KwDo,
    KwUntil,
    KwFor,
    KwRepeat,
    KwSwitch,
    KwCase,
    KwDefault,
    KwBreak,
    KwContinue,
    KwExit,
    KwReturn,
    KwWith,
    KwVar,
    KwGlobalVar,
    KwEnum,
    KwBegin,
    KwEnd,
    KwDiv,
    KwMod,
    KwAnd,
    KwOr,
    KwXor,
    KwNot,

    // Punctuation & delimiters
    LParen,       // (
    RParen,       // )
    LBrace,       // {
    RBrace,       // }
    LBracket,     // [
    RBracket,     // ]
    LBracketBar,  // [|
    LBracketQ,    // [?
    LBracketHash, // [#
    LBracketAt,   // [@
    Comma,        // ,
    Semicolon,    // ;
    Colon,        // :
    Dot,          // .
    Question,     // ?

    // Operators
    Plus,         // +
    Minus,        // -
    Star,         // *
    Slash,        // /
    Percent,      // %
    PlusPlus,     // ++
    MinusMinus,   // --
    BitAnd,       // &
    BitOr,        // |
    BitXor,       // ^
    BitNot,       // ~
    Shl,          // <<
    Shr,          // >>
    LogAnd,       // &&
    LogOr,        // ||
    LogXor,       // ^^
    Bang,         // !

    // Comparisons
    EqEq,         // ==
    NotEq,        // != or <>
    Lt,           // <
    Le,           // <=
    Gt,           // >
    Ge,           // >=

    // Assignments
    Assign,       // = or :=
    PlusAssign,   // +=
    MinusAssign,  // -=
    StarAssign,   // *=
    SlashAssign,  // /=
    PercentAssign,// %=
    AndAssign,    // &=
    OrAssign,     // |=
    XorAssign,    // ^=
};

struct GmlToken {
    TokenKind kind = TokenKind::Eof;
    std::string_view lexeme;
    double numberValue = 0.0;
    int64_t int64Value = 0;
    bool isInt64 = false;
    bool isBool = false;
    std::string stringValue; // Used for String tokens (processed GMS 1.4 escapes/quotes)
    int line = 1;
    int column = 1;
    int32_t charOffset = 0;  // 0-based UTF-16 code unit offset in source (for .yydebug DBGI)
};

} // namespace gmide::compiler

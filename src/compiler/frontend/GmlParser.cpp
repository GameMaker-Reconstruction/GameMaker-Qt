#include "compiler/frontend/GmlParser.h"
#include "compiler/frontend/GmlBuiltins.h"
#include "compiler/frontend/GmlLexer.h"

#include <cmath>

namespace gmide::compiler {

namespace {

bool isAssignOp(TokenKind k) noexcept {
    switch (k) {
    case TokenKind::Assign:
    case TokenKind::PlusAssign:
    case TokenKind::MinusAssign:
    case TokenKind::StarAssign:
    case TokenKind::SlashAssign:
    case TokenKind::PercentAssign:
    case TokenKind::AndAssign:
    case TokenKind::OrAssign:
    case TokenKind::XorAssign:
        return true;
    default:
        return false;
    }
}

bool isBlockOpen(TokenKind k) noexcept {
    return k == TokenKind::LBrace || k == TokenKind::KwBegin;
}

bool isBlockClose(TokenKind k) noexcept {
    return k == TokenKind::RBrace || k == TokenKind::KwEnd;
}

// Evaluate a constant integer expression for `enum` member initializers
// Supports arithmetic, bitwise/shift, ternary, built-in GML constants, same-enum members,
// and qualified `EnumName.Member` references.
bool evalConstInt(
    const ExprNode* e,
    int64_t& out,
    const std::unordered_map<std::string, int64_t>* currentEnumMembers = nullptr,
    const std::unordered_map<std::string, std::unordered_map<std::string, int64_t>>* localEnums = nullptr,
    const CompileSymbolTable* symbols = nullptr) noexcept {
    if (!e) return false;
    switch (e->kind) {
    case ExprKind::Number:
        out = e->isInt64 ? e->int64Value : static_cast<int64_t>(e->numberValue);
        return true;
    case ExprKind::Ident: {
        if (currentEnumMembers) {
            if (auto it = currentEnumMembers->find(e->text); it != currentEnumMembers->end()) {
                out = it->second;
                return true;
            }
        }
        double cval = 0.0;
        if (GmlBuiltins::findConstant(e->text, cval)) {
            out = static_cast<int64_t>(cval);
            return true;
        }
        return false;
    }
    case ExprKind::Member: {
        if (e->left && e->left->kind == ExprKind::Ident) {
            if (localEnums) {
                if (auto eit = localEnums->find(e->left->text); eit != localEnums->end()) {
                    if (auto mit = eit->second.find(e->text); mit != eit->second.end()) {
                        out = mit->second;
                        return true;
                    }
                }
            }
            if (symbols) {
                if (auto eit = symbols->enums.find(e->left->text); eit != symbols->enums.end()) {
                    if (auto mit = eit->second.find(e->text); mit != eit->second.end()) {
                        out = mit->second;
                        return true;
                    }
                }
            }
        }
        return false;
    }
    case ExprKind::Unary: {
        int64_t v = 0;
        if (!evalConstInt(e->left, v, currentEnumMembers, localEnums, symbols)) return false;
        if (e->op == TokenKind::Minus) { out = -v; return true; }
        if (e->op == TokenKind::Plus) { out = v; return true; }
        if (e->op == TokenKind::BitNot) { out = ~v; return true; }
        if (e->op == TokenKind::Bang || e->op == TokenKind::KwNot) { out = (v == 0) ? 1 : 0; return true; }
        return false;
    }
    case ExprKind::Ternary: {
        int64_t c = 0, t = 0, f = 0;
        if (!evalConstInt(e->left, c, currentEnumMembers, localEnums, symbols) ||
            !evalConstInt(e->right, t, currentEnumMembers, localEnums, symbols) ||
            !evalConstInt(e->third, f, currentEnumMembers, localEnums, symbols)) {
            return false;
        }
        out = (c != 0) ? t : f;
        return true;
    }
    case ExprKind::Binary: {
        int64_t l = 0, r = 0;
        if (!evalConstInt(e->left, l, currentEnumMembers, localEnums, symbols) ||
            !evalConstInt(e->right, r, currentEnumMembers, localEnums, symbols)) {
            return false;
        }
        switch (e->op) {
        case TokenKind::Plus: out = l + r; return true;
        case TokenKind::Minus: out = l - r; return true;
        case TokenKind::Star: out = l * r; return true;
        case TokenKind::Slash:
        case TokenKind::KwDiv:
            if (r == 0) return false;
            out = l / r;
            return true;
        case TokenKind::Percent:
        case TokenKind::KwMod:
            if (r == 0) return false;
            out = l % r;
            return true;
        case TokenKind::Shl: out = l << r; return true;
        case TokenKind::Shr: out = l >> r; return true;
        case TokenKind::BitOr: out = l | r; return true;
        case TokenKind::BitAnd: out = l & r; return true;
        case TokenKind::BitXor: out = l ^ r; return true;
        case TokenKind::EqEq: out = (l == r) ? 1 : 0; return true;
        case TokenKind::NotEq: out = (l != r) ? 1 : 0; return true;
        case TokenKind::Lt: out = (l < r) ? 1 : 0; return true;
        case TokenKind::Le: out = (l <= r) ? 1 : 0; return true;
        case TokenKind::Gt: out = (l > r) ? 1 : 0; return true;
        case TokenKind::Ge: out = (l >= r) ? 1 : 0; return true;
        case TokenKind::LogAnd: out = (l != 0 && r != 0) ? 1 : 0; return true;
        case TokenKind::LogOr: out = (l != 0 || r != 0) ? 1 : 0; return true;
        case TokenKind::LogXor: out = ((l != 0) != (r != 0)) ? 1 : 0; return true;
        default: return false;
        }
    }
    default:
        return false;
    }
}

class ParserImpl {
public:
    ParserImpl(const std::vector<GmlToken>& tokens,
               const QString& resourceName,
               const CompileSymbolTable& symbols,
               GmlProgram& prog,
               QVector<CompileDiagnostic>& diags,
               int macroDepth = 0)
        : m_tokens(tokens),
          m_resName(resourceName),
          m_symbols(symbols),
          m_prog(prog),
          m_diags(diags),
          m_macroDepth(macroDepth) {}

    StmtNode* parseProgram() {
        StmtNode* block = m_prog.allocStmt(StmtKind::Block, 1, 1);
        while (!isAtEnd()) {
            skipSemicolons();
            if (isAtEnd()) break;
            if (isBlockClose(peek().kind)) {
                // Tolerate stray closing braces at top level only if needed, otherwise report
                errorAt(peek(), QStringLiteral("Unexpected '%1'").arg(QString::fromUtf8(peek().lexeme.data(), static_cast<qsizetype>(peek().lexeme.size()))));
                advance();
                continue;
            }
            const size_t before = m_pos;
            if (StmtNode* s = parseStatement()) {
                if (s->kind != StmtKind::Empty) {
                    block->stmts.push_back(s);
                }
            }
            if (m_pos == before) {
                errorAt(peek(), QStringLiteral("Unexpected token"));
                advance();
            }
        }
        return block;
    }

    ExprNode* parseExpression() {
        return parseTernary();
    }

    bool hasErrors() const noexcept { return m_hasError; }

private:
    const GmlToken& peek(size_t off = 0) const noexcept {
        const size_t idx = m_pos + off;
        return (idx < m_tokens.size()) ? m_tokens[idx] : m_tokens.back();
    }

    const GmlToken& advance() noexcept {
        const GmlToken& t = peek();
        if (m_pos + 1 < m_tokens.size()) {
            ++m_pos;
        }
        return t;
    }

    bool isAtEnd() const noexcept {
        return peek().kind == TokenKind::Eof;
    }

    bool check(TokenKind k) const noexcept {
        return peek().kind == k;
    }

    bool match(TokenKind k) noexcept {
        if (check(k)) {
            advance();
            return true;
        }
        return false;
    }

    void skipSemicolons() noexcept {
        while (check(TokenKind::Semicolon)) {
            advance();
        }
    }

    void errorAt(const GmlToken& tok, const QString& msg) {
        m_hasError = true;
        if (m_diags.size() < 64) {
            m_diags.append({DiagnosticSeverity::Error, m_resName, tok.line, tok.column, msg});
        }
    }

    bool expect(TokenKind k, const char* what) {
        if (match(k)) return true;
        const GmlToken& tok = peek();
        if (m_pos > 0 && tok.line != m_tokens[m_pos - 1].line) {
            const GmlToken& prev = m_tokens[m_pos - 1];
            GmlToken atPrevEnd = prev;
            atPrevEnd.column = prev.column + static_cast<int>(prev.lexeme.size());
            errorAt(atPrevEnd, QStringLiteral("Expected %1").arg(QString::fromLatin1(what)));
        } else {
            errorAt(tok, QStringLiteral("Expected %1").arg(QString::fromLatin1(what)));
        }
        return false;
    }

    // ------------------------------------------------------------------------
    // Statements
    // ------------------------------------------------------------------------
    StmtNode* parseStatement() {
        skipSemicolons();
        if (isAtEnd()) return m_prog.allocStmt(StmtKind::Empty);

        const GmlToken& tok = peek();
        switch (tok.kind) {
        case TokenKind::LBrace:
        case TokenKind::KwBegin:
            return parseBlock();
        case TokenKind::KwIf:
            return parseIf();
        case TokenKind::KwWhile:
            return parseWhile();
        case TokenKind::KwDo:
            return parseDoUntil();
        case TokenKind::KwFor:
            return parseFor();
        case TokenKind::KwRepeat:
            return parseRepeat();
        case TokenKind::KwWith:
            return parseWith();
        case TokenKind::KwSwitch:
            return parseSwitch();
        case TokenKind::KwVar:
            return parseVarDecl();
        case TokenKind::KwGlobalVar:
            return parseGlobalVarDecl();
        case TokenKind::KwEnum:
            return parseEnumDecl();
        case TokenKind::KwBreak:
            advance();
            skipSemicolons();
            return m_prog.allocStmt(StmtKind::Break, tok.line, tok.column, tok.charOffset);
        case TokenKind::KwContinue:
            advance();
            skipSemicolons();
            return m_prog.allocStmt(StmtKind::Continue, tok.line, tok.column, tok.charOffset);
        case TokenKind::KwExit:
            advance();
            skipSemicolons();
            return m_prog.allocStmt(StmtKind::Exit, tok.line, tok.column, tok.charOffset);
        case TokenKind::KwReturn:
            return parseReturn();
        default:
            return parseSimpleStatement();
        }
    }

    StmtNode* parseBlock() {
        const GmlToken open = advance();
        StmtNode* blk = m_prog.allocStmt(StmtKind::Block, open.line, open.column, open.charOffset);
        while (!isAtEnd() && !isBlockClose(peek().kind)) {
            skipSemicolons();
            if (isAtEnd() || isBlockClose(peek().kind)) break;
            const size_t before = m_pos;
            if (StmtNode* s = parseStatement()) {
                if (s->kind != StmtKind::Empty) {
                    blk->stmts.push_back(s);
                }
            }
            if (m_pos == before) {
                errorAt(peek(), QStringLiteral("Unexpected token in block"));
                advance();
            }
        }
        if (isBlockClose(peek().kind)) {
            blk->endCharOffset = advance().charOffset;
        } else {
            errorAt(peek(), QStringLiteral("Expected '}' or 'end' to close block"));
        }
        return blk;
    }

    StmtNode* parseIf() {
        const GmlToken kw = advance();
        StmtNode* s = m_prog.allocStmt(StmtKind::If, kw.line, kw.column, kw.charOffset);
        s->expr = parseExpression();
        match(TokenKind::KwThen); // Optional classic GML `then`
        s->body = parseStatement();
        skipSemicolons();
        if (match(TokenKind::KwElse)) {
            s->elseBody = parseStatement();
        }
        return s;
    }

    StmtNode* parseWhile() {
        const GmlToken kw = advance();
        StmtNode* s = m_prog.allocStmt(StmtKind::While, kw.line, kw.column, kw.charOffset);
        s->expr = parseExpression();
        match(TokenKind::KwDo); // Optional classic GML `while (cond) do stmt`
        s->body = parseStatement();
        return s;
    }

    StmtNode* parseDoUntil() {
        const GmlToken kw = advance();
        StmtNode* s = m_prog.allocStmt(StmtKind::DoUntil, kw.line, kw.column, kw.charOffset);
        s->body = parseStatement();
        skipSemicolons();
        if (check(TokenKind::KwUntil)) {
            s->endCharOffset = peek().charOffset;
        }
        expect(TokenKind::KwUntil, "'until'");
        s->expr = parseExpression();
        skipSemicolons();
        return s;
    }

    StmtNode* parseFor() {
        const GmlToken kw = advance();
        StmtNode* s = m_prog.allocStmt(StmtKind::For, kw.line, kw.column, kw.charOffset);
        expect(TokenKind::LParen, "'(' after 'for'");

        // Init statement (optional)
        if (!check(TokenKind::Semicolon)) {
            if (check(TokenKind::KwVar)) {
                s->body = parseVarDecl(false);
            } else {
                s->body = parseSimpleStatement(false);
            }
        } else {
            s->body = m_prog.allocStmt(StmtKind::Empty, kw.line, kw.column);
        }
        expect(TokenKind::Semicolon, "';' in 'for' header");

        // Condition (optional -> defaults to true / 1)
        if (!check(TokenKind::Semicolon)) {
            s->expr = parseExpression();
        } else {
            ExprNode* one = m_prog.allocExpr(ExprKind::Number, kw.line, kw.column);
            one->numberValue = 1.0;
            one->int64Value = 1;
            one->isBool = true;
            s->expr = one;
        }
        expect(TokenKind::Semicolon, "';' in 'for' header");

        // Increment/post statement (optional)
        if (!check(TokenKind::RParen)) {
            s->elseBody = parseSimpleStatement(false);
            match(TokenKind::Semicolon); // GMS tolerates trailing ';' before ')'
        } else {
            s->elseBody = m_prog.allocStmt(StmtKind::Empty, kw.line, kw.column);
        }
        expect(TokenKind::RParen, "')' after 'for' header");

        s->forBody = parseStatement();
        return s;
    }

    StmtNode* parseRepeat() {
        const GmlToken kw = advance();
        StmtNode* s = m_prog.allocStmt(StmtKind::Repeat, kw.line, kw.column, kw.charOffset);
        s->expr = parseExpression();
        s->body = parseStatement();
        return s;
    }

    StmtNode* parseWith() {
        const GmlToken kw = advance();
        StmtNode* s = m_prog.allocStmt(StmtKind::With, kw.line, kw.column, kw.charOffset);
        s->expr = parseExpression();
        match(TokenKind::KwDo);
        s->body = parseStatement();
        return s;
    }

    StmtNode* parseSwitch() {
        const GmlToken kw = advance();
        StmtNode* s = m_prog.allocStmt(StmtKind::Switch, kw.line, kw.column, kw.charOffset);
        s->expr = parseExpression();
        if (!isBlockOpen(peek().kind)) {
            errorAt(peek(), QStringLiteral("Expected '{' after switch expression"));
            return s;
        }
        advance();

        while (!isAtEnd() && !isBlockClose(peek().kind)) {
            skipSemicolons();
            if (isAtEnd() || isBlockClose(peek().kind)) break;

            if (match(TokenKind::KwCase)) {
                SwitchEntry entry;
                entry.caseExpr = parseExpression();
                expect(TokenKind::Colon, "':' after case value");
                s->switchEntries.push_back(entry);
            } else if (match(TokenKind::KwDefault)) {
                SwitchEntry entry;
                entry.isDefault = true;
                expect(TokenKind::Colon, "':' after 'default'");
                s->switchEntries.push_back(entry);
            } else {
                const size_t before = m_pos;
                StmtNode* st = parseStatement();
                if (st && st->kind != StmtKind::Empty) {
                    SwitchEntry entry;
                    entry.stmt = st;
                    s->switchEntries.push_back(entry);
                }
                if (m_pos == before) {
                    errorAt(peek(), QStringLiteral("Unexpected token inside switch"));
                    advance();
                }
            }
        }
        if (isBlockClose(peek().kind)) {
            advance();
        } else {
            errorAt(peek(), QStringLiteral("Expected '}' to close switch"));
        }
        return s;
    }

    StmtNode* parseVarDecl(bool consumeSemi = true) {
        const GmlToken kw = advance();
        StmtNode* s = m_prog.allocStmt(StmtKind::VarDecl, kw.line, kw.column, kw.charOffset);
        while (check(TokenKind::Identifier)) {
            const GmlToken nameTok = advance();
            std::string vname(nameTok.lexeme);
            m_prog.declareLocal(vname);
            s->varNames.push_back(vname);

            if (match(TokenKind::Assign)) {
                StmtNode* init = m_prog.allocStmt(StmtKind::Assign, nameTok.line, nameTok.column, nameTok.charOffset);
                ExprNode* lhs = m_prog.allocExpr(ExprKind::Ident, nameTok.line, nameTok.column);
                lhs->text = vname;
                init->op = TokenKind::Assign;
                init->expr = lhs;
                init->expr2 = parseExpression();
                s->stmts.push_back(init);
            }

            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        if (consumeSemi) skipSemicolons();
        return s;
    }

    StmtNode* parseGlobalVarDecl() {
        const GmlToken kw = advance();
        StmtNode* s = m_prog.allocStmt(StmtKind::GlobalVarDecl, kw.line, kw.column);
        while (check(TokenKind::Identifier)) {
            const GmlToken nameTok = advance();
            s->varNames.emplace_back(nameTok.lexeme);
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        skipSemicolons();
        return s;
    }

    StmtNode* parseEnumDecl() {
        const GmlToken kw = advance();
        if (!check(TokenKind::Identifier)) {
            errorAt(peek(), QStringLiteral("Expected enum name"));
            return m_prog.allocStmt(StmtKind::Empty, kw.line, kw.column);
        }
        std::string enumName(advance().lexeme);
        expect(TokenKind::LBrace, "'{' after enum name");
        auto& members = m_localEnums[enumName];
        int64_t nextVal = 0;
        while (!isAtEnd() && !check(TokenKind::RBrace)) {
            if (!check(TokenKind::Identifier)) {
                errorAt(peek(), QStringLiteral("Expected enum member identifier"));
                advance();
                continue;
            }
            std::string memberName(advance().lexeme);
            if (match(TokenKind::Assign)) {
                ExprNode* init = parseExpression();
                int64_t evaluated = 0;
                if (evalConstInt(init, evaluated, &members, &m_localEnums, &m_symbols)) {
                    nextVal = evaluated;
                } else {
                    errorAt(peek(), QStringLiteral("Enum value must be a constant integer expression"));
                }
            }
            members[memberName] = nextVal++;
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        expect(TokenKind::RBrace, "'}' after enum members");
        skipSemicolons();
        return m_prog.allocStmt(StmtKind::Empty, kw.line, kw.column);
    }

    bool canStartExpression(TokenKind k) const noexcept {
        switch (k) {
        case TokenKind::Identifier:
        case TokenKind::Number:
        case TokenKind::String:
        case TokenKind::LParen:
        case TokenKind::LBracket:
        case TokenKind::Plus:
        case TokenKind::Minus:
        case TokenKind::Bang:
        case TokenKind::KwNot:
        case TokenKind::BitNot:
        case TokenKind::PlusPlus:
        case TokenKind::MinusMinus:
            return true;
        default:
            return false;
        }
    }

    StmtNode* parseReturn() {
        const GmlToken kw = advance();
        StmtNode* s = m_prog.allocStmt(StmtKind::Return, kw.line, kw.column, kw.charOffset);
        if (!check(TokenKind::Semicolon) && !isBlockClose(peek().kind) &&
            !isAtEnd() && !check(TokenKind::KwElse) && !check(TokenKind::KwCase) &&
            !check(TokenKind::KwDefault) && !check(TokenKind::KwUntil) &&
            canStartExpression(peek().kind)) {
            s->expr = parseExpression();
        }
        skipSemicolons();
        return s;
    }

    // Simple statement: assignment, compound assignment, function call, or pre/post ++/--
    StmtNode* parseSimpleStatement(bool consumeSemi = true) {
        const GmlToken startTok = peek();

        // Prefix ++x or --x statement
        if (check(TokenKind::PlusPlus) || check(TokenKind::MinusMinus)) {
            const TokenKind op = advance().kind;
            ExprNode* target = parsePostfix(parsePrimary());
            ExprNode* inc = m_prog.allocExpr(ExprKind::PreIncDec, startTok.line, startTok.column);
            inc->op = op;
            inc->left = target;
            StmtNode* s = m_prog.allocStmt(StmtKind::ExprStmt, startTok.line, startTok.column, startTok.charOffset);
            s->expr = inc;
            if (consumeSemi) skipSemicolons();
            return s;
        }

        // Parse LHS (which may be a variable, member, index, function call, or postfix ++/--)
        ExprNode* lhs = parsePostfix(parsePrimary());
        if (!lhs) {
            errorAt(startTok, QStringLiteral("Expected statement"));
            advance();
            return m_prog.allocStmt(StmtKind::Empty, startTok.line, startTok.column, startTok.charOffset);
        }

        if (isAssignOp(peek().kind)) {
            const TokenKind assignOp = advance().kind;
            ExprNode* rhs = parseExpression();
            StmtNode* s = m_prog.allocStmt(StmtKind::Assign, startTok.line, startTok.column, startTok.charOffset);
            s->op = assignOp;
            s->expr = lhs;
            s->expr2 = rhs;
            if (consumeSemi) skipSemicolons();
            return s;
        }

        if (lhs->kind == ExprKind::Call || lhs->kind == ExprKind::PostIncDec || lhs->kind == ExprKind::PreIncDec) {
            StmtNode* s = m_prog.allocStmt(StmtKind::ExprStmt, startTok.line, startTok.column, startTok.charOffset);
            s->expr = lhs;
            if (consumeSemi) skipSemicolons();
            return s;
        }

        const GmlToken& errTok = peek();
        if (m_pos > 0 && errTok.line != m_tokens[m_pos - 1].line) {
            const GmlToken& prev = m_tokens[m_pos - 1];
            GmlToken atPrevEnd = prev;
            atPrevEnd.column = prev.column + static_cast<int>(prev.lexeme.size());
            errorAt(atPrevEnd, QStringLiteral("Assignment operator expected."));
        } else {
            errorAt(errTok, QStringLiteral("Assignment operator expected."));
        }
        if (consumeSemi) skipSemicolons();
        return m_prog.allocStmt(StmtKind::Empty, startTok.line, startTok.column);
    }

    // ------------------------------------------------------------------------
    // Expressions (exact GMS 1.4 operator precedence)
    // ------------------------------------------------------------------------
    ExprNode* parseTernary() {
        ExprNode* cond = parseLogOr();
        if (match(TokenKind::Question)) {
            ExprNode* thenExpr = parseExpression();
            expect(TokenKind::Colon, "':' in conditional expression");
            ExprNode* elseExpr = parseTernary();
            ExprNode* node = m_prog.allocExpr(ExprKind::Ternary, cond ? cond->line : 1, cond ? cond->column : 1);
            node->left = cond;
            node->right = thenExpr;
            node->third = elseExpr;
            return node;
        }
        return cond;
    }

    ExprNode* parseLogOr() {
        ExprNode* left = parseLogXor();
        while (check(TokenKind::LogOr) || check(TokenKind::KwOr)) {
            const GmlToken op = advance();
            ExprNode* right = parseLogXor();
            ExprNode* bin = m_prog.allocExpr(ExprKind::Binary, op.line, op.column);
            bin->op = TokenKind::LogOr;
            bin->left = left;
            bin->right = right;
            left = bin;
        }
        return left;
    }

    ExprNode* parseLogXor() {
        ExprNode* left = parseLogAnd();
        while (check(TokenKind::LogXor) || check(TokenKind::KwXor)) {
            const GmlToken op = advance();
            ExprNode* right = parseLogAnd();
            ExprNode* bin = m_prog.allocExpr(ExprKind::Binary, op.line, op.column);
            bin->op = TokenKind::LogXor;
            bin->left = left;
            bin->right = right;
            left = bin;
        }
        return left;
    }

    ExprNode* parseLogAnd() {
        ExprNode* left = parseComparison();
        while (check(TokenKind::LogAnd) || check(TokenKind::KwAnd)) {
            const GmlToken op = advance();
            ExprNode* right = parseComparison();
            ExprNode* bin = m_prog.allocExpr(ExprKind::Binary, op.line, op.column);
            bin->op = TokenKind::LogAnd;
            bin->left = left;
            bin->right = right;
            left = bin;
        }
        return left;
    }

    ExprNode* parseComparison() {
        ExprNode* left = parseBitOr();
        while (check(TokenKind::Lt) || check(TokenKind::Le) ||
               check(TokenKind::Gt) || check(TokenKind::Ge) ||
               check(TokenKind::EqEq) || check(TokenKind::Assign) ||
               check(TokenKind::NotEq)) {
            const GmlToken op = advance();
            ExprNode* right = parseBitOr();
            ExprNode* bin = m_prog.allocExpr(ExprKind::Binary, op.line, op.column);
            bin->op = (op.kind == TokenKind::Assign) ? TokenKind::EqEq : op.kind;
            bin->left = left;
            bin->right = right;
            left = bin;
        }
        return left;
    }

    ExprNode* parseBitOr() {
        ExprNode* left = parseBitXor();
        while (check(TokenKind::BitOr)) {
            const GmlToken op = advance();
            ExprNode* right = parseBitXor();
            ExprNode* bin = m_prog.allocExpr(ExprKind::Binary, op.line, op.column);
            bin->op = op.kind;
            bin->left = left;
            bin->right = right;
            left = bin;
        }
        return left;
    }

    ExprNode* parseBitXor() {
        ExprNode* left = parseBitAnd();
        while (check(TokenKind::BitXor)) {
            const GmlToken op = advance();
            ExprNode* right = parseBitAnd();
            ExprNode* bin = m_prog.allocExpr(ExprKind::Binary, op.line, op.column);
            bin->op = op.kind;
            bin->left = left;
            bin->right = right;
            left = bin;
        }
        return left;
    }

    ExprNode* parseBitAnd() {
        ExprNode* left = parseShift();
        while (check(TokenKind::BitAnd)) {
            const GmlToken op = advance();
            ExprNode* right = parseShift();
            ExprNode* bin = m_prog.allocExpr(ExprKind::Binary, op.line, op.column);
            bin->op = op.kind;
            bin->left = left;
            bin->right = right;
            left = bin;
        }
        return left;
    }

    ExprNode* parseShift() {
        ExprNode* left = parseAdditive();
        while (check(TokenKind::Shl) || check(TokenKind::Shr)) {
            const GmlToken op = advance();
            ExprNode* right = parseAdditive();
            ExprNode* bin = m_prog.allocExpr(ExprKind::Binary, op.line, op.column);
            bin->op = op.kind;
            bin->left = left;
            bin->right = right;
            left = bin;
        }
        return left;
    }

    ExprNode* parseAdditive() {
        ExprNode* left = parseMultiplicative();
        while (check(TokenKind::Plus) || check(TokenKind::Minus)) {
            const GmlToken op = advance();
            ExprNode* right = parseMultiplicative();
            ExprNode* bin = m_prog.allocExpr(ExprKind::Binary, op.line, op.column);
            bin->op = op.kind;
            bin->left = left;
            bin->right = right;
            left = bin;
        }
        return left;
    }

    ExprNode* parseMultiplicative() {
        ExprNode* left = parseUnary();
        while (check(TokenKind::Star) || check(TokenKind::Slash) ||
               check(TokenKind::KwDiv) || check(TokenKind::KwMod) ||
               check(TokenKind::Percent)) {
            const GmlToken op = advance();
            ExprNode* right = parseUnary();
            ExprNode* bin = m_prog.allocExpr(ExprKind::Binary, op.line, op.column);
            bin->op = (op.kind == TokenKind::Percent) ? TokenKind::KwMod : op.kind;
            bin->left = left;
            bin->right = right;
            left = bin;
        }
        return left;
    }

    ExprNode* parseUnary() {
        const GmlToken tok = peek();
        if (tok.kind == TokenKind::Plus) {
            advance();
            return parseUnary();
        }
        if (tok.kind == TokenKind::Minus || tok.kind == TokenKind::Bang ||
            tok.kind == TokenKind::KwNot || tok.kind == TokenKind::BitNot) {
            advance();
            ExprNode* u = m_prog.allocExpr(ExprKind::Unary, tok.line, tok.column);
            u->op = (tok.kind == TokenKind::KwNot) ? TokenKind::Bang : tok.kind;
            u->left = parseUnary();
            return u;
        }
        if (tok.kind == TokenKind::PlusPlus || tok.kind == TokenKind::MinusMinus) {
            advance();
            ExprNode* target = parsePostfix(parsePrimary());
            ExprNode* p = m_prog.allocExpr(ExprKind::PreIncDec, tok.line, tok.column);
            p->op = tok.kind;
            p->left = target;
            return p;
        }
        return parsePostfix(parsePrimary());
    }

    ExprNode* parsePostfix(ExprNode* expr) {
        if (!expr) return nullptr;
        for (;;) {
            if (check(TokenKind::LParen) && expr->kind == ExprKind::Ident) {
                const GmlToken lp = advance();
                ExprNode* call = m_prog.allocExpr(ExprKind::Call, expr->line, expr->column);
                call->text = expr->text;
                while (!check(TokenKind::RParen) && !isAtEnd()) {
                    call->args.push_back(parseExpression());
                    if (!match(TokenKind::Comma)) break;
                }
                expect(TokenKind::RParen, "')' after function arguments");
                expr = call;
                continue;
            }
            if (check(TokenKind::Dot)) {
                const GmlToken dot = advance();
                if (!check(TokenKind::Identifier)) {
                    errorAt(peek(), QStringLiteral("Expected member name after '.'"));
                    break;
                }
                const GmlToken field = advance();
                // Resolve enum member constant immediately if `EnumName.Member`
                if (expr->kind == ExprKind::Ident &&
                    !m_prog.localVarSet.count(expr->text) &&
                    !m_symbols.resources.count(expr->text)) {
                    const std::string fieldKey(field.lexeme);
                    int64_t enumVal = 0;
                    bool isKnownEnum = false;
                    bool foundEnum = false;
                    if (auto lit = m_localEnums.find(expr->text); lit != m_localEnums.end()) {
                        isKnownEnum = true;
                        if (auto mit = lit->second.find(fieldKey); mit != lit->second.end()) {
                            enumVal = mit->second;
                            foundEnum = true;
                        }
                    }
                    if (!foundEnum) {
                        if (auto eit = m_symbols.enums.find(expr->text); eit != m_symbols.enums.end()) {
                            isKnownEnum = true;
                            if (auto mit = eit->second.find(fieldKey); mit != eit->second.end()) {
                                enumVal = mit->second;
                                foundEnum = true;
                            }
                        }
                    }
                    if (foundEnum) {
                        ExprNode* num = m_prog.allocExpr(ExprKind::Number, dot.line, dot.column);
                        num->numberValue = static_cast<double>(enumVal);
                        num->int64Value = enumVal;
                        num->isInt64 = (enumVal > 2147483647LL || enumVal < -2147483648LL);
                        expr = num;
                        continue;
                    }
                    if (isKnownEnum) {
                        errorAt(field, QStringLiteral("Unknown enum entry '%1' in enum '%2'")
                                           .arg(QString::fromStdString(fieldKey),
                                                QString::fromStdString(expr->text)));
                        ExprNode* num = m_prog.allocExpr(ExprKind::Number, dot.line, dot.column);
                        num->numberValue = 0.0;
                        expr = num;
                        continue;
                    }
                }
                ExprNode* mem = m_prog.allocExpr(ExprKind::Member, dot.line, dot.column);
                mem->left = expr;
                mem->text.assign(field.lexeme);
                expr = mem;
                continue;
            }
            if (check(TokenKind::LBracket) || check(TokenKind::LBracketBar) ||
                check(TokenKind::LBracketQ) || check(TokenKind::LBracketHash) ||
                check(TokenKind::LBracketAt)) {
                const GmlToken lb = advance();
                ExprNode* idx = m_prog.allocExpr(ExprKind::Index, lb.line, lb.column);
                idx->left = expr;
                switch (lb.kind) {
                case TokenKind::LBracketAt: idx->accessor = AccessorKind::ArrayRef; break;
                case TokenKind::LBracketBar: idx->accessor = AccessorKind::List; break;
                case TokenKind::LBracketQ: idx->accessor = AccessorKind::Map; break;
                case TokenKind::LBracketHash: idx->accessor = AccessorKind::Grid; break;
                default: idx->accessor = AccessorKind::Array; break;
                }
                idx->args.push_back(parseExpression());
                if (match(TokenKind::Comma) && !check(TokenKind::RBracket)) {
                    idx->args.push_back(parseExpression());
                }
                expect(TokenKind::RBracket, "']' after subscript");
                expr = idx;
                continue;
            }
            if (check(TokenKind::PlusPlus) || check(TokenKind::MinusMinus)) {
                const GmlToken op = advance();
                ExprNode* post = m_prog.allocExpr(ExprKind::PostIncDec, op.line, op.column);
                post->op = op.kind;
                post->left = expr;
                expr = post;
                continue;
            }
            break;
        }
        return expr;
    }

    ExprNode* parsePrimary() {
        const GmlToken tok = peek();
        if (tok.kind == TokenKind::Number) {
            advance();
            ExprNode* n = m_prog.allocExpr(ExprKind::Number, tok.line, tok.column);
            n->numberValue = tok.numberValue;
            n->int64Value = tok.int64Value;
            n->isInt64 = tok.isInt64;
            n->isBool = tok.isBool;
            return n;
        }
        if (tok.kind == TokenKind::String) {
            advance();
            ExprNode* s = m_prog.allocExpr(ExprKind::String, tok.line, tok.column);
            s->text = tok.stringValue;
            return s;
        }
        if (tok.kind == TokenKind::Identifier) {
            advance();
            std::string name(tok.lexeme);
            // Expand user-defined / extension macros inline (only when not a call name or local var)
            if (!check(TokenKind::LParen) &&
                m_prog.localVarSet.find(name) == m_prog.localVarSet.end() &&
                m_macroDepth < 16) {
                auto mit = m_symbols.macros.find(name);
                if (mit != m_symbols.macros.end() && !mit->second.empty()) {
                    QVector<CompileDiagnostic> macroDiags;
                    auto macroToks = GmlLexer::tokenize(mit->second, m_resName, macroDiags);
                    if (macroDiags.isEmpty() && macroToks.size() > 1) {
                        ParserImpl sub(macroToks, m_resName, m_symbols, m_prog, m_diags, m_macroDepth + 1);
                        if (ExprNode* expanded = sub.parseExpression()) {
                            return expanded;
                        }
                    }
                }
            }
            ExprNode* id = m_prog.allocExpr(ExprKind::Ident, tok.line, tok.column);
            id->text = std::move(name);
            return id;
        }
        if (tok.kind == TokenKind::LParen) {
            advance();
            ExprNode* inner = parseExpression();
            expect(TokenKind::RParen, "')'");
            return inner;
        }
        if (tok.kind == TokenKind::LBracket) {
            // GMS 1.4 array literal `[e1, e2, ...]` -> @@NewGMLArray@@(e1, e2, ...)
            advance();
            ExprNode* call = m_prog.allocExpr(ExprKind::Call, tok.line, tok.column);
            call->text = "@@NewGMLArray@@";
            while (!check(TokenKind::RBracket) && !isAtEnd()) {
                call->args.push_back(parseExpression());
                if (!match(TokenKind::Comma)) break;
            }
            expect(TokenKind::RBracket, "']' after array literal");
            return call;
        }

        errorAt(tok, QStringLiteral("Unexpected token in expression"));
        return nullptr;
    }

    const std::vector<GmlToken>& m_tokens;
    size_t m_pos = 0;
    const QString& m_resName;
    const CompileSymbolTable& m_symbols;
    std::unordered_map<std::string, std::unordered_map<std::string, int64_t>> m_localEnums;
    GmlProgram& m_prog;
    QVector<CompileDiagnostic>& m_diags;
    int m_macroDepth = 0;
    bool m_hasError = false;
};

} // namespace

bool GmlParser::parse(std::string_view source,
                      const QString& resourceName,
                      const CompileSymbolTable& symbols,
                      GmlProgram& outProgram,
                      QVector<CompileDiagnostic>& diagnostics) {
    const qsizetype beforeErrs = diagnostics.size();
    const auto tokens = GmlLexer::tokenize(source, resourceName, diagnostics);
    ParserImpl impl(tokens, resourceName, symbols, outProgram, diagnostics);
    outProgram.root = impl.parseProgram();
    for (qsizetype i = beforeErrs; i < diagnostics.size(); ++i) {
        if (diagnostics[i].severity == DiagnosticSeverity::Error) {
            return false;
        }
    }
    return !impl.hasErrors();
}

bool GmlParser::evalConstantIntExpr(std::string_view exprSource,
                                    const CompileSymbolTable& symbols,
                                    const std::string& activeEnumName,
                                    int64_t& outValue) {
    QVector<CompileDiagnostic> dummyDiags;
    const auto tokens = GmlLexer::tokenize(exprSource, QString(), dummyDiags);
    if (tokens.empty() || tokens.front().kind == TokenKind::Eof) {
        return false;
    }
    GmlProgram prog;
    ParserImpl impl(tokens, QString(), symbols, prog, dummyDiags);
    ExprNode* expr = impl.parseExpression();
    if (!expr || impl.hasErrors()) {
        return false;
    }
    const std::unordered_map<std::string, int64_t>* activeMembers = nullptr;
    if (!activeEnumName.empty()) {
        if (auto it = symbols.enums.find(activeEnumName); it != symbols.enums.end()) {
            activeMembers = &it->second;
        }
    }
    return evalConstInt(expr, outValue, activeMembers, nullptr, &symbols);
}

void GmlGlobalPrescanner::scanSource(std::string_view sourceUtf8, CompileSymbolTable& symbols) {
    if (sourceUtf8.find("globalvar") == std::string_view::npos &&
        sourceUtf8.find("enum") == std::string_view::npos) {
        return;
    }
    QVector<CompileDiagnostic> dummyDiags;
    const auto toks = GmlLexer::tokenize(sourceUtf8, QString(), dummyDiags);
    for (size_t i = 0; i + 1 < toks.size(); ++i) {
        if (toks[i].kind == TokenKind::KwGlobalVar) {
            size_t j = i + 1;
            while (j < toks.size() && toks[j].kind == TokenKind::Identifier) {
                symbols.globalVars.insert(std::string(toks[j].lexeme));
                ++j;
                if (j < toks.size() && toks[j].kind == TokenKind::Comma) {
                    ++j;
                } else {
                    break;
                }
            }
            i = j;
        } else if (toks[i].kind == TokenKind::KwEnum &&
                   i + 2 < toks.size() &&
                   toks[i + 1].kind == TokenKind::Identifier &&
                   toks[i + 2].kind == TokenKind::LBrace) {
            PendingEnum pe;
            pe.name.assign(toks[i + 1].lexeme);
            // Ensure the enum entry exists even if its body is empty
            symbols.enums[pe.name];
            size_t j = i + 3;
            while (j < toks.size() && toks[j].kind != TokenKind::RBrace && toks[j].kind != TokenKind::Eof) {
                if (toks[j].kind != TokenKind::Identifier) {
                    ++j;
                    continue;
                }
                PendingMember pm;
                pm.name.assign(toks[j].lexeme);
                ++j;
                if (j < toks.size() && toks[j].kind == TokenKind::Assign) {
                    ++j;
                    const size_t startIdx = j;
                    int parenDepth = 0;
                    int bracketDepth = 0;
                    while (j < toks.size() && toks[j].kind != TokenKind::Eof) {
                        const TokenKind k = toks[j].kind;
                        if (k == TokenKind::LParen) {
                            ++parenDepth;
                        } else if (k == TokenKind::RParen) {
                            if (parenDepth > 0) --parenDepth;
                        } else if (k == TokenKind::LBracket || k == TokenKind::LBracketBar ||
                                   k == TokenKind::LBracketQ || k == TokenKind::LBracketHash ||
                                   k == TokenKind::LBracketAt) {
                            ++bracketDepth;
                        } else if (k == TokenKind::RBracket) {
                            if (bracketDepth > 0) --bracketDepth;
                        } else if (parenDepth == 0 && bracketDepth == 0 &&
                                   (k == TokenKind::Comma || k == TokenKind::RBrace)) {
                            break;
                        }
                        ++j;
                    }
                    if (j > startIdx) {
                        const char* beg = toks[startIdx].lexeme.data();
                        const char* end = toks[j - 1].lexeme.data() + toks[j - 1].lexeme.size();
                        if (beg && end >= beg) {
                            pm.initExpr.assign(beg, static_cast<size_t>(end - beg));
                        }
                    }
                }
                pe.members.push_back(std::move(pm));
                if (j < toks.size() && toks[j].kind == TokenKind::Comma) {
                    ++j;
                } else {
                    break;
                }
            }
            m_pendingEnums.push_back(std::move(pe));
            i = j;
        }
    }
}

void GmlGlobalPrescanner::resolveEnums(CompileSymbolTable& symbols) {
    if (m_pendingEnums.empty()) {
        return;
    }
    for (int pass = 0; pass < 8; ++pass) {
        bool anyChanged = false;
        for (const auto& pe : m_pendingEnums) {
            auto& members = symbols.enums[pe.name];
            int64_t nextVal = 0;
            bool haveNext = true;
            for (const auto& pm : pe.members) {
                if (pm.initExpr.empty()) {
                    if (haveNext) {
                        auto it = members.find(pm.name);
                        if (it == members.end() || it->second != nextVal) {
                            members[pm.name] = nextVal;
                            anyChanged = true;
                        }
                        ++nextVal;
                    }
                } else {
                    int64_t val = 0;
                    if (GmlParser::evalConstantIntExpr(pm.initExpr, symbols, pe.name, val)) {
                        auto it = members.find(pm.name);
                        if (it == members.end() || it->second != val) {
                            members[pm.name] = val;
                            anyChanged = true;
                        }
                        nextVal = val + 1;
                        haveNext = true;
                    } else {
                        haveNext = false;
                    }
                }
            }
        }
        if (!anyChanged) {
            break;
        }
    }
}

} // namespace gmide::compiler

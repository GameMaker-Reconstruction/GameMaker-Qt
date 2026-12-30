#pragma once

#include "compiler/frontend/GmlToken.h"

#include <cstdint>
#include <deque>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace gmide::compiler {

enum class AccessorKind : uint8_t {
    Array = 0,     // a[i] or a[i, j]
    ArrayRef,      // a[@ i] or a[@ i, j]
    List,          // a[| i]
    Map,           // a[? k]
    Grid,          // a[# x, y]
};

enum class ExprKind : uint8_t {
    Number,
    String,
    Ident,
    Unary,
    Binary,
    Ternary,
    Call,
    Member,        // lhs.field
    Index,         // base[idx1] or base[idx1, idx2] (or DS accessor)
    PreIncDec,     // ++x / --x
    PostIncDec,    // x++ / x--
};

struct ExprNode {
    ExprKind kind = ExprKind::Number;
    int line = 1;
    int column = 1;

    // Number literal
    double numberValue = 0.0;
    int64_t int64Value = 0;
    bool isInt64 = false;
    bool isBool = false;

    // String / Ident / Member field / Call name
    std::string text;

    // Operator (Unary, Binary, PreIncDec, PostIncDec)
    TokenKind op = TokenKind::Eof;

    // Sub-expressions
    ExprNode* left = nullptr;
    ExprNode* right = nullptr;
    ExprNode* third = nullptr;
    std::vector<ExprNode*> args; // Call arguments or Index subscripts (1 or 2)
    AccessorKind accessor = AccessorKind::Array;
};

enum class StmtKind : uint8_t {
    Block,
    Empty,
    ExprStmt,      // Function call or standalone ++/--
    Assign,        // lhs <assignOp> rhs
    If,
    While,
    DoUntil,
    For,
    Repeat,
    With,
    Switch,
    VarDecl,       // var a, b = 1;
    GlobalVarDecl, // globalvar a, b;
    Break,
    Continue,
    Exit,
    Return,
};

struct SwitchEntry {
    bool isDefault = false;
    ExprNode* caseExpr = nullptr; // nullptr for default or plain statement
    struct StmtNode* stmt = nullptr;
};

struct StmtNode {
    StmtKind kind = StmtKind::Empty;
    int line = 1;
    int column = 1;
    int32_t charOffset = -1;     // 0-based UTF-16 char offset of statement start
    int32_t endCharOffset = -1;  // Closing brace / until offset for debug stepping

    TokenKind op = TokenKind::Assign; // For Assign
    ExprNode* expr = nullptr;         // Condition / target / return value / lhs
    ExprNode* expr2 = nullptr;        // rhs of Assign

    StmtNode* body = nullptr;         // Then branch / loop body / for-init
    StmtNode* elseBody = nullptr;     // Else branch / for-post
    StmtNode* forBody = nullptr;      // For loop body

    std::vector<StmtNode*> stmts;     // Block / VarDecl init assignments
    std::vector<std::string> varNames;// Declared names for VarDecl / GlobalVarDecl
    std::vector<SwitchEntry> switchEntries;
};

// Arena-allocated AST unit (zero per-node malloc/free churn, stable pointers).
struct GmlProgram {
    std::deque<ExprNode> exprPool;
    std::deque<StmtNode> stmtPool;
    StmtNode* root = nullptr;

    // Order-preserving list of local variables declared with `var` in this code unit
    std::vector<std::string> localVars;
    std::unordered_set<std::string> localVarSet;

    ExprNode* allocExpr(ExprKind k, int line = 1, int col = 1) {
        exprPool.emplace_back();
        ExprNode& n = exprPool.back();
        n.kind = k;
        n.line = line;
        n.column = col;
        return &n;
    }

    StmtNode* allocStmt(StmtKind k, int line = 1, int col = 1, int32_t charOffset = -1) {
        stmtPool.emplace_back();
        StmtNode& n = stmtPool.back();
        n.kind = k;
        n.line = line;
        n.column = col;
        n.charOffset = charOffset;
        return &n;
    }

    void declareLocal(const std::string& name) {
        if (localVarSet.insert(name).second) {
            localVars.push_back(name);
        }
    }
};

// Shared project-wide symbol table passed into GmlParser and GmlVmCodegen.
struct CompileSymbolTable {
    // Resource names -> dense integer indices (sprites, sounds, backgrounds, paths, scripts,
    // shaders, fonts, timelines, objects, rooms)
    std::unordered_map<std::string, int32_t> resources;

    // Project / configuration / extension macros (name -> raw GML expression text)
    std::unordered_map<std::string, std::string> macros;

    // Global variables declared via `globalvar` across any script/event in the project
    std::unordered_set<std::string> globalVars;

    // Enum declarations: enumName -> (memberName -> int64 value)
    std::unordered_map<std::string, std::unordered_map<std::string, int64_t>> enums;

    // Known script names & extension function names (for optional diagnostics)
    std::unordered_set<std::string> scriptNames;
    std::unordered_set<std::string> extensionFuncNames;

    // Extension functions present in the project but excluded by CopyToMask for the current target
    // (e.g. Windows-only DLL extensions like GMSched when building for Linux/macOS).
    // Compiled as argument-evaluating no-op stubs returning 0.0 instead of emitting unresolved FUNC calls.
    std::unordered_set<std::string> stubbedExtensionFuncNames;
};

} // namespace gmide::compiler

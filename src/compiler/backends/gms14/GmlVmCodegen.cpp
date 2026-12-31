#include "compiler/backends/gms14/GmlVmCodegen.h"
#include "compiler/frontend/GmlBuiltins.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace gmide::compiler {

namespace {

// Stack frame info for clean unwinding on `exit` / `return` inside `switch`, `with`, or `repeat`
enum class ActiveFrameKind : uint8_t {
    With,
    Switch,
    Repeat,
};

struct ActiveFrame {
    ActiveFrameKind kind;
    VmType valueType = VmType::Int; // For Switch / Repeat stack cleanup
};

class CodegenImpl {
public:
    CodegenImpl(const GmlProgram& prog,
                const QString& resourceName,
                const CompileSymbolTable& symbols,
                bool shortCircuit,
                CompiledCodeUnit& out,
                QVector<CompileDiagnostic>& diags)
        : m_prog(prog),
          m_resName(resourceName),
          m_symbols(symbols),
          m_shortCircuit(shortCircuit),
          m_out(out),
          m_diags(diags) {
        m_out.localVars = prog.localVars;
        // Register standard GMS 1.4 sentinel patches (matching GML2VM constructor)
        m_out.varPatches.push_back({"prototype", VmVarScope::Instance, -1});
        m_out.varPatches.push_back({"@@array@@", VmVarScope::Instance, -1});
        m_out.varPatches.push_back({"arguments", VmVarScope::Local, -1});
    }

    bool run() {
        if (m_prog.root) {
            emitStmt(m_prog.root);
        }
        // Empty code blocks emit a single `exit.i` so CODE entry length is non-zero
        if (m_stream.pos() == 0) {
            emitDebugInfo(0);
            m_stream.emitU32(encodeInst1(VmOp::Exit, VmType::Int));
        }
        m_out.bytecode = std::move(m_stream.bytes());
        return !m_hasError;
    }

private:
    void emitDebugInfo(int32_t charIndex) {
        if (charIndex < 0) return;
        const int32_t pos = static_cast<int32_t>(m_stream.pos());
        if (m_lastDebugIdx >= 0 && m_out.debugInfo[static_cast<size_t>(m_lastDebugIdx)] == pos) {
            m_out.debugInfo[static_cast<size_t>(m_lastDebugIdx + 1)] = charIndex;
        } else if (m_lastDebugIdx < 0 ||
                   m_out.debugInfo[static_cast<size_t>(m_lastDebugIdx)] != pos ||
                   m_out.debugInfo[static_cast<size_t>(m_lastDebugIdx + 1)] != charIndex) {
            m_lastDebugIdx = static_cast<int32_t>(m_out.debugInfo.size());
            m_out.debugInfo.push_back(pos);
            m_out.debugInfo.push_back(charIndex);
        }
    }

    void errorAt(int line, int col, const QString& msg) {
        m_hasError = true;
        m_diags.append({DiagnosticSeverity::Error, m_resName, line, col, msg});
    }

    // ------------------------------------------------------------------------
    // Stack type helpers
    // ------------------------------------------------------------------------
    void pushType(VmType t) { m_typeStack.push_back(t); }

    VmType popType() {
        if (m_typeStack.empty()) return VmType::Variable;
        const VmType t = m_typeStack.back();
        m_typeStack.pop_back();
        return t;
    }

    VmType peekType() const noexcept {
        return m_typeStack.empty() ? VmType::Variable : m_typeStack.back();
    }

    void emitConv(VmType from, VmType to) {
        if (from != to) {
            m_stream.emitU32(encodeInst2(VmOp::Conv, from, to));
        }
    }

    void ensureTopType(VmType desired) {
        const VmType cur = popType();
        emitConv(cur, desired);
        pushType(desired);
    }

    void emitPushSmallInt(int16_t val, VmType asType = VmType::Int) {
        m_stream.emitU32(encodeInst1(VmOp::PushImmediate, VmType::Error, static_cast<uint16_t>(val)));
        pushType(asType);
    }

    void emitPushInt32(int32_t val) {
        if (val >= -32768 && val <= 32767) {
            emitPushSmallInt(static_cast<int16_t>(val), VmType::Int);
        } else {
            m_stream.emitU32(encodeInst1(VmOp::Push, VmType::Int));
            m_stream.emitI32(val);
            pushType(VmType::Int);
        }
    }

    void emitPushNumber(double d, int64_t i64, bool isInt64, bool isBool) {
        if (isBool) {
            emitPushSmallInt(static_cast<int16_t>(d != 0.0 ? 1 : 0), VmType::Bool);
            return;
        }
        if (isInt64) {
            m_stream.emitU32(encodeInst1(VmOp::Push, VmType::Long));
            m_stream.emitI64(i64);
            pushType(VmType::Long);
            return;
        }
        const double truncVal = static_cast<double>(static_cast<int64_t>(d));
        if (std::isfinite(d) && truncVal == d && std::abs(d) < 9.0e18) {
            const int64_t iv = static_cast<int64_t>(d);
            if (iv >= -32768 && iv <= 32767) {
                emitPushSmallInt(static_cast<int16_t>(iv), VmType::Int);
            } else if (iv >= -2147483648LL && iv <= 2147483647LL) {
                m_stream.emitU32(encodeInst1(VmOp::Push, VmType::Int));
                m_stream.emitI32(static_cast<int32_t>(iv));
                pushType(VmType::Int);
            } else {
                m_stream.emitU32(encodeInst1(VmOp::Push, VmType::Long));
                m_stream.emitI64(iv);
                pushType(VmType::Long);
            }
        } else {
            m_stream.emitU32(encodeInst1(VmOp::Push, VmType::Double));
            m_stream.emitF64(d);
            pushType(VmType::Double);
        }
    }

    void emitPushString(const std::string& s) {
        m_stream.emitU32(encodeInst1(VmOp::Push, VmType::String));
        m_out.stringPatches.push_back({s, m_stream.pos()});
        m_stream.emitI32(0); // Patched to 0-based STRG index when CODE is emitted
        pushType(VmType::String);
    }

    void emitCallByName(const std::string& name, int argCount) {
        const uint32_t callSite = m_stream.pos();
        m_out.funcPatches.push_back({name, callSite});
        m_stream.emitU32(encodeInst1(VmOp::Call, VmType::Int, static_cast<uint16_t>(argCount)));
        m_stream.emitI32(0); // Patched by FUNC linked list
        pushType(VmType::Variable);
    }

    // ------------------------------------------------------------------------
    // Variable classification & resolution
    // ------------------------------------------------------------------------
    struct VarTarget {
        bool isSimple = false;      // Uses embedded `who` in instruction low16 (no stack target, no array)
        bool isIndexed = false;     // Has 1 or 2 array subscripts
        int32_t simpleWho = VmObjectId::kSelf;
        VmVarScope scope = VmVarScope::Instance;
        std::string varName;
        const ExprNode* dynamicOwner = nullptr; // Non-null if stack target expression
        std::vector<const ExprNode*> indices;   // 0, 1, or 2 subscript expressions
        bool forceZeroIndex = false;            // Built-in array referenced without `[i]` -> auto `[0]`
    };

    bool isDeclaredLocal(const std::string& name) const noexcept {
        return m_prog.localVarSet.find(name) != m_prog.localVarSet.end() || name == "$$$$temp$$$$";
    }

    bool resolveConstTargetWho(const ExprNode* owner, int32_t& outWho, VmVarScope& outScope) const noexcept {
        if (!owner) return false;
        if (owner->kind == ExprKind::Ident) {
            if (owner->text == "global") {
                outWho = VmObjectId::kGlobal;
                outScope = VmVarScope::Global;
                return true;
            }
            if (owner->text == "self") {
                outWho = VmObjectId::kSelf;
                outScope = VmVarScope::Instance;
                return true;
            }
            if (owner->text == "other") {
                outWho = VmObjectId::kOther;
                outScope = VmVarScope::Instance;
                return true;
            }
            if (owner->text == "all") {
                outWho = VmObjectId::kAll;
                outScope = VmVarScope::Instance;
                return true;
            }
            auto rit = m_symbols.resources.find(owner->text);
            if (rit != m_symbols.resources.end() && rit->second >= 0) {
                outWho = rit->second;
                outScope = VmVarScope::Instance;
                return true;
            }
        }
        return false;
    }

    bool classifyVarTarget(const ExprNode* node, VarTarget& out) {
        if (!node) return false;

        if (node->kind == ExprKind::Index &&
            (node->accessor == AccessorKind::Array || node->accessor == AccessorKind::ArrayRef)) {
            if (!classifyVarTarget(node->left, out)) return false;
            out.isSimple = false;
            out.isIndexed = true;
            out.forceZeroIndex = false;
            out.indices.clear();
            for (const ExprNode* a : node->args) {
                out.indices.push_back(a);
            }
            return true;
        }

        if (node->kind == ExprKind::Member) {
            out.varName = node->text;
            out.isIndexed = false;
            int32_t who = VmObjectId::kSelf;
            VmVarScope scope = VmVarScope::Instance;
            if (resolveConstTargetWho(node->left, who, scope)) {
                out.isSimple = true;
                out.simpleWho = who;
                out.scope = scope;
                out.dynamicOwner = nullptr;
            } else {
                out.isSimple = false;
                out.scope = VmVarScope::Instance;
                out.dynamicOwner = node->left;
            }
            return true;
        }

        if (node->kind == ExprKind::Ident) {
            out.varName = node->text;
            out.isIndexed = false;
            out.dynamicOwner = nullptr;

            // 1. Local `var`
            if (isDeclaredLocal(node->text)) {
                out.isSimple = true;
                out.simpleWho = VmObjectId::kLocal;
                out.scope = VmVarScope::Local;
                return true;
            }

            // 2. Built-in variable (global, global array, instance, instance array)
            const BuiltinVarKind bk = GmlBuiltins::lookupVariable(node->text);
            if (bk != BuiltinVarKind::None) {
                out.simpleWho = VmObjectId::kSelf;
                out.scope = VmVarScope::Instance;
                if (bk == BuiltinVarKind::GlobalArray || bk == BuiltinVarKind::InstanceArray) {
                    // Bare built-in array reference defaults to index 0 (Class103.cs line 6759)
                    out.isSimple = false;
                    out.isIndexed = true;
                    out.forceZeroIndex = true;
                } else {
                    out.isSimple = true;
                }
                return true;
            }

            // 3. `globalvar`
            if (m_symbols.globalVars.find(node->text) != m_symbols.globalVars.end()) {
                out.isSimple = true;
                out.simpleWho = VmObjectId::kGlobal;
                out.scope = VmVarScope::Global;
                return true;
            }

            // 4. Regular user instance variable
            out.isSimple = true;
            out.simpleWho = VmObjectId::kSelf;
            out.scope = VmVarScope::Instance;
            return true;
        }

        return false;
    }

    // Push stack target (who) + optional 1D/2D array index for non-simple variable access.
    // Returns variable flag mask (0 for indexed array, kNotArray for unindexed dynamic dot).
    uint32_t emitTargetAndIndexOnStack(const VarTarget& vt) {
        if (vt.dynamicOwner) {
            emitExpr(vt.dynamicOwner);
            ensureTopType(VmType::Int);
        } else {
            emitPushInt32(vt.simpleWho);
        }

        if (vt.isIndexed) {
            if (vt.forceZeroIndex || vt.indices.empty()) {
                emitPushSmallInt(0, VmType::Int);
            } else {
                emitExpr(vt.indices[0]);
                ensureTopType(VmType::Int);
                if (vt.indices.size() >= 2) {
                    // 2D array index: chkindex, * 32000, + idx2 (chkindex) (GML2VM.cs line 917)
                    m_stream.emitU32(encodeInst1(VmOp::Break, VmType::Error, 0xFFFFu));
                    emitPushInt32(32000);
                    m_stream.emitU32(encodeInst2(VmOp::Mul, VmType::Int, VmType::Int));
                    popType(); // pop 32000
                    emitExpr(vt.indices[1]);
                    ensureTopType(VmType::Int);
                    m_stream.emitU32(encodeInst1(VmOp::Break, VmType::Error, 0xFFFFu));
                    m_stream.emitU32(encodeInst2(VmOp::Add, VmType::Int, VmType::Int));
                    popType(); // pop idx2
                }
            }
            popType(); // index consumed by var instruction
            popType(); // owner consumed by var instruction
            return 0u; // Array flag: bit 31 = 0
        }

        popType(); // owner consumed by var instruction
        return VmVarFlags::kNotArray;
    }

    void emitSimpleVarRead(const VarTarget& vt) {
        int32_t who = vt.simpleWho;
        uint32_t flags = VmVarFlags::kSimpleVar;
        if (who >= 100000) {
            who -= 100000;
            flags |= VmVarFlags::kObjIndOver;
        }
        VmOp op = VmOp::Push;
        if (who == VmObjectId::kLocal) {
            op = VmOp::PushLocal;
        } else if (who == VmObjectId::kGlobal) {
            op = VmOp::PushGlobal;
        } else if (who == VmObjectId::kSelf && GmlBuiltins::isGlobalBuiltinVariable(vt.varName)) {
            op = VmOp::PushBuiltin;
        }

        const int32_t patchPos = static_cast<int32_t>(m_stream.pos());
        m_out.varPatches.push_back({vt.varName, vt.scope, patchPos});
        m_stream.emitU32(encodeInst1(op, VmType::Variable, static_cast<uint16_t>(who & 0xFFFF)));
        m_stream.emitU32(flags);
        pushType(VmType::Variable);
    }

    void emitSimpleVarWrite(const VarTarget& vt, VmType valType) {
        int32_t who = vt.simpleWho;
        uint32_t flags = VmVarFlags::kSimpleVar;
        if (who >= 100000) {
            who -= 100000;
            flags |= VmVarFlags::kObjIndOver;
        }
        const int32_t patchPos = static_cast<int32_t>(m_stream.pos());
        m_out.varPatches.push_back({vt.varName, vt.scope, patchPos});
        m_stream.emitU32(encodeInst2(VmOp::Pop, VmType::Variable, valType, static_cast<uint16_t>(who & 0xFFFF)));
        m_stream.emitU32(flags);
    }

    void emitVarRead(const ExprNode* node) {
        VarTarget vt;
        if (!classifyVarTarget(node, vt)) {
            errorAt(node ? node->line : 1, node ? node->column : 1, QStringLiteral("Invalid variable reference"));
            emitPushSmallInt(0);
            return;
        }
        if (vt.isSimple) {
            emitSimpleVarRead(vt);
            return;
        }
        const uint32_t flags = emitTargetAndIndexOnStack(vt);
        const int32_t patchPos = static_cast<int32_t>(m_stream.pos());
        m_out.varPatches.push_back({vt.varName, vt.scope, patchPos});
        m_stream.emitU32(encodeInst1(VmOp::Push, VmType::Variable));
        m_stream.emitU32(flags);
        pushType(VmType::Variable);
    }

    void emitVarWrite(const ExprNode* lhs, VmType valType) {
        VarTarget vt;
        if (!classifyVarTarget(lhs, vt)) {
            errorAt(lhs ? lhs->line : 1, lhs ? lhs->column : 1, QStringLiteral("Cannot assign to expression"));
            m_stream.emitU32(encodeInst1(VmOp::PopNull, valType));
            return;
        }
        if (vt.isSimple) {
            emitSimpleVarWrite(vt, valType);
            return;
        }
        const uint32_t flags = emitTargetAndIndexOnStack(vt);
        const int32_t patchPos = static_cast<int32_t>(m_stream.pos());
        m_out.varPatches.push_back({vt.varName, vt.scope, patchPos});
        m_stream.emitU32(encodeInst2(VmOp::Pop, VmType::Variable, valType));
        m_stream.emitU32(flags);
    }

    // ------------------------------------------------------------------------
    // DS Accessor lowering ([|, [?, [#)
    // ------------------------------------------------------------------------
    bool isDsAccessor(const ExprNode* e) const noexcept {
        return e && e->kind == ExprKind::Index &&
               (e->accessor == AccessorKind::List ||
                e->accessor == AccessorKind::Map ||
                e->accessor == AccessorKind::Grid);
    }

    void emitDsAccessorRead(const ExprNode* e) {
        std::vector<const ExprNode*> callArgs;
        callArgs.push_back(e->left);
        for (const ExprNode* a : e->args) callArgs.push_back(a);

        // Push args in reverse order, converted to Variable
        for (int i = static_cast<int>(callArgs.size()) - 1; i >= 0; --i) {
            emitExpr(callArgs[i]);
            ensureTopType(VmType::Variable);
            popType();
        }
        const char* fn = (e->accessor == AccessorKind::List)
                             ? "ds_list_find_value"
                             : (e->accessor == AccessorKind::Map ? "ds_map_find_value" : "ds_grid_get");
        emitCallByName(fn, static_cast<int>(callArgs.size()));
    }

    void emitDsAccessorAssign(const ExprNode* lhs, TokenKind assignOp, const ExprNode* rhs) {
        // Compute final value (handling compound +=, -=, etc. if needed)
        std::vector<const ExprNode*> setArgs;
        setArgs.push_back(lhs->left);
        for (const ExprNode* a : lhs->args) setArgs.push_back(a);

        // Push value FIRST (it's the LAST argument, pushed first in reverse-arg order!)
        if (assignOp == TokenKind::Assign) {
            emitExpr(rhs);
            ensureTopType(VmType::Variable);
            popType();
        } else {
            emitDsAccessorRead(lhs);
            emitExpr(rhs);
            emitCompoundBinaryOp(assignOp, popType());
            ensureTopType(VmType::Variable);
            popType();
        }

        // Push remaining args in reverse order
        for (int i = static_cast<int>(setArgs.size()) - 1; i >= 0; --i) {
            emitExpr(setArgs[i]);
            ensureTopType(VmType::Variable);
            popType();
        }
        const char* fn = (lhs->accessor == AccessorKind::List)
                             ? "ds_list_set"
                             : (lhs->accessor == AccessorKind::Map ? "ds_map_set" : "ds_grid_set");
        emitCallByName(fn, static_cast<int>(setArgs.size()) + 1);
        m_stream.emitU32(encodeInst1(VmOp::PopNull, popType()));
    }

    // ------------------------------------------------------------------------
    // Expressions
    // ------------------------------------------------------------------------
    void emitExpr(const ExprNode* e) {
        if (!e) {
            emitPushSmallInt(0);
            return;
        }
        switch (e->kind) {
        case ExprKind::Number:
            emitPushNumber(e->numberValue, e->int64Value, e->isInt64, e->isBool);
            break;
        case ExprKind::String:
            emitPushString(e->text);
            break;
        case ExprKind::Ident: {
            // Check local variable FIRST (shadows constants/resources just like GML)
            if (isDeclaredLocal(e->text)) {
                emitVarRead(e);
                break;
            }
            // Built-in variables take precedence over resources/constants
            if (GmlBuiltins::lookupVariable(e->text) != BuiltinVarKind::None) {
                emitVarRead(e);
                break;
            }
            // Match GMAssetCompiler 1.4 (Class84::method_4 / method_5 / method_6):
            // standalone `self` and `other` expressions evaluate to the runtime instance ID
            // (`self.id` / `other.id`), not the raw keyword constants -1 / -2.
            // (Member-access LHS `self.x` / `other.x` is handled directly in classifyVarTarget.)
            if (e->text == "self" || e->text == "other") {
                VarTarget vt;
                vt.isSimple = true;
                vt.simpleWho = (e->text == "self") ? VmObjectId::kSelf : VmObjectId::kOther;
                vt.scope = VmVarScope::Instance;
                vt.varName = "id";
                emitSimpleVarRead(vt);
                break;
            }
            // Built-in constants (true, false, pi, all, noone, global, c_*, vk_*, ...)
            // Match GMS 1.4 (Class103.cs smethod_20 + GML2VM.cs method_27): `true` and `false`
            // are plain numeric constants (1 / 0, VmType::Int -> VALUE_REAL), NOT VALUE_BOOL.
            double cval = 0.0;
            if (GmlBuiltins::findConstant(e->text, cval)) {
                emitPushNumber(cval, static_cast<int64_t>(cval), false, false);
                break;
            }
            // Project resource index (sprites, objects, rooms, fonts, sounds, paths, timelines, backgrounds, scripts, shaders)
            auto rit = m_symbols.resources.find(e->text);
            if (rit != m_symbols.resources.end()) {
                emitPushInt32(rit->second);
                break;
            }
            // User globalvar or instance variable
            emitVarRead(e);
            break;
        }
        case ExprKind::Member:
            emitVarRead(e);
            break;
        case ExprKind::Index:
            if (isDsAccessor(e)) {
                emitDsAccessorRead(e);
            } else {
                emitVarRead(e);
            }
            break;
        case ExprKind::Call: {
            if (m_symbols.stubbedExtensionFuncNames.find(e->text) != m_symbols.stubbedExtensionFuncNames.end()) {
                // Extension function excluded by CopyToMask for the current target platform:
                // evaluate arguments for side effects, discard them, and yield 0.0 (no-op stub).
                for (const ExprNode* arg : e->args) {
                    emitExpr(arg);
                    m_stream.emitU32(encodeInst1(VmOp::PopNull, popType()));
                }
                emitPushNumber(0.0, 0, false, false);
                break;
            }
            // GMS 1.4 pushes arguments in REVERSE order, each converted to Variable
            for (int i = static_cast<int>(e->args.size()) - 1; i >= 0; --i) {
                emitExpr(e->args[i]);
                ensureTopType(VmType::Variable);
                popType();
            }
            emitCallByName(e->text, static_cast<int>(e->args.size()));
            break;
        }
        case ExprKind::Unary:
            emitUnary(e);
            break;
        case ExprKind::Binary:
            emitBinary(e);
            break;
        case ExprKind::Ternary:
            emitTernary(e);
            break;
        case ExprKind::PreIncDec:
            emitPreIncDec(e, true);
            break;
        case ExprKind::PostIncDec:
            emitPostIncDec(e, true);
            break;
        }
    }

    void emitUnary(const ExprNode* e) {
        emitExpr(e->left);
        VmType t = peekType();
        switch (e->op) {
        case TokenKind::Minus:
            if (t == VmType::Bool) {
                ensureTopType(VmType::Int);
                t = VmType::Int;
            }
            m_stream.emitU32(encodeInst1(VmOp::Neg, t));
            break;
        case TokenKind::Bang:
        case TokenKind::KwNot:
            if (t != VmType::Bool) {
                ensureTopType(VmType::Bool);
                t = VmType::Bool;
            }
            m_stream.emitU32(encodeInst1(VmOp::Not, t));
            break;
        case TokenKind::BitNot:
            if (t == VmType::Double || t == VmType::Float || t == VmType::Variable) {
                ensureTopType(VmType::Int);
                t = VmType::Int;
            }
            m_stream.emitU32(encodeInst1(VmOp::Not, t));
            break;
        default:
            break;
        }
    }

    void promoteOperandForBinary(TokenKind op) {
        const VmType t = peekType();
        switch (op) {
        case TokenKind::Slash:
            if (t != VmType::Double && t != VmType::Variable) {
                ensureTopType(VmType::Double);
            }
            break;
        case TokenKind::Plus:
        case TokenKind::Minus:
        case TokenKind::Star:
        case TokenKind::KwDiv:
        case TokenKind::KwMod:
            if (t == VmType::Bool) {
                ensureTopType(VmType::Int);
            }
            break;
        case TokenKind::LogAnd:
        case TokenKind::LogOr:
        case TokenKind::LogXor:
            if (t != VmType::Bool) {
                ensureTopType(VmType::Bool);
            }
            break;
        case TokenKind::BitAnd:
        case TokenKind::BitOr:
        case TokenKind::BitXor:
            if (t != VmType::Int) {
                if (t == VmType::Variable || t == VmType::Double || t == VmType::Long) {
                    ensureTopType(VmType::Long);
                } else {
                    ensureTopType(VmType::Int);
                }
            }
            break;
        case TokenKind::Shl:
        case TokenKind::Shr:
            if (t != VmType::Long) {
                ensureTopType(VmType::Long);
            }
            break;
        default:
            break;
        }
    }

    void emitBinary(const ExprNode* e) {
        // Short-circuit && and || matching GMS 1.4 GML2VM::method_30
        if (m_shortCircuit && (e->op == TokenKind::LogAnd || e->op == TokenKind::LogOr)) {
            VmLabel lblShort;
            VmLabel lblEnd;
            emitExpr(e->left);
            ensureTopType(VmType::Bool);
            popType();
            if (e->op == TokenKind::LogAnd) {
                lblShort.emitJump(m_stream, VmOp::BFalse);
            } else {
                lblShort.emitJump(m_stream, VmOp::BTrue);
            }
            emitExpr(e->right);
            ensureTopType(VmType::Bool);
            popType();
            lblEnd.emitJump(m_stream, VmOp::Branch);
            lblShort.mark(m_stream);
            m_stream.emitU32(encodeInst1(VmOp::Push, VmType::Error, (e->op == TokenKind::LogOr) ? 1u : 0u));
            lblEnd.mark(m_stream);
            pushType(VmType::Bool);
            return;
        }

        emitExpr(e->left);
        promoteOperandForBinary(e->op);
        emitExpr(e->right);
        promoteOperandForBinary(e->op);

        const VmType rightType = popType();
        const VmType leftType = popType();
        const int rSz = vmTypeStackSize(rightType);
        const int lSz = vmTypeStackSize(leftType);
        VmType resultType = (rSz > lSz) ? rightType : leftType;
        if (rSz == lSz) {
            resultType = static_cast<VmType>(std::min(static_cast<uint8_t>(rightType), static_cast<uint8_t>(leftType)));
        }

        switch (e->op) {
        case TokenKind::Lt:
            m_stream.emitU32(encodeCmp(rightType, leftType, VmCond::Lt));
            pushType(VmType::Bool);
            break;
        case TokenKind::Le:
            m_stream.emitU32(encodeCmp(rightType, leftType, VmCond::Le));
            pushType(VmType::Bool);
            break;
        case TokenKind::EqEq:
            m_stream.emitU32(encodeCmp(rightType, leftType, VmCond::Eq));
            pushType(VmType::Bool);
            break;
        case TokenKind::NotEq:
            m_stream.emitU32(encodeCmp(rightType, leftType, VmCond::Ne));
            pushType(VmType::Bool);
            break;
        case TokenKind::Ge:
            m_stream.emitU32(encodeCmp(rightType, leftType, VmCond::Ge));
            pushType(VmType::Bool);
            break;
        case TokenKind::Gt:
            m_stream.emitU32(encodeCmp(rightType, leftType, VmCond::Gt));
            pushType(VmType::Bool);
            break;
        case TokenKind::Plus:
            m_stream.emitU32(encodeInst2(VmOp::Add, rightType, leftType));
            pushType(resultType);
            break;
        case TokenKind::Minus:
            m_stream.emitU32(encodeInst2(VmOp::Sub, rightType, leftType));
            pushType(resultType);
            break;
        case TokenKind::Star:
            m_stream.emitU32(encodeInst2(VmOp::Mul, rightType, leftType));
            pushType(resultType);
            break;
        case TokenKind::Slash:
            m_stream.emitU32(encodeInst2(VmOp::Div, rightType, leftType));
            pushType(resultType);
            break;
        case TokenKind::KwDiv:
            m_stream.emitU32(encodeInst2(VmOp::Rem, rightType, leftType));
            pushType(resultType);
            break;
        case TokenKind::KwMod:
            m_stream.emitU32(encodeInst2(VmOp::Mod, rightType, leftType));
            pushType(resultType);
            break;
        case TokenKind::LogAnd:
        case TokenKind::BitAnd:
            m_stream.emitU32(encodeInst2(VmOp::And, rightType, leftType));
            pushType(resultType);
            break;
        case TokenKind::LogOr:
        case TokenKind::BitOr:
            m_stream.emitU32(encodeInst2(VmOp::Or, rightType, leftType));
            pushType(resultType);
            break;
        case TokenKind::LogXor:
        case TokenKind::BitXor:
            m_stream.emitU32(encodeInst2(VmOp::Xor, rightType, leftType));
            pushType(resultType);
            break;
        case TokenKind::Shl:
            m_stream.emitU32(encodeInst2(VmOp::Shl, rightType, leftType));
            pushType(resultType);
            break;
        case TokenKind::Shr:
            m_stream.emitU32(encodeInst2(VmOp::Shr, rightType, leftType));
            pushType(resultType);
            break;
        default:
            pushType(resultType);
            break;
        }
    }

    void emitTernary(const ExprNode* e) {
        VmLabel lblElse;
        VmLabel lblEnd;
        emitExpr(e->left);
        ensureTopType(VmType::Bool);
        popType();
        lblElse.emitJump(m_stream, VmOp::BFalse);

        emitExpr(e->right);
        ensureTopType(VmType::Variable);
        popType();
        lblEnd.emitJump(m_stream, VmOp::Branch);

        lblElse.mark(m_stream);
        emitExpr(e->third);
        ensureTopType(VmType::Variable);
        popType();

        lblEnd.mark(m_stream);
        pushType(VmType::Variable);
    }

    void emitCompoundBinaryOp(TokenKind assignOp, VmType rhsType) {
        VmOp vmOp = VmOp::Add;
        bool isBitwise = false;
        switch (assignOp) {
        case TokenKind::PlusAssign:    vmOp = VmOp::Add; break;
        case TokenKind::MinusAssign:   vmOp = VmOp::Sub; break;
        case TokenKind::StarAssign:    vmOp = VmOp::Mul; break;
        case TokenKind::SlashAssign:   vmOp = VmOp::Div; break;
        case TokenKind::PercentAssign: vmOp = VmOp::Mod; break;
        case TokenKind::AndAssign:     vmOp = VmOp::And; isBitwise = true; break;
        case TokenKind::OrAssign:      vmOp = VmOp::Or;  isBitwise = true; break;
        case TokenKind::XorAssign:     vmOp = VmOp::Xor; isBitwise = true; break;
        default: break;
        }
        if (isBitwise) {
            if (rhsType != VmType::Int && rhsType != VmType::Long) {
                emitConv(rhsType, VmType::Int);
                rhsType = VmType::Int;
            }
        } else if (rhsType == VmType::Bool) {
            emitConv(rhsType, VmType::Int);
            rhsType = VmType::Int;
        }
        m_stream.emitU32(encodeInst2(vmOp, rhsType, VmType::Variable));
    }

    void emitAssign(const StmtNode* s) {
        if (isDsAccessor(s->expr)) {
            emitDsAccessorAssign(s->expr, s->op, s->expr2);
            return;
        }
        if (s->op == TokenKind::Assign) {
            emitExpr(s->expr2);
            const VmType rhsType = popType();
            emitVarWrite(s->expr, rhsType);
            return;
        }

        // Compound assignment (+=, -=, *=, /=, %=, &=, |=, ^=) matching GML2VM::method_41
        VarTarget vt;
        if (!classifyVarTarget(s->expr, vt)) {
            errorAt(s->line, s->column, QStringLiteral("Invalid compound assignment target"));
            return;
        }
        if (vt.isSimple) {
            emitSimpleVarRead(vt);
            popType();
            emitExpr(s->expr2);
            emitCompoundBinaryOp(s->op, popType());
            emitSimpleVarWrite(vt, VmType::Variable);
        } else {
            const uint32_t flags = emitTargetAndIndexOnStack(vt);
            if (vt.isIndexed) {
                m_stream.emitU32(encodeInst1(VmOp::Dup, VmType::Int, 1)); // Dup target + idx
            } else {
                m_stream.emitU32(encodeInst1(VmOp::Dup, VmType::Int, 0)); // Dup target
            }
            {
                const int32_t p = static_cast<int32_t>(m_stream.pos());
                m_out.varPatches.push_back({vt.varName, vt.scope, p});
                m_stream.emitU32(encodeInst1(VmOp::Push, VmType::Variable));
                m_stream.emitU32(flags);
            }
            emitExpr(s->expr2);
            emitCompoundBinaryOp(s->op, popType());
            {
                const int32_t p = static_cast<int32_t>(m_stream.pos());
                m_out.varPatches.push_back({vt.varName, vt.scope, p});
                // Exact GML2VM::method_41 order: stack is [target, (idx), newVal] -> pop.i.v
                m_stream.emitU32(encodeInst2(VmOp::Pop, VmType::Int, VmType::Variable));
                m_stream.emitU32(flags);
            }
        }
    }

    void emitPreIncDec(const ExprNode* e, bool keepResult) {
        const VmOp op = (e->op == TokenKind::PlusPlus) ? VmOp::Add : VmOp::Sub;
        VarTarget vt;
        if (!classifyVarTarget(e->left, vt)) {
            errorAt(e->line, e->column, QStringLiteral("Invalid ++/-- target"));
            if (keepResult) emitPushSmallInt(0);
            return;
        }
        if (vt.isSimple) {
            emitSimpleVarRead(vt);
            popType();
            m_stream.emitU32(encodeInst1(VmOp::Push, VmType::Error, 1));
            m_stream.emitU32(encodeInst2(op, VmType::Int, VmType::Variable));
            if (keepResult) {
                m_stream.emitU32(encodeInst1(VmOp::Dup, VmType::Variable));
                pushType(VmType::Variable);
            }
            emitSimpleVarWrite(vt, VmType::Variable);
        } else {
            const uint32_t flags = emitTargetAndIndexOnStack(vt);
            if (vt.isIndexed) {
                m_stream.emitU32(encodeInst1(VmOp::Dup, VmType::Long)); // 8 bytes (target+idx)
            } else {
                m_stream.emitU32(encodeInst1(VmOp::Dup, VmType::Int));
            }
            {
                const int32_t p = static_cast<int32_t>(m_stream.pos());
                m_out.varPatches.push_back({vt.varName, vt.scope, p});
                m_stream.emitU32(encodeInst1(VmOp::Push, VmType::Variable));
                m_stream.emitU32(flags);
            }
            m_stream.emitU32(encodeInst1(VmOp::Push, VmType::Error, 1));
            m_stream.emitU32(encodeInst2(op, VmType::Int, VmType::Variable));
            if (keepResult) {
                m_stream.emitU32(encodeInst1(VmOp::Dup, VmType::Variable));
                pushType(VmType::Variable);
                const uint16_t swapWords = (flags & VmVarFlags::kNotArray) ? 5u : 6u;
                m_stream.emitU32(encodeInst2(VmOp::Pop, VmType::Error, VmType::Variable, swapWords));
            }
            {
                const int32_t p = static_cast<int32_t>(m_stream.pos());
                m_out.varPatches.push_back({vt.varName, vt.scope, p});
                m_stream.emitU32(encodeInst2(VmOp::Pop, VmType::Int, VmType::Variable));
                m_stream.emitU32(flags);
            }
        }
    }

    void emitPostIncDec(const ExprNode* e, bool keepResult) {
        const VmOp op = (e->op == TokenKind::PlusPlus) ? VmOp::Add : VmOp::Sub;
        VarTarget vt;
        if (!classifyVarTarget(e->left, vt)) {
            errorAt(e->line, e->column, QStringLiteral("Invalid ++/-- target"));
            if (keepResult) emitPushSmallInt(0);
            return;
        }
        if (vt.isSimple) {
            emitSimpleVarRead(vt);
            popType();
            if (keepResult) {
                m_stream.emitU32(encodeInst1(VmOp::Dup, VmType::Variable));
                pushType(VmType::Variable);
            }
            m_stream.emitU32(encodeInst1(VmOp::Push, VmType::Error, 1));
            m_stream.emitU32(encodeInst2(op, VmType::Int, VmType::Variable));
            emitSimpleVarWrite(vt, VmType::Variable);
        } else {
            const uint32_t flags = emitTargetAndIndexOnStack(vt);
            if (vt.isIndexed) {
                m_stream.emitU32(encodeInst1(VmOp::Dup, VmType::Long));
            } else {
                m_stream.emitU32(encodeInst1(VmOp::Dup, VmType::Int));
            }
            {
                const int32_t p = static_cast<int32_t>(m_stream.pos());
                m_out.varPatches.push_back({vt.varName, vt.scope, p});
                m_stream.emitU32(encodeInst1(VmOp::Push, VmType::Variable));
                m_stream.emitU32(flags);
            }
            if (keepResult) {
                m_stream.emitU32(encodeInst1(VmOp::Dup, VmType::Variable));
                pushType(VmType::Variable);
                const uint16_t swapWords = (flags & VmVarFlags::kNotArray) ? 5u : 6u;
                m_stream.emitU32(encodeInst2(VmOp::Pop, VmType::Error, VmType::Variable, swapWords));
            }
            m_stream.emitU32(encodeInst1(VmOp::Push, VmType::Error, 1));
            m_stream.emitU32(encodeInst2(op, VmType::Int, VmType::Variable));
            {
                const int32_t p = static_cast<int32_t>(m_stream.pos());
                m_out.varPatches.push_back({vt.varName, vt.scope, p});
                m_stream.emitU32(encodeInst2(VmOp::Pop, VmType::Int, VmType::Variable));
                m_stream.emitU32(flags);
            }
        }
    }

    // ------------------------------------------------------------------------
    // Statements
    // ------------------------------------------------------------------------
    void unwindActiveFrames() {
        for (int i = static_cast<int>(m_activeFrames.size()) - 1; i >= 0; --i) {
            const auto& f = m_activeFrames[i];
            if (f.kind == ActiveFrameKind::With) {
                m_stream.emitU32(encodeInst2(VmOp::PopEnv, VmType::Double, VmType::Error));
            } else {
                m_stream.emitU32(encodeInst1(VmOp::PopNull, f.valueType));
            }
        }
    }

    void emitStmt(const StmtNode* s) {
        if (!s) return;
        if (s->kind != StmtKind::Block && s->kind != StmtKind::Empty && s->kind != StmtKind::GlobalVarDecl) {
            emitDebugInfo(s->charOffset);
        }
        switch (s->kind) {
        case StmtKind::Empty:
        case StmtKind::GlobalVarDecl:
            break;
        case StmtKind::Block:
            for (const StmtNode* child : s->stmts) {
                emitStmt(child);
            }
            if (s->endCharOffset >= 0) {
                emitDebugInfo(s->endCharOffset);
            }
            break;
        case StmtKind::VarDecl:
            for (const StmtNode* init : s->stmts) {
                emitStmt(init);
            }
            break;
        case StmtKind::Assign:
            emitAssign(s);
            break;
        case StmtKind::ExprStmt:
            if (s->expr) {
                if (s->expr->kind == ExprKind::PreIncDec) {
                    emitPreIncDec(s->expr, false);
                } else if (s->expr->kind == ExprKind::PostIncDec) {
                    emitPostIncDec(s->expr, false);
                } else {
                    emitExpr(s->expr);
                    m_stream.emitU32(encodeInst1(VmOp::PopNull, popType()));
                }
            }
            break;
        case StmtKind::If: {
            VmLabel lblElse;
            VmLabel lblEnd;
            emitExpr(s->expr);
            ensureTopType(VmType::Bool);
            popType();
            lblElse.emitJump(m_stream, VmOp::BFalse);
            emitStmt(s->body);
            if (s->elseBody) {
                lblEnd.emitJump(m_stream, VmOp::Branch);
            }
            lblElse.mark(m_stream);
            if (s->elseBody) {
                emitStmt(s->elseBody);
            }
            lblEnd.mark(m_stream);
            break;
        }
        case StmtKind::While: {
            VmLabel lblStart;
            VmLabel lblEnd;
            m_continueStack.push_back(&lblStart);
            m_breakStack.push_back(&lblEnd);
            lblStart.mark(m_stream);
            emitExpr(s->expr);
            ensureTopType(VmType::Bool);
            popType();
            lblEnd.emitJump(m_stream, VmOp::BFalse);
            emitStmt(s->body);
            lblStart.emitJump(m_stream, VmOp::Branch);
            lblEnd.mark(m_stream);
            m_continueStack.pop_back();
            m_breakStack.pop_back();
            break;
        }
        case StmtKind::DoUntil: {
            VmLabel lblStart;
            VmLabel lblCond;
            VmLabel lblEnd;
            m_continueStack.push_back(&lblCond);
            m_breakStack.push_back(&lblEnd);
            lblStart.mark(m_stream);
            emitStmt(s->body);
            lblCond.mark(m_stream);
            if (s->endCharOffset >= 0) {
                emitDebugInfo(s->endCharOffset);
            }
            emitExpr(s->expr);
            ensureTopType(VmType::Bool);
            popType();
            lblStart.emitJump(m_stream, VmOp::BFalse);
            lblEnd.mark(m_stream);
            m_continueStack.pop_back();
            m_breakStack.pop_back();
            break;
        }
        case StmtKind::For: {
            VmLabel lblStart;
            VmLabel lblPost;
            VmLabel lblEnd;
            emitStmt(s->body); // init
            m_continueStack.push_back(&lblPost);
            m_breakStack.push_back(&lblEnd);
            lblStart.mark(m_stream);
            emitExpr(s->expr);
            ensureTopType(VmType::Bool);
            popType();
            lblEnd.emitJump(m_stream, VmOp::BFalse);
            emitStmt(s->forBody);
            lblPost.mark(m_stream);
            emitStmt(s->elseBody); // post/increment
            lblStart.emitJump(m_stream, VmOp::Branch);
            lblEnd.mark(m_stream);
            m_continueStack.pop_back();
            m_breakStack.pop_back();
            break;
        }
        case StmtKind::Repeat: {
            VmLabel lblStart;
            VmLabel lblRepeat;
            VmLabel lblEnd;
            emitExpr(s->expr);
            ensureTopType(VmType::Int);
            popType();
            m_stream.emitU32(encodeInst1(VmOp::Dup, VmType::Int));
            emitPushInt32(0);
            popType();
            m_stream.emitU32(encodeCmp(VmType::Int, VmType::Int, VmCond::Le));
            lblEnd.emitJump(m_stream, VmOp::BTrue);

            m_activeFrames.push_back({ActiveFrameKind::Repeat, VmType::Int});
            m_continueStack.push_back(&lblRepeat);
            m_breakStack.push_back(&lblEnd);

            lblStart.mark(m_stream);
            emitStmt(s->body);
            lblRepeat.mark(m_stream);
            emitPushInt32(1);
            popType();
            m_stream.emitU32(encodeInst2(VmOp::Sub, VmType::Int, VmType::Int));
            m_stream.emitU32(encodeInst1(VmOp::Dup, VmType::Int));
            emitConv(VmType::Int, VmType::Bool);
            lblStart.emitJump(m_stream, VmOp::BTrue);

            lblEnd.mark(m_stream);
            m_stream.emitU32(encodeInst1(VmOp::PopNull, VmType::Int));
            m_continueStack.pop_back();
            m_breakStack.pop_back();
            m_activeFrames.pop_back();
            break;
        }
        case StmtKind::With: {
            VmLabel lblStart;
            VmLabel lblPopEnv;
            VmLabel lblEnd;
            emitExpr(s->expr);
            ensureTopType(VmType::Int);
            popType();

            m_activeFrames.push_back({ActiveFrameKind::With, VmType::Int});
            m_continueStack.push_back(&lblPopEnv);
            m_breakStack.push_back(&lblEnd);

            lblPopEnv.emitJump(m_stream, VmOp::PushEnv);
            lblStart.mark(m_stream);
            emitStmt(s->body);
            lblPopEnv.mark(m_stream);
            lblStart.emitJump(m_stream, VmOp::PopEnv);

            if (lblEnd.breakCount > 0) {
                VmLabel lblCleanupEnd;
                lblCleanupEnd.emitJump(m_stream, VmOp::Branch);
                lblEnd.mark(m_stream);
                m_stream.emitU32(encodeInst2(VmOp::PopEnv, VmType::Double, VmType::Error));
                lblCleanupEnd.mark(m_stream);
            } else {
                lblEnd.mark(m_stream);
            }

            m_continueStack.pop_back();
            m_breakStack.pop_back();
            m_activeFrames.pop_back();
            break;
        }
        case StmtKind::Switch: {
            VmLabel lblEnd;
            VmLabel lblContinueCleanup;
            VmLabel* outerContinue = m_continueStack.empty() ? nullptr : m_continueStack.back();
            const int prevContinueHits = m_continueHitCount;

            emitExpr(s->expr);
            const VmType swType = popType();

            m_activeFrames.push_back({ActiveFrameKind::Switch, swType});
            m_breakStack.push_back(&lblEnd);
            if (outerContinue) {
                m_continueStack.push_back(&lblContinueCleanup);
            }

            std::vector<std::unique_ptr<VmLabel>> clauseLabels;
            int defaultIdx = -1;
            for (const auto& entry : s->switchEntries) {
                if (entry.caseExpr) {
                    m_stream.emitU32(encodeInst1(VmOp::Dup, swType));
                    emitExpr(entry.caseExpr);
                    const VmType caseType = popType();
                    m_stream.emitU32(encodeCmp(caseType, swType, VmCond::Eq));
                    auto lbl = std::make_unique<VmLabel>();
                    lbl->emitJump(m_stream, VmOp::BTrue);
                    clauseLabels.push_back(std::move(lbl));
                } else if (entry.isDefault) {
                    defaultIdx = static_cast<int>(clauseLabels.size());
                    clauseLabels.push_back(std::make_unique<VmLabel>());
                }
            }
            if (defaultIdx >= 0) {
                clauseLabels[defaultIdx]->emitJump(m_stream, VmOp::Branch);
            }
            lblEnd.emitJump(m_stream, VmOp::Branch);

            int clauseCursor = 0;
            int pendingFrom = 0;
            for (const auto& entry : s->switchEntries) {
                if (entry.caseExpr || entry.isDefault) {
                    ++clauseCursor;
                    continue;
                }
                for (int k = pendingFrom; k < clauseCursor; ++k) {
                    if (!clauseLabels[k]->marked) {
                        clauseLabels[k]->mark(m_stream);
                    }
                }
                pendingFrom = clauseCursor;
                emitStmt(entry.stmt);
            }
            for (auto& lbl : clauseLabels) {
                if (!lbl->marked) lbl->mark(m_stream);
            }

            if (outerContinue && m_continueHitCount != prevContinueHits) {
                lblEnd.emitJump(m_stream, VmOp::Branch);
                lblContinueCleanup.mark(m_stream);
                m_stream.emitU32(encodeInst1(VmOp::PopNull, swType));
                outerContinue->emitJump(m_stream, VmOp::Branch);
            }

            lblEnd.mark(m_stream);
            m_stream.emitU32(encodeInst1(VmOp::PopNull, swType));
            if (outerContinue) m_continueStack.pop_back();
            m_breakStack.pop_back();
            m_activeFrames.pop_back();
            break;
        }
        case StmtKind::Break:
            if (m_breakStack.empty()) {
                errorAt(s->line, s->column, QStringLiteral("'break' used outside loop or switch"));
            } else {
                m_breakStack.back()->breakCount++;
                m_breakStack.back()->emitJump(m_stream, VmOp::Branch);
            }
            break;
        case StmtKind::Continue:
            if (m_continueStack.empty()) {
                errorAt(s->line, s->column, QStringLiteral("'continue' used outside loop"));
            } else {
                ++m_continueHitCount;
                m_continueStack.back()->emitJump(m_stream, VmOp::Branch);
            }
            break;
        case StmtKind::Exit:
            unwindActiveFrames();
            m_stream.emitU32(encodeInst1(VmOp::Exit, VmType::Int));
            break;
        case StmtKind::Return:
            if (!s->expr) {
                unwindActiveFrames();
                m_stream.emitU32(encodeInst1(VmOp::Exit, VmType::Int));
            } else {
                emitExpr(s->expr);
                ensureTopType(VmType::Variable);
                popType();
                if (!m_activeFrames.empty()) {
                    // Save return value to temp local before unwinding active switch/with/repeat frames
                    if (std::find(m_out.localVars.begin(), m_out.localVars.end(), "$$$$temp$$$$") == m_out.localVars.end()) {
                        m_out.localVars.push_back("$$$$temp$$$$");
                    }
                    VarTarget tmp;
                    tmp.isSimple = true;
                    tmp.simpleWho = VmObjectId::kLocal;
                    tmp.scope = VmVarScope::Local;
                    tmp.varName = "$$$$temp$$$$";
                    emitSimpleVarWrite(tmp, VmType::Variable);
                    unwindActiveFrames();
                    emitSimpleVarRead(tmp);
                    popType();
                }
                m_stream.emitU32(encodeInst1(VmOp::Ret, VmType::Variable));
            }
            break;
        }
    }

    const GmlProgram& m_prog;
    const QString& m_resName;
    const CompileSymbolTable& m_symbols;
    bool m_shortCircuit = true;
    CompiledCodeUnit& m_out;
    QVector<CompileDiagnostic>& m_diags;

    VmStream m_stream;
    std::vector<VmType> m_typeStack;
    std::vector<VmLabel*> m_continueStack;
    std::vector<VmLabel*> m_breakStack;
    std::vector<ActiveFrame> m_activeFrames;
    int m_continueHitCount = 0;
    int32_t m_lastDebugIdx = -1;
    bool m_hasError = false;
};

} // namespace

bool GmlVmCodegen::compile(const GmlProgram& program,
                           const std::string& codeEntryName,
                           const QString& resourceName,
                           const CompileSymbolTable& symbols,
                           bool shortCircuit,
                           CompiledCodeUnit& outUnit,
                           QVector<CompileDiagnostic>& diagnostics) {
    outUnit = CompiledCodeUnit{};
    outUnit.name = codeEntryName;
    CodegenImpl impl(program, resourceName, symbols, shortCircuit, outUnit, diagnostics);
    return impl.run();
}

} // namespace gmide::compiler

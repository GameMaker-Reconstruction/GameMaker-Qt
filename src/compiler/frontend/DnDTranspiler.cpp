#include "compiler/frontend/DnDTranspiler.h"

#include <vector>

namespace gmide::compiler {

namespace {

// GMS 1.4 eAction enum values (ActionData::kind)
constexpr int ACT_NORMAL = 0;
constexpr int ACT_BEGIN = 1;
constexpr int ACT_END = 2;
constexpr int ACT_ELSE = 3;
constexpr int ACT_EXIT = 4;
constexpr int ACT_REPEAT = 5;
constexpr int ACT_VARIABLE = 6;
constexpr int ACT_CODE = 7;

// GMS 1.4 eExecuteTypes enum values (ActionData::exeType)
constexpr int EXE_NOTHING = 0;
constexpr int EXE_FUNCTION = 1;
constexpr int EXE_CODE = 2;

// GMS 1.4 eArgTypes enum values (ActionArgument::kind)
constexpr int ARG_EXPRESSION = 0;
constexpr int ARG_STRING = 1;
constexpr int ARG_BOTH = 2;

QString quoteGmlString(const QString& raw) {
    if (raw.size() >= 2 &&
        ((raw.startsWith(QLatin1Char('"')) && raw.endsWith(QLatin1Char('"'))) ||
         (raw.startsWith(QLatin1Char('\'')) && raw.endsWith(QLatin1Char('\''))))) {
        return raw;
    }
    if (!raw.contains(QLatin1Char('"'))) {
        return QLatin1Char('"') + raw + QLatin1Char('"');
    }
    if (!raw.contains(QLatin1Char('\''))) {
        return QLatin1Char('\'') + raw + QLatin1Char('\'');
    }
    // Concatenate segments if string contains both quote types (GMS 1.4 has no backslash escape)
    QString out = QStringLiteral("\"");
    for (const QChar c : raw) {
        if (c == QLatin1Char('"')) {
            out += QStringLiteral("\" + '\"' + \"");
        } else {
            out += c;
        }
    }
    out += QLatin1Char('"');
    return out;
}

QString formatFunctionArg(const ActionArgument& arg) {
    if (arg.kind == ARG_STRING || arg.kind == ARG_BOTH) {
        return quoteGmlString(arg.value);
    }
    return arg.value.isEmpty() ? QStringLiteral("0") : arg.value;
}

struct TranspileState {
    const QVector<ActionData>& actions;
    QString out;
    std::vector<bool> relativeStack;
    bool declaredConditionVar = false;

    bool pushRelative(const ActionData& act) {
        if (act.useRelative && !relativeStack.empty() && relativeStack.back() != act.relative) {
            out += QStringLiteral("action_set_relative(%1);\n").arg(act.relative ? 1 : 0);
            relativeStack.push_back(act.relative);
            return true;
        }
        return false;
    }

    void popRelative() {
        const bool popped = relativeStack.back();
        relativeStack.pop_back();
        if (!relativeStack.empty() && relativeStack.back() != popped) {
            out += QStringLiteral("action_set_relative(%1);\n").arg(relativeStack.back() ? 1 : 0);
        }
    }

    static bool needsApplyToWrapper(const ActionData& act, QString& withTarget, bool& isObjectTarget) {
        isObjectTarget = false;
        if (!act.useApplyTo) return false;
        const QString who = act.whoName.trimmed();
        if (who.isEmpty() || who == QStringLiteral("self") || who == QStringLiteral("-1")) {
            return false;
        }
        if (who == QStringLiteral("other") || who == QStringLiteral("-2")) {
            withTarget = QStringLiteral("other");
            return true;
        }
        withTarget = who;
        isObjectTarget = true;
        return true;
    }

    void emitFunctionCall(const ActionData& act) {
        if (act.functionName == QStringLiteral("action_execute_script")) {
            if (!act.arguments.isEmpty() && !act.arguments[0].value.trimmed().isEmpty()) {
                out += act.arguments[0].value.trimmed() + QLatin1Char('(');
                bool first = true;
                for (int i = 1; i < act.arguments.size() && i < 6; ++i) {
                    const QString a = act.arguments[i].value.trimmed();
                    if (a.isEmpty()) continue;
                    if (!first) out += QStringLiteral(", ");
                    out += a;
                    first = false;
                }
                out += QStringLiteral(");\n");
            }
            return;
        }

        out += act.functionName + QLatin1Char('(');
        for (int i = 0; i < act.arguments.size(); ++i) {
            if (i > 0) out += QStringLiteral(", ");
            out += formatFunctionArg(act.arguments[i]);
        }
        out += QStringLiteral(");\n");
    }

    int emitAction(int n) {
        if (n >= actions.size()) return n;
        const ActionData& act = actions[n];

        // ACT_EXIT
        if (act.kind == ACT_EXIT) {
            if (!relativeStack.empty()) {
                out += QStringLiteral("action_set_relative(0);\n");
            }
            out += QStringLiteral("exit;\n");
            return n + 1;
        }

        // ACT_BEGIN ... ACT_END
        if (act.kind == ACT_BEGIN) {
            out += QStringLiteral("{\n");
            int cur = n + 1;
            while (cur < actions.size()) {
                if (actions[cur].kind == ACT_END) {
                    ++cur;
                    break;
                }
                cur = emitAction(cur);
            }
            out += QStringLiteral("}\n");
            return cur;
        }

        // ACT_REPEAT
        if (act.kind == ACT_REPEAT) {
            const QString countExpr = act.arguments.isEmpty() ? QStringLiteral("0") : act.arguments[0].value;
            out += QStringLiteral("repeat (%1) ").arg(countExpr);
            return emitAction(n + 1);
        }

        // Question / conditional action
        if (act.isQuestion) {
            QString withTarget;
            bool isObjTarget = false;
            const bool hasWith = needsApplyToWrapper(act, withTarget, isObjTarget);
            const bool relDiff = act.useRelative && !relativeStack.empty() && relativeStack.back() != act.relative;
            const bool wrap = hasWith || relDiff;

            if (!declaredConditionVar) {
                out += QStringLiteral("var __b__;\n");
                declaredConditionVar = true;
            }
            if (hasWith) {
                out += QStringLiteral("with (%1)\n").arg(withTarget);
            }
            if (wrap) out += QStringLiteral("{\n");
            const bool pushedRel = pushRelative(act);

            if (act.execType == EXE_FUNCTION) {
                if (act.functionName == QStringLiteral("action_execute_script")) {
                    out += QStringLiteral("__b__ = ");
                    emitFunctionCall(act);
                } else {
                    out += QStringLiteral("__b__ = ");
                    emitFunctionCall(act);
                }
            } else if (act.execType == EXE_CODE) {
                QString code = act.codeString;
                for (int i = 0; i < act.arguments.size(); ++i) {
                    code.replace(QStringLiteral("argument%1").arg(i), formatFunctionArg(act.arguments[i]));
                }
                out += QStringLiteral("__b__ = (%1);\n").arg(code);
            }

            if (isObjTarget) {
                out += act.isNot ? QStringLiteral("if (!__b__) break;\n")
                                 : QStringLiteral("if (__b__) break;\n");
            }
            if (pushedRel) popRelative();
            if (wrap) out += QStringLiteral("}\n");

            out += act.isNot ? QStringLiteral("if (!__b__)\n{\n")
                             : QStringLiteral("if (__b__)\n{\n");
            int next = emitAction(n + 1);
            out += QStringLiteral("}\n");
            if (next < actions.size() && actions[next].kind == ACT_ELSE) {
                out += QStringLiteral("else\n{\n");
                next = emitAction(next + 1);
                out += QStringLiteral("}\n");
            }
            return next;
        }

        // ACT_VARIABLE (611): set variable (with optional relative += and apply-to)
        if (act.kind == ACT_VARIABLE) {
            if (act.arguments.size() >= 2) {
                QString withTarget;
                bool isObjTarget = false;
                const bool hasWith = needsApplyToWrapper(act, withTarget, isObjTarget);
                if (hasWith) out += QStringLiteral("with (%1) {\n").arg(withTarget);
                const QString lhs = act.arguments[0].value.trimmed();
                const QString rhs = act.arguments[1].value.trimmed();
                if (!lhs.isEmpty()) {
                    out += QStringLiteral("%1 %2 (%3);\n")
                               .arg(lhs, act.relative ? QStringLiteral("+=") : QStringLiteral("="),
                                    rhs.isEmpty() ? QStringLiteral("0") : rhs);
                }
                if (hasWith) out += QStringLiteral("}\n");
            }
            return n + 1;
        }

        // ACT_CODE (603): raw GML code block
        if (act.kind == ACT_CODE) {
            if (!act.arguments.isEmpty()) {
                QString withTarget;
                bool isObjTarget = false;
                const bool hasWith = needsApplyToWrapper(act, withTarget, isObjTarget);
                if (hasWith) out += QStringLiteral("with (%1) {\n").arg(withTarget);
                out += act.arguments[0].value;
                out += QStringLiteral("\n/* */\n");
                if (hasWith) out += QStringLiteral("}\n");
            }
            return n + 1;
        }

        // ACT_NORMAL (function call or inline code action)
        if (act.execType != EXE_NOTHING) {
            QString withTarget;
            bool isObjTarget = false;
            const bool hasWith = needsApplyToWrapper(act, withTarget, isObjTarget);
            const bool relDiff = act.useRelative && !relativeStack.empty() && relativeStack.back() != act.relative;
            const bool wrap = hasWith || relDiff;

            if (hasWith) out += QStringLiteral("with (%1)\n").arg(withTarget);
            if (wrap) out += QStringLiteral("{\n");
            const bool pushedRel = pushRelative(act);

            if (act.execType == EXE_FUNCTION) {
                emitFunctionCall(act);
            } else if (act.execType == EXE_CODE) {
                QString code = act.codeString;
                for (int i = 0; i < act.arguments.size(); ++i) {
                    code.replace(QStringLiteral("argument%1").arg(i), formatFunctionArg(act.arguments[i]));
                }
                out += code;
                out += QStringLiteral("\n/* */\n");
            }

            if (pushedRel) popRelative();
            if (wrap) out += QStringLiteral("}\n");
        }

        return n + 1;
    }
};

} // namespace

QString DnDTranspiler::transpileActions(const QVector<ActionData>& actions) {
    if (actions.isEmpty()) {
        return {};
    }

    // Fast path: single raw GML code action on `self`
    if (actions.size() == 1 && actions[0].kind == ACT_CODE && !actions[0].arguments.isEmpty()) {
        const QString who = actions[0].whoName.trimmed();
        if (!actions[0].useApplyTo || who.isEmpty() || who == QStringLiteral("self") || who == QStringLiteral("-1")) {
            return actions[0].arguments[0].value;
        }
    }

    TranspileState st{actions, {}, {}, false};
    st.out.reserve(actions.size() * 64);

    // Check if any action toggles `relative` (matches GMEvent::CompressEvent)
    int relTransitions = 0;
    bool curRel = false;
    for (const auto& act : actions) {
        if (act.useRelative && act.kind != ACT_VARIABLE) {
            if (curRel != act.relative) {
                ++relTransitions;
                curRel = act.relative;
            }
        }
    }
    if (relTransitions > 0) {
        for (const auto& act : actions) {
            if (act.useRelative && act.kind != ACT_VARIABLE) {
                st.relativeStack.push_back(act.relative);
                break;
            }
        }
    }

    st.out += QStringLiteral("{\n");
    if (!st.relativeStack.empty()) {
        st.out += QStringLiteral("action_set_relative(%1);\n").arg(st.relativeStack.back() ? 1 : 0);
    }

    int idx = 0;
    while (idx < actions.size()) {
        const int next = st.emitAction(idx);
        idx = (next > idx) ? next : (idx + 1);
    }

    if (!st.relativeStack.empty()) {
        st.out += QStringLiteral("action_set_relative(0);\n");
        st.relativeStack.pop_back();
    }
    st.out += QStringLiteral("}\n");

    return st.out;
}

} // namespace gmide::compiler

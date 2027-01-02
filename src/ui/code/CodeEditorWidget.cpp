#include "ui/code/CodeEditorWidget.h"
#include "compiler/frontend/GmlParser.h"
#include "core/Gm8ExtensionManager.h"
#include "skin/SkinManager.h"
#include "ui/code/GmlDictionary.h"

#include <QAbstractItemView>
#include <QAbstractListModel>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QEnterEvent>
#include <QFocusEvent>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QPushButton>
#include <QRegion>
#include <QScreen>
#include <QScrollBar>
#include <QStyle>
#include <QStyleOptionTab>
#include <QStyledItemDelegate>
#include <QTextBlock>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string_view>
#include <vector>

namespace gmide {

namespace {

enum class LexCtx : uint8_t {
    Code = 0,
    LineComment,
    BlockComment,
    DoubleString,
    SingleString
};

inline bool isIdentWordChar(QChar c) noexcept {
    return c.isLetterOrNumber() || c == QLatin1Char('_');
}

inline bool canAutoCloseBefore(QChar next) noexcept {
    if (next.isNull() || next.isSpace()) return true;
    switch (next.unicode()) {
    case ')':
    case ']':
    case '}':
    case ',':
    case ';':
    case ':':
    case '.':
        return true;
    default:
        return false;
    }
}

inline QChar matchingCloseFor(QChar open) noexcept {
    switch (open.unicode()) {
    case '(': return QLatin1Char(')');
    case '[': return QLatin1Char(']');
    case '{': return QLatin1Char('}');
    case '"': return QLatin1Char('"');
    case '\'': return QLatin1Char('\'');
    default: return QChar();
    }
}

inline QChar matchingOpenFor(QChar close) noexcept {
    switch (close.unicode()) {
    case ')': return QLatin1Char('(');
    case ']': return QLatin1Char('[');
    case '}': return QLatin1Char('{');
    default: return QChar();
    }
}

inline QString leadingWhitespace(const QString& line) {
    int i = 0;
    while (i < line.size() && (line[i] == QLatin1Char(' ') || line[i] == QLatin1Char('\t'))) {
        ++i;
    }
    return line.left(i);
}

// Compute lexical state for every character in `text` (handles //, /* */, "...", and GML '...').
std::vector<LexCtx> buildLexMap(const QString& text, bool backslashEscapes, bool allowSingleQuotes) {
    const int n = text.size();
    std::vector<LexCtx> map(static_cast<size_t>(n), LexCtx::Code);
    LexCtx state = LexCtx::Code;
    for (int i = 0; i < n; ++i) {
        const QChar c = text[i];
        const QChar next = (i + 1 < n) ? text[i + 1] : QChar();
        if (state == LexCtx::Code) {
            if (c == QLatin1Char('/') && next == QLatin1Char('/')) {
                state = LexCtx::LineComment;
                map[i] = LexCtx::LineComment;
                continue;
            }
            if (c == QLatin1Char('/') && next == QLatin1Char('*')) {
                state = LexCtx::BlockComment;
                map[i] = LexCtx::BlockComment;
                if (i + 1 < n) map[++i] = LexCtx::BlockComment;
                continue;
            }
            if (c == QLatin1Char('"')) {
                state = LexCtx::DoubleString;
                map[i] = LexCtx::DoubleString;
                continue;
            }
            if (allowSingleQuotes && c == QLatin1Char('\'')) {
                state = LexCtx::SingleString;
                map[i] = LexCtx::SingleString;
                continue;
            }
            map[i] = LexCtx::Code;
        } else if (state == LexCtx::LineComment) {
            if (c == QLatin1Char('\n')) {
                state = LexCtx::Code;
                map[i] = LexCtx::Code;
            } else {
                map[i] = LexCtx::LineComment;
            }
        } else if (state == LexCtx::BlockComment) {
            map[i] = LexCtx::BlockComment;
            if (c == QLatin1Char('*') && next == QLatin1Char('/')) {
                if (i + 1 < n) map[++i] = LexCtx::BlockComment;
                state = LexCtx::Code;
            }
        } else if (state == LexCtx::DoubleString) {
            map[i] = LexCtx::DoubleString;
            if (backslashEscapes && c == QLatin1Char('\\') && i + 1 < n) {
                map[++i] = LexCtx::DoubleString;
            } else if (c == QLatin1Char('"')) {
                state = LexCtx::Code;
            }
        } else if (state == LexCtx::SingleString) {
            map[i] = LexCtx::SingleString;
            if (backslashEscapes && c == QLatin1Char('\\') && i + 1 < n) {
                map[++i] = LexCtx::SingleString;
            } else if (c == QLatin1Char('\'')) {
                state = LexCtx::Code;
            }
        }
    }
    return map;
}

// Fast O(col) lexical context query at `docPos` using the highlighter's block-comment state when available.
LexCtx lexContextAtPosition(const QTextDocument* doc,
                            int docPos,
                            bool backslashEscapes,
                            bool allowSingleQuotes,
                            bool trustBlockState) {
    if (!doc) return LexCtx::Code;
    const QTextBlock blk = doc->findBlock(docPos);
    if (!blk.isValid()) return LexCtx::Code;
    const int col = qBound(0, docPos - blk.position(), blk.text().size());

    LexCtx state = LexCtx::Code;
    if (trustBlockState && blk.blockNumber() > 0) {
        const int prevState = blk.previous().userState();
        if (prevState == 1 || (prevState > 0 && (prevState & GmlHighlighter::BlockStateCommentBit) != 0)) {
            state = LexCtx::BlockComment;
        } else if (prevState > 0 && (prevState & GmlHighlighter::BlockStateDoubleStringBit) != 0) {
            state = LexCtx::DoubleString;
        } else if (prevState > 0 && (prevState & GmlHighlighter::BlockStateSingleStringBit) != 0) {
            state = LexCtx::SingleString;
        }
    } else if (!trustBlockState && blk.blockNumber() > 0) {
        const QString prefix = doc->toPlainText().left(docPos);
        const auto map = buildLexMap(prefix, backslashEscapes, allowSingleQuotes);
        if (map.empty()) return LexCtx::Code;
        // Re-evaluate state right AFTER the last char of `prefix`
        // (buildLexMap marks closing quote/comment char with its own state, so check final transition)
        state = LexCtx::Code;
        const int n = prefix.size();
        for (int i = 0; i < n; ++i) {
            const QChar c = prefix[i];
            const QChar next = (i + 1 < n) ? prefix[i + 1] : QChar();
            if (state == LexCtx::Code) {
                if (c == QLatin1Char('/') && next == QLatin1Char('/')) { state = LexCtx::LineComment; ++i; }
                else if (c == QLatin1Char('/') && next == QLatin1Char('*')) { state = LexCtx::BlockComment; ++i; }
                else if (c == QLatin1Char('"')) state = LexCtx::DoubleString;
                else if (allowSingleQuotes && c == QLatin1Char('\'')) state = LexCtx::SingleString;
            } else if (state == LexCtx::LineComment) {
                if (c == QLatin1Char('\n')) state = LexCtx::Code;
            } else if (state == LexCtx::BlockComment) {
                if (c == QLatin1Char('*') && next == QLatin1Char('/')) { state = LexCtx::Code; ++i; }
            } else if (state == LexCtx::DoubleString) {
                if (backslashEscapes && c == QLatin1Char('\\') && i + 1 < n) ++i;
                else if (c == QLatin1Char('"')) state = LexCtx::Code;
            } else if (state == LexCtx::SingleString) {
                if (backslashEscapes && c == QLatin1Char('\\') && i + 1 < n) ++i;
                else if (c == QLatin1Char('\'')) state = LexCtx::Code;
            }
        }
        return state;
    }

    const QString line = blk.text();
    for (int i = 0; i < col; ++i) {
        const QChar c = line[i];
        const QChar next = (i + 1 < col) ? line[i + 1] : QChar();
        if (state == LexCtx::Code) {
            if (c == QLatin1Char('/') && next == QLatin1Char('/')) return LexCtx::LineComment;
            if (c == QLatin1Char('/') && next == QLatin1Char('*')) { state = LexCtx::BlockComment; ++i; }
            else if (c == QLatin1Char('"')) state = LexCtx::DoubleString;
            else if (allowSingleQuotes && c == QLatin1Char('\'')) state = LexCtx::SingleString;
        } else if (state == LexCtx::BlockComment) {
            if (c == QLatin1Char('*') && next == QLatin1Char('/')) { state = LexCtx::Code; ++i; }
        } else if (state == LexCtx::DoubleString) {
            if (backslashEscapes && c == QLatin1Char('\\') && i + 1 < col) ++i;
            else if (c == QLatin1Char('"')) state = LexCtx::Code;
        } else if (state == LexCtx::SingleString) {
            if (backslashEscapes && c == QLatin1Char('\\') && i + 1 < col) ++i;
            else if (c == QLatin1Char('\'')) state = LexCtx::Code;
        }
    }
    return state;
}

// Strip trailing `// ...` comment from a single-line code slice (respecting strings).
QString stripTrailingLineComment(const QString& line, bool backslashEscapes, bool allowSingleQuotes) {
    LexCtx state = LexCtx::Code;
    const int n = line.size();
    for (int i = 0; i < n; ++i) {
        const QChar c = line[i];
        const QChar next = (i + 1 < n) ? line[i + 1] : QChar();
        if (state == LexCtx::Code) {
            if (c == QLatin1Char('/') && next == QLatin1Char('/')) return line.left(i);
            if (c == QLatin1Char('/') && next == QLatin1Char('*')) { state = LexCtx::BlockComment; ++i; }
            else if (c == QLatin1Char('"')) state = LexCtx::DoubleString;
            else if (allowSingleQuotes && c == QLatin1Char('\'')) state = LexCtx::SingleString;
        } else if (state == LexCtx::BlockComment) {
            if (c == QLatin1Char('*') && next == QLatin1Char('/')) { state = LexCtx::Code; ++i; }
        } else if (state == LexCtx::DoubleString) {
            if (backslashEscapes && c == QLatin1Char('\\') && i + 1 < n) ++i;
            else if (c == QLatin1Char('"')) state = LexCtx::Code;
        } else if (state == LexCtx::SingleString) {
            if (backslashEscapes && c == QLatin1Char('\\') && i + 1 < n) ++i;
            else if (c == QLatin1Char('\'')) state = LexCtx::Code;
        }
    }
    return line;
}

bool endsWithKeywordWord(const QString& trimmedCode, QLatin1StringView kw) {
    if (!trimmedCode.endsWith(kw)) return false;
    const int kwStart = trimmedCode.size() - kw.size();
    return kwStart == 0 || !isIdentWordChar(trimmedCode[kwStart - 1]);
}

bool isCaseOrDefaultHeader(const QString& trimmedCode) {
    if (trimmedCode == QStringLiteral("default")) return true;
    if (trimmedCode.startsWith(QStringLiteral("case")) && trimmedCode.size() > 4) {
        const QChar ch = trimmedCode[4];
        return ch.isSpace() || ch == QLatin1Char('(') || ch == QLatin1Char('"') || ch == QLatin1Char('\'');
    }
    return false;
}

int lineIndentColumns(const QString& line, int tabW) {
    int cols = 0;
    for (QChar ch : line) {
        if (ch == QLatin1Char(' ')) {
            ++cols;
        } else if (ch == QLatin1Char('\t')) {
            cols += tabW - (cols % tabW);
        } else {
            break;
        }
    }
    return cols;
}

bool isBlankLine(const QString& line) {
    for (QChar ch : line) {
        if (!ch.isSpace()) return false;
    }
    return true;
}

bool lineOpensIndentBlock(const QString& line, bool isShader) {
    const QString code = stripTrailingLineComment(line, isShader, !isShader).trimmed();
    if (code.isEmpty()) return false;
    if (code.endsWith(QLatin1Char('{')) || code.endsWith(QLatin1Char('(')) || code.endsWith(QLatin1Char('['))) {
        return true;
    }
    if (!isShader && endsWithKeywordWord(code, QLatin1StringView("begin"))) {
        return true;
    }
    if (code.endsWith(QLatin1Char(':')) && isCaseOrDefaultHeader(code.left(code.size() - 1).trimmed())) {
        return true;
    }
    return false;
}

bool lineStartsClosingToken(const QString& line, bool isShader) {
    const QString trimmed = line.trimmed();
    if (trimmed.isEmpty()) return false;
    const QChar first = trimmed[0];
    if (first == QLatin1Char('}') || first == QLatin1Char(')') || first == QLatin1Char(']')) {
        return true;
    }
    if (!isShader && (trimmed == QStringLiteral("end") ||
                      (trimmed.startsWith(QStringLiteral("end")) && trimmed.size() > 3 && !isIdentWordChar(trimmed[3])))) {
        return true;
    }
    return false;
}

int effectiveIndentLevelForBlock(const QTextBlock& block, int tabW, bool isShader) {
    if (!block.isValid()) return 0;
    const QString text = block.text();
    const int ownLvl = lineIndentColumns(text, tabW) / tabW;
    if (!isBlankLine(text)) {
        return ownLvl;
    }

    // Blank line: interpolate smoothly from nearest enclosing non-blank lines (VS Code behavior)
    int prevExpected = -1;
    QTextBlock prev = block.previous();
    int scanLimit = 64;
    while (prev.isValid() && scanLimit-- > 0) {
        const QString pt = prev.text();
        if (!isBlankLine(pt)) {
            const int pLvl = lineIndentColumns(pt, tabW) / tabW;
            prevExpected = lineOpensIndentBlock(pt, isShader) ? (pLvl + 1) : pLvl;
            break;
        }
        prev = prev.previous();
    }
    if (prevExpected < 0) return ownLvl;

    int nextExpected = -1;
    QTextBlock next = block.next();
    scanLimit = 64;
    while (next.isValid() && scanLimit-- > 0) {
        const QString nt = next.text();
        if (!isBlankLine(nt)) {
            const int nLvl = lineIndentColumns(nt, tabW) / tabW;
            nextExpected = lineStartsClosingToken(nt, isShader) ? (nLvl + 1) : nLvl;
            break;
        }
        next = next.next();
    }
    if (nextExpected < 0) return ownLvl;

    return qMax(ownLvl, qMin(prevExpected, nextExpected));
}

class LineNumberGutter : public QWidget {
public:
    explicit LineNumberGutter(CodeEditorWidget* editor) : QWidget(editor), m_editor(editor) {}
    QSize sizeHint() const override { return QSize(m_editor->lineNumberAreaWidth(), 0); }

protected:
    void paintEvent(QPaintEvent* event) override { m_editor->lineNumberAreaPaintEvent(event); }
    void mousePressEvent(QMouseEvent* event) override { m_editor->lineNumberAreaMousePress(event); }
    bool event(QEvent* ev) override {
        if (ev->type() == QEvent::ToolTip) {
            auto* he = static_cast<QHelpEvent*>(ev);
            const QString tip = m_editor->gutterToolTipAt(he->pos());
            if (!tip.isEmpty()) {
                QToolTip::showText(he->globalPos(), tip, this);
            } else {
                QToolTip::hideText();
                ev->ignore();
            }
            return true;
        }
        return QWidget::event(ev);
    }

private:
    CodeEditorWidget* m_editor = nullptr;
};

constexpr int kFuzzyNoMatch = std::numeric_limits<int>::min();

QString buildAcronymLower(const QString& name, const QString& lower) {
    QString acr;
    const int n = name.size();
    for (int i = 0; i < n; ++i) {
        if (i == 0 ||
            name[i - 1] == QLatin1Char('_') ||
            (name[i].isUpper() && !name[i - 1].isUpper())) {
            acr.append(lower[i]);
        }
    }
    return acr;
}

// Fast, word-boundary-aware fuzzy subsequence matcher tailored for GML snake_case & CamelCase:
//   Tier 0: exact match (1,000,000+)
//   Tier 1: exact prefix match (500,000+, ties preserve alphabetical GMS 1.4 order)
//   Tier 2: word-boundary contiguous substring match (40,000 + DP score)
//   Tier 2.5: exact word-initials acronym match e.g. "dse" -> "draw_sprite_ext" (30,000 + DP score)
//   Tier 3: mid-word contiguous substring match (20,000 + DP score)
//   Tier 4: subsequence fuzzy match (DP preferring word starts, consecutive runs & shorter names)
int fuzzyMatchScore(const QString& query,
                    const QString& qLower,
                    const QString& cand,
                    const QString& cLower,
                    const QString& cAcronymLower,
                    QVector<int>* outPositions = nullptr) {
    const int qLen = qLower.size();
    const int cLen = cLower.size();
    if (outPositions) outPositions->clear();
    if (qLen == 0) return 0;
    if (qLen > cLen) return kFuzzyNoMatch;

    const QChar* qd = qLower.constData();
    const QChar* cd = cLower.constData();
    const QChar* qRaw = query.constData();
    const QChar* cRaw = cand.constData();

    // Fast linear subsequence pre-check (rejects ~95% of non-matches in nanoseconds)
    int qi = 0;
    for (int ci = 0; ci < cLen && qi < qLen; ++ci) {
        if (cd[ci] == qd[qi]) ++qi;
    }
    if (qi < qLen) return kFuzzyNoMatch;

    // Tier 0: Exact match
    if (qLen == cLen) {
        if (outPositions) {
            outPositions->resize(qLen);
            for (int i = 0; i < qLen; ++i) (*outPositions)[i] = i;
        }
        return 1000000 + (query == cand ? 100 : 0);
    }

    // Tier 1: Exact prefix match (all lowercase prefix matches share 500000 -> stable alphabetical order)
    if (cLower.startsWith(qLower)) {
        if (outPositions) {
            outPositions->resize(qLen);
            for (int i = 0; i < qLen; ++i) (*outPositions)[i] = i;
        }
        const bool hasUpper = (query != qLower);
        const int caseBonus = (hasUpper && cand.startsWith(query, Qt::CaseSensitive)) ? 50 : 0;
        return 500000 + caseBonus;
    }

    // Compute per-character word-boundary bonuses (snake_case '_', CamelCase, digit boundaries)
    constexpr int kMaxStackC = 128;
    constexpr int kMaxStackQ = 48;
    int stackBonus[kMaxStackC];
    std::vector<int> heapBonus;
    int* bonus = stackBonus;
    if (cLen > kMaxStackC) {
        heapBonus.resize(static_cast<size_t>(cLen));
        bonus = heapBonus.data();
    }
    for (int ci = 0; ci < cLen; ++ci) {
        if (ci == 0) {
            bonus[ci] = 30;
        } else if (cRaw[ci - 1] == QLatin1Char('_')) {
            bonus[ci] = 28;
        } else if (cRaw[ci].isUpper() && !cRaw[ci - 1].isUpper()) {
            bonus[ci] = 26;
        } else if (cRaw[ci].isDigit() && !cRaw[ci - 1].isDigit()) {
            bonus[ci] = 16;
        } else {
            bonus[ci] = 0;
        }
    }

    // Tier 2: Word-boundary contiguous substring match (e.g. "create" in "surface_create", "Player" in "objPlayer")
    {
        qsizetype bestSubPos = -1;
        qsizetype pos = cLower.indexOf(qLower, 0);
        while (pos >= 0) {
            if (bonus[pos] > 0) {
                bestSubPos = pos;
                break;
            }
            pos = cLower.indexOf(qLower, pos + 1);
        }
        if (bestSubPos >= 0) {
            if (outPositions) {
                outPositions->resize(qLen);
                for (int i = 0; i < qLen; ++i) (*outPositions)[i] = static_cast<int>(bestSubPos) + i;
            }
            const bool exactCase = (query != qLower) && (cand.mid(bestSubPos, qLen) == query);
            return 40000 - static_cast<int>(bestSubPos) * 2 - cLen + (exactCase ? 50 : 0);
        }
    }

    // Tier 2.5 / Tier 3: Exact word-initials acronym or mid-word substring tier bonus
    int subTierBonus = 0;
    if (cLower.indexOf(qLower, 0) >= 0) {
        subTierBonus = 20000;
    }
    if (!cAcronymLower.isEmpty()) {
        if (cAcronymLower == qLower) {
            subTierBonus = qMax(subTierBonus, 30000);
        } else if (cAcronymLower.startsWith(qLower)) {
            subTierBonus = qMax(subTierBonus, 5000);
        }
    }

    // Fallback greedy matcher for extremely long identifiers/queries (>128 or >48 chars)
    if (cLen > kMaxStackC || qLen > kMaxStackQ) {
        int score = subTierBonus - cLen;
        int prevMatch = -2;
        int qIdx = 0;
        for (int ci = 0; ci < cLen && qIdx < qLen; ++ci) {
            if (cd[ci] == qd[qIdx]) {
                if (outPositions) outPositions->append(ci);
                score += bonus[ci] + (ci == prevMatch + 1 ? 18 : -2);
                prevMatch = ci;
                ++qIdx;
            }
        }
        return score;
    }

    constexpr int kNegInf = -100000000;
    constexpr int kValidThresh = kNegInf / 2;

    if (!outPositions) {
        // Ultra-fast 2-row stack DP (zero heap allocation, L1-cache resident)
        int prevD[kMaxStackC];
        int prevM[kMaxStackC];
        int curD[kMaxStackC];
        int curM[kMaxStackC];

        for (int ci = 0; ci < cLen; ++ci) {
            int d = kNegInf;
            if (cd[ci] == qd[0]) {
                const int caseB = (qRaw[0].isUpper() && qRaw[0] == cRaw[ci]) ? 3 : 0;
                d = bonus[ci] + (ci == 0 ? 10 : -ci) + caseB;
            }
            prevD[ci] = d;
            prevM[ci] = (ci == 0) ? d : ((prevM[ci - 1] > kValidThresh) ? qMax(prevM[ci - 1] - 1, d) : d);
        }

        for (int r = 1; r < qLen; ++r) {
            const QChar qc = qd[r];
            const bool qUpper = qRaw[r].isUpper();
            for (int ci = 0; ci < cLen; ++ci) {
                int d = kNegInf;
                if (ci >= r && cd[ci] == qc) {
                    const int caseB = (qUpper && qRaw[r] == cRaw[ci]) ? 3 : 0;
                    if (prevD[ci - 1] > kValidThresh) {
                        d = qMax(d, prevD[ci - 1] + 26 + (bonus[ci] / 2) + caseB);
                    }
                    if (prevM[ci - 1] > kValidThresh) {
                        d = qMax(d, prevM[ci - 1] + bonus[ci] - 2 + caseB);
                    }
                }
                curD[ci] = d;
                curM[ci] = (ci == 0) ? d : ((curM[ci - 1] > kValidThresh) ? qMax(curM[ci - 1] - 1, d) : d);
            }
            std::copy(curD, curD + cLen, prevD);
            std::copy(curM, curM + cLen, prevM);
        }

        int bestEnd = kNegInf;
        for (int ci = qLen - 1; ci < cLen; ++ci) {
            if (prevD[ci] > bestEnd) bestEnd = prevD[ci];
        }
        return subTierBonus + bestEnd - (cLen / 2);
    }

    // Backtracking DP (only invoked for the ~7 visible rows during paintEvent)
    std::vector<int> prevD(static_cast<size_t>(cLen), kNegInf);
    std::vector<int> prevM(static_cast<size_t>(cLen), kNegInf);
    std::vector<int> curD(static_cast<size_t>(cLen), kNegInf);
    std::vector<int> curM(static_cast<size_t>(cLen), kNegInf);
    std::vector<uint8_t> fromConsec(static_cast<size_t>(qLen * cLen), 0);
    std::vector<int16_t> bestMCol(static_cast<size_t>(qLen * cLen), -1);

    for (int ci = 0; ci < cLen; ++ci) {
        int d = kNegInf;
        if (cd[ci] == qd[0]) {
            const int caseB = (qRaw[0].isUpper() && qRaw[0] == cRaw[ci]) ? 3 : 0;
            d = bonus[ci] + (ci == 0 ? 10 : -ci) + caseB;
        }
        prevD[ci] = d;
        if (ci == 0 || prevM[ci - 1] <= kValidThresh || d >= prevM[ci - 1] - 1) {
            prevM[ci] = d;
            bestMCol[ci] = (d > kValidThresh) ? static_cast<int16_t>(ci) : static_cast<int16_t>(-1);
        } else {
            prevM[ci] = prevM[ci - 1] - 1;
            bestMCol[ci] = bestMCol[ci - 1];
        }
    }

    for (int r = 1; r < qLen; ++r) {
        const QChar qc = qd[r];
        const bool qUpper = qRaw[r].isUpper();
        const int rowOff = r * cLen;
        for (int ci = 0; ci < cLen; ++ci) {
            int d = kNegInf;
            uint8_t consec = 0;
            if (ci >= r && cd[ci] == qc) {
                const int caseB = (qUpper && qRaw[r] == cRaw[ci]) ? 3 : 0;
                const int candConsec = (prevD[ci - 1] > kValidThresh)
                                           ? (prevD[ci - 1] + 26 + (bonus[ci] / 2) + caseB)
                                           : kNegInf;
                const int candGap = (prevM[ci - 1] > kValidThresh)
                                        ? (prevM[ci - 1] + bonus[ci] - 2 + caseB)
                                        : kNegInf;
                if (candConsec >= candGap && candConsec > kValidThresh) {
                    d = candConsec;
                    consec = 1;
                } else if (candGap > kValidThresh) {
                    d = candGap;
                    consec = 0;
                }
            }
            curD[ci] = d;
            fromConsec[rowOff + ci] = consec;
            if (ci == 0 || curM[ci - 1] <= kValidThresh || d >= curM[ci - 1] - 1) {
                curM[ci] = d;
                bestMCol[rowOff + ci] = (d > kValidThresh) ? static_cast<int16_t>(ci) : static_cast<int16_t>(-1);
            } else {
                curM[ci] = curM[ci - 1] - 1;
                bestMCol[rowOff + ci] = bestMCol[rowOff + ci - 1];
            }
        }
        prevD.swap(curD);
        prevM.swap(curM);
    }

    int bestEnd = kNegInf;
    int bestCi = -1;
    for (int ci = qLen - 1; ci < cLen; ++ci) {
        if (prevD[ci] > bestEnd) {
            bestEnd = prevD[ci];
            bestCi = ci;
        }
    }

    if (bestCi >= 0) {
        outPositions->resize(qLen);
        int ci = bestCi;
        for (int r = qLen - 1; r >= 0; --r) {
            (*outPositions)[r] = ci;
            if (r == 0) break;
            if (fromConsec[r * cLen + ci]) {
                --ci;
            } else {
                ci = bestMCol[(r - 1) * cLen + (ci - 1)];
            }
        }
    }

    return subTierBonus + bestEnd - (cLen / 2);
}

// Lightweight fuzzy-filtered list model for 1:1 GMS 1.4 completion popup (handles 10,000+ items in <0.5 ms)
class CompletionListModel : public QAbstractListModel {
public:
    explicit CompletionListModel(QObject* parent = nullptr) : QAbstractListModel(parent) {}

    void setAllItems(QVector<GmlCompletionItem> items) {
        beginResetModel();
        m_all = std::move(items);
        m_allLower.clear();
        m_allLower.reserve(m_all.size());
        m_allAcronyms.clear();
        m_allAcronyms.reserve(m_all.size());
        m_filtered.clear();
        m_filtered.reserve(m_all.size());
        for (int i = 0; i < m_all.size(); ++i) {
            const QString low = m_all[i].name.toLower();
            m_allAcronyms.append(buildAcronymLower(m_all[i].name, low));
            m_allLower.append(low);
            m_filtered.append(i);
        }
        m_query.clear();
        m_queryLower.clear();
        endResetModel();
    }

    int setFilterPrefix(const QString& prefix) {
        beginResetModel();
        m_query = prefix;
        m_queryLower = prefix.toLower();
        m_filtered.clear();
        if (prefix.isEmpty()) {
            m_filtered.reserve(m_all.size());
            for (int i = 0; i < m_all.size(); ++i) m_filtered.append(i);
        } else {
            struct ScoredItem {
                int index;
                int score;
            };
            std::vector<ScoredItem> scored;
            scored.reserve(256);
            for (int i = 0; i < m_all.size(); ++i) {
                const int sc = fuzzyMatchScore(m_query, m_queryLower, m_all[i].name, m_allLower[i], m_allAcronyms[i], nullptr);
                if (sc != kFuzzyNoMatch) {
                    scored.push_back({i, sc});
                }
            }
            // Stable descending sort by score: ties (such as exact prefix matches) preserve alphabetical order
            std::stable_sort(scored.begin(), scored.end(), [](const ScoredItem& a, const ScoredItem& b) {
                return a.score > b.score;
            });
            m_filtered.reserve(static_cast<qsizetype>(scored.size()));
            for (const auto& s : scored) {
                m_filtered.append(s.index);
            }
        }
        endResetModel();
        return m_filtered.size();
    }

    const GmlCompletionItem* itemAt(int row) const {
        if (row < 0 || row >= m_filtered.size()) return nullptr;
        return &m_all[m_filtered[row]];
    }

    void matchPositionsForRow(int row, QVector<int>& outPositions) const {
        outPositions.clear();
        if (m_queryLower.isEmpty() || row < 0 || row >= m_filtered.size()) return;
        const int idx = m_filtered[row];
        fuzzyMatchScore(m_query, m_queryLower, m_all[idx].name, m_allLower[idx], m_allAcronyms[idx], &outPositions);
    }

    const QVector<GmlCompletionItem>& allItems() const { return m_all; }

    int rowCount(const QModelIndex& parent = QModelIndex()) const override {
        return parent.isValid() ? 0 : m_filtered.size();
    }

    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override {
        if (!index.isValid() || index.row() < 0 || index.row() >= m_filtered.size()) return {};
        if (role == Qt::DisplayRole) {
            return m_all[m_filtered[index.row()]].name;
        }
        return {};
    }

private:
    QVector<GmlCompletionItem> m_all;
    QVector<QString> m_allLower;
    QVector<QString> m_allAcronyms;
    QVector<int> m_filtered;
    QString m_query;
    QString m_queryLower;
};

// Exact 1:1 GMS 1.4 TSynCompletionProposal row renderer:
//   - Selected background: classic Delphi clNavy (#000080) with all-white text
//   - Unselected dark background: #3A3A3A (#FFFFFF in light GM8 skin)
//   - Left col (~64px): kind label ("function" in warm orange #FFA858, etc.)
//   - Middle col: bold identifier name
//   - Right col: regular parameter list "(left,top,width,height,inside)"
class CompletionItemDelegate : public QStyledItemDelegate {
public:
    explicit CompletionItemDelegate(const CompletionListModel* model, QObject* parent = nullptr)
        : QStyledItemDelegate(parent), m_model(model) {}

    QSize sizeHint(const QStyleOptionViewItem& /*option*/, const QModelIndex& /*index*/) const override {
        return QSize(320, 17);
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const GmlCompletionItem* item = m_model ? m_model->itemAt(index.row()) : nullptr;
        if (!item) return;

        painter->save();
        const bool selected = (option.state & QStyle::State_Selected);
        const bool dark = SkinManager::instance().isDarkSkin();

        const QColor rowBg = selected
                                 ? QColor(0, 0, 128) // Exact GMS clNavy (#000080)
                                 : (dark ? SkinManager::instance().colors().windowFace : QColor(255, 255, 255));
        painter->fillRect(option.rect, rowBg);

        const QFont regularFont = SkinManager::uiFont(false);
        const QFont boldFont = SkinManager::uiFont(true);
        const QFontMetrics fmBold(boldFont);
        const QFontMetrics fmReg(regularFont);

        // 1. Left column: kind label ("function", "script", "variable", "constant", "macro", "keyword", resource)
        QColor kindColor;
        if (selected) {
            kindColor = Qt::white;
        } else if (dark) {
            switch (item->kind) {
            case CompletionKind::Function: kindColor = QColor(255, 168, 88); break;
            case CompletionKind::Script:   kindColor = QColor(255, 168, 88); break;
            case CompletionKind::Variable: kindColor = QColor(120, 184, 255); break;
            case CompletionKind::Constant: kindColor = QColor(255, 136, 136); break;
            case CompletionKind::Macro:    kindColor = QColor(255, 136, 136); break;
            case CompletionKind::Enum:     kindColor = QColor(255, 136, 136); break;
            case CompletionKind::Keyword:  kindColor = QColor(232, 208, 104); break;
            case CompletionKind::Resource: kindColor = QColor(136, 224, 136); break;
            }
        } else {
            switch (item->kind) {
            case CompletionKind::Function: kindColor = QColor(184, 90, 0); break;
            case CompletionKind::Script:   kindColor = QColor(184, 90, 0); break;
            case CompletionKind::Variable: kindColor = QColor(0, 80, 160); break;
            case CompletionKind::Constant: kindColor = QColor(160, 32, 32); break;
            case CompletionKind::Macro:    kindColor = QColor(160, 32, 32); break;
            case CompletionKind::Enum:     kindColor = QColor(160, 32, 32); break;
            case CompletionKind::Keyword:  kindColor = QColor(96, 80, 0); break;
            case CompletionKind::Resource: kindColor = QColor(0, 112, 32); break;
            }
        }

        constexpr int kKindLeft = 5;
        constexpr int kNameLeft = 72;
        const QRect kindRect(option.rect.x() + kKindLeft, option.rect.y(), kNameLeft - kKindLeft - 4, option.rect.height());
        painter->setFont(regularFont);
        painter->setPen(kindColor);
        painter->drawText(kindRect, Qt::AlignVCenter | Qt::AlignLeft, item->kindLabel);

        // 2. Middle column: bold identifier name (with matched fuzzy characters highlighted)
        const int nameX = option.rect.x() + kNameLeft;
        const int maxAvail = qMax(0, option.rect.right() - nameX - 4);
        const int nameW = fmBold.horizontalAdvance(item->name);
        const QColor nameColor = (selected || dark) ? Qt::white : Qt::black;
        const QColor matchColor = selected
                                      ? QColor(148, 255, 112) // Crisp bright GMS green on clNavy
                                      : (dark ? QColor(124, 232, 80) : QColor(0, 102, 204));
        const bool isElided = (item->params.isEmpty() || nameW >= maxAvail);
        const QString displayName = isElided ? fmBold.elidedText(item->name, Qt::ElideRight, maxAvail) : item->name;
        const int highlightLimit = (displayName != item->name) ? qMax(0, displayName.size() - 1) : displayName.size();

        QVector<int> matchedPos;
        if (m_model) {
            m_model->matchPositionsForRow(index.row(), matchedPos);
        }

        painter->setFont(boldFont);
        if (matchedPos.isEmpty()) {
            painter->setPen(nameColor);
            painter->drawText(QRect(nameX, option.rect.y(), isElided ? maxAvail : (nameW + 2), option.rect.height()),
                              Qt::AlignVCenter | Qt::AlignLeft, displayName);
        } else {
            // Paint contiguous runs of normal/highlighted characters using prefix advance for exact kerning
            int pIdx = 0;
            int runStart = 0;
            const int dLen = displayName.size();
            auto isMatched = [&](int charIdx) -> bool {
                while (pIdx < matchedPos.size() && matchedPos[pIdx] < charIdx) ++pIdx;
                return charIdx < highlightLimit && pIdx < matchedPos.size() && matchedPos[pIdx] == charIdx;
            };
            while (runStart < dLen) {
                const bool hl = isMatched(runStart);
                int runEnd = runStart + 1;
                while (runEnd < dLen && isMatched(runEnd) == hl) ++runEnd;
                const int xOff = fmBold.horizontalAdvance(displayName.left(runStart));
                const QString seg = displayName.mid(runStart, runEnd - runStart);
                painter->setPen(hl ? matchColor : nameColor);
                painter->drawText(QRect(nameX + xOff, option.rect.y(), qMax(0, maxAvail - xOff) + 2, option.rect.height()),
                                  Qt::AlignVCenter | Qt::AlignLeft, seg);
                runStart = runEnd;
            }
        }

        if (!isElided) {
            // 3. Parameter signature immediately following name (regular weight)
            const int paramX = nameX + nameW + 3;
            const int paramAvail = qMax(0, option.rect.right() - paramX - 4);
            if (paramAvail > 8) {
                const QColor paramColor = selected ? Qt::white : (dark ? QColor(228, 228, 228) : QColor(80, 80, 80));
                painter->setFont(regularFont);
                painter->setPen(paramColor);
                const QString elidedParams = fmReg.elidedText(item->params, Qt::ElideRight, paramAvail);
                painter->drawText(QRect(paramX, option.rect.y(), paramAvail, option.rect.height()),
                                  Qt::AlignVCenter | Qt::AlignLeft, elidedParams);
            }
        }

        painter->restore();
    }

private:
    const CompletionListModel* m_model = nullptr;
};

} // namespace

// 1:1 GMS 1.4 TSynCompletionProposal floating popup (rounded corners, soft drop shadow,
// bright white top title strip, VCLSkin dark body + scrollbar, clNavy selection row).
class CodeCompletionPopup : public QWidget {
public:
    explicit CodeCompletionPopup(CodeEditorWidget* owner)
        : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus),
          m_owner(owner) {
        setAttribute(Qt::WA_TranslucentBackground, true);
        setAttribute(Qt::WA_ShowWithoutActivating, true);
        setFocusPolicy(Qt::NoFocus);

        m_model = new CompletionListModel(this);
        m_listView = new QListView(this);
        m_listView->setModel(m_model);
        m_listView->setItemDelegate(new CompletionItemDelegate(m_model, m_listView));
        m_listView->setFrameShape(QFrame::NoFrame);
        m_listView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_listView->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        m_listView->setSelectionMode(QAbstractItemView::SingleSelection);
        m_listView->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_listView->setUniformItemSizes(true);
        m_listView->setFocusPolicy(Qt::NoFocus);
        m_listView->verticalScrollBar()->setFocusPolicy(Qt::NoFocus);
        m_listView->setEditTriggers(QAbstractItemView::NoEditTriggers);

        QObject::connect(m_listView, &QListView::doubleClicked, this, [this](const QModelIndex& idx) {
            if (const auto* item = m_model->itemAt(idx.row())) {
                if (onAccepted) onAccepted(item->name);
                hide();
            }
        });

        applyCurrentSkin();
    }

    std::function<void(const QString&)> onAccepted;

    void setItems(QVector<GmlCompletionItem> items) {
        m_model->setAllItems(std::move(items));
    }

    const QVector<GmlCompletionItem>& allItems() const {
        return m_model->allItems();
    }

    int filterPrefix(const QString& prefix) {
        const int cnt = m_model->setFilterPrefix(prefix);
        if (cnt > 0) {
            m_listView->setCurrentIndex(m_model->index(0, 0));
            m_listView->scrollToTop();
        }
        return cnt;
    }

    QString currentCompletionName() const {
        const QModelIndex idx = m_listView->currentIndex();
        if (const auto* item = m_model->itemAt(idx.row())) {
            return item->name;
        }
        return {};
    }

    void moveSelection(int delta) {
        const int rows = m_model->rowCount();
        if (rows <= 0) return;
        const int cur = m_listView->currentIndex().isValid() ? m_listView->currentIndex().row() : 0;
        const int next = qBound(0, cur + delta, rows - 1);
        const QModelIndex nextIdx = m_model->index(next, 0);
        m_listView->setCurrentIndex(nextIdx);
        m_listView->scrollTo(nextIdx, QAbstractItemView::EnsureVisible);
    }

    void applyCurrentSkin() {
        const bool dark = SkinManager::instance().isDarkSkin();
        const QString bg = dark ? SkinManager::instance().colors().windowFace.name() : QStringLiteral("#FFFFFF");
        m_listView->setStyleSheet(QStringLiteral(
            "QListView { background-color: %1; border: none; outline: 0; }").arg(bg));
        m_listView->viewport()->update();
        update();
    }

    void showAtCursor(const QPoint& globalBottomLeft, const QPoint& globalTopLeft) {
        const int rows = m_model->rowCount();
        if (rows <= 0) {
            hide();
            return;
        }
        constexpr int kRowH = 17;
        constexpr int kHeaderH = 9;
        constexpr int kCardW = 384;
        const int listH = (rows <= 6) ? qMax(kRowH, rows * kRowH + 2) : 114; // ~6.7 rows matching GMS 1.4
        const int cardH = kHeaderH + 1 + listH + 2;

        const int totalW = kCardW + kShadowL + kShadowR;
        const int totalH = cardH + kShadowT + kShadowB;
        resize(totalW, totalH);

        const QRect card(kShadowL, kShadowT, kCardW, cardH);
        const QRect listRect(card.left() + 1, card.top() + kHeaderH + 1, card.width() - 2, listH);
        m_listView->setGeometry(listRect);

        // Clip bottom corners of QListView cleanly to match outer rounded card
        QPainterPath listClip;
        listClip.addRoundedRect(QRectF(0, -6, listRect.width(), listRect.height() + 6), 5.0, 5.0);
        m_listView->setMask(QRegion(listClip.toFillPolygon().toPolygon()));

        QPoint pos(globalBottomLeft.x() - kShadowL - 4, globalBottomLeft.y() - kShadowT + 2);
        if (QScreen* scr = QApplication::screenAt(globalBottomLeft)) {
            const QRect avail = scr->availableGeometry();
            if (pos.x() + totalW > avail.right()) {
                pos.setX(qMax(avail.left(), avail.right() - totalW));
            }
            if (pos.x() < avail.left()) {
                pos.setX(avail.left());
            }
            if (pos.y() + totalH > avail.bottom()) {
                pos.setY(qMax(avail.top(), globalTopLeft.y() - cardH - kShadowT - 2));
            }
        }
        move(pos);
        show();
        raise();
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const bool dark = SkinManager::instance().isDarkSkin();
        const QRectF card(kShadowL, kShadowT, width() - kShadowL - kShadowR, height() - kShadowT - kShadowB);

        // Soft multi-pass drop shadow (matches GMS 1.4 popup shadow)
        for (int i = 5; i >= 1; --i) {
            QPainterPath sp;
            sp.addRoundedRect(card.adjusted(-i * 0.7, -i * 0.3 + 2.0, i * 0.9, i * 1.1 + 2.0), 6.0 + i * 0.5, 6.0 + i * 0.5);
            p.fillPath(sp, QColor(0, 0, 0, 14 + (6 - i) * 7));
        }

        // Rounded outer card clipped
        QPainterPath cardPath;
        cardPath.addRoundedRect(card, 6.0, 6.0);
        p.save();
        p.setClipPath(cardPath);

        // Body fill
        const QColor bodyBg = dark ? SkinManager::instance().colors().windowFace : QColor(255, 255, 255);
        p.fillRect(card, bodyBg);

        // Iconic GMS 1.4 bright white/light-gray rounded top title strip (9px)
        const QRectF headerRect(card.left(), card.top(), card.width(), 9.0);
        QLinearGradient hg(headerRect.topLeft(), headerRect.bottomLeft());
        hg.setColorAt(0.0, QColor(255, 255, 255));
        hg.setColorAt(1.0, QColor(232, 232, 232));
        p.fillRect(headerRect, hg);

        // 1px separator right below white header strip
        p.setPen(dark ? QColor(30, 30, 30) : QColor(160, 160, 160));
        p.drawLine(QPointF(card.left(), card.top() + 9.0), QPointF(card.right(), card.top() + 9.0));
        p.restore();

        // Crisp subtle outer border around card
        p.setPen(QPen(dark ? QColor(36, 36, 36) : QColor(128, 128, 128), 1.0));
        p.drawPath(cardPath);
    }

private:
    static constexpr int kShadowL = 7;
    static constexpr int kShadowT = 4;
    static constexpr int kShadowR = 9;
    static constexpr int kShadowB = 10;

    CodeEditorWidget* m_owner = nullptr;
    CompletionListModel* m_model = nullptr;
    QListView* m_listView = nullptr;
};

namespace {
// keep namespace clean below
} // namespace

CodeEditorWidget::CodeEditorWidget(QWidget* parent) : QPlainTextEdit(parent) {
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setFrameShape(QFrame::StyledPanel);
    document()->setDocumentMargin(2.0);

    m_gutter = new LineNumberGutter(this);
    m_highlighter = new GmlHighlighter(document());

    m_completionPopup = new CodeCompletionPopup(this);
    m_completionPopup->onAccepted = [this](const QString& text) {
        insertCompletion(text);
    };

    m_syntaxTimer = new QTimer(this);
    m_syntaxTimer->setSingleShot(true);
    connect(m_syntaxTimer, &QTimer::timeout, this, &CodeEditorWidget::runSyntaxCheckNow);

    connect(this, &QPlainTextEdit::blockCountChanged, this, &CodeEditorWidget::updateLineNumberAreaWidth);
    connect(this, &QPlainTextEdit::updateRequest, this, &CodeEditorWidget::updateLineNumberArea);
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &CodeEditorWidget::updateExtraSelections);
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &CodeEditorWidget::updateCalltip);
    connect(this, &QPlainTextEdit::textChanged, this, &CodeEditorWidget::updateCalltip);
    connect(this, &QPlainTextEdit::textChanged, this, &CodeEditorWidget::scheduleSyntaxCheck);
    connect(this, &QPlainTextEdit::textChanged, this, &CodeEditorWidget::updateActiveIndentScope);
    connect(this, &QPlainTextEdit::textChanged, this, &CodeEditorWidget::scheduleSyncDocumentEnums);
    connect(this, &QPlainTextEdit::textChanged, this, [this]() {
        if (!m_findHighlightQuery.isEmpty()) updateExtraSelections();
    });

    updateLineNumberAreaWidth(0);
}

void CodeEditorWidget::configure(const AppSettings& settings,
                                 ProjectDialect dialect,
                                 CodeLanguage language,
                                 const Project* project) {
    m_settings = settings;
    m_dialect = dialect;
    m_language = language;
    m_project = project;
    m_autoCompleteEnabled = settings.showAutoCompletion;
    m_syntaxCheckEnabled = settings.checkCodeWhileTyping;

    GmlDictionary::instance().ensureLoaded();
    m_highlighter->setDialect(dialect);
    m_highlighter->setLanguage(language);
    m_highlighter->setProjectSymbols(project);

    m_completionInEnumMemberMode = false;
    if (language == CodeLanguage::Gml) {
        rebuildProjectEnums();
        syncDocumentEnums(true);
    } else {
        m_projectEnums.clear();
        m_localEnums.clear();
        m_projectCompiledEnums.clear();
        const QString shType = (language == CodeLanguage::ShaderHlsl)
                                   ? QStringLiteral("HLSL")
                                   : QStringLiteral("GLSL");
        m_baseCompletionItems = GmlDictionary::instance().shaderCompletionItems(shType);
        m_completionPopup->setItems(m_baseCompletionItems);
    }

    applyPaletteAndFont(SkinManager::instance().codePalette(), settings);
}

void CodeEditorWidget::refreshProjectSymbols() {
    if (m_language != CodeLanguage::Gml) return;
    if (m_highlighter) {
        m_highlighter->setProjectSymbols(m_project);
    }
    rebuildProjectEnums();
    syncDocumentEnums(true);
    if (m_syntaxCheckEnabled) {
        runSyntaxCheckNow();
    }
}

void CodeEditorWidget::rebuildProjectEnums() {
    m_projectEnums.clear();
    m_projectCompiledEnums.clear();
    if (!m_project || m_language != CodeLanguage::Gml || m_dialect != ProjectDialect::GMS14) {
        return;
    }

    m_projectEnums = GmlDictionary::collectProjectEnums(m_project);

    // Pre-resolve integer values for live syntax checking (cached once per project symbol refresh)
    compiler::CompileSymbolTable tmpSyms;
    for (const auto& m : m_project->macros) {
        if (!m.name.isEmpty()) tmpSyms.macros[m.name.toStdString()] = m.value.toStdString();
    }
    for (const auto& cfg : m_project->gmsConfigs) {
        if (cfg.name == m_project->activeConfigName) {
            for (const auto& m : cfg.configMacros) {
                if (!m.name.isEmpty()) tmpSyms.macros[m.name.toStdString()] = m.value.toStdString();
            }
            break;
        }
    }
    for (const auto& ext : m_project->gmsExtensions) {
        for (const auto& ef : ext.files) {
            for (const auto& c : ef.constants) {
                if (!c.name.isEmpty()) tmpSyms.macros[c.name.toStdString()] = c.value.toStdString();
            }
        }
    }

    compiler::GmlGlobalPrescanner prescanner;
    auto scanStr = [&](const QString& code) {
        if (code.isEmpty()) return;
        const QByteArray u = code.toUtf8();
        prescanner.scanSource(std::string_view(u.constData(), static_cast<size_t>(u.size())), tmpSyms);
    };
    for (int i = 0; i < m_project->scripts.slotCount(); ++i) {
        if (const auto* sc = m_project->scripts.atSlot(i)) scanStr(sc->code);
    }
    for (int i = 0; i < m_project->objects.slotCount(); ++i) {
        if (const auto* obj = m_project->objects.atSlot(i)) {
            for (const auto& ev : obj->events) {
                for (const auto& act : ev.actions) {
                    if ((act.kind == 7 || (act.libId == 1 && act.id == 603)) && !act.arguments.isEmpty()) {
                        scanStr(act.arguments.first().value);
                    }
                }
            }
        }
    }
    for (int i = 0; i < m_project->timelines.slotCount(); ++i) {
        if (const auto* tl = m_project->timelines.atSlot(i)) {
            for (const auto& mom : tl->moments) {
                for (const auto& act : mom.actions) {
                    if ((act.kind == 7 || (act.libId == 1 && act.id == 603)) && !act.arguments.isEmpty()) {
                        scanStr(act.arguments.first().value);
                    }
                }
            }
        }
    }
    for (int i = 0; i < m_project->rooms.slotCount(); ++i) {
        if (const auto* rm = m_project->rooms.atSlot(i)) {
            scanStr(rm->creationCode);
            for (const auto& inst : rm->instances) scanStr(inst.creationCode);
        }
    }
    prescanner.resolveEnums(tmpSyms);
    m_projectCompiledEnums = std::move(tmpSyms.enums);
}

void CodeEditorWidget::scheduleSyncDocumentEnums() {
    if (m_language != CodeLanguage::Gml || m_dialect != ProjectDialect::GMS14 || m_enumSyncPending) {
        return;
    }
    m_enumSyncPending = true;
    // Defer enum extraction + highlighter rehighlight() to the next event-loop tick so we never
    // re-enter QTextDocumentPrivate::finishEdit() synchronously during undo()/redo()/textChanged().
    QTimer::singleShot(0, this, [this]() {
        m_enumSyncPending = false;
        syncDocumentEnums(false);
    });
}

void CodeEditorWidget::syncDocumentEnums(bool forceRefresh) {
    if (m_language != CodeLanguage::Gml) {
        return;
    }

    QHash<QString, QStringList> nextLocal;
    if (m_dialect == ProjectDialect::GMS14) {
        const QString docText = toPlainText();
        if (docText.contains(QStringLiteral("enum"))) {
            GmlDictionary::extractEnumsFromCode(docText, nextLocal);
        }
    }

    const bool localChanged = (nextLocal != m_localEnums);
    if (!forceRefresh && !localChanged) {
        return;
    }
    m_localEnums = std::move(nextLocal);

    if (m_highlighter) {
        m_highlighter->setDocumentEnums(m_localEnums);
    }

    QVector<GmlCompletionItem> items = GmlDictionary::instance().completionItems(m_dialect, m_project);
    if (m_dialect == ProjectDialect::GMS14 && !m_localEnums.isEmpty()) {
        QSet<QString> existing;
        existing.reserve(items.size());
        for (const auto& it : items) existing.insert(it.name);
        bool addedAny = false;
        for (auto it = m_localEnums.constBegin(); it != m_localEnums.constEnd(); ++it) {
            if (!it.key().isEmpty() && !existing.contains(it.key())) {
                items.append({it.key(), QStringLiteral("enum"), QString(), CompletionKind::Enum});
                existing.insert(it.key());
                addedAny = true;
            }
        }
        if (addedAny) {
            std::sort(items.begin(), items.end(), [](const GmlCompletionItem& a, const GmlCompletionItem& b) {
                return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
            });
        }
    }
    m_baseCompletionItems = std::move(items);
    if (m_completionPopup && !m_completionInEnumMemberMode) {
        m_completionPopup->setItems(m_baseCompletionItems);
    }
}

bool CodeEditorWidget::enumMemberContextAtCursor(QString& outEnumName,
                                                 QString& outMemberPrefix,
                                                 QStringList& outMembers) const {
    outEnumName.clear();
    outMemberPrefix.clear();
    outMembers.clear();
    if (m_language != CodeLanguage::Gml || m_dialect != ProjectDialect::GMS14) {
        return false;
    }

    const QTextCursor tc = textCursor();
    const QString line = tc.block().text();
    const int col = tc.positionInBlock();

    int memStart = col;
    while (memStart > 0 && (line[memStart - 1].isLetterOrNumber() || line[memStart - 1] == QLatin1Char('_'))) {
        --memStart;
    }
    outMemberPrefix = line.mid(memStart, col - memStart);

    // Expect '.' right before the member prefix (allowing optional spaces around '.')
    int dotPos = memStart - 1;
    while (dotPos >= 0 && line[dotPos].isSpace()) --dotPos;
    if (dotPos < 0 || line[dotPos] != QLatin1Char('.')) {
        return false;
    }

    int qualEnd = dotPos;
    while (qualEnd > 0 && line[qualEnd - 1].isSpace()) --qualEnd;
    int qualStart = qualEnd;
    while (qualStart > 0 && (line[qualStart - 1].isLetterOrNumber() || line[qualStart - 1] == QLatin1Char('_'))) {
        --qualStart;
    }
    if (qualStart >= qualEnd) {
        return false;
    }
    outEnumName = line.mid(qualStart, qualEnd - qualStart);

    bool found = false;
    auto collectFrom = [&](const QHash<QString, QStringList>& map) {
        auto it = map.constFind(outEnumName);
        if (it != map.constEnd()) {
            found = true;
            for (const QString& m : it.value()) {
                if (!outMembers.contains(m)) {
                    outMembers.append(m);
                }
            }
        }
    };
    collectFrom(m_localEnums);
    collectFrom(m_projectEnums);
    return found;
}

void CodeEditorWidget::applyPaletteAndFont(const ColPalette& palette, const AppSettings& settings) {
    m_palette = palette;
    m_settings = settings;

    QFont f(settings.codeFontFamily.isEmpty() ? QStringLiteral("Courier New") : settings.codeFontFamily,
            qMax(6, settings.codeFontSize));
    f.setStyleHint(QFont::Monospace);
    setFont(f);
    setTabStopDistance(QFontMetricsF(f).horizontalAdvance(QLatin1Char(' ')) * qMax(1, settings.indentAmount));

    QPalette pal = this->palette();
    pal.setColor(QPalette::Base, m_palette.colors[ColPalette::Background]);
    pal.setColor(QPalette::Text, m_palette.colors[ColPalette::NormalText]);
    pal.setColor(QPalette::Highlight, m_palette.colors[ColPalette::Selection]);
    pal.setColor(QPalette::HighlightedText, m_palette.colors[ColPalette::NormalText]);
    setPalette(pal);

    // Override global QSS input background & focus border (GMS code editor keeps a neutral frame when focused)
    const QString borderCol = SkinManager::instance().isDarkSkin()
                                  ? QStringLiteral("#787878")
                                  : QStringLiteral("#828790");
    setStyleSheet(QStringLiteral(
        "QPlainTextEdit, QPlainTextEdit:focus { "
        "background-color: %1; color: %2; selection-background-color: %3; "
        "border: 1px solid %4; padding: 0px; }")
                      .arg(m_palette.colors[ColPalette::Background].name(),
                           m_palette.colors[ColPalette::NormalText].name(),
                           m_palette.colors[ColPalette::Selection].name(),
                           borderCol));

    m_highlighter->setPalette(m_palette, settings.boldKeywords, settings.useColorCoding);
    m_gutter->setVisible(settings.showLineNumbers);
    if (m_completionPopup) {
        m_completionPopup->applyCurrentSkin();
    }
    m_syntaxCheckEnabled = settings.checkCodeWhileTyping;
    if (!m_syntaxCheckEnabled || m_language != CodeLanguage::Gml) {
        if (m_syntaxTimer) m_syntaxTimer->stop();
        clearSyntaxErrors();
    } else if (!toPlainText().trimmed().isEmpty()) {
        scheduleSyntaxCheck();
    }
    updateLineNumberAreaWidth(0);
    updateExtraSelections();
}

void CodeEditorWidget::setAutoCompletionEnabled(bool enabled) {
    m_autoCompleteEnabled = enabled;
    if (!enabled && m_completionPopup && m_completionPopup->isVisible()) {
        m_completionPopup->hide();
    }
}

QWidget* CodeEditorWidget::completionPopupWidget() const {
    return m_completionPopup;
}

void CodeEditorWidget::showCompletionPopup(bool forceShowAll) {
    if (!m_completionPopup) return;

    // Check enum member completion (`Foo.` or `Foo.BB`) first — matches GMS 1.4 1:1
    QString enumName;
    QString memberPrefix;
    QStringList enumMembers;
    if (enumMemberContextAtCursor(enumName, memberPrefix, enumMembers)) {
        if (enumMembers.isEmpty()) {
            m_completionPopup->hide();
            return;
        }
        QVector<GmlCompletionItem> memberItems;
        memberItems.reserve(enumMembers.size());
        for (const QString& m : enumMembers) {
            memberItems.append({m, QStringLiteral("enum"), QString(), CompletionKind::Enum});
        }
        std::sort(memberItems.begin(), memberItems.end(),
                  [](const GmlCompletionItem& a, const GmlCompletionItem& b) {
                      return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
                  });
        m_completionInEnumMemberMode = true;
        m_completionPopup->setItems(std::move(memberItems));
        if (m_completionPopup->filterPrefix(memberPrefix) <= 0) {
            m_completionPopup->hide();
            return;
        }
        QTextCursor anchorCur = textCursor();
        if (!memberPrefix.isEmpty()) {
            anchorCur.movePosition(QTextCursor::Left, QTextCursor::MoveAnchor, memberPrefix.size());
        }
        const QRect cr = cursorRect(anchorCur);
        const QPoint gBottom = viewport()->mapToGlobal(cr.bottomLeft());
        const QPoint gTop = viewport()->mapToGlobal(cr.topLeft());
        m_completionPopup->showAtCursor(gBottom, gTop);
        return;
    }

    if (m_completionInEnumMemberMode) {
        m_completionInEnumMemberMode = false;
        m_completionPopup->setItems(m_baseCompletionItems);
    }

    const QString prefix = wordUnderCursor();
    if (!forceShowAll && prefix.size() < 2) {
        m_completionPopup->hide();
        return;
    }
    if (m_completionPopup->filterPrefix(prefix) <= 0) {
        m_completionPopup->hide();
        return;
    }
    // Anchor popup directly beneath the start of the current word (exact GMS 1.4 placement)
    QTextCursor anchorCur = textCursor();
    if (!prefix.isEmpty()) {
        anchorCur.movePosition(QTextCursor::Left, QTextCursor::MoveAnchor, prefix.size());
    }
    const QRect cr = cursorRect(anchorCur);
    const QPoint gBottom = viewport()->mapToGlobal(cr.bottomLeft());
    const QPoint gTop = viewport()->mapToGlobal(cr.topLeft());
    m_completionPopup->showAtCursor(gBottom, gTop);
}

void CodeEditorWidget::setShowLineNumbers(bool show) {
    if (m_settings.showLineNumbers == show) {
        return;
    }
    m_settings.showLineNumbers = show;
    m_gutter->setVisible(show);
    updateLineNumberAreaWidth(0);
}

void CodeEditorWidget::setSyntaxCheckEnabled(bool enabled) {
    if (m_syntaxCheckEnabled == enabled) {
        return;
    }
    m_syntaxCheckEnabled = enabled;
    if (!enabled || m_language != CodeLanguage::Gml) {
        if (m_syntaxTimer) m_syntaxTimer->stop();
        clearSyntaxErrors();
    } else {
        runSyntaxCheckNow();
    }
}

void CodeEditorWidget::scheduleSyntaxCheck() {
    if (m_language != CodeLanguage::Gml || !m_syntaxCheckEnabled) {
        if (m_syntaxTimer) m_syntaxTimer->stop();
        return;
    }
    const int delayMs = qBound(100, m_settings.syntaxCheckDelayMs, 10000);
    m_syntaxTimer->start(delayMs);
}

void CodeEditorWidget::clearSyntaxErrors() {
    if (m_syntaxErrors.isEmpty() && m_errorLines.isEmpty()) {
        return;
    }
    m_syntaxErrors.clear();
    m_errorLines.clear();
    if (m_gutter) m_gutter->update();
    emit syntaxErrorsChanged(m_syntaxErrors);
}

void CodeEditorWidget::runSyntaxCheckNow() {
    if (m_syntaxTimer) {
        m_syntaxTimer->stop();
    }
    if (m_language != CodeLanguage::Gml) {
        clearSyntaxErrors();
        return;
    }

    const QString text = toPlainText();
    if (text.trimmed().isEmpty()) {
        clearSyntaxErrors();
        return;
    }

    compiler::CompileSymbolTable symbols;
    if (m_project) {
        for (const auto& m : m_project->macros) {
            if (!m.name.isEmpty()) {
                symbols.macros[m.name.toStdString()] = m.value.toStdString();
            }
        }
        for (const auto& cfg : m_project->gmsConfigs) {
            if (cfg.name == m_project->activeConfigName) {
                for (const auto& m : cfg.configMacros) {
                    if (!m.name.isEmpty()) {
                        symbols.macros[m.name.toStdString()] = m.value.toStdString();
                    }
                }
                break;
            }
        }
        for (const auto& ext : m_project->gmsExtensions) {
            for (const auto& ef : ext.files) {
                for (const auto& c : ef.constants) {
                    if (!c.name.isEmpty()) {
                        symbols.macros[c.name.toStdString()] = c.value.toStdString();
                    }
                }
            }
        }
        if (!m_project->gm8ExtensionPackages.isEmpty()) {
            const Gm8ExtensionSymbols syms =
                Gm8ExtensionManager::collectActiveSymbols(m_project->gm8ExtensionPackages, m_project->filePath);
            for (const QString& c : syms.constants) {
                if (!c.isEmpty()) {
                    symbols.macros[c.toStdString()] = "0";
                }
            }
        }
        auto regRes = [&](const QStringList& names) {
            for (const QString& n : names) {
                if (!n.isEmpty()) symbols.resources[n.toStdString()] = 0;
            }
        };
        regRes(m_project->sprites.activeNames());
        regRes(m_project->sounds.activeNames());
        regRes(m_project->backgrounds.activeNames());
        regRes(m_project->paths.activeNames());
        regRes(m_project->shaders.activeNames());
        regRes(m_project->fonts.activeNames());
        regRes(m_project->timelines.activeNames());
        regRes(m_project->objects.activeNames());
        regRes(m_project->rooms.activeNames());
        symbols.enums = m_projectCompiledEnums;
    }

    const QByteArray utf8 = text.toUtf8();
    compiler::GmlProgram prog;
    QVector<compiler::CompileDiagnostic> diags;
    compiler::GmlParser::parse(
        std::string_view(utf8.constData(), static_cast<size_t>(utf8.size())),
        m_resourceName,
        symbols,
        prog,
        diags);

    const int maxLine = qMax(1, blockCount());
    QVector<GmlSyntaxError> nextErrors;
    QHash<int, QString> nextErrorLines;
    nextErrors.reserve(diags.size());

    for (const auto& d : diags) {
        if (d.severity != compiler::DiagnosticSeverity::Error) continue;
        GmlSyntaxError err;
        err.line = qBound(1, d.line, maxLine);
        err.column = qMax(1, d.column);
        err.message = d.message;
        if (!nextErrors.isEmpty() && nextErrors.last() == err) continue;
        nextErrors.append(err);

        const QString formatted = QStringLiteral("ERROR at line %1 pos %2: %3")
                                      .arg(err.line)
                                      .arg(err.column)
                                      .arg(err.message);
        auto it = nextErrorLines.find(err.line);
        if (it == nextErrorLines.end()) {
            nextErrorLines.insert(err.line, formatted);
        } else {
            it.value().append(QLatin1Char('\n') + formatted);
        }
    }

    const bool changed = (nextErrors != m_syntaxErrors);
    m_syntaxErrors = std::move(nextErrors);
    m_errorLines = std::move(nextErrorLines);
    if (m_gutter) m_gutter->update();
    if (changed) {
        emit syntaxErrorsChanged(m_syntaxErrors);
    }
}

void CodeEditorWidget::jumpToLineColumn(int line1Based, int column1Based) {
    const int blkIdx = qBound(0, line1Based - 1, qMax(0, blockCount() - 1));
    const QTextBlock blk = document()->findBlockByNumber(blkIdx);
    if (!blk.isValid()) return;
    const int maxCol = qMax(0, blk.text().size());
    const int col = qBound(0, column1Based - 1, maxCol);
    QTextCursor tc(blk);
    tc.setPosition(blk.position() + col);
    setTextCursor(tc);
    centerCursor();
    setFocus();
}

QString CodeEditorWidget::gutterToolTipAt(const QPoint& pos) const {
    if (m_errorLines.isEmpty()) return {};
    const QTextCursor tc = cursorForPosition(QPoint(0, pos.y()));
    const int lineNum = tc.blockNumber() + 1;
    return m_errorLines.value(lineNum);
}

void CodeEditorWidget::toggleBreakpointAtLine(int line1Based) {
    if (m_externalBreakpointHandler) {
        emit breakpointToggled(line1Based);
        return;
    }
    if (m_breakpoints.contains(line1Based)) {
        m_breakpoints.remove(line1Based);
    } else {
        m_breakpoints.insert(line1Based);
    }
    m_gutter->update();
    emit breakpointToggled(line1Based);
}

void CodeEditorWidget::setBreakpoints(const QSet<int>& lines1Based) {
    m_breakpoints = lines1Based;
    if (m_gutter) m_gutter->update();
}

void CodeEditorWidget::setDebugExecutionLine(int line1Based) {
    if (m_debugExecLine == line1Based) return;
    m_debugExecLine = line1Based;
    updateExtraSelections();
}

void CodeEditorWidget::setDebugStackFrameLine(int line1Based) {
    if (m_debugStackLine == line1Based) return;
    m_debugStackLine = line1Based;
    updateExtraSelections();
}

void CodeEditorWidget::clearAllBreakpoints() {
    m_breakpoints.clear();
    m_gutter->update();
}

void CodeEditorWidget::clearAllBookmarks() {
    m_bookmarks.clear();
    m_gutter->update();
}

int CodeEditorWidget::lineNumberAreaWidth() const {
    if (!m_settings.showLineNumbers) {
        return 0;
    }
    int digits = 2;
    int maxNum = qMax(1, blockCount());
    while (maxNum >= 100) {
        maxNum /= 10;
        ++digits;
    }
    const int charW = fontMetrics().horizontalAdvance(QLatin1Char('9'));
    return 18 + charW * qMax(digits, 3);
}

void CodeEditorWidget::updateLineNumberAreaWidth(int /*newBlockCount*/) {
    setViewportMargins(lineNumberAreaWidth(), 0, 0, 0);
}

void CodeEditorWidget::updateLineNumberArea(const QRect& rect, int dy) {
    if (dy != 0) {
        m_gutter->scroll(0, dy);
    } else {
        m_gutter->update(0, rect.y(), m_gutter->width(), rect.height());
    }
    if (rect.contains(viewport()->rect())) {
        updateLineNumberAreaWidth(0);
    }
}

void CodeEditorWidget::resizeEvent(QResizeEvent* event) {
    QPlainTextEdit::resizeEvent(event);
    const QRect cr = contentsRect();
    m_gutter->setGeometry(QRect(cr.left(), cr.top(), lineNumberAreaWidth(), cr.height()));
}

void CodeEditorWidget::updateActiveIndentScope() {
    const int tabW = qMax(1, m_settings.indentAmount);
    const bool isShader = (m_language != CodeLanguage::Gml);
    const QTextBlock curBlk = textCursor().block();
    int newLevel = -1;
    int newStart = -1;
    int newEnd = -1;

    if (curBlk.isValid()) {
        const int curNum = curBlk.blockNumber();
        const QString curText = curBlk.text();
        const int curLvl = effectiveIndentLevelForBlock(curBlk, tabW, isShader);

        if (!isBlankLine(curText) && lineOpensIndentBlock(curText, isShader)) {
            // Cursor on opening header line (e.g. `if (a) {`) -> highlight its child block guide
            newLevel = curLvl;
            newStart = curNum + 1;
            QTextBlock b = curBlk.next();
            newEnd = curNum;
            int guard = 2000;
            while (b.isValid() && guard-- > 0) {
                const int lvl = effectiveIndentLevelForBlock(b, tabW, isShader);
                if (lvl <= newLevel) break;
                newEnd = b.blockNumber();
                b = b.next();
            }
            if (newEnd < newStart) {
                newLevel = -1;
                newStart = -1;
                newEnd = -1;
            }
        } else if (!isBlankLine(curText) && lineStartsClosingToken(curText, isShader)) {
            // Cursor on closing brace line (e.g. `}`) -> highlight the block it closes
            newLevel = curLvl;
            newEnd = curNum - 1;
            QTextBlock b = curBlk.previous();
            newStart = curNum;
            int guard = 2000;
            while (b.isValid() && guard-- > 0) {
                const int lvl = effectiveIndentLevelForBlock(b, tabW, isShader);
                if (lvl <= newLevel) break;
                newStart = b.blockNumber();
                b = b.previous();
            }
            if (newStart > newEnd) {
                newLevel = -1;
                newStart = -1;
                newEnd = -1;
            }
        } else if (curLvl > 0) {
            // Cursor inside an indented block -> highlight innermost enclosing guide (curLvl - 1)
            newLevel = curLvl - 1;
            newStart = curNum;
            newEnd = curNum;

            QTextBlock b = curBlk.previous();
            int guard = 2000;
            while (b.isValid() && guard-- > 0) {
                const int lvl = effectiveIndentLevelForBlock(b, tabW, isShader);
                if (lvl <= newLevel) break;
                newStart = b.blockNumber();
                b = b.previous();
            }
            b = curBlk.next();
            guard = 2000;
            while (b.isValid() && guard-- > 0) {
                const int lvl = effectiveIndentLevelForBlock(b, tabW, isShader);
                if (lvl <= newLevel) break;
                newEnd = b.blockNumber();
                b = b.next();
            }
        }
    }

    if (newLevel != m_activeGuideLevel ||
        newStart != m_activeGuideStartBlock ||
        newEnd != m_activeGuideEndBlock) {
        m_activeGuideLevel = newLevel;
        m_activeGuideStartBlock = newStart;
        m_activeGuideEndBlock = newEnd;
        viewport()->update();
    }
}

void CodeEditorWidget::paintEvent(QPaintEvent* event) {
    QPlainTextEdit::paintEvent(event);

    const int tabW = qMax(1, m_settings.indentAmount);
    const qreal spaceW = QFontMetricsF(font()).horizontalAdvance(QLatin1Char(' '));
    if (spaceW <= 0.0) return;

    const bool isShader = (m_language != CodeLanguage::Gml);
    const QColor bg = m_palette.colors[ColPalette::Background];
    const bool darkBg = (bg.lightness() < 128);
    const QColor inactiveColor = darkBg ? QColor(255, 255, 255, 28) : QColor(0, 0, 0, 26);
    const QColor activeColor = darkBg ? QColor(255, 255, 255, 88) : QColor(0, 0, 0, 92);

    const qreal originX = contentOffset().x() + document()->documentMargin();
    const int vpLeft = event->rect().left();
    const int vpRight = event->rect().right();
    const int vpTop = event->rect().top();
    const int vpBottom = event->rect().bottom();

    QPainter p(viewport());
    p.setRenderHint(QPainter::Antialiasing, false);

    QTextBlock block = firstVisibleBlock();
    while (block.isValid()) {
        const QRectF geom = blockBoundingGeometry(block).translated(contentOffset());
        const int top = static_cast<int>(std::floor(geom.top()));
        const int bottom = static_cast<int>(std::ceil(geom.bottom())) - 1;
        if (top > vpBottom) break;

        if (block.isVisible() && bottom >= vpTop) {
            const int blkNum = block.blockNumber();
            const int guideLevels = effectiveIndentLevelForBlock(block, tabW, isShader);
            for (int lvl = 0; lvl < guideLevels; ++lvl) {
                const int x = qRound(originX + lvl * tabW * spaceW);
                if (x < vpLeft || x > vpRight) continue;
                const bool isActive = (lvl == m_activeGuideLevel &&
                                       blkNum >= m_activeGuideStartBlock &&
                                       blkNum <= m_activeGuideEndBlock);
                p.setPen(isActive ? activeColor : inactiveColor);
                p.drawLine(x, top, x, bottom);
            }
        }
        block = block.next();
    }
}

void CodeEditorWidget::lineNumberAreaPaintEvent(QPaintEvent* event) {
    QPainter p(m_gutter);
    const QColor gutterBg = m_palette.colors[ColPalette::LineNumbersBg];
    p.fillRect(event->rect(), gutterBg);
    const QColor dividerColor = (gutterBg.lightness() >= 128)
                                    ? m_palette.colors[ColPalette::SelectedLineNumber]
                                    : m_palette.colors[ColPalette::LineNumbersText];
    p.setPen(dividerColor);
    p.drawLine(m_gutter->width() - 1, event->rect().top(), m_gutter->width() - 1, event->rect().bottom());

    QTextBlock block = firstVisibleBlock();
    int blockNumber = block.blockNumber();
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + qRound(blockBoundingRect(block).height());
    const int lineH = fontMetrics().height();

    const int curBlockNum = textCursor().blockNumber();
    p.setFont(font());
    while (block.isValid() && top <= event->rect().bottom()) {
        if (block.isVisible() && bottom >= event->rect().top()) {
            const int lineNum = blockNumber + 1;
            const bool hasError = m_errorLines.contains(lineNum);
            const bool isCurrentLine = (blockNumber == curBlockNum);
            if (hasError) {
                // Exact GMS 1.4 Error Line Colour behind the line number (#FF0000)
                p.fillRect(0, top, m_gutter->width() - 1, lineH, m_palette.colors[ColPalette::ErrorLine]);
            }
            if (m_breakpoints.contains(lineNum)) {
                p.setBrush(QColor(220, 48, 48));
                p.setPen(hasError ? QColor(255, 255, 255) : QColor(120, 16, 16));
                const int d = qMin(10, lineH - 4);
                p.drawEllipse(3, top + (lineH - d) / 2, d, d);
            }
            if (lineNum == m_debugExecLine || lineNum == m_debugStackLine) {
                const bool isExec = (lineNum == m_debugExecLine);
                p.save();
                p.setRenderHint(QPainter::Antialiasing, true);
                p.setBrush(isExec ? QColor(255, 212, 42) : QColor(88, 200, 108));
                p.setPen(QColor(60, 48, 0));
                const int cy = top + lineH / 2;
                const int s = qMin(5, qMax(3, lineH / 3));
                QPolygon arrow;
                arrow << QPoint(2, cy - s + 1)
                      << QPoint(2 + s, cy - s + 1)
                      << QPoint(2 + s, cy - s - 1)
                      << QPoint(2 + s * 2 + 1, cy)
                      << QPoint(2 + s, cy + s + 1)
                      << QPoint(2 + s, cy + s - 1)
                      << QPoint(2, cy + s - 1);
                p.drawPolygon(arrow);
                p.restore();
            }
            if (hasError) {
                p.setPen(QColor(255, 255, 255));
            } else if (isCurrentLine) {
                p.setPen(m_palette.colors[ColPalette::SelectedLineNumber]);
            } else {
                p.setPen(m_palette.colors[ColPalette::LineNumbersText]);
            }
            p.drawText(0, top, m_gutter->width() - 5, lineH, Qt::AlignRight | Qt::AlignVCenter,
                       QString::number(lineNum));
        }
        block = block.next();
        top = bottom;
        if (block.isValid()) {
            bottom = top + qRound(blockBoundingRect(block).height());
        }
        ++blockNumber;
    }
}

void CodeEditorWidget::lineNumberAreaMousePress(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        return;
    }
    const QTextCursor tc = cursorForPosition(QPoint(0, event->position().toPoint().y()));
    toggleBreakpointAtLine(tc.blockNumber() + 1);
}

int CodeEditorWidget::findMatchingBracket(int pos) const {
    const QString text = toPlainText();
    if (pos < 0 || pos >= text.size()) {
        return -1;
    }
    const QChar c = text[pos];
    QChar openCh, closeCh;
    int dir = 0;
    if (c == QLatin1Char('(')) { openCh = c; closeCh = QLatin1Char(')'); dir = 1; }
    else if (c == QLatin1Char('{')) { openCh = c; closeCh = QLatin1Char('}'); dir = 1; }
    else if (c == QLatin1Char('[')) { openCh = c; closeCh = QLatin1Char(']'); dir = 1; }
    else if (c == QLatin1Char(')')) { closeCh = c; openCh = QLatin1Char('('); dir = -1; }
    else if (c == QLatin1Char('}')) { closeCh = c; openCh = QLatin1Char('{'); dir = -1; }
    else if (c == QLatin1Char(']')) { closeCh = c; openCh = QLatin1Char('['); dir = -1; }
    else return -1;

    const bool isShader = (m_language != CodeLanguage::Gml);
    const auto lexMap = buildLexMap(text, isShader, !isShader);
    if (lexMap[static_cast<size_t>(pos)] != LexCtx::Code) {
        return -1;
    }

    int depth = 0;
    for (int i = pos; i >= 0 && i < text.size(); i += dir) {
        if (lexMap[static_cast<size_t>(i)] != LexCtx::Code) continue;
        if (text[i] == openCh) depth += (dir == 1 ? 1 : -1);
        else if (text[i] == closeCh) depth += (dir == 1 ? -1 : 1);
        if (depth == 0) {
            return i;
        }
    }
    return -1;
}

void CodeEditorWidget::updateExtraSelections() {
    QList<QTextEdit::ExtraSelection> extras;

    // 1. Active line highlight (or live debugger execution / stack-frame line)
    if (!isReadOnly()) {
        QTextEdit::ExtraSelection lineSel;
        lineSel.format.setBackground(m_palette.colors[ColPalette::CurrentLine]);
        lineSel.format.setProperty(QTextFormat::FullWidthSelection, true);
        lineSel.cursor = textCursor();
        lineSel.cursor.clearSelection();
        extras.append(lineSel);
    }
    if (m_debugStackLine > 0 && m_debugStackLine != m_debugExecLine) {
        const QTextBlock blk = document()->findBlockByNumber(m_debugStackLine - 1);
        if (blk.isValid()) {
            const bool darkBg = (m_palette.colors[ColPalette::Background].lightness() < 128);
            QTextEdit::ExtraSelection s;
            s.format.setBackground(darkBg ? QColor(42, 92, 54) : QColor(186, 240, 194));
            s.format.setProperty(QTextFormat::FullWidthSelection, true);
            s.cursor = QTextCursor(blk);
            s.cursor.clearSelection();
            extras.append(s);
        }
    }
    if (m_debugExecLine > 0) {
        const QTextBlock blk = document()->findBlockByNumber(m_debugExecLine - 1);
        if (blk.isValid()) {
            const bool darkBg = (m_palette.colors[ColPalette::Background].lightness() < 128);
            QTextEdit::ExtraSelection s;
            s.format.setBackground(darkBg ? QColor(138, 114, 24) : QColor(255, 242, 128));
            s.format.setProperty(QTextFormat::FullWidthSelection, true);
            s.cursor = QTextCursor(blk);
            s.cursor.clearSelection();
            extras.append(s);
        }
    }

    // 2. Find-all match highlights
    if (!m_findHighlightQuery.isEmpty() && m_settings.showFindStrings) {
        const bool darkBg = (m_palette.colors[ColPalette::Background].lightness() < 128);
        const QColor findBg = darkBg ? QColor(128, 96, 0) : QColor(255, 255, 0);
        const auto flags = makeFindFlags(m_findCaseSensitive, m_findWholeWord, false);
        QTextCursor cur(document());
        int safety = 0;
        while (safety++ < 2000) {
            cur = document()->find(m_findHighlightQuery, cur, flags);
            if (cur.isNull()) break;
            QTextEdit::ExtraSelection s;
            s.cursor = cur;
            s.format.setBackground(findBg);
            extras.append(s);
        }
    }

    // 3. Matching brackets highlight (exact GMS 1.4 clAqua #00FFFF bright cyan)
    if (m_settings.showMatchingBrackets) {
        const int pos = textCursor().position();
        int bPos = pos;
        int match = findMatchingBracket(bPos);
        if (match < 0 && pos > 0) {
            bPos = pos - 1;
            match = findMatchingBracket(bPos);
        }
        if (match >= 0) {
            auto addBr = [&](int idx) {
                QTextEdit::ExtraSelection s;
                QTextCursor c = textCursor();
                c.setPosition(idx);
                c.setPosition(idx + 1, QTextCursor::KeepAnchor);
                s.cursor = c;
                s.format.setBackground(QColor(0, 255, 255));
                extras.append(s);
            };
            addBr(bPos);
            addBr(match);
        }
    }

    setExtraSelections(extras);
    if (m_gutter) m_gutter->update();
    updateActiveIndentScope();
}

void CodeEditorWidget::updateCalltip() {
    if (m_language != CodeLanguage::Gml || !m_settings.showFunctionArgHelp) {
        emit calltipChanged(QString(), -1);
        return;
    }

    const QTextCursor tc = textCursor();
    const QString lineText = tc.block().text();
    const int col = qBound(0, tc.positionInBlock(), lineText.size());

    // Scan backwards from cursor to find enclosing '(' and argument index
    int depth = 0;
    int argIdx = 0;
    int openParen = -1;
    for (int i = col - 1; i >= 0; --i) {
        const QChar c = lineText[i];
        if (c == QLatin1Char(')')) {
            ++depth;
        } else if (c == QLatin1Char('(')) {
            if (depth == 0) {
                openParen = i;
                break;
            }
            --depth;
        } else if (c == QLatin1Char(',') && depth == 0) {
            ++argIdx;
        }
    }

    if (openParen > 0) {
        int end = openParen - 1;
        while (end >= 0 && lineText[end].isSpace()) --end;
        int start = end;
        while (start >= 0 && (lineText[start].isLetterOrNumber() || lineText[start] == QLatin1Char('_'))) {
            --start;
        }
        const QString fn = lineText.mid(start + 1, end - start);
        QString sig = GmlDictionary::instance().functionSignature(m_dialect, fn);
        if (sig.isEmpty()) {
            for (const auto& item : m_baseCompletionItems) {
                if ((item.kind == CompletionKind::Script || item.kind == CompletionKind::Function) &&
                    !item.params.isEmpty() && item.name.compare(fn, Qt::CaseInsensitive) == 0) {
                    sig = item.name + item.params;
                    break;
                }
            }
        }
        if (!sig.isEmpty()) {
            emit calltipChanged(sig, argIdx);
            return;
        }
    }
    emit calltipChanged(QString(), -1);
}

QString CodeEditorWidget::wordUnderCursor() const {
    QTextCursor tc = textCursor();
    const QString line = tc.block().text();
    const int col = qBound(0, tc.positionInBlock(), line.size());
    int start = col;
    while (start > 0 && (line[start - 1].isLetterOrNumber() || line[start - 1] == QLatin1Char('_'))) {
        --start;
    }
    return line.mid(start, col - start);
}

void CodeEditorWidget::insertCompletion(const QString& completion) {
    QTextCursor tc = textCursor();
    const QString prefix = wordUnderCursor();
    tc.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, prefix.size());
    tc.insertText(completion);
    setTextCursor(tc);
}

void CodeEditorWidget::showSnippetsPopup() {
    if (isReadOnly()) return;
    if (m_completionPopup && m_completionPopup->isVisible()) {
        m_completionPopup->hide();
    }
    GmlDictionary::instance().ensureLoaded();
    const auto& snips = GmlDictionary::instance().snippets();
    if (snips.isEmpty()) {
        return;
    }

    class SnippetMenu : public QMenu {
    public:
        explicit SnippetMenu(QWidget* parent) : QMenu(parent) {}
        QHash<QChar, QAction*> hotkeys;

    protected:
        void keyPressEvent(QKeyEvent* ev) override {
            const Qt::KeyboardModifiers mods = ev->modifiers() & ~Qt::KeypadModifier;
            if (ev->key() == Qt::Key_F2 && mods == Qt::NoModifier) {
                close();
                ev->accept();
                return;
            }
            if (mods == Qt::NoModifier || mods == Qt::ShiftModifier) {
                QChar keyCh;
                if (ev->key() >= Qt::Key_0 && ev->key() <= Qt::Key_9) {
                    keyCh = QChar(QLatin1Char('0').unicode() + (ev->key() - Qt::Key_0));
                } else if (ev->text().size() == 1 && ev->text()[0].isLetterOrNumber()) {
                    keyCh = ev->text()[0].toLower();
                }
                if (!keyCh.isNull()) {
                    if (auto it = hotkeys.constFind(keyCh); it != hotkeys.constEnd() && it.value()) {
                        QAction* act = it.value();
                        close();
                        act->trigger();
                        ev->accept();
                        return;
                    }
                }
            }
            QMenu::keyPressEvent(ev);
        }
    };

    SnippetMenu menu(this);
    for (const auto& sn : snips) {
        QString label = sn.title;
        label.replace(QLatin1Char('&'), QStringLiteral("&&"));
        const QString trimmed = sn.title.trimmed();
        QChar hotkey;
        if (!trimmed.isEmpty() && trimmed[0].isLetterOrNumber()) {
            hotkey = trimmed[0].toLower();
            if (!menu.hotkeys.contains(hotkey)) {
                const int firstIdx = label.indexOf(trimmed[0]);
                if (firstIdx >= 0) {
                    label.insert(firstIdx, QLatin1Char('&'));
                }
            }
        }
        QAction* act = menu.addAction(label);
        if (!hotkey.isNull() && !menu.hotkeys.contains(hotkey)) {
            menu.hotkeys.insert(hotkey, act);
        }
        connect(act, &QAction::triggered, this, [this, sn]() {
            QTextCursor tc = textCursor();
            const QString lineText = tc.block().text();
            const QString baseIndent = leadingWhitespace(lineText);
            QString expanded = sn.rawTemplate;
            expanded.replace(QLatin1Char('#'), QLatin1Char('\n') + baseIndent);
            const int p1 = expanded.indexOf(QLatin1Char('|'));
            const int p2 = (p1 >= 0) ? expanded.indexOf(QLatin1Char('|'), p1 + 1) : -1;
            tc.beginEditBlock();
            const int insertStart = tc.selectionStart();
            if (p1 >= 0 && p2 > p1) {
                const QString clean = expanded.left(p1) + expanded.mid(p1 + 1, p2 - p1 - 1) + expanded.mid(p2 + 1);
                tc.insertText(clean);
                tc.setPosition(insertStart + p1);
                tc.setPosition(insertStart + p2 - 1, QTextCursor::KeepAnchor);
            } else {
                tc.insertText(expanded);
            }
            tc.endEditBlock();
            setTextCursor(tc);
        });
    }
    const QRect cr = cursorRect();
    menu.exec(viewport()->mapToGlobal(cr.bottomLeft()));
}

void CodeEditorWidget::commentSelection() {
    QTextCursor tc = textCursor();
    const int startBlock = document()->findBlock(tc.selectionStart()).blockNumber();
    const int endBlock = document()->findBlock(tc.selectionEnd()).blockNumber();
    tc.beginEditBlock();
    for (int b = startBlock; b <= endBlock; ++b) {
        QTextCursor lineCur(document()->findBlockByNumber(b));
        lineCur.insertText(QStringLiteral("//"));
    }
    tc.endEditBlock();
}

void CodeEditorWidget::uncommentSelection() {
    QTextCursor tc = textCursor();
    const int startBlock = document()->findBlock(tc.selectionStart()).blockNumber();
    const int endBlock = document()->findBlock(tc.selectionEnd()).blockNumber();
    tc.beginEditBlock();
    for (int b = startBlock; b <= endBlock; ++b) {
        QTextBlock blk = document()->findBlockByNumber(b);
        const QString t = blk.text();
        int idx = 0;
        while (idx < t.size() && t[idx].isSpace()) ++idx;
        if (t.mid(idx, 2) == QStringLiteral("//")) {
            QTextCursor lineCur(blk);
            lineCur.setPosition(blk.position() + idx);
            lineCur.setPosition(blk.position() + idx + 2, QTextCursor::KeepAnchor);
            lineCur.removeSelectedText();
        }
    }
    tc.endEditBlock();
}

void CodeEditorWidget::toggleCommentSelection() {
    QTextCursor tc = textCursor();
    const int startBlock = document()->findBlock(tc.selectionStart()).blockNumber();
    int endBlock = document()->findBlock(tc.selectionEnd()).blockNumber();
    if (tc.hasSelection() && endBlock > startBlock &&
        tc.selectionEnd() == document()->findBlockByNumber(endBlock).position()) {
        --endBlock;
    }

    bool allCommented = true;
    bool hasNonEmpty = false;
    for (int b = startBlock; b <= endBlock; ++b) {
        const QString trimmed = document()->findBlockByNumber(b).text().trimmed();
        if (trimmed.isEmpty()) continue;
        hasNonEmpty = true;
        if (!trimmed.startsWith(QStringLiteral("//"))) {
            allCommented = false;
            break;
        }
    }

    if (hasNonEmpty && allCommented) {
        uncommentSelection();
    } else {
        commentSelection();
    }
}

void CodeEditorWidget::insertLineBelow() {
    if (isReadOnly()) return;
    if (m_completionPopup && m_completionPopup->isVisible()) {
        m_completionPopup->hide();
    }

    QTextCursor tc = textCursor();
    const QTextBlock blk = tc.block();
    const QString line = blk.text();
    const QString lineIndent = leadingWhitespace(line);
    const bool isShader = (m_language != CodeLanguage::Gml);
    const bool allowSingleQuotes = !isShader;

    QString nextIndent;
    if (m_settings.autoIndent) {
        nextIndent = lineIndent;
        const int lineEndPos = blk.position() + line.size();
        const LexCtx ctx = lexContextAtPosition(
            document(), lineEndPos, isShader, allowSingleQuotes, m_settings.useColorCoding);
        if (ctx == LexCtx::BlockComment) {
            const QString trimmed = line.trimmed();
            if (trimmed.startsWith(QStringLiteral("/*"))) {
                nextIndent = lineIndent + QStringLiteral(" * ");
            } else if (trimmed.startsWith(QLatin1Char('*')) && !trimmed.startsWith(QStringLiteral("*/"))) {
                nextIndent = lineIndent + QStringLiteral("* ");
            }
        } else if (lineOpensIndentBlock(line, isShader)) {
            nextIndent = lineIndent + indentUnit();
        }
    }

    tc.beginEditBlock();
    tc.setPosition(blk.position() + line.size());
    tc.insertText(QLatin1Char('\n') + nextIndent);
    tc.endEditBlock();
    setTextCursor(tc);
    ensureCursorVisible();
}

void CodeEditorWidget::insertLineAbove() {
    if (isReadOnly()) return;
    if (m_completionPopup && m_completionPopup->isVisible()) {
        m_completionPopup->hide();
    }

    QTextCursor tc = textCursor();
    const QTextBlock blk = tc.block();
    const QString line = blk.text();
    const bool isShader = (m_language != CodeLanguage::Gml);

    QString targetIndent;
    if (m_settings.autoIndent) {
        targetIndent = leadingWhitespace(line);
        // When inserting above a closing brace/token (e.g. `}`), match the inner block's indentation
        if (lineStartsClosingToken(line, isShader) && blk.previous().isValid()) {
            QTextBlock prev = blk.previous();
            while (prev.isValid() && isBlankLine(prev.text())) {
                prev = prev.previous();
            }
            if (prev.isValid()) {
                const QString prevText = prev.text();
                const QString prevIndent = leadingWhitespace(prevText);
                const QString candidate = lineOpensIndentBlock(prevText, isShader)
                                              ? (prevIndent + indentUnit())
                                              : prevIndent;
                if (candidate.size() > targetIndent.size()) {
                    targetIndent = candidate;
                }
            }
        }
    }

    tc.beginEditBlock();
    const int blkStart = blk.position();
    tc.setPosition(blkStart);
    tc.insertText(targetIndent + QLatin1Char('\n'));
    tc.setPosition(blkStart + targetIndent.size());
    tc.endEditBlock();
    setTextCursor(tc);
    ensureCursorVisible();
}

void CodeEditorWidget::moveLines(int delta) {
    if (isReadOnly() || (delta != -1 && delta != 1)) return;
    if (m_completionPopup && m_completionPopup->isVisible()) {
        m_completionPopup->hide();
    }

    QTextCursor tc = textCursor();
    const bool hadSelection = tc.hasSelection();
    const int startBlock = document()->findBlock(tc.selectionStart()).blockNumber();
    int endBlock = document()->findBlock(tc.selectionEnd()).blockNumber();
    if (hadSelection && endBlock > startBlock &&
        tc.selectionEnd() == document()->findBlockByNumber(endBlock).position()) {
        --endBlock;
    }

    if (delta < 0 && startBlock <= 0) return;
    if (delta > 0 && endBlock >= document()->blockCount() - 1) return;

    const int anchorBlk = document()->findBlock(tc.anchor()).blockNumber();
    const int anchorCol = tc.anchor() - document()->findBlockByNumber(anchorBlk).position();
    const int posBlk = document()->findBlock(tc.position()).blockNumber();
    const int posCol = tc.position() - document()->findBlockByNumber(posBlk).position();

    QStringList movedLines;
    movedLines.reserve(endBlock - startBlock + 1);
    for (int b = startBlock; b <= endBlock; ++b) {
        movedLines.append(document()->findBlockByNumber(b).text());
    }
    const QString movedJoined = movedLines.join(QLatin1Char('\n'));

    tc.beginEditBlock();
    if (delta < 0) {
        const QTextBlock aboveBlk = document()->findBlockByNumber(startBlock - 1);
        const QTextBlock lastMovedBlk = document()->findBlockByNumber(endBlock);
        const QString aboveText = aboveBlk.text();
        const int replaceStart = aboveBlk.position();
        const int replaceEnd = lastMovedBlk.position() + lastMovedBlk.text().size();
        tc.setPosition(replaceStart);
        tc.setPosition(replaceEnd, QTextCursor::KeepAnchor);
        tc.insertText(movedJoined + QLatin1Char('\n') + aboveText);
    } else {
        const QTextBlock firstMovedBlk = document()->findBlockByNumber(startBlock);
        const QTextBlock belowBlk = document()->findBlockByNumber(endBlock + 1);
        const QString belowText = belowBlk.text();
        const int replaceStart = firstMovedBlk.position();
        const int replaceEnd = belowBlk.position() + belowText.size();
        tc.setPosition(replaceStart);
        tc.setPosition(replaceEnd, QTextCursor::KeepAnchor);
        tc.insertText(belowText + QLatin1Char('\n') + movedJoined);
    }
    tc.endEditBlock();

    const QTextBlock newAnchorBlk = document()->findBlockByNumber(anchorBlk + delta);
    const QTextBlock newPosBlk = document()->findBlockByNumber(posBlk + delta);
    const int newAnchor = newAnchorBlk.position() + qMin(anchorCol, newAnchorBlk.text().size());
    const int newPos = newPosBlk.position() + qMin(posCol, newPosBlk.text().size());

    tc.setPosition(newAnchor);
    if (hadSelection) {
        tc.setPosition(newPos, QTextCursor::KeepAnchor);
    }
    setTextCursor(tc);
    ensureCursorVisible();
}

void CodeEditorWidget::deleteLines() {
    if (isReadOnly()) return;
    if (m_completionPopup && m_completionPopup->isVisible()) {
        m_completionPopup->hide();
    }

    QTextCursor tc = textCursor();
    const int keepCol = tc.positionInBlock();
    const int startBlock = document()->findBlock(tc.selectionStart()).blockNumber();
    int endBlock = document()->findBlock(tc.selectionEnd()).blockNumber();
    if (tc.hasSelection() && endBlock > startBlock &&
        tc.selectionEnd() == document()->findBlockByNumber(endBlock).position()) {
        --endBlock;
    }

    const int totalBlocks = document()->blockCount();
    tc.beginEditBlock();
    int targetBlock = startBlock;
    if (startBlock == 0 && endBlock >= totalBlocks - 1) {
        tc.select(QTextCursor::Document);
        tc.removeSelectedText();
        targetBlock = 0;
    } else if (endBlock < totalBlocks - 1) {
        const QTextBlock firstBlk = document()->findBlockByNumber(startBlock);
        const QTextBlock afterBlk = document()->findBlockByNumber(endBlock + 1);
        tc.setPosition(firstBlk.position());
        tc.setPosition(afterBlk.position(), QTextCursor::KeepAnchor);
        tc.removeSelectedText();
        targetBlock = startBlock;
    } else {
        const QTextBlock firstBlk = document()->findBlockByNumber(startBlock);
        const QTextBlock lastBlk = document()->findBlockByNumber(endBlock);
        tc.setPosition(qMax(0, firstBlk.position() - 1));
        tc.setPosition(lastBlk.position() + lastBlk.text().size(), QTextCursor::KeepAnchor);
        tc.removeSelectedText();
        targetBlock = qMax(0, startBlock - 1);
    }
    tc.endEditBlock();

    const QTextBlock dstBlk = document()->findBlockByNumber(qBound(0, targetBlock, qMax(0, document()->blockCount() - 1)));
    if (dstBlk.isValid()) {
        tc.setPosition(dstBlk.position() + qMin(keepCol, dstBlk.text().size()));
        setTextCursor(tc);
        ensureCursorVisible();
    }
}

void CodeEditorWidget::performUndo() {
    if (isReadOnly() || !document() || !document()->isUndoAvailable()) return;
    if (m_completionPopup && m_completionPopup->isVisible()) {
        m_completionPopup->hide();
    }
    QPlainTextEdit::undo();
}

void CodeEditorWidget::performRedo() {
    if (isReadOnly() || !document() || !document()->isRedoAvailable()) return;
    if (m_completionPopup && m_completionPopup->isVisible()) {
        m_completionPopup->hide();
    }
    QPlainTextEdit::redo();
}

QString CodeEditorWidget::indentUnit() const {
    if (m_settings.smartTabs) {
        return QString(qMax(1, m_settings.indentAmount), QLatin1Char(' '));
    }
    return QStringLiteral("\t");
}

bool CodeEditorWidget::findMatchingOpenIndent(int beforeDocPos, QChar openCh, QChar closeCh, QString& outIndent) const {
    const QString text = toPlainText();
    const int limit = qBound(0, beforeDocPos, text.size());
    if (limit == 0) return false;

    const bool isShader = (m_language != CodeLanguage::Gml);
    const auto lexMap = buildLexMap(text.left(limit), isShader, !isShader);

    int depth = 0;
    for (int i = limit - 1; i >= 0; --i) {
        if (lexMap[static_cast<size_t>(i)] != LexCtx::Code) continue;
        if (text[i] == closeCh) {
            ++depth;
        } else if (text[i] == openCh) {
            if (depth == 0) {
                const QTextBlock openBlk = document()->findBlock(i);
                outIndent = leadingWhitespace(openBlk.text());
                return true;
            }
            --depth;
        }
    }
    return false;
}

bool CodeEditorWidget::handleSmartHome(QKeyEvent* event) {
    if (event->key() != Qt::Key_Home) return false;
    const Qt::KeyboardModifiers mods = event->modifiers();
    if (mods != Qt::NoModifier && mods != Qt::ShiftModifier) return false;

    QTextCursor tc = textCursor();
    const QTextBlock blk = tc.block();
    const QString line = blk.text();
    int firstNonWs = 0;
    while (firstNonWs < line.size() && (line[firstNonWs] == QLatin1Char(' ') || line[firstNonWs] == QLatin1Char('\t'))) {
        ++firstNonWs;
    }
    const int col = tc.positionInBlock();
    const int targetCol = (col == firstNonWs || firstNonWs == line.size()) ? 0 : firstNonWs;
    const QTextCursor::MoveMode mode = (mods & Qt::ShiftModifier) ? QTextCursor::KeepAnchor : QTextCursor::MoveAnchor;
    tc.setPosition(blk.position() + targetCol, mode);
    setTextCursor(tc);
    return true;
}

bool CodeEditorWidget::handleSmartBackspace() {
    if (isReadOnly()) return false;
    QTextCursor tc = textCursor();
    if (tc.hasSelection()) return false;

    const QTextBlock blk = tc.block();
    const QString line = blk.text();
    const int col = tc.positionInBlock();
    if (col <= 0) return false;

    const QChar prevChar = line[col - 1];
    const QChar nextChar = (col < line.size()) ? line[col] : QChar();
    const bool isShader = (m_language != CodeLanguage::Gml);
    const bool allowSingleQuotes = !isShader;

    // 1. Delete empty auto-closed pair: (|), [|], {|}, "|", '|'
    const QChar expectedClose = matchingCloseFor(prevChar);
    const bool isQuotePair = (prevChar == QLatin1Char('"') || (allowSingleQuotes && prevChar == QLatin1Char('\'')));
    const bool isBracketPair = (prevChar == QLatin1Char('(') || prevChar == QLatin1Char('[') || prevChar == QLatin1Char('{'));
    if (!expectedClose.isNull() && nextChar == expectedClose && (isBracketPair || isQuotePair)) {
        const LexCtx ctxBeforeOpen = lexContextAtPosition(
            document(), blk.position() + col - 1, isShader, allowSingleQuotes, m_settings.useColorCoding);
        if (ctxBeforeOpen == LexCtx::Code) {
            tc.beginEditBlock();
            tc.setPosition(blk.position() + col - 1);
            tc.setPosition(blk.position() + col + 1, QTextCursor::KeepAnchor);
            tc.removeSelectedText();
            tc.endEditBlock();
            setTextCursor(tc);
            return true;
        }
    }

    // 2. Soft-tab unindent when backspacing inside pure leading spaces
    if (m_settings.smartTabs) {
        bool allSpacesBefore = true;
        for (int i = 0; i < col; ++i) {
            if (line[i] != QLatin1Char(' ')) {
                allSpacesBefore = false;
                break;
            }
        }
        if (allSpacesBefore) {
            const int tabW = qMax(1, m_settings.indentAmount);
            const int rem = col % tabW;
            const int delCount = (rem == 0) ? tabW : rem;
            tc.beginEditBlock();
            tc.setPosition(blk.position() + col - delCount);
            tc.setPosition(blk.position() + col, QTextCursor::KeepAnchor);
            tc.removeSelectedText();
            tc.endEditBlock();
            setTextCursor(tc);
            return true;
        }
    }

    return false;
}

bool CodeEditorWidget::handleSmartEnter() {
    if (isReadOnly() || !m_settings.autoIndent) return false;

    const bool isShader = (m_language != CodeLanguage::Gml);
    const bool allowSingleQuotes = !isShader;
    const QString unit = indentUnit();

    QTextCursor tc = textCursor();
    tc.beginEditBlock();
    if (tc.hasSelection()) {
        tc.removeSelectedText();
    }

    const QTextBlock blk = tc.block();
    const QString line = blk.text();
    const int col = tc.positionInBlock();
    const QString lineIndent = leadingWhitespace(line);
    const QString effectiveIndent = lineIndent.left(qMin(col, lineIndent.size()));
    const QString before = line.left(col);
    const QString after = line.mid(col);

    // 1. Expand empty bracket pair: {|} / (|) / [|] (allowing spaces between them)
    QString beforeTrimRight = before;
    while (!beforeTrimRight.isEmpty() &&
           (beforeTrimRight.back() == QLatin1Char(' ') || beforeTrimRight.back() == QLatin1Char('\t'))) {
        beforeTrimRight.chop(1);
    }
    int afterWs = 0;
    while (afterWs < after.size() && (after[afterWs] == QLatin1Char(' ') || after[afterWs] == QLatin1Char('\t'))) {
        ++afterWs;
    }
    const QString afterTrimLeft = after.mid(afterWs);
    if (!beforeTrimRight.isEmpty() && !afterTrimLeft.isEmpty()) {
        const QChar openCh = beforeTrimRight.back();
        const QChar closeCh = afterTrimLeft.front();
        const bool matchedPair =
            (openCh == QLatin1Char('{') && closeCh == QLatin1Char('}')) ||
            (openCh == QLatin1Char('(') && closeCh == QLatin1Char(')')) ||
            (openCh == QLatin1Char('[') && closeCh == QLatin1Char(']'));
        if (matchedPair) {
            const LexCtx ctx = lexContextAtPosition(
                document(), blk.position() + col, isShader, allowSingleQuotes, m_settings.useColorCoding);
            if (ctx == LexCtx::Code) {
                // Trim any whitespace between cursor and the closing bracket so closer aligns cleanly on line 3
                if (afterWs > 0) {
                    tc.setPosition(blk.position() + col);
                    tc.setPosition(blk.position() + col + afterWs, QTextCursor::KeepAnchor);
                    tc.removeSelectedText();
                }
                const QString innerIndent = lineIndent + unit;
                const int insertStart = tc.position();
                tc.insertText(QLatin1Char('\n') + innerIndent + QLatin1Char('\n') + lineIndent);
                tc.setPosition(insertStart + 1 + innerIndent.size());
                tc.endEditBlock();
                setTextCursor(tc);
                ensureCursorVisible();
                return true;
            }
        }
    }

    // 2. Block comment continuation (`/* ...` or ` * ...`)
    const LexCtx ctx = lexContextAtPosition(
        document(), blk.position() + col, isShader, allowSingleQuotes, m_settings.useColorCoding);
    if (ctx == LexCtx::BlockComment) {
        const QString trimmedBefore = before.trimmed();
        if (trimmedBefore.startsWith(QStringLiteral("/*"))) {
            tc.insertText(QLatin1Char('\n') + lineIndent + QStringLiteral(" * "));
            tc.endEditBlock();
            setTextCursor(tc);
            ensureCursorVisible();
            return true;
        }
        if (trimmedBefore.startsWith(QLatin1Char('*')) && !trimmedBefore.startsWith(QStringLiteral("*/"))) {
            tc.insertText(QLatin1Char('\n') + lineIndent + QStringLiteral("* "));
            tc.endEditBlock();
            setTextCursor(tc);
            ensureCursorVisible();
            return true;
        }
    }

    // 3. Context-aware indentation on Enter
    QString nextIndent = effectiveIndent;
    if (ctx == LexCtx::Code) {
        const QString codeBefore = stripTrailingLineComment(before, isShader, allowSingleQuotes).trimmed();
        bool increaseIndent = false;
        if (codeBefore.endsWith(QLatin1Char('{')) ||
            codeBefore.endsWith(QLatin1Char('(')) ||
            codeBefore.endsWith(QLatin1Char('['))) {
            increaseIndent = true;
        } else if (!isShader && endsWithKeywordWord(codeBefore, QLatin1StringView("begin"))) {
            increaseIndent = true;
        } else if (codeBefore.endsWith(QLatin1Char(':')) &&
                   isCaseOrDefaultHeader(codeBefore.left(codeBefore.size() - 1).trimmed())) {
            increaseIndent = true;
        }
        if (increaseIndent) {
            nextIndent = lineIndent + unit;
        }
    }

    // Trim leading spaces right after cursor when splitting a non-empty line (VS Code behavior)
    if (col > lineIndent.size() && afterWs > 0 && !afterTrimLeft.isEmpty()) {
        tc.setPosition(blk.position() + col);
        tc.setPosition(blk.position() + col + afterWs, QTextCursor::KeepAnchor);
        tc.removeSelectedText();
    }

    tc.insertText(QLatin1Char('\n') + nextIndent);
    tc.endEditBlock();
    setTextCursor(tc);
    ensureCursorVisible();
    return true;
}

bool CodeEditorWidget::handleSmartBracketOrQuote(QKeyEvent* event) {
    if (isReadOnly()) return false;
    const QString text = event->text();
    if (text.size() != 1) return false;

    const Qt::KeyboardModifiers mods = event->modifiers();
    if (mods & Qt::MetaModifier) return false;
    // Allow AltGr (Ctrl+Alt on Windows), reject pure Ctrl+key shortcuts
    if ((mods & Qt::ControlModifier) && !(mods & Qt::AltModifier)) return false;

    const QChar ch = text[0];
    const bool isShader = (m_language != CodeLanguage::Gml);
    const bool allowSingleQuotes = !isShader;
    const bool isOpenBracket = (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{'));
    const bool isCloseBracket = (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}'));
    const bool isQuote = (ch == QLatin1Char('"') || (allowSingleQuotes && ch == QLatin1Char('\'')));
    const bool isColon = (ch == QLatin1Char(':'));
    if (!isOpenBracket && !isCloseBracket && !isQuote && !isColon) {
        return false;
    }

    QTextCursor tc = textCursor();

    // 1. Auto-wrap selection when pressing (, [, {, ", or GML '
    if (tc.hasSelection()) {
        if (isOpenBracket || isQuote) {
            const QChar closeCh = matchingCloseFor(ch);
            const int selStart = tc.selectionStart();
            const int selEnd = tc.selectionEnd();
            tc.beginEditBlock();
            tc.setPosition(selEnd);
            tc.insertText(QString(closeCh));
            tc.setPosition(selStart);
            tc.insertText(QString(ch));
            tc.setPosition(selStart + 1);
            tc.setPosition(selEnd + 1, QTextCursor::KeepAnchor);
            tc.endEditBlock();
            setTextCursor(tc);
            if (m_completionPopup && m_completionPopup->isVisible()) m_completionPopup->hide();
            return true;
        }
        return false;
    }

    if (overwriteMode()) {
        return false;
    }

    const QTextBlock blk = tc.block();
    const QString line = blk.text();
    const int col = tc.positionInBlock();
    const QChar prevChar = (col > 0) ? line[col - 1] : QChar();
    const QChar nextChar = (col < line.size()) ? line[col] : QChar();
    const LexCtx ctx = lexContextAtPosition(
        document(), blk.position() + col, isShader, allowSingleQuotes, m_settings.useColorCoding);

    // 2. Smart outdent when finishing `case ...:` or `default:` inside a switch block
    if (isColon) {
        if (!m_settings.autoIndent || ctx != LexCtx::Code) return false;
        const QString before = line.left(col);
        const QString trimmedBefore = before.trimmed();
        if (!isCaseOrDefaultHeader(trimmedBefore)) return false;

        QString switchBraceIndent;
        if (!findMatchingOpenIndent(blk.position() + col, QLatin1Char('{'), QLatin1Char('}'), switchBraceIndent)) {
            return false;
        }
        const QString curIndent = leadingWhitespace(line);
        const QString targetIndent = switchBraceIndent + indentUnit();
        tc.beginEditBlock();
        if (curIndent != targetIndent) {
            tc.setPosition(blk.position());
            tc.setPosition(blk.position() + curIndent.size(), QTextCursor::KeepAnchor);
            tc.insertText(targetIndent);
            const int delta = targetIndent.size() - curIndent.size();
            tc.setPosition(blk.position() + col + delta);
        }
        tc.insertText(QStringLiteral(":"));
        tc.endEditBlock();
        setTextCursor(tc);
        return true;
    }

    // 3. Quotes: overtype closing quote OR auto-close opening quote
    if (isQuote) {
        const LexCtx myStrCtx = (ch == QLatin1Char('"')) ? LexCtx::DoubleString : LexCtx::SingleString;
        if (ctx == myStrCtx && nextChar == ch) {
            bool escaped = false;
            if (isShader) {
                int bs = 0;
                for (int k = col - 1; k >= 0 && line[k] == QLatin1Char('\\'); --k) ++bs;
                escaped = (bs % 2 == 1);
            }
            if (!escaped) {
                tc.movePosition(QTextCursor::Right);
                setTextCursor(tc);
                if (m_completionPopup && m_completionPopup->isVisible()) m_completionPopup->hide();
                return true;
            }
        }
        if (ctx == LexCtx::Code && !isIdentWordChar(prevChar) && prevChar != ch &&
            nextChar != ch && canAutoCloseBefore(nextChar)) {
            tc.beginEditBlock();
            tc.insertText(QString(ch) + QString(ch));
            tc.movePosition(QTextCursor::Left);
            tc.endEditBlock();
            setTextCursor(tc);
            if (m_completionPopup && m_completionPopup->isVisible()) m_completionPopup->hide();
            return true;
        }
        return false;
    }

    if (ctx != LexCtx::Code) {
        return false;
    }

    // 4. Auto-close opening brackets (, [, {
    if (isOpenBracket) {
        if (!canAutoCloseBefore(nextChar)) return false;
        const QChar closeCh = matchingCloseFor(ch);
        tc.beginEditBlock();
        tc.insertText(QString(ch) + QString(closeCh));
        tc.movePosition(QTextCursor::Left);
        tc.endEditBlock();
        setTextCursor(tc);
        if (m_completionPopup && m_completionPopup->isVisible()) m_completionPopup->hide();
        return true;
    }

    // 5. Closing brackets ), ], }: overtype if already ahead, or smart outdent on whitespace-only line
    if (isCloseBracket) {
        if (nextChar == ch) {
            tc.movePosition(QTextCursor::Right);
            setTextCursor(tc);
            if (m_completionPopup && m_completionPopup->isVisible()) m_completionPopup->hide();
            return true;
        }
        if (m_settings.autoIndent && line.left(col).trimmed().isEmpty() && col > 0) {
            const QChar openCh = matchingOpenFor(ch);
            QString targetIndent;
            if (!findMatchingOpenIndent(blk.position() + col, openCh, ch, targetIndent)) {
                // Fallback: outdent by one indent level
                const QString curIndent = line.left(col);
                const QString unit = indentUnit();
                if (curIndent.endsWith(unit)) {
                    targetIndent = curIndent.left(curIndent.size() - unit.size());
                } else {
                    int rm = 0;
                    const int maxRm = qMax(1, m_settings.indentAmount);
                    while (rm < maxRm && rm < curIndent.size() && curIndent[curIndent.size() - 1 - rm] == QLatin1Char(' ')) ++rm;
                    if (rm == 0 && !curIndent.isEmpty() && curIndent.back() == QLatin1Char('\t')) rm = 1;
                    targetIndent = curIndent.left(curIndent.size() - rm);
                }
            }
            tc.beginEditBlock();
            tc.setPosition(blk.position());
            tc.setPosition(blk.position() + col, QTextCursor::KeepAnchor);
            tc.insertText(targetIndent + ch);
            tc.endEditBlock();
            setTextCursor(tc);
            if (m_completionPopup && m_completionPopup->isVisible()) m_completionPopup->hide();
            return true;
        }
    }

    return false;
}

void CodeEditorWidget::focusOutEvent(QFocusEvent* event) {
    if (m_completionPopup && m_completionPopup->isVisible() &&
        !m_completionPopup->isAncestorOf(QApplication::focusWidget())) {
        m_completionPopup->hide();
    }
    QPlainTextEdit::focusOutEvent(event);
}

void CodeEditorWidget::hideEvent(QHideEvent* event) {
    if (m_completionPopup && m_completionPopup->isVisible()) {
        m_completionPopup->hide();
    }
    QPlainTextEdit::hideEvent(event);
}

QString CodeEditorWidget::identifierAtViewportPos(const QPoint& pos) const {
    const QTextCursor tc = cursorForPosition(pos);
    const QTextBlock blk = tc.block();
    if (!blk.isValid() || !blk.isVisible()) {
        return {};
    }

    const QRectF blkRect = blockBoundingGeometry(blk).translated(contentOffset());
    if (pos.y() < blkRect.top() || pos.y() > blkRect.bottom()) {
        return {};
    }

    const QString line = blk.text();
    if (line.isEmpty()) {
        return {};
    }

    const int col = qBound(0, tc.positionInBlock(), line.size());
    int hitIdx = -1;
    if (col < line.size() && isIdentWordChar(line[col])) {
        hitIdx = col;
    } else if (col > 0 && isIdentWordChar(line[col - 1])) {
        hitIdx = col - 1;
    }
    if (hitIdx < 0) {
        return {};
    }

    int start = hitIdx;
    while (start > 0 && isIdentWordChar(line[start - 1])) {
        --start;
    }
    int end = hitIdx + 1;
    while (end < line.size() && isIdentWordChar(line[end])) {
        ++end;
    }

    // Valid GML resource identifiers start with a letter or underscore
    if (line[start].isDigit()) {
        return {};
    }

    // Verify the click actually fell within the word's visual pixel bounds (not past EOL or on adjacent punctuation)
    QTextCursor cStart(blk);
    cStart.setPosition(blk.position() + start);
    QTextCursor cEnd(blk);
    cEnd.setPosition(blk.position() + end);
    const QRect rStart = cursorRect(cStart);
    const QRect rEnd = cursorRect(cEnd);
    if (pos.x() < rStart.left() || pos.x() > rEnd.left()) {
        return {};
    }

    return line.mid(start, end - start);
}

bool CodeEditorWidget::resolveProjectResource(const QString& name,
                                              ResourceCategory& outCategory,
                                              QString& outResourceName,
                                              QString& outSubScriptName) const {
    if (!m_project || m_language != CodeLanguage::Gml || name.isEmpty()) {
        return false;
    }
    outSubScriptName.clear();

    if (m_project->scripts.findByName(name)) {
        outCategory = ResourceCategory::Scripts;
        outResourceName = name;
        outSubScriptName = name;
        return true;
    }
    if (m_project->objects.findByName(name)) {
        outCategory = ResourceCategory::Objects;
        outResourceName = name;
        return true;
    }
    if (m_project->sprites.findByName(name)) {
        outCategory = ResourceCategory::Sprites;
        outResourceName = name;
        return true;
    }
    if (m_project->sounds.findByName(name)) {
        outCategory = ResourceCategory::Sounds;
        outResourceName = name;
        return true;
    }
    if (m_project->backgrounds.findByName(name)) {
        outCategory = ResourceCategory::Backgrounds;
        outResourceName = name;
        return true;
    }
    if (m_project->paths.findByName(name)) {
        outCategory = ResourceCategory::Paths;
        outResourceName = name;
        return true;
    }
    if (m_project->shaders.findByName(name)) {
        outCategory = ResourceCategory::Shaders;
        outResourceName = name;
        return true;
    }
    if (m_project->fonts.findByName(name)) {
        outCategory = ResourceCategory::Fonts;
        outResourceName = name;
        return true;
    }
    if (m_project->timelines.findByName(name)) {
        outCategory = ResourceCategory::Timelines;
        outResourceName = name;
        return true;
    }
    if (m_project->rooms.findByName(name)) {
        outCategory = ResourceCategory::Rooms;
        outResourceName = name;
        return true;
    }

    // GMS 1.4 `#define <subScript>` sub-scripts inside multi-tab scripts
    if (m_project->dialect == ProjectDialect::GMS14) {
        for (int i = 0; i < m_project->scripts.slotCount(); ++i) {
            const auto* sc = m_project->scripts.atSlot(i);
            if (!sc || !sc->code.contains(QStringLiteral("#define")) || !sc->code.contains(name)) {
                continue;
            }
            const auto tabs = splitScriptDefineTabs(sc->name, sc->code);
            for (const auto& sec : tabs) {
                if (sec.name == name) {
                    outCategory = ResourceCategory::Scripts;
                    outResourceName = sc->name;
                    outSubScriptName = sec.name;
                    return true;
                }
            }
        }
    }

    // GM 8.x Triggers (by trigger name or constantName)
    if (m_project->triggers.findByName(name)) {
        outCategory = ResourceCategory::Triggers;
        outResourceName = name;
        return true;
    }
    for (int i = 0; i < m_project->triggers.slotCount(); ++i) {
        if (const auto* tr = m_project->triggers.atSlot(i); tr && tr->constantName == name) {
            outCategory = ResourceCategory::Triggers;
            outResourceName = tr->name;
            return true;
        }
    }

    // GMS 1.4 Extensions
    for (const auto& ext : m_project->gmsExtensions) {
        if (ext.name == name) {
            outCategory = ResourceCategory::Extensions;
            outResourceName = ext.name;
            return true;
        }
    }

    // Project-defined Macros / GM8 Constants
    for (const auto& m : m_project->macros) {
        if (m.name == name) {
            outCategory = ResourceCategory::Macros;
            outResourceName = QStringLiteral("__ALL__");
            return true;
        }
    }
    for (const auto& cfg : m_project->gmsConfigs) {
        if (cfg.name != m_project->activeConfigName) {
            continue;
        }
        for (const auto& m : cfg.configMacros) {
            if (m.name == name) {
                outCategory = ResourceCategory::Macros;
                outResourceName = cfg.name;
                return true;
            }
        }
        break;
    }

    return false;
}

void CodeEditorWidget::mousePressEvent(QMouseEvent* event) {
    if (m_completionPopup && m_completionPopup->isVisible()) {
        m_completionPopup->hide();
    }
    if (event->button() == Qt::MiddleButton) {
        const QString word = identifierAtViewportPos(event->position().toPoint());
        if (!word.isEmpty()) {
            ResourceCategory cat{};
            QString resName;
            QString subScript;
            if (resolveProjectResource(word, cat, resName, subScript)) {
                m_suppressMiddleRelease = true;
                event->accept();
                emit openResourceRequested(cat, resName, subScript);
                return;
            }
        }
    }
    QPlainTextEdit::mousePressEvent(event);
}

void CodeEditorWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::MiddleButton && m_suppressMiddleRelease) {
        m_suppressMiddleRelease = false;
        event->accept();
        return;
    }
    QPlainTextEdit::mouseReleaseEvent(event);
}

void CodeEditorWidget::wheelEvent(QWheelEvent* event) {
    if (m_completionPopup && m_completionPopup->isVisible()) {
        m_completionPopup->hide();
    }
    QPlainTextEdit::wheelEvent(event);
}

void CodeEditorWidget::keyPressEvent(QKeyEvent* event) {
    const Qt::KeyboardModifiers mods = event->modifiers() & ~Qt::KeypadModifier;

    if (m_completionPopup && m_completionPopup->isVisible() && mods == Qt::NoModifier) {
        switch (event->key()) {
        case Qt::Key_Down:
            m_completionPopup->moveSelection(1);
            return;
        case Qt::Key_Up:
            m_completionPopup->moveSelection(-1);
            return;
        case Qt::Key_PageDown:
            m_completionPopup->moveSelection(6);
            return;
        case Qt::Key_PageUp:
            m_completionPopup->moveSelection(-6);
            return;
        case Qt::Key_Enter:
        case Qt::Key_Return:
        case Qt::Key_Tab: {
            const QString picked = m_completionPopup->currentCompletionName();
            m_completionPopup->hide();
            if (!picked.isEmpty()) {
                insertCompletion(picked);
            }
            return;
        }
        case Qt::Key_Escape:
            m_completionPopup->hide();
            return;
        default:
            break;
        }
    }

    if (event->key() == Qt::Key_Insert && mods == Qt::NoModifier) {
        setOverwriteMode(!overwriteMode());
        emit overwriteModeChanged(overwriteMode());
        return;
    }

    if (event->key() == Qt::Key_F2 && m_settings.showSnippetsWithF2 && m_language == CodeLanguage::Gml) {
        showSnippetsPopup();
        return;
    }

    if (event->matches(QKeySequence::Find)) {
        emit findShortcutRequested();
        return;
    }

    if (mods == Qt::ControlModifier && event->key() == Qt::Key_Space) {
        showCompletionPopup(true);
        return;
    }

    if (mods == Qt::ControlModifier && event->key() == Qt::Key_Slash && !isReadOnly()) {
        toggleCommentSelection();
        return;
    }

    // VS Code line operations: Ctrl+Enter (insert line below), Ctrl+Shift+Enter (insert line above), Alt+Up/Down (move lines)
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && !isReadOnly()) {
        if (mods == Qt::ControlModifier) {
            insertLineBelow();
            return;
        }
        if (mods == (Qt::ControlModifier | Qt::ShiftModifier)) {
            insertLineAbove();
            return;
        }
    }
    if (mods == Qt::AltModifier && !isReadOnly()) {
        if (event->key() == Qt::Key_Up) {
            moveLines(-1);
            return;
        }
        if (event->key() == Qt::Key_Down) {
            moveLines(1);
            return;
        }
    }
    if (!isReadOnly() &&
        ((event->key() == Qt::Key_Delete && mods == Qt::ShiftModifier) ||
         (event->key() == Qt::Key_K && mods == (Qt::ControlModifier | Qt::ShiftModifier)))) {
        deleteLines();
        return;
    }

    if (handleSmartHome(event)) {
        return;
    }

    // Smart Tab -> spaces (aligned to tab stop when no selection, block indent when selected)
    if (event->key() == Qt::Key_Tab && m_settings.smartTabs && !isReadOnly()) {
        QTextCursor tc = textCursor();
        const int tabW = qMax(1, m_settings.indentAmount);
        if (tc.hasSelection()) {
            const int sb = document()->findBlock(tc.selectionStart()).blockNumber();
            int eb = document()->findBlock(tc.selectionEnd()).blockNumber();
            if (eb > sb && tc.selectionEnd() == document()->findBlockByNumber(eb).position()) {
                --eb;
            }
            tc.beginEditBlock();
            for (int b = sb; b <= eb; ++b) {
                QTextCursor lc(document()->findBlockByNumber(b));
                lc.insertText(QString(tabW, QLatin1Char(' ')));
            }
            tc.endEditBlock();
        } else {
            const int col = tc.positionInBlock();
            const int spaces = tabW - (col % tabW);
            insertPlainText(QString(spaces, QLatin1Char(' ')));
        }
        return;
    }

    if (event->key() == Qt::Key_Backtab && !isReadOnly()) {
        QTextCursor tc = textCursor();
        const int sb = document()->findBlock(tc.selectionStart()).blockNumber();
        int eb = document()->findBlock(tc.selectionEnd()).blockNumber();
        if (tc.hasSelection() && eb > sb && tc.selectionEnd() == document()->findBlockByNumber(eb).position()) {
            --eb;
        }
        tc.beginEditBlock();
        for (int b = sb; b <= eb; ++b) {
            QTextBlock blk = document()->findBlockByNumber(b);
            const QString t = blk.text();
            int rm = 0;
            while (rm < m_settings.indentAmount && rm < t.size() && t[rm] == QLatin1Char(' ')) ++rm;
            if (rm == 0 && !t.isEmpty() && t[0] == QLatin1Char('\t')) rm = 1;
            if (rm > 0) {
                QTextCursor lc(blk);
                lc.setPosition(blk.position() + rm, QTextCursor::KeepAnchor);
                lc.removeSelectedText();
            }
        }
        tc.endEditBlock();
        return;
    }

    // VS Code smart Enter (bracket pair expansion {|} / (|) / [|], auto-indent, block comment continuation)
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        if (handleSmartEnter()) {
            return;
        }
    }

    // VS Code smart Backspace (empty pair deletion + soft-tab unindent)
    if (event->key() == Qt::Key_Backspace && event->modifiers() == Qt::NoModifier) {
        if (handleSmartBackspace()) {
            if (m_completionPopup && m_completionPopup->isVisible()) {
                showCompletionPopup(false);
            }
            return;
        }
    }

    // VS Code smart auto-closing brackets/quotes, selection surround, overtype skip, auto-outdent on } / ] / ) / case:
    if (handleSmartBracketOrQuote(event)) {
        return;
    }

    QPlainTextEdit::keyPressEvent(event);

    // Live autocomplete trigger after typing identifier characters, '.' (for enum members), or Backspace while popup is open
    if (!m_autoCompleteEnabled || !m_completionPopup) {
        return;
    }
    const bool wasVisible = m_completionPopup->isVisible();
    const bool isBackspace = (event->key() == Qt::Key_Backspace);
    const bool isDot = (m_language == CodeLanguage::Gml && event->text() == QStringLiteral("."));
    const bool isIdentChar = !event->text().isEmpty() &&
                             (event->text().back().isLetterOrNumber() || event->text().back() == QLatin1Char('_'));
    if (!isIdentChar && !isDot && !(isBackspace && wasVisible)) {
        if (wasVisible) m_completionPopup->hide();
        return;
    }
    showCompletionPopup(false);
}

QTextDocument::FindFlags CodeEditorWidget::makeFindFlags(bool caseSensitive, bool wholeWord, bool backward) const {
    QTextDocument::FindFlags flags;
    if (caseSensitive) flags |= QTextDocument::FindCaseSensitively;
    if (wholeWord) flags |= QTextDocument::FindWholeWords;
    if (backward) flags |= QTextDocument::FindBackward;
    return flags;
}

bool CodeEditorWidget::findOccurrence(const QString& query, bool caseSensitive, bool wholeWord, int mode) {
    if (query.isEmpty()) return false;
    setSearchHighlight(query, caseSensitive, wholeWord);

    QTextCursor start = textCursor();
    bool backward = false;
    if (mode == 1) { // Previous
        backward = true;
    } else if (mode == 2) { // First
        start.movePosition(QTextCursor::Start);
    } else if (mode == 3) { // Last
        start.movePosition(QTextCursor::End);
        backward = true;
    }

    QTextCursor found = document()->find(query, start, makeFindFlags(caseSensitive, wholeWord, backward));
    if (found.isNull() && (mode == 0 || mode == 1)) {
        // Wrap around
        start.movePosition(backward ? QTextCursor::End : QTextCursor::Start);
        found = document()->find(query, start, makeFindFlags(caseSensitive, wholeWord, backward));
    }
    if (!found.isNull()) {
        setTextCursor(found);
        ensureCursorVisible();
        return true;
    }
    return false;
}

bool CodeEditorWidget::replaceOccurrence(const QString& query,
                                         const QString& replacement,
                                         bool caseSensitive,
                                         bool wholeWord,
                                         int mode) {
    if (query.isEmpty() || isReadOnly()) return false;
    setSearchHighlight(query, caseSensitive, wholeWord);

    QTextCursor tc = textCursor();
    const Qt::CaseSensitivity cs = caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
    auto selectionMatchesQuery = [&]() -> bool {
        if (!tc.hasSelection()) return false;
        if (QString::compare(tc.selectedText(), query, cs) != 0) return false;
        if (!wholeWord) return true;
        QTextCursor probe(document());
        probe.setPosition(tc.selectionStart());
        const QTextCursor check = document()->find(query, probe, makeFindFlags(caseSensitive, true, false));
        return !check.isNull() &&
               check.selectionStart() == tc.selectionStart() &&
               check.selectionEnd() == tc.selectionEnd();
    };

    if ((mode == 0 || mode == 1) && selectionMatchesQuery()) {
        const int replaceStart = tc.selectionStart();
        tc.insertText(replacement);
        if (mode == 1) {
            // Search strictly before the newly inserted replacement so backward search never re-matches inside it
            tc.setPosition(replaceStart);
        }
        setTextCursor(tc);
        ensureCursorVisible();
        findOccurrence(query, caseSensitive, wholeWord, mode);
        updateExtraSelections();
        return true;
    }

    if (findOccurrence(query, caseSensitive, wholeWord, mode)) {
        QTextCursor found = textCursor();
        found.insertText(replacement);
        setTextCursor(found);
        ensureCursorVisible();
        updateExtraSelections();
        return true;
    }
    return false;
}

int CodeEditorWidget::replaceAllOccurrences(const QString& query,
                                            const QString& replacement,
                                            bool caseSensitive,
                                            bool wholeWord) {
    if (query.isEmpty() || isReadOnly()) return 0;
    setSearchHighlight(query, caseSensitive, wholeWord);

    const auto flags = makeFindFlags(caseSensitive, wholeWord, false);
    QTextCursor found = document()->find(query, QTextCursor(document()), flags);
    if (found.isNull()) {
        return 0;
    }

    // Keep a dedicated valid cursor for beginEditBlock/endEditBlock so the block is ALWAYS closed
    // (calling endEditBlock on a null cursor returned by find() leaves the document's edit block open,
    // suppressing layout/repaint and making replaced lines render blank!).
    QTextCursor editGuard(document());
    editGuard.beginEditBlock();
    int count = 0;
    while (!found.isNull()) {
        found.insertText(replacement);
        ++count;
        found = document()->find(query, found, flags);
    }
    editGuard.endEditBlock();
    updateExtraSelections();
    return count;
}

void CodeEditorWidget::setSearchHighlight(const QString& query, bool caseSensitive, bool wholeWord) {
    m_findHighlightQuery = query;
    m_findCaseSensitive = caseSensitive;
    m_findWholeWord = wholeWord;
    updateExtraSelections();
}

// ============================================================================
// CodeSearchPanel (1:1 GMS 185px right-side SearchPanel)
// ============================================================================
CodeSearchPanel::CodeSearchPanel(bool showAllTabsOption, const QString& allTabsLabel, QWidget* parent)
    : QWidget(parent) {
    setFixedWidth(185);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(5, 6, 5, 6);
    root->setSpacing(8);

    // --- Find GroupBox ---
    auto* findGrp = new QGroupBox(tr(" Find "), this);
    auto* findLay = new QVBoxLayout(findGrp);
    findLay->setContentsMargins(6, 10, 6, 6);
    findLay->setSpacing(5);

    m_findBox = new QComboBox(findGrp);
    m_findBox->setEditable(true);
    m_findBox->setInsertPolicy(QComboBox::NoInsert);
    m_findBox->setFixedHeight(21);
    findLay->addWidget(m_findBox);

    m_caseCheck = new QCheckBox(tr("Case sensitive"), findGrp);
    m_wholeCheck = new QCheckBox(tr("Whole word only"), findGrp);
    findLay->addWidget(m_caseCheck);
    findLay->addWidget(m_wholeCheck);

    if (showAllTabsOption) {
        m_findAllTabsCheck = new QCheckBox(
            allTabsLabel.isEmpty() ? tr("Search in all tabs") : allTabsLabel, findGrp);
        findLay->addWidget(m_findAllTabsCheck);
    }

    auto& skin = SkinManager::instance();
    auto* row1 = new QHBoxLayout();
    row1->setSpacing(4);
    auto* btnPrev = new QPushButton(skin.dfmGlyph(QStringLiteral("TCodeForm_CodeForm_TPanel_SearchPanel_TGroupBox_GroupBox1_TBitBtn_FindPreviousBtn_Glyph_Data.png")), tr("Previous"), findGrp);
    auto* btnNext = new QPushButton(skin.dfmGlyph(QStringLiteral("TCodeForm_CodeForm_TPanel_SearchPanel_TGroupBox_GroupBox1_TBitBtn_FindNextBtn_Glyph_Data.png")),     tr("Next"),     findGrp);
    btnPrev->setFixedHeight(24);
    btnNext->setFixedHeight(24);
    row1->addWidget(btnPrev);
    row1->addWidget(btnNext);
    findLay->addLayout(row1);

    auto* row2 = new QHBoxLayout();
    row2->setSpacing(4);
    auto* btnFirst = new QPushButton(skin.dfmGlyph(QStringLiteral("TCodeForm_CodeForm_TPanel_SearchPanel_TGroupBox_GroupBox1_TBitBtn_FindFirstBtn_Glyph_Data.png")), tr("First"), findGrp);
    auto* btnLast  = new QPushButton(skin.dfmGlyph(QStringLiteral("TCodeForm_CodeForm_TPanel_SearchPanel_TGroupBox_GroupBox1_TBitBtn_FindLastBtn_Glyph_Data.png")),  tr("Last"),  findGrp);
    btnFirst->setFixedHeight(24);
    btnLast->setFixedHeight(24);
    row2->addWidget(btnFirst);
    row2->addWidget(btnLast);
    findLay->addLayout(row2);

    root->addWidget(findGrp);

    // --- Replace GroupBox ---
    auto* repGrp = new QGroupBox(tr(" Replace "), this);
    auto* repLay = new QVBoxLayout(repGrp);
    repLay->setContentsMargins(6, 10, 6, 6);
    repLay->setSpacing(5);

    m_replaceBox = new QComboBox(repGrp);
    m_replaceBox->setEditable(true);
    m_replaceBox->setInsertPolicy(QComboBox::NoInsert);
    m_replaceBox->setFixedHeight(21);
    repLay->addWidget(m_replaceBox);

    auto* rrow1 = new QHBoxLayout();
    rrow1->setSpacing(4);
    auto* btnRepPrev = new QPushButton(skin.dfmGlyph(QStringLiteral("TCodeForm_CodeForm_TPanel_SearchPanel_TGroupBox_GroupBox2_TBitBtn_ReplacePreviousBtn_Glyph_Data.png")), tr("Previous"), repGrp);
    auto* btnRepNext = new QPushButton(skin.dfmGlyph(QStringLiteral("TCodeForm_CodeForm_TPanel_SearchPanel_TGroupBox_GroupBox2_TBitBtn_ReplaceNextBtn_Glyph_Data.png")),     tr("Next"),     repGrp);
    btnRepPrev->setFixedHeight(24);
    btnRepNext->setFixedHeight(24);
    rrow1->addWidget(btnRepPrev);
    rrow1->addWidget(btnRepNext);
    repLay->addLayout(rrow1);

    auto* rrow2 = new QHBoxLayout();
    rrow2->setSpacing(4);
    auto* btnRepFirst = new QPushButton(skin.dfmGlyph(QStringLiteral("TCodeForm_CodeForm_TPanel_SearchPanel_TGroupBox_GroupBox2_TBitBtn_ReplaceFirstBtn_Glyph_Data.png")), tr("First"), repGrp);
    auto* btnRepLast  = new QPushButton(skin.dfmGlyph(QStringLiteral("TCodeForm_CodeForm_TPanel_SearchPanel_TGroupBox_GroupBox2_TBitBtn_ReplaceLastBtn_Glyph_Data.png")),  tr("Last"),  repGrp);
    btnRepFirst->setFixedHeight(24);
    btnRepLast->setFixedHeight(24);
    rrow2->addWidget(btnRepFirst);
    rrow2->addWidget(btnRepLast);
    repLay->addLayout(rrow2);

    auto* btnRepAll = new QPushButton(skin.dfmGlyph(QStringLiteral("TCodeForm_CodeForm_TPanel_SearchPanel_TGroupBox_GroupBox2_TBitBtn_ReplaceAllBtn_Glyph_Data.png")), tr("Replace All"), repGrp);
    btnRepAll->setFixedHeight(24);
    repLay->addWidget(btnRepAll);

    if (showAllTabsOption) {
        const QString repLabel = allTabsLabel.contains(QStringLiteral("both"), Qt::CaseInsensitive)
                                     ? tr("Replace in both tabs")
                                     : tr("Replace in all tabs");
        m_replaceAllTabsCheck = new QCheckBox(repLabel, repGrp);
        repLay->addWidget(m_replaceAllTabsCheck);
    }

    root->addWidget(repGrp);
    root->addStretch(1);

    auto emitPat = [this]() {
        emit searchPatternChanged(findText(), caseSensitive(), wholeWord());
    };
    connect(m_findBox, &QComboBox::currentTextChanged, this, emitPat);
    connect(m_caseCheck, &QCheckBox::toggled, this, emitPat);
    connect(m_wholeCheck, &QCheckBox::toggled, this, emitPat);

    auto fireFind = [this](int mode) {
        recordComboHistory(m_findBox);
        emit findRequested(mode);
    };
    connect(btnNext, &QPushButton::clicked, this, [fireFind]() { fireFind(0); });
    connect(btnPrev, &QPushButton::clicked, this, [fireFind]() { fireFind(1); });
    connect(btnFirst, &QPushButton::clicked, this, [fireFind]() { fireFind(2); });
    connect(btnLast, &QPushButton::clicked, this, [fireFind]() { fireFind(3); });

    auto fireRep = [this](int mode) {
        recordComboHistory(m_findBox);
        recordComboHistory(m_replaceBox);
        emit replaceRequested(mode);
    };
    connect(btnRepNext, &QPushButton::clicked, this, [fireRep]() { fireRep(0); });
    connect(btnRepPrev, &QPushButton::clicked, this, [fireRep]() { fireRep(1); });
    connect(btnRepFirst, &QPushButton::clicked, this, [fireRep]() { fireRep(2); });
    connect(btnRepLast, &QPushButton::clicked, this, [fireRep]() { fireRep(3); });
    connect(btnRepAll, &QPushButton::clicked, this, [this]() {
        recordComboHistory(m_findBox);
        recordComboHistory(m_replaceBox);
        emit replaceAllRequested();
    });
    if (auto* le = m_findBox->lineEdit()) {
        connect(le, &QLineEdit::returnPressed, this, [fireFind]() { fireFind(0); });
    }
    if (auto* le = m_replaceBox->lineEdit()) {
        connect(le, &QLineEdit::returnPressed, this, [fireRep]() { fireRep(0); });
    }
}

void CodeSearchPanel::recordComboHistory(QComboBox* cb) {
    const QString t = cb->currentText();
    if (!t.isEmpty() && cb->findText(t) < 0) {
        cb->insertItem(0, t);
        cb->setCurrentIndex(0);
    }
}

void CodeSearchPanel::focusFindBox(const QString& initialText) {
    if (!initialText.isEmpty()) {
        m_findBox->setCurrentText(initialText);
    }
    m_findBox->setFocus();
    if (auto* le = m_findBox->lineEdit()) {
        le->selectAll();
    }
}

QString CodeSearchPanel::findText() const { return m_findBox->currentText(); }
QString CodeSearchPanel::replaceText() const { return m_replaceBox->currentText(); }
bool CodeSearchPanel::caseSensitive() const { return m_caseCheck->isChecked(); }
bool CodeSearchPanel::wholeWord() const { return m_wholeCheck->isChecked(); }
bool CodeSearchPanel::searchInAllTabs() const { return m_findAllTabsCheck && m_findAllTabsCheck->isChecked(); }
bool CodeSearchPanel::replaceInAllTabs() const { return m_replaceAllTabsCheck && m_replaceAllTabsCheck->isChecked(); }

// ============================================================================
// CodeEditorTabBar (Exact 1:1 GMS 1.4 code editor tab strip)
// ============================================================================
CodeEditorTabBar::CodeEditorTabBar(QWidget* parent) : QWidget(parent) {
    setFixedHeight(22);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void CodeEditorTabBar::setClosableTabs(bool closable) {
    m_closableTabs = closable;
    update();
}

void CodeEditorTabBar::setShowAddTab(bool showAdd) {
    m_showAddTab = showAdd;
    update();
}

QString CodeEditorTabBar::tabText(int index) const {
    return (index >= 0 && index < m_tabs.size()) ? m_tabs[index] : QString();
}

int CodeEditorTabBar::addTab(const QString& text) {
    m_tabs.append(text);
    const int idx = m_tabs.size() - 1;
    if (m_currentIndex < 0) {
        m_currentIndex = 0;
    }
    update();
    return idx;
}

void CodeEditorTabBar::setTabText(int index, const QString& text) {
    if (index < 0 || index >= m_tabs.size()) return;
    if (m_tabs[index] == text) return;
    m_tabs[index] = text;
    update();
}

void CodeEditorTabBar::removeTab(int index) {
    if (index < 0 || index >= m_tabs.size()) return;
    m_tabs.removeAt(index);
    if (m_tabs.isEmpty()) {
        m_currentIndex = -1;
    } else if (m_currentIndex >= m_tabs.size()) {
        m_currentIndex = m_tabs.size() - 1;
    } else if (index < m_currentIndex) {
        --m_currentIndex;
    }
    m_scrollX = qBound(0, m_scrollX, qMax(0, totalContentWidth() - width()));
    update();
}

void CodeEditorTabBar::setCurrentIndex(int index) {
    if (index < 0 || index >= m_tabs.size()) return;
    const bool changed = (m_currentIndex != index);
    m_currentIndex = index;
    ensureTabVisible(index);
    update();
    if (changed) {
        emit currentChanged(m_currentIndex);
    }
}

void CodeEditorTabBar::clearTabs() {
    m_tabs.clear();
    m_currentIndex = -1;
    m_scrollX = 0;
    update();
}

void CodeEditorTabBar::recomputeLayout() const {
    m_layout.resize(m_tabs.size());
    const QFontMetrics fm(SkinManager::uiFont());
    int x = 2 - m_scrollX;
    const int tabY = 2;
    const int tabH = height() - 3; // Leaves 1px crisp bottom divider line below tabs

    for (int i = 0; i < m_tabs.size(); ++i) {
        const int textW = fm.horizontalAdvance(m_tabs[i]);
        const int extraW = m_closableTabs ? 28 : 16;
        const int tabW = qMax(m_closableTabs ? 60 : 44, textW + extraW);
        QRect r(x, tabY, tabW, tabH);
        QRect closeR;
        if (m_closableTabs) {
            closeR = QRect(r.right() - 14, r.top() + (r.height() - 10) / 2, 11, 11);
        }
        m_layout[i] = {r, closeR};
        x += tabW;
    }

    if (m_showAddTab) {
        m_addTabRect = QRect(x, tabY, 36, tabH);
    } else {
        m_addTabRect = QRect();
    }
}

int CodeEditorTabBar::totalContentWidth() const {
    recomputeLayout();
    int right = 2;
    if (!m_layout.isEmpty()) {
        right = m_layout.last().tabRect.right() + m_scrollX + 2;
    }
    if (m_showAddTab) {
        right = m_addTabRect.right() + m_scrollX + 2;
    }
    return right;
}

void CodeEditorTabBar::ensureTabVisible(int index) {
    recomputeLayout();
    if (index < 0 || index >= m_layout.size()) return;
    const QRect r = m_layout[index].tabRect;
    if (r.left() < 2) {
        m_scrollX = qMax(0, m_scrollX + (r.left() - 2));
    } else if (r.right() > width() - 2) {
        m_scrollX = qMax(0, m_scrollX + (r.right() - (width() - 2)));
    }
}

void CodeEditorTabBar::paintEvent(QPaintEvent*) {
    recomputeLayout();
    QPainter p(this);
    const bool dark = SkinManager::instance().isDarkSkin();
    const QColor stripBg = dark ? SkinManager::instance().colors().windowFace : palette().window().color();
    p.fillRect(rect(), stripBg);

    auto drawTabShell = [&](const QRect& r, bool selected) {
        QStyleOptionTab opt;
        opt.initFrom(this);
        opt.rect = r;
        opt.shape = QTabBar::RoundedNorth;
        opt.state = QStyle::State_Enabled;
        if (selected) {
            opt.state |= QStyle::State_Selected | QStyle::State_Active;
        }
        style()->drawControl(QStyle::CE_TabBarTabShape, &opt, &p, this);
    };

    const QFont tabFont = SkinManager::uiFont(false);
    p.setFont(tabFont);

    // Paint inactive tabs first, then add-tab stub, then active tab on top
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < m_tabs.size(); ++i) {
            const bool selected = (i == m_currentIndex);
            if ((pass == 0 && selected) || (pass == 1 && !selected)) {
                continue;
            }
            const QRect& r = m_layout[i].tabRect;
            if (r.right() < 0 || r.left() > width()) continue;

            drawTabShell(r, selected);

            const int rightPad = m_closableTabs ? 16 : 6;
            const QRect textR(r.left() + 8, r.top() + (selected ? 2 : 1),
                              qMax(0, r.width() - 8 - rightPad), r.height() - 2);
            if (dark) {
                p.setPen(selected ? QColor(255, 255, 255) : QColor(210, 210, 210));
            } else {
                p.setPen(QColor(0, 0, 0));
            }
            p.drawText(textR, Qt::AlignVCenter | Qt::AlignLeft, m_tabs[i]);

            if (m_closableTabs) {
                const QRect& cr = m_layout[i].closeRect;
                const bool canClose = (m_tabs.size() > 1);
                const bool hovered = (canClose && m_hoverCloseTab == i);
                QColor xColor;
                if (hovered) {
                    xColor = dark ? QColor(255, 255, 255) : QColor(200, 30, 30);
                } else if (canClose) {
                    xColor = dark ? QColor(120, 120, 120) : QColor(110, 110, 110);
                } else {
                    xColor = dark ? QColor(74, 74, 74) : QColor(155, 155, 155);
                }
                p.save();
                p.setPen(QPen(xColor, 1));
                const int cx = cr.center().x();
                const int cy = cr.center().y();
                p.drawLine(cx - 2, cy - 2, cx + 2, cy + 2);
                p.drawLine(cx + 2, cy - 2, cx - 2, cy + 2);
                p.restore();
            }
        }

        if (pass == 0 && m_showAddTab && !m_addTabRect.isEmpty()) {
            drawTabShell(m_addTabRect, false);
            if (m_hoverAddTab) {
                p.fillRect(m_addTabRect.adjusted(2, 2, -2, -1),
                           dark ? QColor(255, 255, 255, 22) : QColor(0, 0, 0, 16));
            }
        }
    }

    // Crisp bottom separator line right above the code editor pane (exact GMS 1.4 look)
    p.setPen(dark ? QColor(168, 168, 168) : QColor(160, 160, 160));
    p.drawLine(0, height() - 1, width(), height() - 1);
}

void CodeEditorTabBar::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton && event->button() != Qt::MiddleButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    recomputeLayout();
    const QPoint pos = event->pos();

    if (event->button() == Qt::LeftButton && m_showAddTab && m_addTabRect.contains(pos)) {
        emit addTabRequested();
        return;
    }

    for (int i = 0; i < m_layout.size(); ++i) {
        if (!m_layout[i].tabRect.contains(pos)) continue;
        if (m_closableTabs && m_tabs.size() > 1 &&
            (event->button() == Qt::MiddleButton || m_layout[i].closeRect.contains(pos))) {
            emit tabCloseRequested(i);
            return;
        }
        if (event->button() == Qt::LeftButton) {
            setCurrentIndex(i);
            return;
        }
    }
}

void CodeEditorTabBar::mouseMoveEvent(QMouseEvent* event) {
    recomputeLayout();
    const QPoint pos = event->pos();
    int newClose = -1;
    for (int i = 0; i < m_layout.size(); ++i) {
        if (m_closableTabs && m_layout[i].closeRect.contains(pos)) {
            newClose = i;
            break;
        }
    }
    const bool newAdd = (m_showAddTab && m_addTabRect.contains(pos));
    if (newAdd && !m_hoverAddTab) {
        setToolTip(tr("Add a new sub-script"));
    } else if (!newAdd && m_hoverAddTab) {
        setToolTip(QString());
    }
    if (newClose != m_hoverCloseTab || newAdd != m_hoverAddTab) {
        m_hoverCloseTab = newClose;
        m_hoverAddTab = newAdd;
        update();
    }
}

void CodeEditorTabBar::leaveEvent(QEvent* event) {
    if (m_hoverCloseTab != -1 || m_hoverAddTab) {
        m_hoverCloseTab = -1;
        m_hoverAddTab = false;
        setToolTip(QString());
        update();
    }
    QWidget::leaveEvent(event);
}

void CodeEditorTabBar::wheelEvent(QWheelEvent* event) {
    const int maxScroll = qMax(0, totalContentWidth() - width());
    if (maxScroll <= 0) {
        event->ignore();
        return;
    }
    const int delta = (event->angleDelta().y() != 0) ? event->angleDelta().y() : event->angleDelta().x();
    m_scrollX = qBound(0, m_scrollX - (delta > 0 ? 48 : -48), maxScroll);
    update();
    event->accept();
}

void CodeEditorTabBar::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    m_scrollX = qBound(0, m_scrollX, qMax(0, totalContentWidth() - width()));
}

// ============================================================================
// CodeErrorBar (Exact 1:1 GMS 1.4 bottom syntax error panel)
// ============================================================================
CodeErrorBar::CodeErrorBar(QWidget* parent) : QWidget(parent) {
    setFixedHeight(22);
    setVisible(false);
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void CodeErrorBar::setErrors(const QVector<GmlSyntaxError>& errors) {
    m_errors = errors;
    setVisible(!m_errors.isEmpty());
    if (m_errors.isEmpty()) {
        setToolTip(QString());
    } else if (m_errors.size() == 1) {
        setToolTip(displayText() + QStringLiteral("\n") + tr("Click to jump to error"));
    } else {
        QStringList lines;
        lines.reserve(m_errors.size() + 1);
        for (const auto& e : m_errors) {
            lines.append(QStringLiteral("ERROR at line %1 pos %2: %3").arg(e.line).arg(e.column).arg(e.message));
        }
        lines.append(tr("Click to jump to first error"));
        setToolTip(lines.join(QLatin1Char('\n')));
    }
    update();
}

QString CodeErrorBar::displayText() const {
    if (m_errors.isEmpty()) return {};
    const auto& e = m_errors.first();
    return QStringLiteral("ERROR at line %1 pos %2: %3").arg(e.line).arg(e.column).arg(e.message);
}

void CodeErrorBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const bool dark = SkinManager::instance().isDarkSkin();
    const QColor baseBg = dark ? SkinManager::instance().colors().windowFace : palette().window().color();
    const QColor bg = m_hovered ? (dark ? baseBg.lighter(110) : baseBg.darker(104)) : baseBg;
    p.fillRect(rect(), bg);

    // Classic GMS 1.4 VCL sunken error panel border (crisp light-gray outer frame + dark inner top/left)
    const QColor outerBorder = dark ? QColor(148, 148, 148) : QColor(130, 135, 144);
    const QColor innerShadow = dark ? QColor(34, 34, 34) : QColor(160, 160, 160);
    p.setPen(outerBorder);
    p.drawRect(0, 0, width() - 1, height() - 1);
    p.setPen(innerShadow);
    p.drawLine(1, 1, width() - 2, 1);
    p.drawLine(1, 1, 1, height() - 2);

    if (m_errors.isEmpty()) return;

    // 1:1 GMS 1.4 warning triangle icon (14x14 crisp white tile + dark-green warning triangle + white '!')
    const int iconSize = 14;
    const int ix = 8;
    const int iy = (height() - iconSize) / 2;
    p.fillRect(ix, iy, iconSize, iconSize, QColor(255, 255, 255));

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    QPolygonF tri;
    tri << QPointF(ix + 7.0, iy + 1.2)
        << QPointF(ix + 13.0, iy + 12.6)
        << QPointF(ix + 1.0, iy + 12.6);
    p.setBrush(QColor(46, 98, 24));
    p.setPen(QPen(QColor(22, 42, 14), 1.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPolygon(tri);

    // Crisp white exclamation mark inside triangle
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255));
    p.drawRect(ix + 6, iy + 5, 2, 4);
    p.drawRect(ix + 6, iy + 10, 2, 2);
    p.restore();

    // Error text: "ERROR at line X pos Y: <message>"
    const QFont f = SkinManager::uiFont(false);
    p.setFont(f);
    p.setPen(dark ? QColor(238, 238, 238) : QColor(0, 0, 0));
    const int textX = ix + iconSize + 7;
    const QRect textRect(textX, 1, qMax(0, width() - textX - 8), height() - 2);
    const QString elided = QFontMetrics(f).elidedText(displayText(), Qt::ElideRight, textRect.width());
    p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, elided);
}

void CodeErrorBar::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && !m_errors.isEmpty()) {
        const auto& first = m_errors.first();
        emit errorClicked(first.line, first.column);
        return;
    }
    QWidget::mousePressEvent(event);
}

void CodeErrorBar::enterEvent(QEnterEvent* event) {
    m_hovered = true;
    update();
    QWidget::enterEvent(event);
}

void CodeErrorBar::leaveEvent(QEvent* event) {
    m_hovered = false;
    update();
    QWidget::leaveEvent(event);
}

} // namespace gmide

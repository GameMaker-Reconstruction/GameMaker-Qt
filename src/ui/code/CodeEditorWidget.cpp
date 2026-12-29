#include "ui/code/CodeEditorWidget.h"
#include "skin/SkinManager.h"
#include "ui/code/GmlDictionary.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QStringListModel>
#include <QTextBlock>
#include <QVBoxLayout>

namespace gmide {

namespace {

class LineNumberGutter : public QWidget {
public:
    explicit LineNumberGutter(CodeEditorWidget* editor) : QWidget(editor), m_editor(editor) {}
    QSize sizeHint() const override { return QSize(m_editor->lineNumberAreaWidth(), 0); }

protected:
    void paintEvent(QPaintEvent* event) override { m_editor->lineNumberAreaPaintEvent(event); }
    void mousePressEvent(QMouseEvent* event) override { m_editor->lineNumberAreaMousePress(event); }

private:
    CodeEditorWidget* m_editor = nullptr;
};

} // namespace

CodeEditorWidget::CodeEditorWidget(QWidget* parent) : QPlainTextEdit(parent) {
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setFrameShape(QFrame::StyledPanel);

    m_gutter = new LineNumberGutter(this);
    m_highlighter = new GmlHighlighter(document());

    m_completerModel = new QStringListModel(this);
    m_completer = new QCompleter(m_completerModel, this);
    m_completer->setWidget(this);
    m_completer->setCompletionMode(QCompleter::PopupCompletion);
    m_completer->setCaseSensitivity(Qt::CaseInsensitive);
    m_completer->setMaxVisibleItems(12);

    connect(m_completer, QOverload<const QString&>::of(&QCompleter::activated),
            this, &CodeEditorWidget::insertCompletion);
    connect(this, &QPlainTextEdit::blockCountChanged, this, &CodeEditorWidget::updateLineNumberAreaWidth);
    connect(this, &QPlainTextEdit::updateRequest, this, &CodeEditorWidget::updateLineNumberArea);
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &CodeEditorWidget::updateExtraSelections);
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &CodeEditorWidget::updateCalltip);
    connect(this, &QPlainTextEdit::textChanged, this, &CodeEditorWidget::updateCalltip);

    updateLineNumberAreaWidth(0);
}

void CodeEditorWidget::configure(const AppSettings& settings,
                                 ProjectDialect dialect,
                                 CodeLanguage language,
                                 const Project* project) {
    m_settings = settings;
    m_dialect = dialect;
    m_language = language;
    m_autoCompleteEnabled = settings.showAutoCompletion;

    GmlDictionary::instance().ensureLoaded();
    m_highlighter->setDialect(dialect);
    m_highlighter->setLanguage(language);
    m_highlighter->setProjectSymbols(project);

    if (language == CodeLanguage::Gml) {
        m_completerModel->setStringList(GmlDictionary::instance().completionWords(dialect, project));
    } else {
        const QString shType = (language == CodeLanguage::ShaderHlsl)
                                   ? QStringLiteral("HLSL")
                                   : QStringLiteral("GLSL");
        m_completerModel->setStringList(GmlDictionary::instance().shaderCompletionWords(shType));
    }

    applyPaletteAndFont(SkinManager::instance().codePalette(), settings);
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

    // Override global QSS input background so exact .col Background color is honored
    setStyleSheet(QStringLiteral(
        "QPlainTextEdit { background-color: %1; color: %2; selection-background-color: %3; }")
                      .arg(m_palette.colors[ColPalette::Background].name(),
                           m_palette.colors[ColPalette::NormalText].name(),
                           m_palette.colors[ColPalette::Selection].name()));

    m_highlighter->setPalette(m_palette, settings.boldKeywords, settings.useColorCoding);
    m_gutter->setVisible(settings.showLineNumbers);
    updateLineNumberAreaWidth(0);
    updateExtraSelections();
}

void CodeEditorWidget::setAutoCompletionEnabled(bool enabled) {
    m_autoCompleteEnabled = enabled;
    if (!enabled && m_completer->popup()->isVisible()) {
        m_completer->popup()->hide();
    }
}

void CodeEditorWidget::toggleBreakpointAtLine(int line1Based) {
    if (m_breakpoints.contains(line1Based)) {
        m_breakpoints.remove(line1Based);
    } else {
        m_breakpoints.insert(line1Based);
    }
    m_gutter->update();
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

void CodeEditorWidget::lineNumberAreaPaintEvent(QPaintEvent* event) {
    QPainter p(m_gutter);
    p.fillRect(event->rect(), m_palette.colors[ColPalette::LineNumbersBg]);
    p.setPen(m_palette.colors[ColPalette::LineNumbersText].darker(140));
    p.drawLine(m_gutter->width() - 1, event->rect().top(), m_gutter->width() - 1, event->rect().bottom());

    QTextBlock block = firstVisibleBlock();
    int blockNumber = block.blockNumber();
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + qRound(blockBoundingRect(block).height());
    const int lineH = fontMetrics().height();

    p.setFont(font());
    while (block.isValid() && top <= event->rect().bottom()) {
        if (block.isVisible() && bottom >= event->rect().top()) {
            const int lineNum = blockNumber + 1;
            if (m_breakpoints.contains(lineNum)) {
                p.setBrush(QColor(220, 48, 48));
                p.setPen(QColor(120, 16, 16));
                const int d = qMin(10, lineH - 4);
                p.drawEllipse(3, top + (lineH - d) / 2, d, d);
            }
            p.setPen(m_palette.colors[ColPalette::LineNumbersText]);
            p.drawText(0, top, m_gutter->width() - 5, lineH, Qt::AlignRight | Qt::AlignVCenter,
                       QString::number(lineNum));
        }
        block = block.next();
        top = bottom;
        bottom = top + qRound(blockBoundingRect(block).height());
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

    int depth = 0;
    for (int i = pos; i >= 0 && i < text.size(); i += dir) {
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

    // 1. Active line highlight
    if (!isReadOnly()) {
        QTextEdit::ExtraSelection lineSel;
        lineSel.format.setBackground(m_palette.colors[ColPalette::CurrentLine]);
        lineSel.format.setProperty(QTextFormat::FullWidthSelection, true);
        lineSel.cursor = textCursor();
        lineSel.cursor.clearSelection();
        extras.append(lineSel);
    }

    // 2. Find-all match highlights
    if (!m_findHighlightQuery.isEmpty() && m_settings.showFindStrings) {
        const auto flags = makeFindFlags(m_findCaseSensitive, m_findWholeWord, false);
        QTextCursor cur(document());
        int safety = 0;
        while (safety++ < 2000) {
            cur = document()->find(m_findHighlightQuery, cur, flags);
            if (cur.isNull()) break;
            QTextEdit::ExtraSelection s;
            s.cursor = cur;
            s.format.setBackground(m_palette.colors[ColPalette::FindHighlight]);
            extras.append(s);
        }
    }

    // 3. Matching brackets highlight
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
                s.format.setBackground(m_palette.colors[ColPalette::MatchedBracket]);
                s.format.setFontWeight(QFont::Bold);
                extras.append(s);
            };
            addBr(bPos);
            addBr(match);
        }
    }

    setExtraSelections(extras);
}

void CodeEditorWidget::updateCalltip() {
    if (m_language != CodeLanguage::Gml || !m_settings.showFunctionArgHelp) {
        emit calltipChanged(QString(), -1);
        return;
    }

    const QTextCursor tc = textCursor();
    const QString lineText = tc.block().text();
    const int col = tc.positionInBlock();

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
        const QString sig = GmlDictionary::instance().functionSignature(m_dialect, fn);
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
    int col = tc.positionInBlock();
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
    GmlDictionary::instance().ensureLoaded();
    const auto& snips = GmlDictionary::instance().snippets();
    if (snips.isEmpty()) {
        return;
    }
    QMenu menu(this);
    for (const auto& sn : snips) {
        QAction* act = menu.addAction(sn.title);
        connect(act, &QAction::triggered, this, [this, sn]() {
            QTextCursor tc = textCursor();
            const QString lineText = tc.block().text();
            QString baseIndent;
            for (QChar ch : lineText) {
                if (ch == QLatin1Char(' ') || ch == QLatin1Char('\t')) baseIndent += ch;
                else break;
            }
            QString expanded = sn.rawTemplate;
            expanded.replace(QLatin1Char('#'), QLatin1Char('\n') + baseIndent);
            const int p1 = expanded.indexOf(QLatin1Char('|'));
            const int p2 = (p1 >= 0) ? expanded.indexOf(QLatin1Char('|'), p1 + 1) : -1;
            const int insertStart = tc.position();
            if (p1 >= 0 && p2 > p1) {
                const QString clean = expanded.left(p1) + expanded.mid(p1 + 1, p2 - p1 - 1) + expanded.mid(p2 + 1);
                tc.insertText(clean);
                tc.setPosition(insertStart + p1);
                tc.setPosition(insertStart + p2 - 1, QTextCursor::KeepAnchor);
                setTextCursor(tc);
            } else {
                tc.insertText(expanded);
                setTextCursor(tc);
            }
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

void CodeEditorWidget::keyPressEvent(QKeyEvent* event) {
    if (m_completer && m_completer->popup()->isVisible()) {
        switch (event->key()) {
        case Qt::Key_Enter:
        case Qt::Key_Return:
        case Qt::Key_Escape:
        case Qt::Key_Tab:
        case Qt::Key_Backtab:
            event->ignore();
            return;
        default:
            break;
        }
    }

    if (event->key() == Qt::Key_F2 && m_settings.showSnippetsWithF2 && m_language == CodeLanguage::Gml) {
        showSnippetsPopup();
        return;
    }

    if (event->matches(QKeySequence::Find)) {
        emit findShortcutRequested();
        return;
    }

    if (event->modifiers() == Qt::ControlModifier && event->key() == Qt::Key_Space) {
        const QString prefix = wordUnderCursor();
        m_completer->setCompletionPrefix(prefix);
        QRect cr = cursorRect();
        cr.setWidth(m_completer->popup()->sizeHintForColumn(0) +
                    m_completer->popup()->verticalScrollBar()->sizeHint().width() + 24);
        m_completer->complete(cr);
        return;
    }

    // Smart Tab -> spaces
    if (event->key() == Qt::Key_Tab && m_settings.smartTabs) {
        QTextCursor tc = textCursor();
        if (tc.hasSelection()) {
            const int sb = document()->findBlock(tc.selectionStart()).blockNumber();
            const int eb = document()->findBlock(tc.selectionEnd()).blockNumber();
            tc.beginEditBlock();
            for (int b = sb; b <= eb; ++b) {
                QTextCursor lc(document()->findBlockByNumber(b));
                lc.insertText(QString(qMax(1, m_settings.indentAmount), QLatin1Char(' ')));
            }
            tc.endEditBlock();
        } else {
            insertPlainText(QString(qMax(1, m_settings.indentAmount), QLatin1Char(' ')));
        }
        return;
    }

    if (event->key() == Qt::Key_Backtab) {
        QTextCursor tc = textCursor();
        const int sb = document()->findBlock(tc.selectionStart()).blockNumber();
        const int eb = document()->findBlock(tc.selectionEnd()).blockNumber();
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

    // Auto-indent on Enter
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && m_settings.autoIndent) {
        const QString line = textCursor().block().text();
        QString indent;
        for (QChar ch : line) {
            if (ch == QLatin1Char(' ') || ch == QLatin1Char('\t')) indent += ch;
            else break;
        }
        const QString trimmed = line.trimmed();
        if (trimmed.endsWith(QLatin1Char('{'))) {
            indent += QString(qMax(1, m_settings.indentAmount), QLatin1Char(' '));
        }
        QPlainTextEdit::keyPressEvent(event);
        insertPlainText(indent);
        return;
    }

    QPlainTextEdit::keyPressEvent(event);

    // Live autocomplete trigger after typing identifier characters
    if (!m_autoCompleteEnabled || !m_completer) {
        return;
    }
    const QString prefix = wordUnderCursor();
    if (event->text().isEmpty() || prefix.size() < 2 ||
        !(event->text().back().isLetterOrNumber() || event->text().back() == QLatin1Char('_'))) {
        m_completer->popup()->hide();
        return;
    }

    if (prefix != m_completer->completionPrefix()) {
        m_completer->setCompletionPrefix(prefix);
        m_completer->popup()->setCurrentIndex(m_completer->completionModel()->index(0, 0));
    }
    if (m_completer->completionCount() == 0) {
        m_completer->popup()->hide();
        return;
    }
    QRect cr = cursorRect();
    cr.setWidth(m_completer->popup()->sizeHintForColumn(0) +
                m_completer->popup()->verticalScrollBar()->sizeHint().width() + 24);
    m_completer->complete(cr);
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
    if (query.isEmpty()) return false;
    QTextCursor tc = textCursor();
    const Qt::CaseSensitivity cs = caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
    if (tc.hasSelection() && QString::compare(tc.selectedText(), query, cs) == 0 && (mode == 0 || mode == 1)) {
        tc.insertText(replacement);
        setTextCursor(tc);
        findOccurrence(query, caseSensitive, wholeWord, mode);
        return true;
    }
    if (findOccurrence(query, caseSensitive, wholeWord, mode)) {
        QTextCursor found = textCursor();
        found.insertText(replacement);
        setTextCursor(found);
        return true;
    }
    return false;
}

int CodeEditorWidget::replaceAllOccurrences(const QString& query,
                                            const QString& replacement,
                                            bool caseSensitive,
                                            bool wholeWord) {
    if (query.isEmpty()) return 0;
    const auto flags = makeFindFlags(caseSensitive, wholeWord, false);
    QTextCursor cur(document());
    cur.beginEditBlock();
    int count = 0;
    while (true) {
        cur = document()->find(query, cur, flags);
        if (cur.isNull()) break;
        cur.insertText(replacement);
        ++count;
    }
    cur.endEditBlock();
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
        m_replaceAllTabsCheck = new QCheckBox(
            allTabsLabel.isEmpty() ? tr("Replace in all tabs") : tr("Replace in both tabs"), repGrp);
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

} // namespace gmide

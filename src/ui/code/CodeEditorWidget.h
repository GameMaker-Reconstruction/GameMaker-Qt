#pragma once

#include "core/AppSettings.h"
#include "core/ProjectDialect.h"
#include "core/ProjectModel.h"
#include "skin/ColPalette.h"
#include "ui/code/GmlHighlighter.h"

#include <QPlainTextEdit>
#include <QSet>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QCompleter;
class QPushButton;
class QStringListModel;

namespace gmide {

// 1:1 recreation of GMS 1.4 / GM 8.1 embedded GML & Shader code editor:
//   - Line number + breakpoint + bookmark gutter using exact .col palette
//   - 17-color .col syntax highlighting & active line / matched bracket / find highlights
//   - Auto-indent, smart tabs, F2 snippet popup, dialect-aware autocomplete & calltip signal
class CodeEditorWidget : public QPlainTextEdit {
    Q_OBJECT
public:
    explicit CodeEditorWidget(QWidget* parent = nullptr);

    void configure(const AppSettings& settings,
                   ProjectDialect dialect,
                   CodeLanguage language,
                   const Project* project = nullptr);
    void applyPaletteAndFont(const ColPalette& palette, const AppSettings& settings);
    void setAutoCompletionEnabled(bool enabled);
    bool isAutoCompletionEnabled() const { return m_autoCompleteEnabled; }

    // Breakpoint & bookmark helpers
    void toggleBreakpointAtLine(int line1Based);
    void clearAllBreakpoints();
    void clearAllBookmarks();

    // Editing actions
    void commentSelection();
    void uncommentSelection();
    void showSnippetsPopup();

    // Find & Replace operations (matching GMS SearchPanel 1:1)
    bool findOccurrence(const QString& query, bool caseSensitive, bool wholeWord, int mode); // 0=next,1=prev,2=first,3=last
    bool replaceOccurrence(const QString& query, const QString& replacement, bool caseSensitive, bool wholeWord, int mode);
    int replaceAllOccurrences(const QString& query, const QString& replacement, bool caseSensitive, bool wholeWord);
    void setSearchHighlight(const QString& query, bool caseSensitive, bool wholeWord);

    int lineNumberAreaWidth() const;
    void lineNumberAreaPaintEvent(QPaintEvent* event);
    void lineNumberAreaMousePress(QMouseEvent* event);

signals:
    void calltipChanged(const QString& signature, int activeArgIndex);
    void findShortcutRequested();

protected:
    void resizeEvent(QResizeEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private slots:
    void updateLineNumberAreaWidth(int newBlockCount);
    void updateLineNumberArea(const QRect& rect, int dy);
    void updateExtraSelections();
    void updateCalltip();
    void insertCompletion(const QString& completion);

private:
    QString wordUnderCursor() const;
    QTextDocument::FindFlags makeFindFlags(bool caseSensitive, bool wholeWord, bool backward) const;
    int findMatchingBracket(int pos) const;

    QWidget* m_gutter = nullptr;
    GmlHighlighter* m_highlighter = nullptr;
    QCompleter* m_completer = nullptr;
    QStringListModel* m_completerModel = nullptr;

    ColPalette m_palette;
    AppSettings m_settings;
    ProjectDialect m_dialect = ProjectDialect::GMS14;
    CodeLanguage m_language = CodeLanguage::Gml;
    bool m_autoCompleteEnabled = true;

    QSet<int> m_breakpoints; // 1-based line numbers
    QHash<int, int> m_bookmarks; // slot 0..9 -> 1-based line

    QString m_findHighlightQuery;
    bool m_findCaseSensitive = false;
    bool m_findWholeWord = false;
};

// 1:1 recreation of GMS TScriptForm / TShaderForm / TCodeForm right-side SearchPanel (185px wide)
class CodeSearchPanel : public QWidget {
    Q_OBJECT
public:
    explicit CodeSearchPanel(bool showAllTabsOption, const QString& allTabsLabel = QString(), QWidget* parent = nullptr);

    void focusFindBox(const QString& initialText = QString());
    QString findText() const;
    QString replaceText() const;
    bool caseSensitive() const;
    bool wholeWord() const;
    bool searchInAllTabs() const;
    bool replaceInAllTabs() const;

signals:
    void findRequested(int mode);    // 0=next, 1=prev, 2=first, 3=last
    void replaceRequested(int mode); // 0=next, 1=prev, 2=first, 3=last
    void replaceAllRequested();
    void searchPatternChanged(const QString& query, bool caseSensitive, bool wholeWord);

private:
    void recordComboHistory(QComboBox* cb);

    QComboBox* m_findBox = nullptr;
    QComboBox* m_replaceBox = nullptr;
    QCheckBox* m_caseCheck = nullptr;
    QCheckBox* m_wholeCheck = nullptr;
    QCheckBox* m_findAllTabsCheck = nullptr;
    QCheckBox* m_replaceAllTabsCheck = nullptr;
};

} // namespace gmide

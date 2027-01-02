#pragma once

#include "core/AppSettings.h"
#include "core/ProjectDialect.h"
#include "core/ProjectModel.h"
#include "skin/ColPalette.h"
#include "ui/code/GmlDictionary.h"
#include "ui/code/GmlHighlighter.h"

#include <QHash>
#include <QPlainTextEdit>
#include <QSet>
#include <QVector>
#include <QWidget>
#include <cstdint>
#include <string>
#include <unordered_map>

class QCheckBox;
class QComboBox;
class QPushButton;
class QTimer;

namespace gmide {

class CodeCompletionPopup;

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
    void refreshProjectSymbols();
    void applyPaletteAndFont(const ColPalette& palette, const AppSettings& settings);
    void setAutoCompletionEnabled(bool enabled);
    bool isAutoCompletionEnabled() const { return m_autoCompleteEnabled; }
    void setShowLineNumbers(bool show);
    bool showLineNumbers() const { return m_settings.showLineNumbers; }
    void showCompletionPopup(bool forceShowAll = false);
    QWidget* completionPopupWidget() const;

    // Real-time GML syntax checking (powered by compiler::GmlParser)
    void setResourceName(const QString& name) { m_resourceName = name; }
    void setSyntaxCheckEnabled(bool enabled);
    bool isSyntaxCheckEnabled() const { return m_syntaxCheckEnabled; }
    void runSyntaxCheckNow();
    void clearSyntaxErrors();
    const QVector<GmlSyntaxError>& syntaxErrors() const { return m_syntaxErrors; }
    void jumpToLineColumn(int line1Based, int column1Based);
    QString gutterToolTipAt(const QPoint& pos) const;

    // Breakpoint, bookmark, & live debugger execution line helpers
    void toggleBreakpointAtLine(int line1Based);
    void setBreakpoints(const QSet<int>& lines1Based);
    const QSet<int>& breakpoints() const { return m_breakpoints; }
    void setExternalBreakpointHandler(bool externalOnly) { m_externalBreakpointHandler = externalOnly; }
    void setDebugExecutionLine(int line1Based);
    void setDebugStackFrameLine(int line1Based);
    void clearAllBreakpoints();
    void clearAllBookmarks();

    // Editing actions
    void commentSelection();
    void uncommentSelection();
    void toggleCommentSelection();
    void insertLineBelow();
    void insertLineAbove();
    void moveLines(int delta);
    void deleteLines();
    void performUndo();
    void performRedo();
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
    void overwriteModeChanged(bool overwrite);
    void syntaxErrorsChanged(const QVector<GmlSyntaxError>& errors);
    void breakpointToggled(int line1Based);
    void openResourceRequested(ResourceCategory category,
                               const QString& resourceName,
                               const QString& subScriptName = QString());

protected:
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private slots:
    void updateLineNumberAreaWidth(int newBlockCount);
    void updateLineNumberArea(const QRect& rect, int dy);
    void updateExtraSelections();
    void updateCalltip();
    void insertCompletion(const QString& completion);
    void scheduleSyntaxCheck();

private:
    QString wordUnderCursor() const;
    QString identifierAtViewportPos(const QPoint& pos) const;
    bool resolveProjectResource(const QString& name,
                                ResourceCategory& outCategory,
                                QString& outResourceName,
                                QString& outSubScriptName) const;
    QTextDocument::FindFlags makeFindFlags(bool caseSensitive, bool wholeWord, bool backward) const;
    int findMatchingBracket(int pos) const;
    QString indentUnit() const;
    bool findMatchingOpenIndent(int beforeDocPos, QChar openCh, QChar closeCh, QString& outIndent) const;
    bool handleSmartBracketOrQuote(QKeyEvent* event);
    bool handleSmartBackspace();
    bool handleSmartEnter();
    bool handleSmartHome(QKeyEvent* event);
    void updateActiveIndentScope();
    void rebuildProjectEnums();
    void scheduleSyncDocumentEnums();
    void syncDocumentEnums(bool forceRefresh = false);
    bool enumMemberContextAtCursor(QString& outEnumName,
                                   QString& outMemberPrefix,
                                   QStringList& outMembers) const;

    QWidget* m_gutter = nullptr;
    GmlHighlighter* m_highlighter = nullptr;
    CodeCompletionPopup* m_completionPopup = nullptr;
    QTimer* m_syntaxTimer = nullptr;

    QHash<QString, QStringList> m_projectEnums;
    QHash<QString, QStringList> m_localEnums;
    std::unordered_map<std::string, std::unordered_map<std::string, int64_t>> m_projectCompiledEnums;
    QVector<GmlCompletionItem> m_baseCompletionItems;
    bool m_completionInEnumMemberMode = false;

    int m_activeGuideLevel = -1;
    int m_activeGuideStartBlock = -1;
    int m_activeGuideEndBlock = -1;

    ColPalette m_palette;
    AppSettings m_settings;
    ProjectDialect m_dialect = ProjectDialect::GMS14;
    CodeLanguage m_language = CodeLanguage::Gml;
    const Project* m_project = nullptr;
    QString m_resourceName = QStringLiteral("code");
    bool m_autoCompleteEnabled = true;
    bool m_syntaxCheckEnabled = true;

    QVector<GmlSyntaxError> m_syntaxErrors;
    QHash<int, QString> m_errorLines; // 1-based line -> formatted error tooltip

    QSet<int> m_breakpoints; // 1-based line numbers
    QHash<int, int> m_bookmarks; // slot 0..9 -> 1-based line
    bool m_externalBreakpointHandler = false;
    int m_debugExecLine = -1;  // 1-based active paused execution line (-1 = none)
    int m_debugStackLine = -1; // 1-based selected call-stack frame line (-1 = none)

    QString m_findHighlightQuery;
    bool m_findCaseSensitive = false;
    bool m_findWholeWord = false;
    bool m_suppressMiddleRelease = false;
    bool m_enumSyncPending = false;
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

// 1:1 GMS 1.4 code editor tab bar (used by ScriptEditorForm, CodeActionEditorForm, ShaderEditorForm):
//   - VCLSkin rounded tabs with accent top bar on active tab
//   - Optional per-tab close 'x' button and trailing blank add-tab stub (for GMS `#define` sub-scripts)
//   - Single non-closable "action" tab for Object/Timeline/Room code actions
class CodeEditorTabBar : public QWidget {
    Q_OBJECT
public:
    explicit CodeEditorTabBar(QWidget* parent = nullptr);

    void setClosableTabs(bool closable);
    void setShowAddTab(bool showAdd);

    int count() const { return m_tabs.size(); }
    int currentIndex() const { return m_currentIndex; }
    QString tabText(int index) const;

    int addTab(const QString& text);
    void setTabText(int index, const QString& text);
    void removeTab(int index);
    void setCurrentIndex(int index);
    void clearTabs();

    QSize sizeHint() const override { return QSize(200, 22); }

signals:
    void currentChanged(int index);
    void tabCloseRequested(int index);
    void addTabRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    struct TabLayout {
        QRect tabRect;
        QRect closeRect;
    };

    void recomputeLayout() const;
    void ensureTabVisible(int index);
    int totalContentWidth() const;

    QStringList m_tabs;
    int m_currentIndex = -1;
    bool m_closableTabs = false;
    bool m_showAddTab = false;
    int m_scrollX = 0;
    int m_hoverCloseTab = -1;
    bool m_hoverAddTab = false;

    mutable QVector<TabLayout> m_layout;
    mutable QRect m_addTabRect;
};

// 1:1 GMS 1.4 bottom syntax error bar (shown above the code editor status bar when syntax errors exist).
// Displays the GMS warning triangle icon + "ERROR at line X pos Y: <message>" and jumps to the error on click.
class CodeErrorBar : public QWidget {
    Q_OBJECT
public:
    explicit CodeErrorBar(QWidget* parent = nullptr);

    void setErrors(const QVector<GmlSyntaxError>& errors);
    const QVector<GmlSyntaxError>& errors() const { return m_errors; }
    bool hasErrors() const { return !m_errors.isEmpty(); }
    QString displayText() const;

signals:
    void errorClicked(int line1Based, int column1Based);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    QVector<GmlSyntaxError> m_errors;
    bool m_hovered = false;
};

} // namespace gmide

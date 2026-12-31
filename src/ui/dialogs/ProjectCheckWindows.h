#pragma once

#include "core/ProjectModel.h"
#include "ui/dialogs/SearchInScriptsDialog.h"
#include "ui/editors/ResourceEditorWindow.h"

#include <QString>
#include <QVector>
#include <functional>

class QLabel;
class QStatusBar;
class QTableWidget;
class QToolBar;

namespace gmide {

struct ResourceNameIssue {
    ResourceCategory category = ResourceCategory::Sprites;
    QString resourceName;
    QString subScriptName; // Non-empty when a GMS 1.4 #define sub-script has an issue
    QString message;       // Exact GMS 1.4 message, e.g. `Sprite name "foo" is equal to an object name.`
};

struct ScriptErrorIssue {
    bool isTrigger = false;
    QString triggerName;
    ScriptSearchMatch target; // Reused by MainWindow::openSearchMatch() for exact jump-to-line/column
    QString message;          // Exact GMS 1.4 message, e.g. `In Script foo at line 3 : ...`
};

// Checks all project resource names for invalid syntax, duplicates, cross-category clashes,
// and collisions with GML keywords, built-in functions, constants, macros, and built-in variables.
QVector<ResourceNameIssue> runResourceNameCheck(const Project& project);

// Runs the native GML parser across all scripts (#define tabs), object events/actions,
// timeline moments/actions, room creation code, instance creation code, and GM8 triggers.
QVector<ScriptErrorIssue> runCheckAllScripts(const Project& project);

// Exact 1:1 GMS 1.4 TScriptInfoForm ("Checking Resource Names").
// Hosted as a non-modal ResourceEditorWindow inside WorkspaceWindowManager.
class ResourceNameCheckWindow : public ResourceEditorWindow {
    Q_OBJECT
public:
    using RefreshProvider = std::function<QVector<ResourceNameIssue>()>;

    ResourceNameCheckWindow(const QString& resourceKey,
                            const QVector<ResourceNameIssue>& initialIssues,
                            RefreshProvider refreshProvider,
                            QWidget* parent = nullptr);

    void setIssues(const QVector<ResourceNameIssue>& issues);

signals:
    void issueActivated(ResourceCategory category, const QString& resourceName, const QString& subScriptName);

private slots:
    void onSaveReport();
    void onPrintReport();
    void onRefreshReport();

private:
    void applyGridStyle();
    void populateTable();
    void activateRow(int row);

    QVector<ResourceNameIssue> m_issues;
    RefreshProvider m_refreshProvider;

    QToolBar* m_toolBar = nullptr;
    QTableWidget* m_table = nullptr;
    QStatusBar* m_statusBar = nullptr;
    QLabel* m_statusLabel = nullptr;
};

// Exact 1:1 GMS 1.4 TScriptInfoForm ("Checking All Scripts").
// Hosted as a non-modal ResourceEditorWindow inside WorkspaceWindowManager.
class ScriptCheckWindow : public ResourceEditorWindow {
    Q_OBJECT
public:
    using RefreshProvider = std::function<QVector<ScriptErrorIssue>()>;

    ScriptCheckWindow(const QString& resourceKey,
                      const QVector<ScriptErrorIssue>& initialIssues,
                      RefreshProvider refreshProvider,
                      QWidget* parent = nullptr);

    void setIssues(const QVector<ScriptErrorIssue>& issues);

signals:
    void issueActivated(const ScriptErrorIssue& issue);

private slots:
    void onSaveReport();
    void onPrintReport();
    void onRefreshReport();

private:
    void applyGridStyle();
    void populateTable();
    void activateRow(int row);

    QVector<ScriptErrorIssue> m_issues;
    RefreshProvider m_refreshProvider;

    QToolBar* m_toolBar = nullptr;
    QTableWidget* m_table = nullptr;
    QStatusBar* m_statusBar = nullptr;
    QLabel* m_statusLabel = nullptr;
};

} // namespace gmide

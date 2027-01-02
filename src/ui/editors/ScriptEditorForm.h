#pragma once

#include "core/AppSettings.h"
#include "core/ProjectModel.h"
#include "ui/editors/ResourceEditorWindow.h"

#include <QVector>

class QAction;
class QLabel;
class QLineEdit;
class QStackedWidget;
class QToolBar;

namespace gmide {

class CodeEditorTabBar;
class CodeEditorWidget;
class CodeErrorBar;
class CodeSearchPanel;

// 1:1 recreation of GMS 1.4 / GM 8.1 TScriptForm with `#define` multi-script tabs.
class ScriptEditorForm : public ResourceEditorWindow {
    Q_OBJECT
public:
    ScriptEditorForm(const QString& resourceKey,
                     const ScriptResource& script,
                     const Project* project,
                     const AppSettings& settings,
                     QWidget* parent = nullptr);

    void applySkinAndSettings(const AppSettings& settings);
    void applyLiveEditsTo(Project& snapshot) const override;
    void onProjectResourceRenamed(ResourceCategory cat, const QString& oldName, const QString& newName) override;
    void onProjectResourceUpdated(ResourceCategory cat, const QString& name) override;
    bool onProjectResourceDeleted(ResourceCategory cat, const QString& name) override;

    int tabCount() const { return m_tabs.size(); }
    int activeTabIndex() const;
    QString tabName(int index) const;
    CodeEditorWidget* tabEditor(int index) const;
    bool selectTabByName(const QString& tabName);
    void jumpToSubScriptLine(const QString& subName, int line1Based, int column1Based);
    CodeErrorBar* errorBar() const { return m_errorBar; }
    QString composeCombinedCode() const;

signals:
    void scriptCommitted(const QString& oldName, const ScriptResource& updated);
    void openResourceRequested(ResourceCategory category,
                               const QString& resourceName,
                               const QString& subScriptName = QString());

protected:
    bool validateAndCommit() override;

private slots:
    void onLoadFromFile();
    void onSaveToFile();
    void onToggleSyntaxCheck(bool enabled);
    void onToggleFindPanel();
    void onUpdateCursorStatus();
    void onCalltipChanged(const QString& signature, int activeArg);
    void onCurrentTabChanged(int index);
    void onAddSubScriptTab();
    void onCloseSubScriptTab(int index);

private:
    struct ScriptTabEntry {
        QString name;
        CodeEditorWidget* editor = nullptr;
    };

    CodeEditorWidget* currentEditor() const;
    CodeEditorWidget* createTabEditor(const QString& initialCode);
    void rebuildTabsFromCode(const QString& primaryName, const QString& rawCode);
    void updateUndoRedoEnabled();
    QString generateUniqueSubScriptName() const;
    bool tabNameUsedLocally(const QString& name, int ignoreIdx = -1) const;

    QString m_originalName;
    ScriptResource m_working;
    const Project* m_project = nullptr;
    AppSettings m_settings;
    bool m_isGms = true;
    bool m_syncingTab = false;
    bool m_preserveTrailingNewline = true;

    QToolBar* m_toolBar = nullptr;
    QLineEdit* m_nameEdit = nullptr;
    QAction* m_actUndo = nullptr;
    QAction* m_actRedo = nullptr;
    QAction* m_actFind = nullptr;
    QAction* m_actCheck = nullptr;
    QAction* m_actComplete = nullptr;
    CodeEditorTabBar* m_tabBar = nullptr;
    QStackedWidget* m_editorStack = nullptr;
    QVector<ScriptTabEntry> m_tabs;
    CodeSearchPanel* m_searchPanel = nullptr;
    CodeErrorBar* m_errorBar = nullptr;
    QLabel* m_posLabel = nullptr;
    QLabel* m_insLabel = nullptr;
    QLabel* m_modifiedLabel = nullptr;
    QLabel* m_fontPtLabel = nullptr;
    QLabel* m_calltipLabel = nullptr;
};

} // namespace gmide

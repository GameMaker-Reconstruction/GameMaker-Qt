#pragma once

#include "core/AppSettings.h"
#include "core/ProjectModel.h"
#include "ui/editors/ResourceEditorWindow.h"

class QAction;
class QLabel;
class QLineEdit;
class QToolBar;

namespace gmide {

class CodeEditorWidget;
class CodeSearchPanel;

// 1:1 recreation of GMS 1.4 / GM 8.1 TScriptForm.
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
    bool onProjectResourceDeleted(ResourceCategory cat, const QString& name) override;

signals:
    void scriptCommitted(const QString& oldName, const ScriptResource& updated);

protected:
    bool validateAndCommit() override;

private slots:
    void onLoadFromFile();
    void onSaveToFile();
    void onCheckSyntax();
    void onToggleFindPanel();
    void onUpdateCursorStatus();
    void onCalltipChanged(const QString& signature, int activeArg);

private:
    QString m_originalName;
    ScriptResource m_working;
    const Project* m_project = nullptr;
    AppSettings m_settings;

    QToolBar* m_toolBar = nullptr;
    QLineEdit* m_nameEdit = nullptr;
    QAction* m_actFind = nullptr;
    QAction* m_actComplete = nullptr;
    CodeEditorWidget* m_editor = nullptr;
    CodeSearchPanel* m_searchPanel = nullptr;
    QLabel* m_posLabel = nullptr;
    QLabel* m_calltipLabel = nullptr;
};

} // namespace gmide

#pragma once

#include "core/AppSettings.h"
#include "core/ProjectModel.h"
#include "ui/editors/ResourceEditorWindow.h"

class QAction;
class QComboBox;
class QLabel;
class QLineEdit;
class QTabWidget;
class QToolBar;

namespace gmide {

class CodeEditorWidget;
class CodeSearchPanel;

// 1:1 recreation of GMS 1.4 TShaderForm (Vertex / Fragment tabs + Shader Type selector + SearchPanel).
class ShaderEditorForm : public ResourceEditorWindow {
    Q_OBJECT
public:
    ShaderEditorForm(const QString& resourceKey,
                     const ShaderResource& shader,
                     const Project* project,
                     const AppSettings& settings,
                     QWidget* parent = nullptr);

    void applyLiveEditsTo(Project& snapshot) const override;
    void onProjectResourceRenamed(ResourceCategory cat, const QString& oldName, const QString& newName) override;
    bool onProjectResourceDeleted(ResourceCategory cat, const QString& name) override;

signals:
    void shaderCommitted(const QString& oldName, const ShaderResource& updated);

protected:
    bool validateAndCommit() override;

private slots:
    void onShaderTypeChanged(int index);
    void onLoadFromFile();
    void onSaveToFile();
    void onToggleFindPanel();
    void onUpdateCursorStatus();

private:
    CodeEditorWidget* currentEditor() const;

    QString m_originalName;
    ShaderResource m_working;
    const Project* m_project = nullptr;
    AppSettings m_settings;

    QToolBar* m_toolBar = nullptr;
    QLineEdit* m_nameEdit = nullptr;
    QComboBox* m_typeCombo = nullptr;
    QAction* m_actFind = nullptr;
    QAction* m_actComplete = nullptr;
    QTabWidget* m_tabs = nullptr;
    CodeEditorWidget* m_vertexEditor = nullptr;
    CodeEditorWidget* m_fragmentEditor = nullptr;
    CodeSearchPanel* m_searchPanel = nullptr;
    QLabel* m_posLabel = nullptr;
};

} // namespace gmide

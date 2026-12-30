#pragma once

#include "core/AppSettings.h"
#include "core/ProjectModel.h"
#include "ui/editors/ResourceEditorWindow.h"

#include <QPointer>
#include <functional>
#include <memory>

class QAction;
class QLabel;
class QLineEdit;
class QRadioButton;
class QToolBar;
class QToolButton;

namespace gmide {

class CodeEditorWidget;
class CodeSearchPanel;

// 1:1 recreation of GMS 1.4 / GM 8.1 TCodeForm as a non-modal ResourceEditorWindow:
// Used for DnD 603 Execute Code actions (with Applies To: Self/Other/Object),
// Room/Instance creation code, and (via editModal) modal Trigger/InstanceOrder dialogs.
class CodeActionEditorForm : public ResourceEditorWindow {
    Q_OBJECT
public:
    using CommitCallback = std::function<void(const QString& code, const QString& whoName)>;
    using LiveOverlayCallback = std::function<void(Project& snapshot, const QString& code, const QString& whoName)>;

    CodeActionEditorForm(const QString& resourceKey,
                         const QString& title,
                         const QString& initialCode,
                         const QString& initialWhoName,
                         bool showAppliesTo,
                         const Project* project,
                         const AppSettings& settings,
                         CommitCallback onCommit = {},
                         LiveOverlayCallback onLiveOverlay = {},
                         QWidget* parent = nullptr);

    QString resultCode() const;
    QString resultWhoName() const;

    void applySkinAndSettings(const AppSettings& settings);
    void setOwnerInfo(ResourceCategory category, std::shared_ptr<QString> trackedName) {
        m_ownerCategory = category;
        m_ownerTrackedName = std::move(trackedName);
    }
    int liveOverlayPriority() const override { return 10; }
    void applyLiveEditsTo(Project& snapshot) const override;
    void onProjectResourceRenamed(ResourceCategory cat, const QString& oldName, const QString& newName) override;
    bool onProjectResourceDeleted(ResourceCategory cat, const QString& name) override;

    // Convenience modal wrapper for modal parent dialogs (TriggerEditorDialog, InstanceOrderDialog)
    static bool editModal(const QString& title,
                          QString& inOutCode,
                          QString& inOutWhoName,
                          bool showAppliesTo,
                          const Project* project,
                          const AppSettings& settings,
                          QWidget* parent = nullptr);

protected:
    bool validateAndCommit() override;

private slots:
    void onLoadFromFile();
    void onSaveToFile();
    void onCheckSyntax();
    void onToggleFindPanel();
    void onChooseObjectPopup();
    void onUpdateCursorStatus();
    void onCalltipChanged(const QString& signature, int activeArg);

private:
    const Project* m_project = nullptr;
    AppSettings m_settings;
    bool m_showAppliesTo = true;
    CommitCallback m_onCommit;
    LiveOverlayCallback m_onLiveOverlay;
    ResourceCategory m_ownerCategory = ResourceCategory::Objects;
    std::shared_ptr<QString> m_ownerTrackedName;

    QToolBar* m_toolBar = nullptr;
    QAction* m_actFind = nullptr;
    QAction* m_actComplete = nullptr;

    QRadioButton* m_whoSelf = nullptr;
    QRadioButton* m_whoOther = nullptr;
    QRadioButton* m_whoObject = nullptr;
    QLineEdit* m_whoNameEdit = nullptr;
    QToolButton* m_whoMenuBtn = nullptr;

    CodeEditorWidget* m_editor = nullptr;
    CodeSearchPanel* m_searchPanel = nullptr;
    QLabel* m_posLabel = nullptr;
    QLabel* m_calltipLabel = nullptr;
};

// Descriptor emitted by ObjectEditorForm / TimelineEditorForm / RoomEditorForm so MainWindow
// can host a non-modal CodeActionEditorForm in WorkspaceWindowManager.
struct CodeEditorLaunchRequest {
    QString resourceKey;
    QString title;
    QString initialCode;
    QString initialWhoName = QStringLiteral("self");
    bool showAppliesTo = true;
    ResourceCategory ownerCategory = ResourceCategory::Objects;
    std::shared_ptr<QString> ownerTrackedName;
    QPointer<ResourceEditorWindow> parentEditor;
    CodeActionEditorForm::CommitCallback onParentCommit;
    CodeActionEditorForm::LiveOverlayCallback onLiveOverlay;
};

} // namespace gmide

#pragma once

#include "core/AppSettings.h"
#include "core/ProjectModel.h"
#include "ui/editors/CodeActionEditorForm.h"
#include "ui/editors/ResourceEditorWindow.h"

#include <memory>

class QCheckBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QRadioButton;
class QToolButton;

namespace gmide {

class ActionListWidget;
class ActionPaletteWidget;

// 1:1 recreation of GMS 1.4 / GM 8.1 TObjectForm ("Object Properties").
// Includes:
//   - Left settings column (Name, Sprite box w/ thumbnail + New/Edit, Visible/Solid/Persistent/Uses Physics,
//     Depth, Parent, Mask, Children list, Show Information, OK)
//   - Collapsible GMS Physics Properties groupbox + Modify Collision Shape dialog
//   - Middle Events list w/ EventImages icons + Add Event / Delete / Change buttons
//   - Middle-Right Actions list w/ 24x24 .lib icons + block indentation + drag-and-drop
//   - Far-Right vertical-tab DnD Action Library palette
class ObjectEditorForm : public ResourceEditorWindow {
    Q_OBJECT
public:
    ObjectEditorForm(const QString& resourceKey,
                     const ObjectResource& obj,
                     const Project* project,
                     const AppSettings& settings,
                     QWidget* parent = nullptr);

    void applyLiveEditsTo(Project& snapshot) const override;
    QString resolvedLiveName(const Project& snapshot) const;
    void assignSpriteName(const QString& spriteName);
    void onProjectResourceRenamed(ResourceCategory cat, const QString& oldName, const QString& newName) override;
    bool onProjectResourceDeleted(ResourceCategory cat, const QString& name) override;
    void onProjectResourceUpdated(ResourceCategory cat, const QString& name) override;
    void applyCodeActionEdit(int eventType,
                             int eventNumb,
                             const QString& eventObjName,
                             const QString& triggerName,
                             int actionRow,
                             const QString& code,
                             const QString& whoName);
    void openEventCodeActionAt(int eventType,
                               int eventNumb,
                               const QString& eventObjName,
                               const QString& triggerName,
                               int actionRow,
                               int line1Based,
                               int column1Based);

signals:
    void objectCommitted(const QString& oldName, const ObjectResource& updated);
    void openResourceRequested(ResourceCategory category, const QString& resourceName);
    void createSpriteForObjectRequested(const QString& objectName);
    void openCodeEditorRequested(const CodeEditorLaunchRequest& request);

protected:
    bool validateAndCommit() override;

private slots:
    void onChooseSprite();
    void onChooseParent();
    void onChooseMask();
    void onUsesPhysicsToggled(bool checked);
    void onModifyPhysicsShape();
    void onShowObjectInformation();

    void onEventSelectionChanged(int row);
    void onEventDoubleClicked(int row);
    void onAddEvent();
    void onChangeEvent();
    void onDeleteEvent();
    void onEventsContextMenu(const QPoint& pos);

    void onEditAction(int actionRow);
    void onInsertPaletteAction(int libId, int actionId, int insertRow);
    void onActionsModified();

private:
    void refreshSpritePreview();
    void refreshChildrenList();
    void sortEventsCanonically();
    void refreshEventList(int selectRow = -1);
    void syncCurrentEventActionsFromWidget();
    int findEventIndex(const ObjectEvent& ev) const;
    void launchCodeActionEditor(int actionRow, int jumpLine1Based = 0, int jumpColumn1Based = 1);

    QString m_originalName;
    std::shared_ptr<QString> m_trackedName;
    ObjectResource m_working;
    const Project* m_project = nullptr;
    AppSettings m_settings;
    bool m_hasPhysics = true;
    int m_currentEventIdx = -1;

    // Left panel
    QLineEdit* m_nameEdit = nullptr;
    QLabel* m_spriteThumb = nullptr;
    QLabel* m_spriteNameEdit = nullptr;
    QPushButton* m_editSprBtn = nullptr;
    QCheckBox* m_visibleCheck = nullptr;
    QCheckBox* m_solidCheck = nullptr;
    QCheckBox* m_persistentCheck = nullptr;
    QCheckBox* m_usesPhysicsCheck = nullptr;
    QLineEdit* m_depthEdit = nullptr;
    QLabel* m_parentNameEdit = nullptr;
    QLabel* m_maskNameEdit = nullptr;
    QListWidget* m_childrenList = nullptr;

    // Collapsible Physics Properties groupbox (GMS 1.4)
    QGroupBox* m_physicsGroup = nullptr;
    QRadioButton* m_physCircleRad = nullptr;
    QRadioButton* m_physBoxRad = nullptr;
    QRadioButton* m_physConvexRad = nullptr;
    QLineEdit* m_physDensityEdit = nullptr;
    QLineEdit* m_physRestitutionEdit = nullptr;
    QLineEdit* m_physGroupEdit = nullptr;
    QLineEdit* m_physLinDampEdit = nullptr;
    QLineEdit* m_physAngDampEdit = nullptr;
    QLineEdit* m_physFrictionEdit = nullptr;
    QCheckBox* m_physSensorCheck = nullptr;
    QCheckBox* m_physAwakeCheck = nullptr;
    QCheckBox* m_physKinematicCheck = nullptr;

    // Middle & Right panels
    QListWidget* m_eventList = nullptr;
    ActionListWidget* m_actionList = nullptr;
    ActionPaletteWidget* m_actionPalette = nullptr;
};

} // namespace gmide

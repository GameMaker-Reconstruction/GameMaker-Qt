#pragma once

#include "core/AppSettings.h"
#include "core/ProjectModel.h"
#include "ui/editors/ResourceEditorWindow.h"

class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QRadioButton;
class QStatusBar;

namespace gmide {

// ============================================================================
// Exact 1:1 Path Properties Editor (TPathForm, 787x430 client)
// ============================================================================
class PathEditorForm : public ResourceEditorWindow {
    Q_OBJECT
public:
    PathEditorForm(const QString& resourceKey,
                   const PathResource& path,
                   const Project* project,
                   const AppSettings& settings,
                   QWidget* parent = nullptr);

    QSize sizeHint() const override;
    int liveOverlayPriority() const override { return -10; }
    void applyLiveEditsTo(Project& snapshot) const override;
    void onProjectResourceRenamed(ResourceCategory cat, const QString& oldName, const QString& newName) override;
    bool onProjectResourceDeleted(ResourceCategory cat, const QString& name) override;
    void onProjectResourceUpdated(ResourceCategory cat, const QString& name) override;

signals:
    void pathCommitted(const QString& oldName, const PathResource& updated);

protected:
    bool validateAndCommit() override;

private:
    class PathCanvas;

    void pushUndo();
    void undo();
    void refreshPointList(int selectRow = -1);
    void syncPointEditsFromSelection();
    void updateStatus(const QPointF& mouseWorld = QPointF(-1e9, -1e9));
    void selectRoomBackground(const QString& roomName);

    void onAddPoint();
    void onInsertPoint();
    void onDeletePoint();
    void onClearPath();
    void onReversePath();
    void onShiftPath();
    void onMirrorPath();
    void onFlipPath();
    void onRotatePath();
    void onScalePath();
    void onCenterView();

    QString m_originalName;
    PathResource m_working;
    const Project* m_project = nullptr;
    AppSettings m_settings;
    bool m_syncing = false;
    bool m_showGrid = true;

    QVector<QVector<PathPoint>> m_undoStack;
    QAction* m_actUndo = nullptr;

    QLineEdit* m_nameEdit = nullptr;
    QListWidget* m_pointList = nullptr;
    QLineEdit* m_xEdit = nullptr;
    QLineEdit* m_yEdit = nullptr;
    QLineEdit* m_spEdit = nullptr;
    QRadioButton* m_straightRad = nullptr;
    QRadioButton* m_smoothRad = nullptr;
    QCheckBox* m_closedCheck = nullptr;
    QLineEdit* m_precEdit = nullptr;
    QLineEdit* m_hSnapEdit = nullptr;
    QLineEdit* m_vSnapEdit = nullptr;
    QPushButton* m_roomBgBtn = nullptr;

    PathCanvas* m_canvas = nullptr;
    QStatusBar* m_statusBar = nullptr;
    QLabel* m_sbPos = nullptr;
    QLabel* m_sbInfo = nullptr;
};

} // namespace gmide

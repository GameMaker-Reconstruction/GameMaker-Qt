#pragma once

#include "core/AppSettings.h"
#include "core/ProjectModel.h"
#include "ui/editors/CodeActionEditorForm.h"
#include "ui/editors/ResourceEditorWindow.h"

#include <memory>

class QLineEdit;
class QListWidget;

namespace gmide {

class ActionListWidget;
class ActionPaletteWidget;

// 1:1 recreation of GMS 1.4 / GM 8.1 TTimeLineForm ("Time Line Properties", 593x360).
class TimelineEditorForm : public ResourceEditorWindow {
    Q_OBJECT
public:
    TimelineEditorForm(const QString& resourceKey,
                       const TimelineResource& timeline,
                       const Project* project,
                       const AppSettings& settings,
                       QWidget* parent = nullptr);

    void applyLiveEditsTo(Project& snapshot) const override;
    QString resolvedLiveName(const Project& snapshot) const;
    void applyCodeActionEdit(int momentStep, int actionRow, const QString& code, const QString& whoName);
    void openMomentCodeActionAt(int step, int actionRow, int line1Based, int column1Based);
    void onProjectResourceRenamed(ResourceCategory cat, const QString& oldName, const QString& newName) override;
    bool onProjectResourceDeleted(ResourceCategory cat, const QString& name) override;

signals:
    void timelineCommitted(const QString& oldName, const TimelineResource& updated);
    void openCodeEditorRequested(const CodeEditorLaunchRequest& request);

protected:
    bool validateAndCommit() override;

private slots:
    void onMomentSelectionChanged(int row);
    void onMomentDoubleClicked(int row);
    void onAddMoment();
    void onChangeMoment();
    void onDeleteMoment();
    void onClearMoments();
    void onShiftMoments();
    void onDuplicateMoments();
    void onSpreadMoments();
    void onMergeMoments();
    void onShowInformation();

    void onEditAction(int actionRow);
    void onInsertPaletteAction(int libId, int actionId, int insertRow);
    void onActionsModified();

private:
    void syncCurrentMomentActions();
    void launchCodeActionEditor(int actionRow, int jumpLine1Based = 0, int jumpColumn1Based = 1);

    std::shared_ptr<QString> m_trackedName;
    void sortAndRefreshMoments(int selectStep = -1);

    QString m_originalName;
    TimelineResource m_working;
    const Project* m_project = nullptr;
    AppSettings m_settings;
    int m_currentMomentIdx = -1;

    QLineEdit* m_nameEdit = nullptr;
    QListWidget* m_momentList = nullptr;
    ActionListWidget* m_actionList = nullptr;
    ActionPaletteWidget* m_actionPalette = nullptr;
};

} // namespace gmide

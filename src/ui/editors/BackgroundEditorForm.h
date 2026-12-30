#pragma once

#include "core/AppSettings.h"
#include "core/ProjectModel.h"
#include "ui/editors/ResourceEditorWindow.h"

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;

namespace gmide {

// ============================================================================
// Exact 1:1 Background Properties Editor (TBackgroundForm: 487x337 GMS / 487x249 GM8)
// ============================================================================
class BackgroundEditorForm : public ResourceEditorWindow {
    Q_OBJECT
public:
    BackgroundEditorForm(const QString& resourceKey,
                         const BackgroundResource& background,
                         const Project* project,
                         const AppSettings& settings,
                         QWidget* parent = nullptr);

    QSize sizeHint() const override;
    int liveOverlayPriority() const override { return 5; }
    void applyLiveEditsTo(Project& snapshot) const override;
    void onProjectResourceRenamed(ResourceCategory cat, const QString& oldName, const QString& newName) override;
    bool onProjectResourceDeleted(ResourceCategory cat, const QString& name) override;

signals:
    void backgroundCommitted(const QString& oldName, const BackgroundResource& updated);

protected:
    bool validateAndCommit() override;

private:
    class BackgroundPreviewCanvas;

    void refreshUiFromWorking();
    void updateTilesetPanelVisibility();
    void onLoadBackground();
    void onSaveBackground();
    void onEditBackground();

    QString m_originalName;
    BackgroundResource m_working;
    const Project* m_project = nullptr;
    AppSettings m_settings;
    bool m_isGms = true;
    bool m_syncing = false;

    QWidget* m_panel1 = nullptr;
    QLineEdit* m_nameEdit = nullptr;
    QLabel* m_widthLabel = nullptr;
    QLabel* m_heightLabel = nullptr;
    QCheckBox* m_tilesetCheck = nullptr;

    QGroupBox* m_tileGrp = nullptr;
    QLineEdit* m_tileWEdit = nullptr;
    QLineEdit* m_tileHEdit = nullptr;
    QLineEdit* m_tileXOffEdit = nullptr;
    QLineEdit* m_tileYOffEdit = nullptr;
    QLineEdit* m_tileHSepEdit = nullptr;
    QLineEdit* m_tileVSepEdit = nullptr;

    // GMS Texture Settings
    QCheckBox* m_hTileCheck = nullptr;
    QCheckBox* m_vTileCheck = nullptr;
    QCheckBox* m_for3DCheck = nullptr;
    QComboBox* m_texGroupCombo = nullptr;

    BackgroundPreviewCanvas* m_preview = nullptr;
};

} // namespace gmide

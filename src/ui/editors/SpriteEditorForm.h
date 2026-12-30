#pragma once

#include "core/AppSettings.h"
#include "core/ProjectModel.h"
#include "ui/editors/ResourceEditorWindow.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace gmide {

// ============================================================================
// Exact 1:1 Sprite Properties Editor (TSpriteForm: 597x334 GMS / 597x327 GM8)
// ============================================================================
class SpriteEditorForm : public ResourceEditorWindow {
    Q_OBJECT
public:
    SpriteEditorForm(const QString& resourceKey,
                     const SpriteResource& sprite,
                     const Project* project,
                     const AppSettings& settings,
                     QWidget* parent = nullptr);

    QSize sizeHint() const override;
    int liveOverlayPriority() const override { return 5; }
    void applyLiveEditsTo(Project& snapshot) const override;
    void onProjectResourceRenamed(ResourceCategory cat, const QString& oldName, const QString& newName) override;
    bool onProjectResourceDeleted(ResourceCategory cat, const QString& name) override;

signals:
    void spriteCommitted(const QString& oldName, const SpriteResource& updated);

protected:
    bool validateAndCommit() override;

private:
    class SpritePreviewCanvas;

    void refreshUiFromWorking();
    void onLoadSprite();
    void onSaveSprite();
    void onEditSprite();
    void onModifyMask();
    void onCenterOrigin();

    QString m_originalName;
    SpriteResource m_working;
    const Project* m_project = nullptr;
    AppSettings m_settings;
    bool m_isGms = true;
    int m_showFrame = 0;
    bool m_syncing = false;

    QLineEdit* m_nameEdit = nullptr;
    QLabel* m_widthLabel = nullptr;
    QLabel* m_heightLabel = nullptr;
    QLabel* m_numLabel = nullptr;
    QPushButton* m_prevBtn = nullptr;
    QLabel* m_frameLabel = nullptr;
    QPushButton* m_nextBtn = nullptr;

    QLineEdit* m_originXEdit = nullptr;
    QLineEdit* m_originYEdit = nullptr;

    QCheckBox* m_preciseCheck = nullptr;
    QCheckBox* m_sepMasksCheck = nullptr;
    QLabel* m_modifiedLabel = nullptr;

    // GMS Texture Settings
    QCheckBox* m_hTileCheck = nullptr;
    QCheckBox* m_vTileCheck = nullptr;
    QCheckBox* m_for3DCheck = nullptr;
    QComboBox* m_texGroupCombo = nullptr;

    SpritePreviewCanvas* m_preview = nullptr;
};

} // namespace gmide

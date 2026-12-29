#pragma once

#include "core/ProjectModel.h"
#include "skin/VclWindowFrame.h"

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QScrollArea;
class QSlider;

namespace gmide {

// ============================================================================
// Exact 1:1 Collision Mask Properties Dialog (TMaskForm, 597x327 client)
// ============================================================================
class MaskEditorDialog : public VclDialog {
    Q_OBJECT
public:
    explicit MaskEditorDialog(const SpriteResource& sprite, QWidget* parent = nullptr);

    SpriteResource resultSprite() const { return m_working; }

private:
    class MaskPreviewCanvas;

    void refreshFieldsAndPreview();
    void applyManualBBoxFromEdits();

    SpriteResource m_working;
    int m_frameIndex = 0;
    int m_zoom = 1;
    bool m_showMask = true;
    bool m_syncing = false;

    QLabel* m_frameLabel = nullptr;
    QPushButton* m_prevBtn = nullptr;
    QPushButton* m_nextBtn = nullptr;
    QCheckBox* m_showMaskCheck = nullptr;

    QRadioButton* m_autoBtn = nullptr;
    QRadioButton* m_fullBtn = nullptr;
    QRadioButton* m_manualBtn = nullptr;
    QLineEdit* m_leftEdit = nullptr;
    QLineEdit* m_rightEdit = nullptr;
    QLineEdit* m_topEdit = nullptr;
    QLineEdit* m_bottomEdit = nullptr;

    QCheckBox* m_sepMasksCheck = nullptr;
    QSlider* m_tolSlider = nullptr;
    QLineEdit* m_tolEdit = nullptr;

    QRadioButton* m_preciseBtn = nullptr;
    QRadioButton* m_rectBtn = nullptr;
    QRadioButton* m_ellipseBtn = nullptr;
    QRadioButton* m_diamondBtn = nullptr;

    MaskPreviewCanvas* m_preview = nullptr;
};

} // namespace gmide

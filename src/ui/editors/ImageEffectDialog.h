#pragma once

#include "skin/VclWindowFrame.h"

#include <QColor>
#include <QImage>
#include <functional>

class QCheckBox;
class QLineEdit;
class QRadioButton;
class QScrollArea;
class QSlider;
class QToolButton;

namespace gmide {

// ============================================================================
// Exact 1:1 Delphi TChangeForm (450px client width, live Original vs New preview)
// Covers all 23 Transform & Image menu operations across Sprite & Image Editors.
// ============================================================================
class ImageEffectDialog : public VclDialog {
    Q_OBJECT
public:
    enum Mode {
        Shift,
        MirrorFlip,
        Rotate,
        Scale,
        Skew,
        Erase,
        BlackAndWhite,
        Colorize,
        ColorizePartial,
        Intensity,
        Invert,
        MakeOpaque,
        EraseColor,
        SmoothEdges,
        Opacity,
        Fade,
        Blur,
        Sharpen,
        Outline,
        Shadow,
        Glow,
        Buttonize,
        GradientFill
    };

    ImageEffectDialog(Mode mode,
                      const QImage& previewSource,
                      bool allowApplyAll,
                      const QColor& defaultColor1 = QColor(0, 0, 0),
                      const QColor& defaultColor2 = QColor(255, 255, 255),
                      QWidget* parent = nullptr);

    bool applyToAll() const;
    QImage applyTo(const QImage& src) const;

private:
    class PreviewCanvas;
    class HueSwatchBox;
    class ColorSwatchBox;
    class GradientKindButton;

    void refreshPreview();
    void onOriginalPixelClicked(const QColor& c);
    QSlider* makeTrackBar(QWidget* parent, int x, int y, int w, int h, int minV, int maxV, int pos, int freq);
    QLineEdit* makeValueEdit(QWidget* parent, int x, int y, int w, int h, int minV, int maxV, int val);
    void linkSliderAndEdit(QSlider* slider, QLineEdit* edit, int minV, int maxV);

    Mode m_mode;
    QImage m_source;
    bool m_allowApplyAll = false;
    bool m_syncing = false;

    PreviewCanvas* m_origCanvas = nullptr;
    PreviewCanvas* m_newCanvas = nullptr;
    QCheckBox* m_allCheck = nullptr;

    // Shared parameter state across the 23 modes
    QColor m_color1 = Qt::black;
    QColor m_color2 = Qt::white;
    ColorSwatchBox* m_colorBtn1 = nullptr;
    ColorSwatchBox* m_colorBtn2 = nullptr;

    // Shift
    QSlider* m_shiftXBar = nullptr;
    QSlider* m_shiftYBar = nullptr;
    QCheckBox* m_wrapHCheck = nullptr;
    QCheckBox* m_wrapVCheck = nullptr;

    // Mirror/Flip
    QCheckBox* m_mirrorHCheck = nullptr;
    QCheckBox* m_flipVCheck = nullptr;

    // Rotate
    QSlider* m_rotBar = nullptr;
    QLineEdit* m_rotEdit = nullptr;
    QCheckBox* m_clockCheck = nullptr;

    // Scale
    QSlider* m_scaleBar = nullptr;
    QLineEdit* m_scaleEdit = nullptr;
    QCheckBox* m_scaleHCheck = nullptr;
    QCheckBox* m_scaleVCheck = nullptr;

    // Skew
    QSlider* m_skewXBar = nullptr;
    QSlider* m_skewYBar = nullptr;

    // Erase
    QSlider* m_eraseAlphaBar = nullptr;

    // Colorize
    QSlider* m_hueBar = nullptr;
    HueSwatchBox* m_hueBox = nullptr;
    QCheckBox* m_shiftHueCheck = nullptr;

    // Colorize Partial
    QSlider* m_newHueBar = nullptr;
    QSlider* m_oldHueBar = nullptr;
    QSlider* m_tolHueBar = nullptr;
    HueSwatchBox* m_newHueBox = nullptr;
    HueSwatchBox* m_oldHueBox = nullptr;
    QCheckBox* m_shiftPartialCheck = nullptr;

    // Intensity
    QSlider* m_valBar = nullptr;
    QSlider* m_satBar = nullptr;

    // Erase Color (BackGroup)
    QSlider* m_backTolBar = nullptr;

    // Opacity
    QSlider* m_opacityBar = nullptr;
    QCheckBox* m_opacityRelCheck = nullptr;

    // Fade
    QSlider* m_fadeAmtBar = nullptr;

    // Blur
    QRadioButton* m_blurRad[3] = {};
    QCheckBox* m_blurColorsCheck = nullptr;
    QCheckBox* m_blurAlphaCheck = nullptr;

    // Sharpen
    QRadioButton* m_sharpRad[3] = {};
    QCheckBox* m_sharpColorsCheck = nullptr;
    QCheckBox* m_sharpAlphaCheck = nullptr;

    // Outline
    QSlider* m_outlineBar = nullptr;
    QCheckBox* m_outlineInsideCheck = nullptr;
    QCheckBox* m_outlineRemoveCheck = nullptr;
    QCheckBox* m_outlineSmoothCheck = nullptr;

    // Shadow
    QSlider* m_shadowAlphaBar = nullptr;
    QSlider* m_shadowXBar = nullptr;
    QSlider* m_shadowYBar = nullptr;
    QCheckBox* m_shadowSoftCheck = nullptr;

    // Glow
    QSlider* m_glowAlphaBar = nullptr;
    QSlider* m_glowThickBar = nullptr;
    QCheckBox* m_glowInsideCheck = nullptr;

    // Buttonize
    QSlider* m_btnAlphaBar = nullptr;
    QSlider* m_btnThickBar = nullptr;
    QCheckBox* m_btnSmoothCheck = nullptr;

    // Gradient Fill
    QSlider* m_gradAlphaBar = nullptr;
    QCheckBox* m_gradReplaceCheck = nullptr;
    QCheckBox* m_gradChangeAlphaCheck = nullptr;
    int m_gradKind = 1;
    GradientKindButton* m_gradButtons[12] = {};
};

} // namespace gmide

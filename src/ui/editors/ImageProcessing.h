#pragma once

#include "skin/VclWindowFrame.h"

#include <QColor>
#include <QImage>
#include <QRect>
#include <QVector>

class QCheckBox;
class QLineEdit;
class QRadioButton;
class QToolButton;

namespace gmide {

struct SpriteResource;

// ============================================================================
// Shared Visual Helpers (Checkerboard, Pixel Transforms, Effects, Sequences)
// ============================================================================
struct TransparencyBgStyle {
    bool useBlocks = true;
    int blockSize = 12;
    QColor color1 = QColor(192, 192, 192);
    QColor color2 = QColor(153, 153, 153);
    QColor singleColor = QColor(192, 192, 192);
};

// Grid settings matching TGridForm.json
struct GridSettings {
    int hSize = 1;
    int vSize = 1;
    QColor color = QColor(0, 0, 0);
    bool useXor = false;
    bool snapToGrid = false;
};

// Shared global transparency background style across Image/Sprite/Background editors
TransparencyBgStyle& globalTransparencyBgStyle();

// Paints the authentic GameMaker transparency checkerboard or solid color
void paintTransparencyBackground(QPainter& p, const QRect& rect, const TransparencyBgStyle& style = globalTransparencyBgStyle());

// Computes automatic bounding box across sprite frames (alpha > tolerance)
QRect computeSpriteAutoBBox(const SpriteResource& sprite, int frameIndex = -1);

// Renders a sprite frame with darkened collision mask overlay (for TMaskForm)
QImage renderSpriteMaskPreview(const SpriteResource& sprite, int frameIndex, bool showMask);

// GameMaker _stripN sprite file helpers (exact GMS 1.4 / GM8 load & save rules):
//  - Load: loads animated GIF frames or automatically slices horizontally into N frames when
//    the filename ends with _stripN (case-insensitive); optionally returns base name
//    with the _stripN suffix removed.
//  - Save: suggests "<name>_stripN.png" when N > 1 ("<name>.png" for N == 1), ensures multi-frame
//    save paths carry "_stripN", and stitches frames horizontally into a PNG strip.
QVector<QImage> loadSpriteFramesFromFile(const QString& filePath, QString* cleanBaseNameOut = nullptr);
QString defaultSpriteStripFileName(const QString& spriteName, int frameCount);
QString normalizeSpriteStripSavePath(const QString& chosenPath, int frameCount);
bool saveSpriteStripPng(const QString& filePath, const QVector<QImage>& frames);

namespace ImageOps {

// Anchor index matching Delphi TResizeDialog Corner1..Corner9:
//   7=TopLeft, 8=Top, 9=TopRight
//   4=Left,    5=Center, 6=Right
//   1=BotLeft, 2=Bottom, 3=BotRight
QImage shift(const QImage& src, int dx, int dy, bool wrap);
QImage shift(const QImage& src, int dx, int dy, bool wrapH, bool wrapV);
QImage mirrorHorizontal(const QImage& src);
QImage flipVertical(const QImage& src);
QImage rotate(const QImage& src, double degrees, bool resizeToFit = false, bool smooth = true);
QImage scale(const QImage& src, double sx, double sy, bool smooth = true);
QImage skew(const QImage& src, double hPixels, double vPixels, bool smooth = true);
QImage resizeCanvas(const QImage& src, int newW, int newH, int anchorCorner);
QImage stretch(const QImage& src, int newW, int newH, int qualityLevel);
QImage trim(const QImage& src, int borderMargin = 0);

// Color & alpha image effects (legacy + exact TChangeForm parameter variants)
QImage eraseFill(const QImage& src, const QColor& color, int alpha255);
QImage blackAndWhite(const QImage& src);
QImage colorize(const QImage& src, int hueDegrees);
QImage colorizeGms(const QImage& src, int hue255, bool shiftHue);
QImage colorizePartial(const QImage& src, int hueShiftDegrees, double satScale);
QImage colorizePartialGms(const QImage& src, int newHue255, int oldHue255, int tolerance128, bool shiftHue);
QImage intensity(const QImage& src, int brightnessDelta, int saturationDelta);
QImage intensityGms(const QImage& src, int value255, int saturation255);
QImage invert(const QImage& src);
QImage makeOpaque(const QImage& src);
QImage eraseColor(const QImage& src, const QColor& target, int tolerance);
QImage smoothEdges(const QImage& src);
QImage setOpacity(const QImage& src, int alphaValue, bool relative);
QImage setAlphaFromImage(const QImage& src, const QImage& alphaMask);
QImage fade(const QImage& src, const QColor& targetColor, double amount01);
QImage blur(const QImage& src, int radius);
QImage blurGms(const QImage& src, int level0to2, bool blurColors, bool blurAlpha);
QImage sharpen(const QImage& src, double strength);
QImage sharpenGms(const QImage& src, int level0to2, bool sharpenColors, bool sharpenAlpha);
QImage outline(const QImage& src, const QColor& color, int thickness, bool inside, bool smooth);
QImage outlineGms(const QImage& src, const QColor& color, int thickness, bool inside, bool removeImage, bool smooth);
QImage shadow(const QImage& src, const QColor& color, int dx, int dy, double opacity01, bool smooth);
QImage glow(const QImage& src, const QColor& color, int radius, bool inside);
QImage glowGms(const QImage& src, const QColor& color, int alpha255, int thickness, bool inside);
QImage buttonize(const QImage& src, int thickness, bool smooth);
QImage buttonizeGms(const QImage& src, const QColor& color, int alpha255, int thickness, bool smooth);
QImage gradientFill(const QImage& src, const QColor& c1, const QColor& c2, int direction, bool preserveAlpha);
QImage gradientFillGms(const QImage& src, const QColor& c1, const QColor& c2, int alpha255, int kind0to11, bool replace, bool changeTransparency);
QImage premultiplyAlpha(const QImage& src);

// Animation sequence generators (operating on frame arrays)
QVector<QImage> setLength(const QVector<QImage>& frames, int newLength);
QVector<QImage> stretchAnimation(const QVector<QImage>& frames, int newLength);
QVector<QImage> reverseFrames(const QVector<QImage>& frames);
QVector<QImage> addReverseFrames(const QVector<QImage>& frames);
QVector<QImage> translationSequence(const QImage& base, int frameCount, int dx, int dy);
QVector<QImage> rotationSequence(const QImage& base, int frameCount, bool clockwise, double totalDegrees = 360.0);
QVector<QImage> colorizeSequence(const QImage& base, int frameCount, int startHue, int endHue);
QVector<QImage> fadeToColorSequence(const QImage& base, int frameCount, const QColor& color);
QVector<QImage> disappearSequence(const QImage& base, int frameCount);
QVector<QImage> shrinkGrowSequence(const QImage& base, int frameCount, bool grow, int anchorMode);
QVector<QImage> flattenRaiseSequence(const QImage& base, int frameCount, bool raise, int edgeMode);
QVector<QImage> overlaySequence(const QVector<QImage>& frames, const QImage& overlay);
QVector<QImage> morphSequence(const QImage& fromImg, const QImage& toImg, int frameCount);

} // namespace ImageOps

// ============================================================================
// Exact 1:1 TResizeDialog (265x279 client, 9-corner anchor glyphs + quality)
// Used for both "Resize Canvas..." and "Stretch..." in Image/Sprite editors
// ============================================================================
class ResizeCanvasDialog : public VclDialog {
    Q_OBJECT
public:
    enum Mode { ResizeCanvas, StretchImage };

    ResizeCanvasDialog(Mode mode,
                       int currentWidth,
                       int currentHeight,
                       bool showMaintainOrigin,
                       QWidget* parent = nullptr);

    int newWidth() const { return m_newW; }
    int newHeight() const { return m_newH; }
    int anchorCorner() const { return m_anchor; } // 1..9 matching Corner1..Corner9
    int qualityLevel() const { return m_quality; } // 0..4
    bool maintainOrigin() const;

private:
    void syncFromPixels(bool widthChanged);
    void syncFromPercent(bool widthChanged);

    Mode m_mode;
    int m_origW = 32;
    int m_origH = 32;
    int m_newW = 32;
    int m_newH = 32;
    int m_anchor = 5;
    int m_quality = 1;
    bool m_updating = false;

    QLineEdit* m_wPerc = nullptr;
    QLineEdit* m_hPerc = nullptr;
    QLineEdit* m_wPix = nullptr;
    QLineEdit* m_hPix = nullptr;
    QCheckBox* m_aspectCheck = nullptr;
    QCheckBox* m_originCheck = nullptr;
    QRadioButton* m_qualRad[5] = {};
    QToolButton* m_cornerBtn[9] = {};
};

// Exact 1:1 TTranspForm (253x182 client) for "Set Transparency Background..."
class TransparencyBgDialog : public VclDialog {
    Q_OBJECT
public:
    explicit TransparencyBgDialog(const TransparencyBgStyle& current, QWidget* parent = nullptr);
    TransparencyBgStyle resultStyle() const { return m_style; }

private:
    TransparencyBgStyle m_style;
};

// Exact 1:1 TGridForm (344x163 client) for "Grid Settings..."
class GridSettingsDialog : public VclDialog {
    Q_OBJECT
public:
    explicit GridSettingsDialog(const GridSettings& current, QWidget* parent = nullptr);
    GridSettings resultSettings() const { return m_settings; }

private:
    GridSettings m_settings;
};

// Exact 1:1 TValuesDialog (233px wide, 1..3 rows) replacing all QInputDialog numeric prompts
class ProvideValuesDialog : public VclDialog {
    Q_OBJECT
public:
    struct FieldSpec {
        QString label;
        int initialValue = 0;
        int minValue = -1000000;
        int maxValue = 1000000;
    };

    ProvideValuesDialog(const QString& title,
                        const QVector<FieldSpec>& fields,
                        QWidget* parent = nullptr);

    int value(int index) const;

    static bool askOne(QWidget* parent,
                       const QString& title,
                       const QString& label,
                       int initialValue,
                       int minValue,
                       int maxValue,
                       int* outValue);

    static bool askTwo(QWidget* parent,
                       const QString& title,
                       const FieldSpec& f1,
                       const FieldSpec& f2,
                       int* out1,
                       int* out2);

    static bool askThree(QWidget* parent,
                         const QString& title,
                         const FieldSpec& f1,
                         const FieldSpec& f2,
                         const FieldSpec& f3,
                         int* out1,
                         int* out2,
                         int* out3);

private:
    QVector<QLineEdit*> m_edits;
    QVector<FieldSpec> m_specs;
};

// VclDialog multi-line text prompt (used by Image Editor Text tool)
class VclTextPromptDialog : public VclDialog {
    Q_OBJECT
public:
    VclTextPromptDialog(const QString& title,
                        const QString& label,
                        QWidget* parent = nullptr,
                        const QString& initialText = QString(),
                        bool singleLine = false);
    QString text() const { return m_text; }

private:
    QString m_text;
};

} // namespace gmide

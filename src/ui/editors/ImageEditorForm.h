#pragma once

#include "skin/VclWindowFrame.h"
#include "ui/editors/ImageEffectDialog.h"
#include "ui/editors/ImageProcessing.h"

#include <QColor>
#include <QFont>
#include <QImage>
#include <QPoint>
#include <QRect>
#include <QVector>

class QAction;
class QCheckBox;
class QGroupBox;
class QLabel;
class QMenuBar;
class QRadioButton;
class QScrollArea;
class QSpinBox;
class QStatusBar;
class QToolBar;
class QToolButton;

namespace gmide {

// ============================================================================
// Exact 1:1 Built-in Image Editor (TImageEditorForm, 874x717 client)
// Supports single-image editing (Background) AND multi-frame sprite subimages
// with Previous/Next navigation and Onion Skinning (Forward/Backwards 0..4).
// ============================================================================
class ImageEditorForm : public VclDialog {
    Q_OBJECT
public:
    enum Tool {
        ToolPaint = 0,
        ToolSpray,
        ToolErase,
        ToolGetColor,
        ToolLine,
        ToolPolygon,
        ToolRectangle,
        ToolEllipse,
        ToolRoundRect,
        ToolSelectRect,
        ToolFill,
        ToolColorChange,
        ToolText,
        ToolSelectWand,
        ToolSelectSpray
    };

    // Single-image constructor (Background Editor)
    ImageEditorForm(const QImage& image, const QString& title, QWidget* parent = nullptr);

    // Multi-frame constructor (Sprite Strip Editor)
    ImageEditorForm(const QVector<QImage>& frames, int startFrame, const QString& title, QWidget* parent = nullptr);

    QImage resultImage() const;
    QVector<QImage> resultFrames() const { return m_frames; }
    int currentFrameIndex() const { return m_currentFrame; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    class PixelCanvas;
    class ColorSwatchWidget;
    class PaletteGridWidget;
    class SpectrumWidget;
    class ValueSliderBar;
    class PreviewThumbWidget;

    void initUi(const QString& title);
    void buildMenusAndToolBar();
    void buildLeftPanel(QWidget* parent);
    void buildRightPanel(QWidget* parent);
    void updateToolOptionVisibility();
    void setActiveTool(Tool tool);
    void setRightEraseMode(bool on);
    void notifyToolOptionChanged();
    void setStatusHintOverride(const QString& hint);

    // Document & Undo/Redo
    QImage& activeImage();
    const QImage& activeImage() const;
    void pushUndoSnapshot();
    void undo();
    void redo();
    void updateUndoRedoUi();
    void updatePreviewAndStatus(const QPoint& hoverPx = QPoint(-1, -1));
    void switchFrame(int newIndex);

    // Edit & clipboard
    void commitFloatingSelection();
    void cancelSelection();
    void selectAll();
    void deleteSelection();
    void cutSelection();
    void copySelection();
    void pasteFromClipboard();
    void pasteFromFile();
    void eraseToLeftColor();

    // File operations
    void onNewImage();
    void onOpenImage();
    void onSavePng();
    void onSavePalette();
    void onLoadPalette();

    // View operations
    void setZoom(int zoom);
    void stepZoom(int direction);
    void onGridSettings();
    void onTransparencyBackground();
    void onToggleScratchPage();

    // Transform & Image Effect operations
    void applyTransformOrEffect(const std::function<QImage(const QImage&)>& fn);
    void runEffectDialog(ImageEffectDialog::Mode mode);
    void onShift();
    void onMirrorFlip();
    void onRotate();
    void onScale();
    void onSkew();
    void onResizeCanvas();
    void onStretchImage();
    void onTrimImage();
    void onColorize();
    void onColorizePartial();
    void onIntensity();
    void onEraseColor();
    void onOpacityEffect();
    void onSetAlphaFromFile();
    void onFade();
    void onBlur();
    void onSharpen();
    void onOutline();
    void onShadow();
    void onGlow();
    void onButtonize();
    void onGradientFill();

    // Multi-frame storage (size 1 in single-image mode)
    QString m_baseTitle;
    bool m_multiFrame = false;
    QVector<QImage> m_frames;
    int m_currentFrame = 0;
    bool m_scratchMode = false;
    QImage m_scratchImage;
    bool m_dirty = false;
    bool m_acceptedClose = false;

    // Undo / Redo per current frame (stores full image + frame index)
    struct UndoEntry {
        int frameIndex = 0;
        QImage image;
    };
    QVector<UndoEntry> m_undoStack;
    QVector<UndoEntry> m_redoStack;

    // Drawing state
    Tool m_tool = ToolPaint;
    QColor m_leftColor = Qt::black;
    QColor m_rightColor = Qt::white;
    bool m_rightEraseMode = false; // Right-click EraseBtn toggles right-mouse erasing in Paint tool
    int m_opacity = 255;
    bool m_replaceMode = false; // false=Blend, true=Replace
    int m_brushSizeIdx = 0;     // 0..5 (Paint masks 1..16, Spray 4..64, SelectSpray radius 1..32)
    int m_hardness = 128;       // 0..255
    int m_shapeMode = 1;        // 0=Outline, 1=Outline+Fill, 2=Filled
    bool m_shapeAA = false;
    int m_lineStyle = 0;        // 0=Straight, 1=ArrowRight, 2=ArrowLeft, 3=DoubleArrow
    bool m_lineAA = false;
    int m_tolerance = 0;        // 0..64
    bool m_colorOnly = false;
    QFont m_textFont = QFont(QStringLiteral("Arial"), 12);
    int m_textAlign = 0;        // 0=Left, 1=Center, 2=Right
    QString m_statusHintOverride;

    // Onion skin state
    int m_onionAlpha = 64;
    int m_onionForward = 0;
    int m_onionBackwards = 0;

    // View state (GMS 1.4 starts at 100% zoom = 1)
    int m_zoom = 1;
    bool m_showGrid = false;
    GridSettings m_gridSettings;
    bool m_showPreview = true;
    bool m_panning = false;
    bool m_spaceDown = false;
    QPoint m_panLastGlobal;
    QVector<QColor> m_palette;

    // UI pointers
    QMenuBar* m_menuBar = nullptr;
    QToolBar* m_toolBar = nullptr;
    QStatusBar* m_statusBar = nullptr;
    QLabel* m_sbHint = nullptr;
    QLabel* m_sbPos = nullptr;
    QLabel* m_sbZoom = nullptr;
    QLabel* m_sbSize = nullptr;
    QLabel* m_sbMemory = nullptr;

    QWidget* m_leftPanel = nullptr;
    QToolButton* m_toolBtns[15] = {};
    QGroupBox* m_sizeGroup = nullptr;
    QGroupBox* m_hardnessGroup = nullptr;
    QGroupBox* m_shapeGroup = nullptr;
    QGroupBox* m_lineGroup = nullptr;
    QGroupBox* m_fillGroup = nullptr;
    QGroupBox* m_fontGroup = nullptr;
    QToolButton* m_fontBtn = nullptr;

    ColorSwatchWidget* m_leftSwatch = nullptr;
    ColorSwatchWidget* m_rightSwatch = nullptr;
    PaletteGridWidget* m_paletteGrid = nullptr;
    QSpinBox* m_alphaSpin = nullptr;
    ValueSliderBar* m_alphaBar = nullptr;
    QGroupBox* m_onionGroup = nullptr;
    QGroupBox* m_previewBox = nullptr;
    PreviewThumbWidget* m_previewThumb = nullptr;

    QScrollArea* m_canvasScroll = nullptr;
    PixelCanvas* m_canvas = nullptr;

    QAction* m_actPrev = nullptr;
    QAction* m_actNext = nullptr;
    QAction* m_actUndo = nullptr;
    QAction* m_actRedo = nullptr;
    QAction* m_actGrid = nullptr;
    QAction* m_actPreview = nullptr;
    QAction* m_actScratch = nullptr;
};

} // namespace gmide

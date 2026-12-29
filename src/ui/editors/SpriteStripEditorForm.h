#pragma once

#include "core/ProjectModel.h"
#include "skin/VclWindowFrame.h"
#include "ui/editors/ImageEffectDialog.h"

#include <QColor>
#include <QImage>
#include <QVector>

class QAction;
class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QMenuBar;
class QStatusBar;
class QTimer;
class QToolBar;

namespace gmide {

// ============================================================================
// Exact 1:1 Sprite Strip Editor (TSpriteEditorForm, 663x635 client)
// ============================================================================
class SpriteStripEditorForm : public VclDialog {
    Q_OBJECT
public:
    SpriteStripEditorForm(const SpriteResource& sprite,
                          const Project* project,
                          QWidget* parent = nullptr);

    QVector<QImage> resultFrames() const { return m_frames; }
    int resultOriginX() const { return m_originX; }
    int resultOriginY() const { return m_originY; }

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    class AnimPreviewWidget;

    void buildMenusAndToolBar();
    void pushUndo();
    void undo();
    void redo();
    void rebuildImageGrid(int selectRow = -1);
    void updateStatusAndPreview();
    int selectedIndex() const;

    void applyAllFrames(const std::function<QImage(const QImage&)>& fn);
    void runEffectDialog(ImageEffectDialog::Mode mode,
                         const QColor& defaultColor1 = QColor(0, 0, 0),
                         const QColor& defaultColor2 = QColor(255, 255, 255));

    // File actions
    void onNewSprite();
    void onCreateFromFile();
    void onAddFromFile();
    void onSaveStripPng();
    void onCreateFromStrip();
    void onAddFromStrip();

    // Edit actions
    void onCut();
    void onCopy();
    void onPaste();
    void onEraseSelected();
    void onDeleteSelected();
    void onMoveLeft();
    void onMoveRight();
    void onAddEmpty();
    void onInsertEmpty();
    void onEditSelectedImage();

    // Transform / Images / Animation actions
    void onShift();
    void onMirrorFlip();
    void onRotate();
    void onScale();
    void onSkew();
    void onResizeCanvas();
    void onStretch();
    void onTrim();

    QVector<QImage> m_frames;
    int m_originX = 0;
    int m_originY = 0;
    const Project* m_project = nullptr;
    QString m_spriteName;
    bool m_dirty = false;
    bool m_acceptedClose = false;

    QVector<QVector<QImage>> m_undoStack;
    QVector<QVector<QImage>> m_redoStack;

    // Preview state
    QTimer* m_previewTimer = nullptr;
    int m_previewFrame = 0;
    QColor m_previewBgColor = QColor(58, 58, 58);
    bool m_useCustomBgColor = false;
    QImage m_previewBgImage;
    bool m_previewStretchBg = false;

    QMenuBar* m_menuBar = nullptr;
    QToolBar* m_toolBar = nullptr;
    QStatusBar* m_statusBar = nullptr;
    QLabel* m_sbCount = nullptr;
    QLabel* m_sbSize = nullptr;
    QLabel* m_sbMemory = nullptr;

    QCheckBox* m_showPreviewCheck = nullptr;
    QWidget* m_previewContainer = nullptr;
    AnimPreviewWidget* m_animPreview = nullptr;
    QLineEdit* m_speedEdit = nullptr;
    QLabel* m_bgNameLbl = nullptr;
    QCheckBox* m_stretchBgCheck = nullptr;
    QListWidget* m_imageView = nullptr;

    QAction* m_actUndo = nullptr;
    QAction* m_actRedo = nullptr;
};

} // namespace gmide

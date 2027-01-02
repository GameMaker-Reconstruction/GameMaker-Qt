#include "ui/editors/SpriteStripEditorForm.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"
#include "ui/dialogs/KeyBindingsRuntime.h"
#include "ui/editors/DnDActionWidgets.h"
#include "ui/editors/ImageEditorForm.h"
#include "ui/editors/ImageEffectDialog.h"
#include "ui/editors/ImageProcessing.h"
#include "ui/editors/StripImportDialog.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QColorDialog>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

namespace gmide {

class SpriteStripEditorForm::AnimPreviewWidget : public QWidget {
public:
    explicit AnimPreviewWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setMinimumSize(105, 105);
    }

    void setState(const QImage& frame,
                  const QColor& bgCol,
                  bool customBgCol,
                  const QImage& bgImg,
                  bool stretch,
                  bool visible) {
        m_frame = frame;
        m_bgCol = bgCol;
        m_customBgCol = customBgCol;
        m_bgImg = bgImg;
        m_stretch = stretch;
        m_show = visible;
        if (!m_frame.isNull()) {
            setMinimumSize(qMax(105, m_frame.width() + 4), qMax(105, m_frame.height() + 4));
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const QColor baseBg = m_customBgCol
                                  ? m_bgCol
                                  : (SkinManager::instance().isDarkSkin() ? QColor(58, 58, 58) : QColor(240, 240, 240));
        p.fillRect(rect(), baseBg);
        if (!m_show) return;
        if (!m_bgImg.isNull()) {
            if (m_stretch) p.drawImage(rect(), m_bgImg);
            else p.drawImage(0, 0, m_bgImg);
        }
        if (!m_frame.isNull()) {
            // Exact GMS 1.4 preview: flush top-left (1,1) with transparency checkerboard strictly under sprite
            const QRect imgRect(1, 1, m_frame.width(), m_frame.height());
            if (!m_customBgCol && m_bgImg.isNull()) {
                paintTransparencyBackground(p, imgRect);
            }
            p.drawImage(1, 1, m_frame);
        }
    }

private:
    QImage m_frame;
    QColor m_bgCol = QColor(58, 58, 58);
    bool m_customBgCol = false;
    QImage m_bgImg;
    bool m_stretch = false;
    bool m_show = false;
};

SpriteStripEditorForm::SpriteStripEditorForm(const SpriteResource& sprite,
                                             const Project* project,
                                             QWidget* parent)
    : VclDialog(parent, VclTitleBar::AllButtons, true),
      m_frames(sprite.frames),
      m_originX(sprite.originX),
      m_originY(sprite.originY),
      m_project(project),
      m_spriteName(sprite.name) {
    setWindowTitle(tr("Sprite Editor: %1").arg(sprite.name));
    setWindowIcon(SkinManager::instance().appIcon());
    // Exact TSpriteEditorForm.json 663x635 client size
    resize(663, 635);
    setMinimumSize(480, 420);

    auto* outer = new QVBoxLayout(contentWidget());
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    buildMenusAndToolBar();
    outer->addWidget(m_menuBar, 0);
    outer->addWidget(m_toolBar, 0);

    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    const QString flatEdit = dark
        ? QStringLiteral("QLineEdit { background-color: #212121; color: #FFFFFF; border: 1px solid #303030; padding: 0px 3px; }")
        : QStringLiteral("QLineEdit { padding: 0px 2px; }");
    const QString boxReadout = dark
        ? QStringLiteral("QLabel { background-color: #212121; color: #FFFFFF; border: 1px solid #ACA899; padding: 0px 2px; }")
        : QStringLiteral("QLabel { background-color: #FFFFFF; color: #000000; border: 1px solid #7A7A7A; padding: 0px 2px; }");

    // --- Center Splitter (Panel1 129px | ImageView alClient) ---
    auto* split = new QSplitter(Qt::Horizontal, this);
    split->setHandleWidth(3);
    split->setChildrenCollapsible(false);

    // Left Panel1 (exact 129px width)
    auto* leftPanel = new QWidget(split);
    leftPanel->setMinimumWidth(129);
    auto* lLay = new QVBoxLayout(leftPanel);
    lLay->setContentsMargins(0, 0, 0, 0);
    lLay->setSpacing(0);

    auto* topBar = new QWidget(leftPanel);
    topBar->setFixedHeight(31);
    m_showPreviewCheck = new QCheckBox(tr("Show Preview"), topBar);
    m_showPreviewCheck->setGeometry(8, 8, 110, 17);
    lLay->addWidget(topBar, 0);

    // Everything below Show Preview lives inside m_previewContainer and is hidden when unchecked (1:1 GMS)
    m_previewContainer = new QWidget(leftPanel);
    auto* pcLay = new QVBoxLayout(m_previewContainer);
    pcLay->setContentsMargins(0, 0, 0, 0);
    pcLay->setSpacing(0);

    auto* previewScroll = new QScrollArea(m_previewContainer);
    previewScroll->setWidgetResizable(true);
    previewScroll->setStyleSheet(dark
        ? QStringLiteral("QScrollArea { background-color: #3A3A3A; border: 1px solid #ACA899; }")
        : QStringLiteral("QScrollArea { background-color: #F0F0F0; border: 1px solid #808080; }"));
    m_animPreview = new AnimPreviewWidget(previewScroll);
    previewScroll->setWidget(m_animPreview);
    pcLay->addWidget(previewScroll, 1);

    // Bottom PreviewPanel (exact 129x167 coordinates from TSpriteEditorForm.json)
    auto* prevPanel = new QWidget(m_previewContainer);
    prevPanel->setFixedSize(129, 167);

    auto* spLbl = new QLabel(tr("Speed:"), prevPanel);
    spLbl->setGeometry(14, 10, 38, 15);
    m_speedEdit = new QLineEdit(QStringLiteral("30"), prevPanel);
    m_speedEdit->setGeometry(56, 8, 57, 19);
    m_speedEdit->setValidator(new QIntValidator(1, 1000, m_speedEdit));
    m_speedEdit->setStyleSheet(flatEdit);

    auto* warnLbl = new QLabel(tr("This is not the speed in the game! Use only for preview."), prevPanel);
    warnLbl->setWordWrap(true);
    warnLbl->setGeometry(4, 30, 121, 38);

    auto* colBtn = new QPushButton(tr("Background Color"), prevPanel);
    colBtn->setGeometry(8, 71, 113, 25);

    auto* bgLbl = new QLabel(tr("Background:"), prevPanel);
    bgLbl->setGeometry(8, 99, 75, 14);
    m_bgNameLbl = new QLabel(tr("No Background"), prevPanel);
    m_bgNameLbl->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    m_bgNameLbl->setGeometry(8, 118, 86, 21);
    m_bgNameLbl->setStyleSheet(boxReadout);

    auto* bgMenuBtn = new QToolButton(prevPanel);
    bgMenuBtn->setGeometry(96, 118, 25, 21);
    bgMenuBtn->setIconSize(QSize(16, 16));
    bgMenuBtn->setIcon(skin.dfmGlyph(QStringLiteral(
        "TSpriteEditorForm_SpriteEditorForm_TPanel_Panel1_TPanel_PreviewPanel_TSpeedButton_BackgroundMenu_Glyph_Data.png")));

    m_stretchBgCheck = new QCheckBox(tr("Stretch background"), prevPanel);
    m_stretchBgCheck->setGeometry(8, 146, 118, 17);

    pcLay->addWidget(prevPanel, 0);
    m_previewContainer->setVisible(false); // Hidden by default when Show Preview is unchecked
    lLay->addWidget(m_previewContainer, 1);

    auto* emptySpacer = new QWidget(leftPanel);
    emptySpacer->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    lLay->addWidget(emptySpacer, 1);
    split->addWidget(leftPanel);

    // Right ImageView (exact borderless TListView multi-frame icon strip matching GMS 1.4)
    m_imageView = new QListWidget(split);
    m_imageView->setFrameShape(QFrame::NoFrame);
    m_imageView->setStyleSheet(dark
        ? QStringLiteral("QListWidget { background-color: #151515; border: none; }"
                         "QListWidget::item { padding: 2px 4px; }"
                         "QListWidget::item:selected { background-color: #0078D7; color: #FFFFFF; }")
        : QStringLiteral("QListWidget { background-color: #FFFFFF; border: none; }"));
    m_imageView->setViewMode(QListView::IconMode);
    m_imageView->setResizeMode(QListView::Adjust);
    m_imageView->setMovement(QListView::Static);
    m_imageView->setSpacing(12);
    m_imageView->setUniformItemSizes(false);
    split->addWidget(m_imageView);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setSizes({129, 531});

    outer->addWidget(split, 1);

    // Bottom StatusBar1 (exact Height=20, matching GMS: Frames | Size | Memory)
    m_statusBar = new QStatusBar(this);
    m_statusBar->setFixedHeight(20);
    m_sbCount = new QLabel(m_statusBar);
    m_sbSize = new QLabel(m_statusBar);
    m_sbMemory = new QLabel(m_statusBar);
    m_sbCount->setMinimumWidth(90);
    m_sbSize->setMinimumWidth(110);
    m_sbMemory->setMinimumWidth(110);
    m_statusBar->addWidget(m_sbCount);
    m_statusBar->addWidget(m_sbSize);
    m_statusBar->addWidget(m_sbMemory);
    outer->addWidget(m_statusBar, 0);

    applyCurrentSkin();

    // Preview animation timer
    m_previewTimer = new QTimer(this);
    m_previewTimer->setInterval(33);
    connect(m_previewTimer, &QTimer::timeout, this, [this]() {
        if (!m_frames.isEmpty()) {
            m_previewFrame = (m_previewFrame + 1) % m_frames.size();
        }
        updateStatusAndPreview();
    });

    connect(m_showPreviewCheck, &QCheckBox::toggled, this, [this, emptySpacer](bool on) {
        m_previewContainer->setVisible(on);
        emptySpacer->setVisible(!on);
        if (on) m_previewTimer->start();
        else m_previewTimer->stop();
        updateStatusAndPreview();
    });
    connect(m_speedEdit, &QLineEdit::textChanged, this, [this](const QString& s) {
        const int fps = qBound(1, s.toInt(), 1000);
        m_previewTimer->setInterval(qMax(1, 1000 / fps));
    });
    connect(colBtn, &QPushButton::clicked, this, [this]() {
        const QColor c = QColorDialog::getColor(m_previewBgColor, this, tr("Preview Background Color"));
        if (c.isValid()) { m_previewBgColor = c; m_useCustomBgColor = true; updateStatusAndPreview(); }
    });
    connect(bgMenuBtn, &QToolButton::clicked, this, [this, bgMenuBtn]() {
        QMenu menu(this);
        populateResourcePickerMenu(&menu, m_project, ResourceCategory::Backgrounds, true, tr("No Background"),
            [this](const QString& bgName) {
                if (bgName.isEmpty()) {
                    m_previewBgImage = QImage();
                    m_bgNameLbl->setText(tr("No Background"));
                } else if (m_project) {
                    if (const auto* bg = m_project->backgrounds.findByName(bgName)) {
                        m_previewBgImage = bg->image;
                        m_bgNameLbl->setText(bgName);
                    }
                }
                updateStatusAndPreview();
            });
        menu.exec(bgMenuBtn->mapToGlobal(QPoint(0, bgMenuBtn->height())));
    });
    connect(m_stretchBgCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_previewStretchBg = on; updateStatusAndPreview();
    });
    connect(m_imageView, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem*) {
        onEditSelectedImage();
    });

    rebuildImageGrid(0);
    updateStatusAndPreview();
}

void SpriteStripEditorForm::buildMenusAndToolBar() {
    auto& skin = SkinManager::instance();
    m_menuBar = new QMenuBar(this);
    m_toolBar = new QToolBar(this);
    m_toolBar->setIconSize(QSize(16, 16));
    m_toolBar->setFixedHeight(28);
    m_toolBar->setMovable(false);

    // --- File Menu ---
    auto* mFile = m_menuBar->addMenu(tr("&File"));
    auto* aNew = mFile->addAction(skin.toolbarIcon(47), tr("&New..."), QKeySequence::New, this, &SpriteStripEditorForm::onNewSprite);
    auto* aOpen = mFile->addAction(skin.toolbarIcon(1), tr("&Create from File..."), QKeySequence::Open, this, &SpriteStripEditorForm::onCreateFromFile);
    auto* aAddF = mFile->addAction(skin.toolbarIcon(26), tr("&Add from File..."), this, &SpriteStripEditorForm::onAddFromFile);
    mFile->addSeparator();
    auto* aSave = mFile->addAction(skin.toolbarIcon(2), tr("&Save as PNG File..."), QKeySequence::Save, this, &SpriteStripEditorForm::onSaveStripPng);
    mFile->addSeparator();
    mFile->addAction(skin.toolbarIcon(54), tr("Create from Str&ip..."), this, &SpriteStripEditorForm::onCreateFromStrip);
    mFile->addAction(skin.toolbarIcon(53), tr("Add from Stri&p..."), this, &SpriteStripEditorForm::onAddFromStrip);
    mFile->addSeparator();
    auto* aOk = mFile->addAction(skin.toolbarIcon(18), tr("&Close Saving Changes"), [this]() {
        m_acceptedClose = true;
        accept();
    });

    // --- Edit Menu ---
    auto* mEdit = m_menuBar->addMenu(tr("&Edit"));
    m_actUndo = mEdit->addAction(skin.toolbarIcon(4), tr("&Undo"), QKeySequence::Undo, this, &SpriteStripEditorForm::undo);
    m_actRedo = mEdit->addAction(skin.toolbarIcon(60), tr("&Redo"), QKeySequence(QStringLiteral("Ctrl+Shift+Z")), this, &SpriteStripEditorForm::redo);
    m_actUndo->setEnabled(false);
    m_actRedo->setEnabled(false);
    mEdit->addSeparator();
    auto* aCut = mEdit->addAction(skin.toolbarIcon(5), tr("Cu&t"), QKeySequence::Cut, this, &SpriteStripEditorForm::onCut);
    auto* aCopy = mEdit->addAction(skin.toolbarIcon(6), tr("&Copy"), QKeySequence::Copy, this, &SpriteStripEditorForm::onCopy);
    auto* aPaste = mEdit->addAction(skin.toolbarIcon(7), tr("&Paste"), QKeySequence::Paste, this, &SpriteStripEditorForm::onPaste);
    mEdit->addSeparator();
    mEdit->addAction(skin.toolbarIcon(68), tr("&Erase"), this, &SpriteStripEditorForm::onEraseSelected);
    mEdit->addAction(skin.toolbarIcon(65), tr("&Delete"), QKeySequence::Delete, this, &SpriteStripEditorForm::onDeleteSelected);
    mEdit->addSeparator();
    auto* aLeft = mEdit->addAction(skin.toolbarIcon(20), tr("Move &Left"), this, &SpriteStripEditorForm::onMoveLeft);
    auto* aRight = mEdit->addAction(skin.toolbarIcon(21), tr("Move &Right"), this, &SpriteStripEditorForm::onMoveRight);
    mEdit->addSeparator();
    auto* aAddEmpty = mEdit->addAction(skin.toolbarIcon(63), tr("&Add Empty"), this, &SpriteStripEditorForm::onAddEmpty);
    auto* aInsEmpty = mEdit->addAction(skin.toolbarIcon(70), tr("&Insert Empty"), this, &SpriteStripEditorForm::onInsertEmpty);
    mEdit->addSeparator();
    auto* aEdit = mEdit->addAction(skin.toolbarIcon(24), tr("Edi&t..."), this, &SpriteStripEditorForm::onEditSelectedImage);
    mEdit->addSeparator();
    mEdit->addAction(skin.toolbarIcon(108), tr("Set &Transparency Background..."), this, [this]() {
        TransparencyBgDialog dlg(globalTransparencyBgStyle(), this);
        if (dlg.exec() == QDialog::Accepted) {
            globalTransparencyBgStyle() = dlg.resultStyle();
            rebuildImageGrid(selectedIndex());
        }
    });

    // --- Transform Menu ---
    auto* mTrans = m_menuBar->addMenu(tr("&Transform"));
    mTrans->addAction(skin.toolbarIcon(86), tr("&Shift..."), this, &SpriteStripEditorForm::onShift);
    mTrans->addAction(skin.toolbarIcon(83), tr("&Mirror/Flip..."), this, &SpriteStripEditorForm::onMirrorFlip);
    mTrans->addAction(skin.toolbarIcon(84), tr("&Rotate..."), this, &SpriteStripEditorForm::onRotate);
    mTrans->addAction(skin.toolbarIcon(85), tr("Sc&ale..."), this, &SpriteStripEditorForm::onScale);
    mTrans->addAction(skin.toolbarIcon(109), tr("S&kew..."), this, &SpriteStripEditorForm::onSkew);
    mTrans->addSeparator();
    mTrans->addAction(skin.toolbarIcon(81), tr("Resize &Canvas..."), this, &SpriteStripEditorForm::onResizeCanvas);
    mTrans->addAction(skin.toolbarIcon(87), tr("Str&etch..."), this, &SpriteStripEditorForm::onStretch);
    mTrans->addAction(skin.toolbarIcon(75), tr("&Trim..."), this, &SpriteStripEditorForm::onTrim);

    // --- Images Menu (ALL items backed by 1:1 TChangeForm live-preview dialog!) ---
    auto* mImgs = m_menuBar->addMenu(tr("&Images"));
    mImgs->addAction(skin.toolbarIcon(76), tr("Cycle &Left"), [this]() {
        if (m_frames.size() > 1) { pushUndo(); m_frames.append(m_frames.takeFirst()); m_dirty = true; rebuildImageGrid(selectedIndex()); }
    });
    mImgs->addAction(skin.toolbarIcon(77), tr("Cycle &Right"), [this]() {
        if (m_frames.size() > 1) { pushUndo(); m_frames.prepend(m_frames.takeLast()); m_dirty = true; rebuildImageGrid(selectedIndex()); }
    });
    mImgs->addSeparator();
    mImgs->addAction(skin.toolbarIcon(72), tr("Black and &White..."), [this]() { runEffectDialog(ImageEffectDialog::BlackAndWhite); });
    mImgs->addAction(skin.toolbarIcon(74), tr("&Colorize..."), [this]() { runEffectDialog(ImageEffectDialog::Colorize); });
    mImgs->addAction(skin.toolbarIcon(74), tr("C&olorize Partial..."), [this]() { runEffectDialog(ImageEffectDialog::ColorizePartial); });
    mImgs->addAction(skin.toolbarIcon(79), tr("&Intensity..."), [this]() { runEffectDialog(ImageEffectDialog::Intensity); });
    mImgs->addAction(skin.toolbarIcon(101), tr("In&vert..."), [this]() { runEffectDialog(ImageEffectDialog::Invert); });
    mImgs->addSeparator();
    mImgs->addAction(skin.toolbarIcon(99), tr("&Make Opaque..."), [this]() { runEffectDialog(ImageEffectDialog::MakeOpaque); });
    mImgs->addAction(skin.toolbarIcon(100), tr("&Erase a Color..."), [this]() { runEffectDialog(ImageEffectDialog::EraseColor); });
    mImgs->addAction(skin.toolbarIcon(98), tr("&Smooth Edges..."), [this]() { runEffectDialog(ImageEffectDialog::SmoothEdges); });
    mImgs->addAction(skin.toolbarIcon(80), tr("O&pacity..."), [this]() { runEffectDialog(ImageEffectDialog::Opacity); });
    mImgs->addAction(skin.toolbarIcon(112), tr("Set &Alpha from File..."), [this]() {
        const QString p = QFileDialog::getOpenFileName(this, tr("Alpha Mask Image"), QString(), tr("Images (*.png *.bmp *.jpg)"));
        if (!p.isEmpty()) {
            QImage m(p);
            if (!m.isNull()) applyAllFrames([=](const QImage& s) { return ImageOps::setAlphaFromImage(s, m); });
        }
    });
    mImgs->addAction(skin.toolbarIcon(78), tr("&Fade..."), [this]() { runEffectDialog(ImageEffectDialog::Fade, Qt::black); });
    mImgs->addAction(skin.toolbarIcon(73), tr("&Blur..."), [this]() { runEffectDialog(ImageEffectDialog::Blur); });
    mImgs->addAction(skin.toolbarIcon(111), tr("S&harpen..."), [this]() { runEffectDialog(ImageEffectDialog::Sharpen); });
    mImgs->addSeparator();
    mImgs->addAction(skin.toolbarIcon(102), tr("O&utline..."), [this]() { runEffectDialog(ImageEffectDialog::Outline, Qt::black); });
    mImgs->addAction(skin.toolbarIcon(104), tr("Sha&dow..."), [this]() { runEffectDialog(ImageEffectDialog::Shadow, Qt::black); });
    mImgs->addAction(skin.toolbarIcon(103), tr("&Glow..."), [this]() { runEffectDialog(ImageEffectDialog::Glow, Qt::yellow); });
    mImgs->addAction(skin.toolbarIcon(110), tr("B&uttonize..."), [this]() { runEffectDialog(ImageEffectDialog::Buttonize, Qt::white); });
    mImgs->addAction(skin.toolbarIcon(106), tr("G&radient Fill..."), [this]() { runEffectDialog(ImageEffectDialog::GradientFill, Qt::blue, Qt::red); });

    // --- Animation Menu (ALL numeric prompts backed by 1:1 TValuesDialog!) ---
    auto* mAnim = m_menuBar->addMenu(tr("&Animation"));
    mAnim->addAction(tr("Set &Length..."), [this]() {
        if (m_frames.isEmpty()) return;
        int n = m_frames.size();
        if (ProvideValuesDialog::askOne(this, tr("Set Length"), tr("Number of frames:"), m_frames.size(), 1, 1024, &n)) {
            pushUndo(); m_frames = ImageOps::setLength(m_frames, n); m_dirty = true; rebuildImageGrid(0);
        }
    });
    mAnim->addAction(tr("&Stretch..."), [this]() {
        if (m_frames.isEmpty()) return;
        int n = m_frames.size();
        if (ProvideValuesDialog::askOne(this, tr("Stretch Animation"), tr("Number of frames:"), m_frames.size(), 1, 1024, &n)) {
            pushUndo(); m_frames = ImageOps::stretchAnimation(m_frames, n); m_dirty = true; rebuildImageGrid(0);
        }
    });
    mAnim->addSeparator();
    mAnim->addAction(tr("&Reverse"), [this]() {
        if (m_frames.size() > 1) { pushUndo(); m_frames = ImageOps::reverseFrames(m_frames); m_dirty = true; rebuildImageGrid(0); }
    });
    mAnim->addAction(tr("&Add Reverse"), [this]() {
        if (!m_frames.isEmpty()) { pushUndo(); m_frames = ImageOps::addReverseFrames(m_frames); m_dirty = true; rebuildImageGrid(0); }
    });
    mAnim->addSeparator();
    mAnim->addAction(tr("&Translation Sequence..."), [this]() {
        if (m_frames.isEmpty()) return;
        const QImage base = m_frames[qMax(0, selectedIndex())];
        int n = 8, dx = base.width(), dy = 0;
        if (ProvideValuesDialog::askThree(this, tr("Translation Sequence"),
                {tr("Number of frames:"), 8, 2, 256},
                {tr("Horizontal shift:"), base.width(), -2048, 2048},
                {tr("Vertical shift:"), 0, -2048, 2048}, &n, &dx, &dy)) {
            pushUndo();
            m_frames = ImageOps::translationSequence(base, n, dx, dy);
            m_dirty = true; rebuildImageGrid(0);
        }
    });
    auto* mRotSeq = mAnim->addMenu(tr("R&otation Sequence"));
    mRotSeq->addAction(tr("&Clockwise..."), [this]() {
        if (m_frames.isEmpty()) return;
        int n = 8, deg = 360;
        if (ProvideValuesDialog::askTwo(this, tr("Rotation Sequence (Clockwise)"),
                {tr("Number of frames:"), 8, 2, 256},
                {tr("Total rotation:"), 360, 1, 3600}, &n, &deg)) {
            pushUndo(); m_frames = ImageOps::rotationSequence(m_frames[qMax(0, selectedIndex())], n, true, deg); m_dirty = true; rebuildImageGrid(0);
        }
    });
    mRotSeq->addAction(tr("C&ounter-Clockwise..."), [this]() {
        if (m_frames.isEmpty()) return;
        int n = 8, deg = 360;
        if (ProvideValuesDialog::askTwo(this, tr("Rotation Sequence (Counter-Clockwise)"),
                {tr("Number of frames:"), 8, 2, 256},
                {tr("Total rotation:"), 360, 1, 3600}, &n, &deg)) {
            pushUndo(); m_frames = ImageOps::rotationSequence(m_frames[qMax(0, selectedIndex())], n, false, deg); m_dirty = true; rebuildImageGrid(0);
        }
    });
    mAnim->addSeparator();
    mAnim->addAction(tr("&Colorize..."), [this]() {
        if (m_frames.isEmpty()) return;
        int n = 8;
        if (ProvideValuesDialog::askOne(this, tr("Colorize Sequence"), tr("Number of frames:"), 8, 2, 256, &n)) {
            pushUndo(); m_frames = ImageOps::colorizeSequence(m_frames[qMax(0, selectedIndex())], n, 0, 359); m_dirty = true; rebuildImageGrid(0);
        }
    });
    mAnim->addAction(tr("&Fade to Color..."), [this]() {
        if (m_frames.isEmpty()) return;
        const QColor c = QColorDialog::getColor(Qt::black, this, tr("Fade Target Color"));
        if (!c.isValid()) return;
        int n = 8;
        if (ProvideValuesDialog::askOne(this, tr("Fade to Color"), tr("Number of frames:"), 8, 2, 256, &n)) {
            pushUndo(); m_frames = ImageOps::fadeToColorSequence(m_frames[qMax(0, selectedIndex())], n, c); m_dirty = true; rebuildImageGrid(0);
        }
    });
    mAnim->addAction(tr("&Disappear..."), [this]() {
        if (m_frames.isEmpty()) return;
        int n = 8;
        if (ProvideValuesDialog::askOne(this, tr("Disappear"), tr("Number of frames:"), 8, 2, 256, &n)) {
            pushUndo(); m_frames = ImageOps::disappearSequence(m_frames[qMax(0, selectedIndex())], n); m_dirty = true; rebuildImageGrid(0);
        }
    });
    mAnim->addSeparator();
    auto addSubDirs = [&](QMenu* parent, const QString& title, bool secondMode, bool isFlat) {
        auto* sub = parent->addMenu(title);
        const QStringList dirs = isFlat ? QStringList{tr("&Left"), tr("&Right"), tr("&Top"), tr("&Bottom")}
                                        : QStringList{tr("&Center"), tr("&Left"), tr("&Right"), tr("&Top"), tr("&Bottom")};
        for (int i = 0; i < dirs.size(); ++i) {
            sub->addAction(dirs[i], [this, secondMode, isFlat, i]() {
                if (m_frames.isEmpty()) return;
                int n = 8;
                if (!ProvideValuesDialog::askOne(this, tr("Animation Sequence"), tr("Number of frames:"), 8, 2, 256, &n)) return;
                pushUndo();
                const QImage base = m_frames[qMax(0, selectedIndex())];
                m_frames = isFlat ? ImageOps::flattenRaiseSequence(base, n, secondMode, i)
                                  : ImageOps::shrinkGrowSequence(base, n, secondMode, i);
                m_dirty = true;
                rebuildImageGrid(0);
            });
        }
    };
    addSubDirs(mAnim, tr("S&hrink"), false, false);
    addSubDirs(mAnim, tr("&Grow"), true, false);
    addSubDirs(mAnim, tr("Flatte&n"), false, true);
    addSubDirs(mAnim, tr("Ra&ise"), true, true);
    mAnim->addSeparator();
    mAnim->addAction(tr("&Overlay..."), [this]() {
        if (m_frames.isEmpty()) return;
        const QString p = QFileDialog::getOpenFileName(this, tr("Select Overlay Image"), QString(), tr("Images (*.png *.bmp *.jpg)"));
        if (!p.isEmpty()) {
            QImage ov(p);
            if (!ov.isNull()) { pushUndo(); m_frames = ImageOps::overlaySequence(m_frames, ov); m_dirty = true; rebuildImageGrid(0); }
        }
    });
    mAnim->addAction(tr("&Morph..."), [this]() {
        if (m_frames.isEmpty()) return;
        const QString p = QFileDialog::getOpenFileName(this, tr("Select Target Image to Morph To"), QString(), tr("Images (*.png *.bmp *.jpg)"));
        if (p.isEmpty()) return;
        QImage dst(p);
        if (dst.isNull()) return;
        int n = 8;
        if (ProvideValuesDialog::askOne(this, tr("Morph"), tr("Number of frames:"), 8, 2, 256, &n)) {
            pushUndo(); m_frames = ImageOps::morphSequence(m_frames[qMax(0, selectedIndex())], dst, n); m_dirty = true; rebuildImageGrid(0);
        }
    });

    // --- Exact ToolBar1 sequence from TSpriteEditorForm.json ---
    auto* aPremul = new QAction(skin.toolbarIcon(80), tr("Pre-Multiply Alpha"), this);
    connect(aPremul, &QAction::triggered, this, [this]() { applyAllFrames(ImageOps::premultiplyAlpha); });

    m_toolBar->addAction(aOk);
    m_toolBar->addSeparator();
    m_toolBar->addAction(aNew);
    m_toolBar->addAction(aOpen);
    m_toolBar->addAction(aAddF);
    m_toolBar->addAction(aSave);
    m_toolBar->addSeparator();
    m_toolBar->addAction(aInsEmpty);
    m_toolBar->addAction(aAddEmpty);
    m_toolBar->addSeparator();
    m_toolBar->addAction(m_actUndo);
    m_toolBar->addAction(m_actRedo);
    m_toolBar->addSeparator();
    m_toolBar->addAction(aCut);
    m_toolBar->addAction(aCopy);
    m_toolBar->addAction(aPaste);
    m_toolBar->addSeparator();
    m_toolBar->addAction(aLeft);
    m_toolBar->addAction(aRight);
    m_toolBar->addSeparator();
    m_toolBar->addAction(aEdit);
    m_toolBar->addAction(aPremul);

    KeyBindingsRuntime::instance().autoBindFormMenus(QStringLiteral("SpriteEditorForm"), m_menuBar);
}

void SpriteStripEditorForm::pushUndo() {
    m_undoStack.append(m_frames);
    if (m_undoStack.size() > 32) m_undoStack.removeFirst();
    m_redoStack.clear();
    m_actUndo->setEnabled(true);
    m_actRedo->setEnabled(false);
}

void SpriteStripEditorForm::undo() {
    if (m_undoStack.isEmpty()) return;
    m_redoStack.append(m_frames);
    m_frames = m_undoStack.takeLast();
    m_actUndo->setEnabled(!m_undoStack.isEmpty());
    m_actRedo->setEnabled(true);
    rebuildImageGrid(0);
}

void SpriteStripEditorForm::redo() {
    if (m_redoStack.isEmpty()) return;
    m_undoStack.append(m_frames);
    m_frames = m_redoStack.takeLast();
    m_actUndo->setEnabled(true);
    m_actRedo->setEnabled(!m_redoStack.isEmpty());
    rebuildImageGrid(0);
}

int SpriteStripEditorForm::selectedIndex() const {
    return m_imageView ? m_imageView->currentRow() : -1;
}

void SpriteStripEditorForm::rebuildImageGrid(int selectRow) {
    m_imageView->clear();
    // Exact GMS 1.4 thumbnails: render at native 1:1 sprite size (only scale DOWN if > 128px)
    const int rawW = m_frames.isEmpty() ? 32 : m_frames.first().width();
    const int rawH = m_frames.isEmpty() ? 32 : m_frames.first().height();
    const int thumbW = qBound(16, rawW, 128);
    const int thumbH = qBound(16, rawH, 128);
    m_imageView->setIconSize(QSize(thumbW, thumbH));

    for (int i = 0; i < m_frames.size(); ++i) {
        QPixmap pm(thumbW, thumbH);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        const QRect inner(0, 0, thumbW, thumbH);
        paintTransparencyBackground(p, inner);
        if (m_frames[i].width() <= thumbW && m_frames[i].height() <= thumbH) {
            p.drawImage((thumbW - m_frames[i].width()) / 2,
                        (thumbH - m_frames[i].height()) / 2, m_frames[i]);
        } else {
            const QImage scaled = m_frames[i].scaled(thumbW, thumbH, Qt::KeepAspectRatio, Qt::FastTransformation);
            p.drawImage((thumbW - scaled.width()) / 2,
                        (thumbH - scaled.height()) / 2, scaled);
        }
        p.end();

        auto* item = new QListWidgetItem(QIcon(pm), tr("image %1").arg(i), m_imageView);
        item->setTextAlignment(Qt::AlignHCenter);
    }

    if (m_imageView->count() > 0) {
        const int r = (selectRow >= 0 && selectRow < m_imageView->count()) ? selectRow : 0;
        m_imageView->setCurrentRow(r);
    }
    updateStatusAndPreview();
}

void SpriteStripEditorForm::updateStatusAndPreview() {
    const int n = m_frames.size();
    const int w = n > 0 ? m_frames.first().width() : 0;
    const int h = n > 0 ? m_frames.first().height() : 0;
    const int memKb = (n > 0 && w > 0 && h > 0) ? qMax(1, (w * h * 4 * n) / 1024) : 0;
    m_sbCount->setText(tr(" Frames: %1").arg(n));
    m_sbSize->setText(tr(" Size: %1 x %2").arg(w).arg(h));
    if (m_sbMemory) m_sbMemory->setText(tr(" Memory: %1 KB").arg(memKb));

    const QImage fr = (n > 0) ? m_frames[m_previewFrame % n] : QImage();
    m_animPreview->setState(fr, m_previewBgColor, m_useCustomBgColor, m_previewBgImage,
                            m_previewStretchBg, m_showPreviewCheck->isChecked());
}

void SpriteStripEditorForm::applyAllFrames(const std::function<QImage(const QImage&)>& fn) {
    if (m_frames.isEmpty()) return;
    pushUndo();
    for (QImage& f : m_frames) {
        f = fn(f);
    }
    m_dirty = true;
    rebuildImageGrid(selectedIndex());
}

void SpriteStripEditorForm::runEffectDialog(ImageEffectDialog::Mode mode,
                                            const QColor& defaultColor1,
                                            const QColor& defaultColor2) {
    if (m_frames.isEmpty()) return;
    const int idx = qBound(0, selectedIndex(), m_frames.size() - 1);
    ImageEffectDialog dlg(mode, m_frames[idx], true, defaultColor1, defaultColor2, this);
    if (dlg.exec() != QDialog::Accepted) return;
    pushUndo();
    if (dlg.applyToAll()) {
        for (QImage& fr : m_frames) {
            fr = dlg.applyTo(fr);
        }
    } else {
        m_frames[idx] = dlg.applyTo(m_frames[idx]);
    }
    m_dirty = true;
    rebuildImageGrid(idx);
}

void SpriteStripEditorForm::onNewSprite() {
    int w = m_frames.isEmpty() ? 32 : m_frames.first().width();
    int h = m_frames.isEmpty() ? 32 : m_frames.first().height();
    if (ProvideValuesDialog::askTwo(this, tr("Create a New Sprite"),
            {tr("Width:"), w, 1, 4096},
            {tr("Height:"), h, 1, 4096}, &w, &h)) {
        pushUndo();
        QImage blank(w, h, QImage::Format_ARGB32);
        blank.fill(Qt::transparent);
        m_frames = {blank};
        m_dirty = true;
        rebuildImageGrid(0);
    }
}

void SpriteStripEditorForm::onCreateFromFile() {
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Create Sprite from File"), QString(),
        tr("Images (*.png *.bmp *.gif *.jpg *.jpeg);;All Files (*.*)"));
    if (path.isEmpty()) return;
    QImage img(path);
    if (img.isNull()) return;
    pushUndo();
    m_frames = {img.convertToFormat(QImage::Format_ARGB32)};
    m_dirty = true;
    rebuildImageGrid(0);
}

void SpriteStripEditorForm::onAddFromFile() {
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Add Sprite from File"), QString(),
        tr("Images (*.png *.bmp *.gif *.jpg *.jpeg);;All Files (*.*)"));
    if (path.isEmpty()) return;
    QImage img(path);
    if (img.isNull()) return;
    pushUndo();
    QImage f = img.convertToFormat(QImage::Format_ARGB32);
    if (!m_frames.isEmpty() && f.size() != m_frames.first().size()) {
        f = ImageOps::resizeCanvas(f, m_frames.first().width(), m_frames.first().height(), 7);
    }
    m_frames.append(f);
    m_dirty = true;
    rebuildImageGrid(m_frames.size() - 1);
}

void SpriteStripEditorForm::onSaveStripPng() {
    if (m_frames.isEmpty()) return;
    const QString path = QFileDialog::getSaveFileName(this, tr("Save Strip as PNG"), m_spriteName + QStringLiteral("_strip.png"), tr("PNG Images (*.png)"));
    if (path.isEmpty()) return;
    const int w = m_frames.first().width(), h = m_frames.first().height();
    QImage strip(w * m_frames.size(), h, QImage::Format_ARGB32);
    strip.fill(Qt::transparent);
    QPainter p(&strip);
    for (int i = 0; i < m_frames.size(); ++i) {
        p.drawImage(i * w, 0, m_frames[i]);
    }
    strip.save(path, "PNG");
}

void SpriteStripEditorForm::onCreateFromStrip() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Select Strip Image"), QString(), tr("Images (*.png *.bmp *.gif *.jpg)"));
    if (path.isEmpty()) return;
    QImage img(path);
    if (img.isNull()) return;
    StripImportDialog dlg(img, this);
    if (dlg.exec() == QDialog::Accepted) {
        const auto cells = dlg.extractedFrames();
        if (!cells.isEmpty()) {
            pushUndo();
            m_frames = cells;
            m_dirty = true;
            rebuildImageGrid(0);
        }
    }
}

void SpriteStripEditorForm::onAddFromStrip() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Select Strip Image"), QString(), tr("Images (*.png *.bmp *.gif *.jpg)"));
    if (path.isEmpty()) return;
    QImage img(path);
    if (img.isNull()) return;
    StripImportDialog dlg(img, this);
    if (dlg.exec() == QDialog::Accepted) {
        const auto cells = dlg.extractedFrames();
        if (!cells.isEmpty()) {
            pushUndo();
            for (QImage c : cells) {
                if (!m_frames.isEmpty() && c.size() != m_frames.first().size()) {
                    c = ImageOps::resizeCanvas(c, m_frames.first().width(), m_frames.first().height(), 7);
                }
                m_frames.append(c);
            }
            m_dirty = true;
            rebuildImageGrid(m_frames.size() - 1);
        }
    }
}

void SpriteStripEditorForm::onCut() {
    onCopy();
    onDeleteSelected();
}

void SpriteStripEditorForm::onCopy() {
    const int r = selectedIndex();
    if (r >= 0 && r < m_frames.size()) {
        QApplication::clipboard()->setImage(m_frames[r]);
    }
}

void SpriteStripEditorForm::onPaste() {
    QImage img = QApplication::clipboard()->image();
    if (img.isNull()) return;
    pushUndo();
    img = img.convertToFormat(QImage::Format_ARGB32);
    if (!m_frames.isEmpty() && img.size() != m_frames.first().size()) {
        img = ImageOps::resizeCanvas(img, m_frames.first().width(), m_frames.first().height(), 7);
    }
    const int ins = qBound(0, selectedIndex() + 1, m_frames.size());
    m_frames.insert(ins, img);
    m_dirty = true;
    rebuildImageGrid(ins);
}

void SpriteStripEditorForm::onEraseSelected() {
    runEffectDialog(ImageEffectDialog::Erase, Qt::white);
}

void SpriteStripEditorForm::onDeleteSelected() {
    const int r = selectedIndex();
    if (r < 0 || r >= m_frames.size()) return;
    pushUndo();
    m_frames.removeAt(r);
    m_dirty = true;
    rebuildImageGrid(qMin(r, m_frames.size() - 1));
}

void SpriteStripEditorForm::onMoveLeft() {
    const int r = selectedIndex();
    if (r > 0 && r < m_frames.size()) {
        pushUndo();
        m_frames.swapItemsAt(r, r - 1);
        m_dirty = true;
        rebuildImageGrid(r - 1);
    }
}

void SpriteStripEditorForm::onMoveRight() {
    const int r = selectedIndex();
    if (r >= 0 && r + 1 < m_frames.size()) {
        pushUndo();
        m_frames.swapItemsAt(r, r + 1);
        m_dirty = true;
        rebuildImageGrid(r + 1);
    }
}

void SpriteStripEditorForm::onAddEmpty() {
    pushUndo();
    const QSize sz = m_frames.isEmpty() ? QSize(32, 32) : m_frames.first().size();
    QImage blank(sz, QImage::Format_ARGB32);
    blank.fill(Qt::transparent);
    m_frames.append(blank);
    m_dirty = true;
    rebuildImageGrid(m_frames.size() - 1);
}

void SpriteStripEditorForm::onInsertEmpty() {
    pushUndo();
    const QSize sz = m_frames.isEmpty() ? QSize(32, 32) : m_frames.first().size();
    QImage blank(sz, QImage::Format_ARGB32);
    blank.fill(Qt::transparent);
    const int pos = qMax(0, selectedIndex());
    m_frames.insert(pos, blank);
    m_dirty = true;
    rebuildImageGrid(pos);
}

void SpriteStripEditorForm::onEditSelectedImage() {
    if (m_frames.isEmpty()) {
        onAddEmpty();
    }
    const int idx = qBound(0, selectedIndex(), m_frames.size() - 1);
    ImageEditorForm dlg(m_frames, idx, m_spriteName, this);
    if (dlg.exec() == QDialog::Accepted) {
        pushUndo();
        m_frames = dlg.resultFrames();
        m_dirty = true;
        rebuildImageGrid(dlg.currentFrameIndex());
    }
}

void SpriteStripEditorForm::onShift() {
    runEffectDialog(ImageEffectDialog::Shift);
}

void SpriteStripEditorForm::onMirrorFlip() {
    runEffectDialog(ImageEffectDialog::MirrorFlip);
}

void SpriteStripEditorForm::onRotate() {
    runEffectDialog(ImageEffectDialog::Rotate);
}

void SpriteStripEditorForm::onScale() {
    runEffectDialog(ImageEffectDialog::Scale);
}

void SpriteStripEditorForm::onSkew() {
    runEffectDialog(ImageEffectDialog::Skew);
}

void SpriteStripEditorForm::onResizeCanvas() {
    if (m_frames.isEmpty()) return;
    const int oldW = m_frames.first().width(), oldH = m_frames.first().height();
    ResizeCanvasDialog dlg(ResizeCanvasDialog::ResizeCanvas, oldW, oldH, true, this);
    if (dlg.exec() == QDialog::Accepted) {
        const int nw = dlg.newWidth(), nh = dlg.newHeight(), anc = dlg.anchorCorner();
        if (dlg.maintainOrigin()) {
            const int col = (anc - 1) % 3;
            const int row = 2 - ((anc - 1) / 3);
            if (col == 1) m_originX += (nw - oldW) / 2;
            else if (col == 2) m_originX += (nw - oldW);
            if (row == 1) m_originY += (nh - oldH) / 2;
            else if (row == 2) m_originY += (nh - oldH);
        }
        applyAllFrames([=](const QImage& s) { return ImageOps::resizeCanvas(s, nw, nh, anc); });
    }
}

void SpriteStripEditorForm::onStretch() {
    if (m_frames.isEmpty()) return;
    const int oldW = m_frames.first().width(), oldH = m_frames.first().height();
    ResizeCanvasDialog dlg(ResizeCanvasDialog::StretchImage, oldW, oldH, true, this);
    if (dlg.exec() == QDialog::Accepted) {
        const int nw = dlg.newWidth(), nh = dlg.newHeight(), ql = dlg.qualityLevel();
        if (dlg.maintainOrigin() && oldW > 0 && oldH > 0) {
            m_originX = qRound(double(m_originX) * nw / double(oldW));
            m_originY = qRound(double(m_originY) * nh / double(oldH));
        }
        applyAllFrames([=](const QImage& s) { return ImageOps::stretch(s, nw, nh, ql); });
    }
}

void SpriteStripEditorForm::onTrim() {
    if (m_frames.isEmpty()) return;
    int border = 0;
    if (!ProvideValuesDialog::askOne(this, tr("Crop the Images"), tr("Border:"), 0, 0, 512, &border)) return;
    // Compute shared union bounding box across all frames so subimages stay aligned
    int minX = m_frames.first().width(), minY = m_frames.first().height(), maxX = -1, maxY = -1;
    for (const QImage& fr : m_frames) {
        for (int y = 0; y < fr.height(); ++y) {
            const auto* s = reinterpret_cast<const QRgb*>(fr.constScanLine(y));
            for (int x = 0; x < fr.width(); ++x) {
                if (qAlpha(s[x]) > 0) {
                    minX = qMin(minX, x); minY = qMin(minY, y);
                    maxX = qMax(maxX, x); maxY = qMax(maxY, y);
                }
            }
        }
    }
    if (maxX < minX || maxY < minY) return;
    pushUndo();
    const QRect r(QPoint(minX, minY), QPoint(maxX, maxY));
    const int nw = r.width() + border * 2;
    const int nh = r.height() + border * 2;
    for (QImage& fr : m_frames) {
        QImage out(nw, nh, QImage::Format_ARGB32);
        out.fill(Qt::transparent);
        QPainter p(&out);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.drawImage(border, border, fr.copy(r));
        fr = out;
    }
    m_originX = m_originX - minX + border;
    m_originY = m_originY - minY + border;
    m_dirty = true;
    rebuildImageGrid(selectedIndex());
}

void SpriteStripEditorForm::closeEvent(QCloseEvent* event) {
    if (m_previewTimer) {
        m_previewTimer->stop();
    }
    if (!m_acceptedClose && m_dirty) {
        const auto reply = VclMessageBox::question(
            this, tr("Sprite Editor"),
            tr("Save changes to the sprite frames before closing?"),
            QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel,
            QMessageBox::Yes);
        if (reply == QMessageBox::Cancel) { event->ignore(); return; }
        if (reply == QMessageBox::Yes) { m_acceptedClose = true; accept(); event->accept(); return; }
    }
    QDialog::closeEvent(event);
}

} // namespace gmide

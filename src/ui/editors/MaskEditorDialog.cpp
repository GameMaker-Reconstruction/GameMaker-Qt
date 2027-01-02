#include "ui/editors/MaskEditorDialog.h"
#include "skin/SkinManager.h"
#include "ui/dialogs/KeyBindingsRuntime.h"
#include "skin/VclWindowFrame.h"
#include "ui/editors/ImageProcessing.h"

#include <QCheckBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>

namespace gmide {

namespace {

class MaskDivider : public QWidget {
public:
    explicit MaskDivider(QWidget* parent = nullptr) : QWidget(parent) { setFixedWidth(3); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), SkinManager::instance().isDarkSkin() ? QColor(33, 33, 33) : QColor(200, 200, 200));
    }
};

} // namespace

class MaskEditorDialog::MaskPreviewCanvas : public QWidget {
public:
    explicit MaskPreviewCanvas(QWidget* parent = nullptr) : QWidget(parent) {}

    void setPreview(const QImage& img, int zoom) {
        m_img = img;
        m_zoom = qBound(1, zoom, 16);
        const int w = qMax(1, m_img.width()) * m_zoom;
        const int h = qMax(1, m_img.height()) * m_zoom;
        setFixedSize(w, h);
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), SkinManager::instance().colors().windowFace);
        if (m_img.isNull()) return;
        const QRect dst(0, 0, m_img.width() * m_zoom, m_img.height() * m_zoom);
        paintTransparencyBackground(p, dst);
        p.drawImage(dst, m_img);
    }

private:
    QImage m_img;
    int m_zoom = 1;
};

MaskEditorDialog::MaskEditorDialog(const SpriteResource& sprite, QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, true), m_working(sprite) {
    setWindowTitle(tr("Mask Properties: %1").arg(sprite.name));
    setWindowIcon(SkinManager::instance().appIcon());
    m_zoom = 1; // Exact GMS TMaskForm default (1:1 NoZoom)

    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    const QString flatEdit = dark
        ? QStringLiteral("QLineEdit { background-color: #212121; color: #FFFFFF; border: 1px solid #303030; padding: 0px 3px; }")
        : QStringLiteral("QLineEdit { padding: 0px 2px; }");

    // Client body (exact TMaskForm.json 597x327)
    auto* client = contentWidget();
    client->setMinimumSize(597, 327);
    auto* root = new QHBoxLayout(client);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // Left Panel1 (exact 328x327 + 3px Splitter1 = 331px)
    auto* panel1 = new QWidget(client);
    panel1->setFixedSize(328, 327);

    // --- Image GroupBox (exact 9, 11, 153, 146) ---
    auto* imgGrp = new QGroupBox(tr(" Image "), panel1);
    imgGrp->setGeometry(9, 11, 153, 146);

    auto* wLbl = new QLabel(tr("Width: %1").arg(m_working.width()), imgGrp);
    wLbl->setGeometry(11, 21, 64, 14);
    auto* hLbl = new QLabel(tr("Height: %1").arg(m_working.height()), imgGrp);
    hLbl->setGeometry(76, 21, 70, 14);
    auto* numLbl = new QLabel(tr("Number of subimages: %1").arg(m_working.frames.size()), imgGrp);
    numLbl->setGeometry(11, 40, 134, 14);

    auto* showLbl = new QLabel(tr("Show:"), imgGrp);
    showLbl->setGeometry(11, 61, 34, 15);
    m_prevBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TMaskForm_MaskForm_TPanel_Panel1_TGroupBox_ImageGroup_TSpeedButton_PreviousBtn_Glyph_Data.png")),
        QString(), imgGrp);
    m_prevBtn->setGeometry(47, 59, 25, 20);
    m_prevBtn->setIconSize(QSize(16, 16));
    m_frameLabel = new QLabel(QStringLiteral("0"), imgGrp);
    m_frameLabel->setAlignment(Qt::AlignCenter);
    m_frameLabel->setGeometry(72, 60, 23, 19);
    m_nextBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TMaskForm_MaskForm_TPanel_Panel1_TGroupBox_ImageGroup_TSpeedButton_NextBtn_Glyph_Data.png")),
        QString(), imgGrp);
    m_nextBtn->setGeometry(95, 59, 25, 20);
    m_nextBtn->setIconSize(QSize(16, 16));

    m_showMaskCheck = new QCheckBox(tr("Show collision mask"), imgGrp);
    m_showMaskCheck->setChecked(true);
    m_showMaskCheck->setGeometry(11, 85, 134, 17);

    auto* zoomOutBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TMaskForm_MaskForm_TPanel_Panel1_TGroupBox_ImageGroup_TBitBtn_ZoomOutBtn_Glyph_Data.png")),
        QString(), imgGrp);
    zoomOutBtn->setGeometry(11, 108, 25, 25);
    zoomOutBtn->setToolTip(tr("Zoom out"));

    auto* noZoomBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TMaskForm_MaskForm_TPanel_Panel1_TGroupBox_ImageGroup_TBitBtn_NoZoomBtn_Glyph_Data.png")),
        QString(), imgGrp);
    noZoomBtn->setGeometry(42, 108, 25, 25);
    noZoomBtn->setToolTip(tr("No zoom"));

    auto* zoomInBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TMaskForm_MaskForm_TPanel_Panel1_TGroupBox_ImageGroup_TBitBtn_ZoomInBtn_Glyph_Data.png")),
        QString(), imgGrp);
    zoomInBtn->setGeometry(73, 108, 25, 25);
    zoomInBtn->setToolTip(tr("Zoom in"));

    // --- Bounding Box GroupBox (exact 168, 11, 153, 146) ---
    auto* boxGrp = new QGroupBox(tr(" Bounding Box "), panel1);
    boxGrp->setGeometry(168, 11, 153, 146);

    m_autoBtn = new QRadioButton(tr("A&utomatic"), boxGrp);
    m_autoBtn->setGeometry(16, 20, 95, 16);
    m_fullBtn = new QRadioButton(tr("&Full image"), boxGrp);
    m_fullBtn->setGeometry(16, 42, 95, 16);
    m_manualBtn = new QRadioButton(tr("&Manual"), boxGrp);
    m_manualBtn->setGeometry(16, 64, 95, 16);

    if (m_working.bboxMode == 1) m_fullBtn->setChecked(true);
    else if (m_working.bboxMode == 2) m_manualBtn->setChecked(true);
    else m_autoBtn->setChecked(true);

    auto* lLbl = new QLabel(tr("&Left"), boxGrp);   lLbl->setGeometry(10, 93, 25, 15);
    auto* rLbl = new QLabel(tr("&Right"), boxGrp);  rLbl->setGeometry(82, 93, 32, 15);
    auto* tLbl = new QLabel(tr("&Top"), boxGrp);    tLbl->setGeometry(10, 115, 25, 15);
    auto* bLbl = new QLabel(tr("&Bottom"), boxGrp); bLbl->setGeometry(74, 115, 40, 15);

    auto mkCoordEdit = [&](int x, int y) {
        auto* le = new QLineEdit(boxGrp);
        le->setGeometry(x, y, 33, 19);
        le->setValidator(new QIntValidator(0, 16384, le));
        le->setStyleSheet(flatEdit);
        return le;
    };
    m_leftEdit   = mkCoordEdit(35, 89);
    m_rightEdit  = mkCoordEdit(115, 89);
    m_topEdit    = mkCoordEdit(35, 112);
    m_bottomEdit = mkCoordEdit(115, 112);
    lLbl->setBuddy(m_leftEdit);
    rLbl->setBuddy(m_rightEdit);
    tLbl->setBuddy(m_topEdit);
    bLbl->setBuddy(m_bottomEdit);

    // --- General GroupBox (exact 9, 163, 153, 110) ---
    auto* genGrp = new QGroupBox(tr(" General "), panel1);
    genGrp->setGeometry(9, 163, 153, 110);

    m_sepMasksCheck = new QCheckBox(tr("Separa&te collision masks"), genGrp);
    m_sepMasksCheck->setChecked(m_working.separateMasks);
    m_sepMasksCheck->setGeometry(9, 20, 141, 17);

    auto* tolLbl = new QLabel(tr("Alpha Tolerance:"), genGrp);
    tolLbl->setGeometry(11, 43, 95, 14);
    m_tolSlider = new QSlider(Qt::Horizontal, genGrp);
    m_tolSlider->setRange(0, 255);
    m_tolSlider->setValue(qBound(0, m_working.alphaTolerance, 255));
    m_tolSlider->setGeometry(9, 64, 92, 20);
    m_tolEdit = new QLineEdit(QString::number(m_working.alphaTolerance), genGrp);
    m_tolEdit->setGeometry(106, 64, 39, 19);
    m_tolEdit->setValidator(new QIntValidator(0, 255, m_tolEdit));
    m_tolEdit->setStyleSheet(flatEdit);

    // --- Shape GroupBox (exact 168, 163, 153, 110) ---
    auto* shpGrp = new QGroupBox(tr(" Shape "), panel1);
    shpGrp->setGeometry(168, 163, 153, 110);

    m_preciseBtn = new QRadioButton(tr("&Precise"), shpGrp);   m_preciseBtn->setGeometry(15, 21, 112, 16);
    m_rectBtn    = new QRadioButton(tr("&Rectangle"), shpGrp); m_rectBtn->setGeometry(15, 43, 112, 16);
    m_ellipseBtn = new QRadioButton(tr("&Ellipse"), shpGrp);   m_ellipseBtn->setGeometry(15, 65, 112, 16);
    m_diamondBtn = new QRadioButton(tr("&Diamond"), shpGrp);   m_diamondBtn->setGeometry(15, 86, 112, 16);

    if (m_working.colKind == 0) m_preciseBtn->setChecked(true);
    else if (m_working.colKind == 2) m_ellipseBtn->setChecked(true);
    else if (m_working.colKind == 3) m_diamondBtn->setChecked(true);
    else m_rectBtn->setChecked(true);

    // --- OK Button (exact 128, 287, 81, 25) ---
    auto* okBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TMaskForm_MaskForm_TPanel_Panel1_TBitBtn_OKBtn_Glyph_Data.png")),
        tr("&OK"), panel1);
    okBtn->setGeometry(128, 287, 81, 25);
    okBtn->setDefault(true);

    root->addWidget(panel1, 0);
    root->addWidget(new MaskDivider(client), 0);

    // --- Right ScrollBox1 preview (exact 1px #ACA899 border & windowFace #3A3A3A background) ---
    auto* scroll = new QScrollArea(client);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    scroll->setStyleSheet(dark
        ? QStringLiteral("QScrollArea { border: 1px solid #ACA899; background-color: #3A3A3A; }")
        : QStringLiteral("QScrollArea { border: 1px solid #7A7A7A; background-color: #F0F0F0; }"));
    scroll->viewport()->setStyleSheet(dark ? QStringLiteral("background-color: #3A3A3A;")
                                           : QStringLiteral("background-color: #F0F0F0;"));
    m_preview = new MaskPreviewCanvas(scroll);
    scroll->setWidget(m_preview);
    root->addWidget(scroll, 1);

    applyCurrentSkin();
    resize(sizeHint());

    // Wire signals
    connect(m_prevBtn, &QPushButton::clicked, this, [this]() {
        if (m_frameIndex > 0) { --m_frameIndex; refreshFieldsAndPreview(); }
    });
    connect(m_nextBtn, &QPushButton::clicked, this, [this]() {
        if (m_frameIndex + 1 < m_working.frames.size()) { ++m_frameIndex; refreshFieldsAndPreview(); }
    });
    connect(m_showMaskCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_showMask = on; refreshFieldsAndPreview();
    });
    connect(zoomOutBtn, &QPushButton::clicked, this, [this]() {
        if (m_zoom > 1) { --m_zoom; refreshFieldsAndPreview(); }
    });
    connect(noZoomBtn, &QPushButton::clicked, this, [this]() {
        m_zoom = 1; refreshFieldsAndPreview();
    });
    connect(zoomInBtn, &QPushButton::clicked, this, [this]() {
        if (m_zoom < 16) { ++m_zoom; refreshFieldsAndPreview(); }
    });

    connect(m_autoBtn, &QRadioButton::toggled, this, [this](bool on) { if (on) { m_working.bboxMode = 0; refreshFieldsAndPreview(); } });
    connect(m_fullBtn, &QRadioButton::toggled, this, [this](bool on) { if (on) { m_working.bboxMode = 1; refreshFieldsAndPreview(); } });
    connect(m_manualBtn, &QRadioButton::toggled, this, [this](bool on) { if (on) { m_working.bboxMode = 2; refreshFieldsAndPreview(); } });

    connect(m_leftEdit, &QLineEdit::textEdited, this, &MaskEditorDialog::applyManualBBoxFromEdits);
    connect(m_rightEdit, &QLineEdit::textEdited, this, &MaskEditorDialog::applyManualBBoxFromEdits);
    connect(m_topEdit, &QLineEdit::textEdited, this, &MaskEditorDialog::applyManualBBoxFromEdits);
    connect(m_bottomEdit, &QLineEdit::textEdited, this, &MaskEditorDialog::applyManualBBoxFromEdits);

    connect(m_sepMasksCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_working.separateMasks = on;
        refreshFieldsAndPreview();
    });
    connect(m_tolSlider, &QSlider::valueChanged, this, [this](int v) {
        if (m_syncing) return;
        m_working.alphaTolerance = v;
        m_syncing = true;
        m_tolEdit->setText(QString::number(v));
        m_syncing = false;
        refreshFieldsAndPreview();
    });
    connect(m_tolEdit, &QLineEdit::textEdited, this, [this](const QString& s) {
        if (m_syncing) return;
        const int v = qBound(0, s.toInt(), 255);
        m_working.alphaTolerance = v;
        m_syncing = true;
        m_tolSlider->setValue(v);
        m_syncing = false;
        refreshFieldsAndPreview();
    });

    connect(m_preciseBtn, &QRadioButton::toggled, this, [this](bool on) { if (on) { m_working.colKind = 0; refreshFieldsAndPreview(); } });
    connect(m_rectBtn,    &QRadioButton::toggled, this, [this](bool on) { if (on) { m_working.colKind = 1; refreshFieldsAndPreview(); } });
    connect(m_ellipseBtn, &QRadioButton::toggled, this, [this](bool on) { if (on) { m_working.colKind = 2; refreshFieldsAndPreview(); } });
    connect(m_diamondBtn, &QRadioButton::toggled, this, [this](bool on) { if (on) { m_working.colKind = 3; refreshFieldsAndPreview(); } });
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);

    refreshFieldsAndPreview();
    KeyBindingsRuntime::instance().autoBindFormAnchors(QStringLiteral("MaskForm"), this);
}

void MaskEditorDialog::applyManualBBoxFromEdits() {
    if (m_syncing) return;
    m_working.bboxMode = 2;
    m_syncing = true;
    m_manualBtn->setChecked(true);
    m_syncing = false;
    m_working.bboxLeft = m_leftEdit->text().toInt();
    m_working.bboxRight = m_rightEdit->text().toInt();
    m_working.bboxTop = m_topEdit->text().toInt();
    m_working.bboxBottom = m_bottomEdit->text().toInt();
    refreshFieldsAndPreview();
}

void MaskEditorDialog::refreshFieldsAndPreview() {
    m_syncing = true;
    const int n = m_working.frames.size();
    m_frameIndex = (n > 0) ? qBound(0, m_frameIndex, n - 1) : 0;
    m_frameLabel->setText(QString::number(m_frameIndex));
    m_prevBtn->setVisible(m_frameIndex > 0);
    m_nextBtn->setVisible(m_frameIndex + 1 < n);

    const int w = m_working.width();
    const int h = m_working.height();
    if (m_working.bboxMode == 0) {
        const QRect r = computeSpriteAutoBBox(m_working, m_working.separateMasks ? m_frameIndex : -1);
        if (r.isValid() && !r.isEmpty()) {
            m_working.bboxLeft = r.left();
            m_working.bboxRight = r.right();
            m_working.bboxTop = r.top();
            m_working.bboxBottom = r.bottom();
        } else {
            m_working.bboxLeft = m_working.bboxRight = m_working.bboxTop = m_working.bboxBottom = 0;
        }
    } else if (m_working.bboxMode == 1) {
        m_working.bboxLeft = 0;
        m_working.bboxTop = 0;
        m_working.bboxRight = qMax(0, w - 1);
        m_working.bboxBottom = qMax(0, h - 1);
    }

    const bool manual = (m_working.bboxMode == 2);
    m_leftEdit->setEnabled(manual);
    m_rightEdit->setEnabled(manual);
    m_topEdit->setEnabled(manual);
    m_bottomEdit->setEnabled(manual);
    m_leftEdit->setText(QString::number(m_working.bboxLeft));
    m_rightEdit->setText(QString::number(m_working.bboxRight));
    m_topEdit->setText(QString::number(m_working.bboxTop));
    m_bottomEdit->setText(QString::number(m_working.bboxBottom));
    m_syncing = false;

    const QImage img = renderSpriteMaskPreview(m_working, m_frameIndex, m_showMask);
    m_preview->setPreview(img, m_zoom);
}

} // namespace gmide

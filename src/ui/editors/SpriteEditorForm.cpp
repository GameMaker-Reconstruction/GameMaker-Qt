#include "ui/editors/SpriteEditorForm.h"
#include "skin/VclWindowFrame.h"
#include "skin/SkinManager.h"
#include "ui/dialogs/KeyBindingsRuntime.h"
#include "ui/editors/ImageProcessing.h"
#include "ui/editors/MaskEditorDialog.h"
#include "ui/editors/SpriteStripEditorForm.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QToolButton>

namespace gmide {

namespace {

class SpriteDivider : public QWidget {
public:
    explicit SpriteDivider(QWidget* parent = nullptr) : QWidget(parent) { setFixedWidth(3); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), SkinManager::instance().isDarkSkin() ? QColor(33, 33, 33) : QColor(200, 200, 200));
    }
};

} // namespace

// Interactive right preview canvas showing checkerboard + subimage + draggable origin crosshair
class SpriteEditorForm::SpritePreviewCanvas : public QWidget {
public:
    explicit SpritePreviewCanvas(QWidget* parent = nullptr) : QWidget(parent) {
        setFocusPolicy(Qt::ClickFocus);
    }

    void setPreview(const QImage& img, int ox, int oy) {
        m_img = img;
        m_ox = ox;
        m_oy = oy;
        const int w = qMax(1, m_img.width());
        const int h = qMax(1, m_img.height());
        setMinimumSize(w, h);
        resize(w, h);
        update();
    }

    std::function<void(int, int)> onOriginPicked;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), SkinManager::instance().colors().windowFace);
        if (m_img.isNull()) return;

        // Render checkerboard + sprite onto an offscreen buffer, then apply exact Delphi
        // Canvas.Pen.Mode = pmNot bitwise RGB inversion strictly inside the sprite bounds
        // (horizontal line y=oy and vertical line x=ox; intersection (ox,oy) double-XORs back).
        const int w = m_img.width();
        const int h = m_img.height();
        QImage composed(w, h, QImage::Format_RGB32);
        {
            QPainter cp(&composed);
            paintTransparencyBackground(cp, QRect(0, 0, w, h));
            cp.drawImage(0, 0, m_img);
        }
        if (m_ox >= 0 && m_ox < w) {
            for (int y = 0; y < h; ++y) {
                if (y == m_oy) continue; // Double-XOR at exact intersection
                const QRgb px = composed.pixel(m_ox, y);
                composed.setPixel(m_ox, y, qRgb(255 - qRed(px), 255 - qGreen(px), 255 - qBlue(px)));
            }
        }
        if (m_oy >= 0 && m_oy < h) {
            auto* scan = reinterpret_cast<QRgb*>(composed.scanLine(m_oy));
            for (int x = 0; x < w; ++x) {
                if (x == m_ox) continue; // Double-XOR at exact intersection
                const QRgb px = scan[x];
                scan[x] = qRgb(255 - qRed(px), 255 - qGreen(px), 255 - qBlue(px));
            }
        }
        p.drawImage(0, 0, composed);
    }

    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton && !m_img.isNull() && onOriginPicked &&
            QRect(0, 0, m_img.width(), m_img.height()).contains(e->pos())) {
            m_draggingOrigin = true;
            onOriginPicked(e->pos().x(), e->pos().y());
        } else if (e->button() == Qt::LeftButton) {
            m_draggingOrigin = false;
        }
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        if (m_draggingOrigin && (e->buttons() & Qt::LeftButton) && !m_img.isNull() && onOriginPicked) {
            onOriginPicked(e->pos().x(), e->pos().y());
        }
    }

    void mouseReleaseEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton) {
            m_draggingOrigin = false;
        }
    }

private:
    QImage m_img;
    int m_ox = 0;
    int m_oy = 0;
    bool m_draggingOrigin = false;
};

SpriteEditorForm::SpriteEditorForm(const QString& resourceKey,
                                   const SpriteResource& sprite,
                                   const Project* project,
                                   const AppSettings& settings,
                                   QWidget* parent)
    : ResourceEditorWindow(resourceKey, parent),
      m_originalName(sprite.name),
      m_working(sprite),
      m_project(project),
      m_settings(settings),
      m_isGms(!project || project->dialect == ProjectDialect::GMS14) {
    setWindowTitle(tr("Sprite Properties: %1").arg(sprite.name));
    // Exact DFM dimensions: GMS 597x334, GM8 597x327
    resize(597, m_isGms ? 334 : 327);
    setMinimumSize(460, m_isGms ? 334 : 327);

    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    const QString flatEdit = dark
        ? QStringLiteral("QLineEdit { background-color: #212121; color: #FFFFFF; border: 1px solid #303030; padding: 0px 3px; }")
        : QStringLiteral("QLineEdit { padding: 0px 2px; }");

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // --- Left Panel1 (exact 334px + 3px divider = 337px) ---
    auto* panel1 = new QWidget(this);
    panel1->setFixedWidth(334);
    panel1->setMinimumHeight(m_isGms ? 334 : 327);

    auto* nameLbl = new QLabel(tr("&Name:"), panel1);
    nameLbl->setGeometry(8, 10, 36, 15);
    m_nameEdit = new QLineEdit(m_working.name, panel1);
    m_nameEdit->setGeometry(48, 8, 97, 19);
    m_nameEdit->setStyleSheet(flatEdit);
    nameLbl->setBuddy(m_nameEdit);

    auto* loadBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TSpriteForm_SpriteForm_TPanel_Panel1_TBitBtn_FileBtn_Glyph_Data.png")),
        tr("&Load Sprite"), panel1);
    loadBtn->setGeometry(24, 40, 121, 25);

    if (!m_isGms) {
        auto* saveBtn = new QPushButton(
            skin.dfmGlyph(QStringLiteral("TSpriteForm_SpriteForm_TPanel_Panel1_TBitBtn_SaveBtn_Glyph_Data.png")),
            tr("&Save Sprite"), panel1);
        saveBtn->setGeometry(24, 71, 121, 25);
        connect(saveBtn, &QPushButton::clicked, this, &SpriteEditorForm::onSaveSprite);
    }

    auto* editBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TSpriteForm_SpriteForm_TPanel_Panel1_TBitBtn_EditBtn_Glyph_Data.png")),
        tr("&Edit Sprite"), panel1);
    editBtn->setGeometry(24, m_isGms ? 71 : 102, 121, 25);

    // Exact info labels & frame stepper positions (GMS vs GM81 DFM)
    const int infoY = m_isGms ? 111 : 147;
    const int numY  = m_isGms ? 127 : 163;
    const int showY = m_isGms ? 151 : 187;

    m_widthLabel = new QLabel(panel1);
    m_widthLabel->setGeometry(24, infoY, 64, 14);
    m_heightLabel = new QLabel(panel1);
    m_heightLabel->setGeometry(88, infoY, 68, 14);
    m_numLabel = new QLabel(panel1);
    m_numLabel->setGeometry(24, numY, 134, 14);

    auto* showLbl = new QLabel(tr("Show:"), panel1);
    showLbl->setGeometry(24, showY + 3, 36, 14);
    m_prevBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TSpriteForm_SpriteForm_TPanel_Panel1_TSpeedButton_PreviousBtn_Glyph_Data.png")),
        QString(), panel1);
    m_prevBtn->setGeometry(72, showY, 25, 20);
    m_prevBtn->setIconSize(QSize(16, 16));
    m_frameLabel = new QLabel(QStringLiteral("0"), panel1);
    m_frameLabel->setAlignment(Qt::AlignCenter);
    m_frameLabel->setGeometry(97, showY + 1, 23, 19);
    m_nextBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TSpriteForm_SpriteForm_TPanel_Panel1_TSpeedButton_NextBtn_Glyph_Data.png")),
        QString(), panel1);
    m_nextBtn->setGeometry(120, showY, 25, 20);
    m_nextBtn->setIconSize(QSize(16, 16));

    // Origin GroupBox (exact 8, 213, 153, 69 GMS / 7, 220, 153, 69 GM8)
    auto* origGrp = new QGroupBox(tr(" Origin "), panel1);
    origGrp->setGeometry(8, m_isGms ? 213 : 220, 153, 69);

    auto* xLbl = new QLabel(tr("&X"), origGrp); xLbl->setGeometry(16, 20, 16, 14);
    m_originXEdit = new QLineEdit(origGrp);
    m_originXEdit->setGeometry(32, 16, 36, 19);
    m_originXEdit->setValidator(new QIntValidator(-32768, 32768, m_originXEdit));
    m_originXEdit->setStyleSheet(flatEdit);
    xLbl->setBuddy(m_originXEdit);

    auto* yLbl = new QLabel(tr("&Y"), origGrp); yLbl->setGeometry(84, 20, 16, 14);
    m_originYEdit = new QLineEdit(origGrp);
    m_originYEdit->setGeometry(100, 16, 36, 19);
    m_originYEdit->setValidator(new QIntValidator(-32768, 32768, m_originYEdit));
    m_originYEdit->setStyleSheet(flatEdit);
    yLbl->setBuddy(m_originYEdit);

    auto* centerBtn = new QPushButton(tr("&Center"), origGrp);
    centerBtn->setGeometry(40, 44, 65, 19);

    // OK Button (exact 41, 297, 81, 25)
    auto* okBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TSpriteForm_SpriteForm_TPanel_Panel1_TBitBtn_OKBtn_Glyph_Data.png")),
        tr("&OK"), panel1);
    okBtn->setGeometry(41, m_isGms ? 297 : 295, 81, 25);

    // --- Collision Checking GroupBox (exact 174, 8, 154, 121) ---
    auto* colGrp = new QGroupBox(tr(" Collision Checking "), panel1);
    colGrp->setGeometry(174, 8, 154, 121);

    m_preciseCheck = new QCheckBox(tr("&Precise collision checking"), colGrp);
    m_preciseCheck->setGeometry(8, 21, 142, 17);
    m_sepMasksCheck = new QCheckBox(tr("Separa&te collision masks"), colGrp);
    m_sepMasksCheck->setGeometry(8, 44, 142, 17);
    m_modifiedLabel = new QLabel(tr("Modified"), colGrp);
    m_modifiedLabel->setStyleSheet(QStringLiteral("color: #800000; font-weight: bold;"));
    m_modifiedLabel->setGeometry(88, 66, 56, 14);

    auto* maskBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TSpriteForm_SpriteForm_TPanel_Panel1_TGroupBox_CollisionGroup_TBitBtn_MoreOptionsBtn_Glyph_Data.png")),
        tr("&Modify Mask"), colGrp);
    maskBtn->setGeometry(16, 86, 121, 25);

    // --- GMS Texture Settings GroupBox (exact 174, 135, 154, 154) ---
    if (m_isGms) {
        auto* texGrp = new QGroupBox(tr("Texture Settings"), panel1);
        texGrp->setGeometry(174, 135, 154, 154);

        m_hTileCheck = new QCheckBox(tr("Tile: Horizontal"), texGrp);
        m_hTileCheck->setGeometry(8, 19, 137, 17);
        m_vTileCheck = new QCheckBox(tr("Tile: Vertical"), texGrp);
        m_vTileCheck->setGeometry(8, 42, 137, 17);
        m_for3DCheck = new QCheckBox(tr("Used for 3D"), texGrp);
        m_for3DCheck->setGeometry(8, 68, 120, 17);
        auto* powLbl = new QLabel(tr("(Must be a power of 2)"), texGrp);
        powLbl->setGeometry(22, 86, 120, 14);
        auto* tgLbl = new QLabel(tr("Texture Group:"), texGrp);
        tgLbl->setGeometry(8, 108, 110, 14);
        m_texGroupCombo = new QComboBox(texGrp);
        m_texGroupCombo->addItems({QStringLiteral("Default")});
        m_texGroupCombo->setGeometry(8, 126, 137, 21);

        connect(m_hTileCheck, &QCheckBox::toggled, this, [this](bool on) { m_working.hTile = on; setDirty(true); });
        connect(m_vTileCheck, &QCheckBox::toggled, this, [this](bool on) { m_working.vTile = on; setDirty(true); });
        connect(m_for3DCheck, &QCheckBox::toggled, this, [this](bool on) { m_working.for3D = on; setDirty(true); });
        connect(m_texGroupCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
            if (!m_syncing) { m_working.textureGroups = {qMax(0, idx)}; setDirty(true); }
        });
    }

    root->addWidget(panel1, 0);
    root->addWidget(new SpriteDivider(this), 0);

    // --- Right ScrollBox1 preview (exact 1px #ACA899 border & windowFace #3A3A3A background) ---
    auto* scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setStyleSheet(dark
        ? QStringLiteral("QScrollArea { border: 1px solid #ACA899; background-color: #3A3A3A; }")
        : QStringLiteral("QScrollArea { border: 1px solid #7A7A7A; background-color: #F0F0F0; }"));
    scroll->viewport()->setStyleSheet(dark ? QStringLiteral("background-color: #3A3A3A;")
                                           : QStringLiteral("background-color: #F0F0F0;"));
    m_preview = new SpritePreviewCanvas(scroll);
    m_preview->onOriginPicked = [this](int ox, int oy) {
        m_working.originX = ox;
        m_working.originY = oy;
        setDirty(true);
        refreshUiFromWorking();
    };
    scroll->setWidget(m_preview);
    root->addWidget(scroll, 1);

    // Wire signals
    connect(m_nameEdit, &QLineEdit::textEdited, this, [this]() { setDirty(true); });
    connect(loadBtn, &QPushButton::clicked, this, &SpriteEditorForm::onLoadSprite);
    connect(editBtn, &QPushButton::clicked, this, &SpriteEditorForm::onEditSprite);
    connect(maskBtn, &QPushButton::clicked, this, &SpriteEditorForm::onModifyMask);
    connect(centerBtn, &QPushButton::clicked, this, &SpriteEditorForm::onCenterOrigin);
    connect(okBtn, &QPushButton::clicked, this, &ResourceEditorWindow::acceptAndClose);

    connect(m_prevBtn, &QPushButton::clicked, this, [this]() {
        if (m_showFrame > 0) { --m_showFrame; refreshUiFromWorking(); }
    });
    connect(m_nextBtn, &QPushButton::clicked, this, [this]() {
        if (m_showFrame + 1 < m_working.frames.size()) { ++m_showFrame; refreshUiFromWorking(); }
    });
    connect(m_originXEdit, &QLineEdit::textEdited, this, [this](const QString& s) {
        if (m_syncing) return;
        m_working.originX = s.toInt();
        setDirty(true);
        refreshUiFromWorking();
    });
    connect(m_originYEdit, &QLineEdit::textEdited, this, [this](const QString& s) {
        if (m_syncing) return;
        m_working.originY = s.toInt();
        setDirty(true);
        refreshUiFromWorking();
    });
    connect(m_preciseCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncing) return;
        m_working.colKind = on ? 0 : 1;
        setDirty(true);
        refreshUiFromWorking();
    });
    connect(m_sepMasksCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncing) return;
        m_working.separateMasks = on;
        setDirty(true);
        refreshUiFromWorking();
    });

    refreshUiFromWorking();
    KeyBindingsRuntime::instance().autoBindFormAnchors(QStringLiteral("SpriteForm"), this);
}

QSize SpriteEditorForm::sizeHint() const {
    return QSize(597, m_isGms ? 334 : 327);
}

void SpriteEditorForm::refreshUiFromWorking() {
    m_syncing = true;
    const int n = m_working.frames.size();
    m_showFrame = (n > 0) ? qBound(0, m_showFrame, n - 1) : 0;

    m_widthLabel->setText(tr("Width: %1").arg(m_working.width()));
    m_heightLabel->setText(tr("Height: %1").arg(m_working.height()));
    m_numLabel->setText(tr("Number of subimages: %1").arg(n));
    m_frameLabel->setText(QString::number(m_showFrame));
    m_prevBtn->setVisible(m_showFrame > 0);
    m_nextBtn->setVisible(m_showFrame + 1 < n);

    if (m_originXEdit->text().toInt() != m_working.originX || m_originXEdit->text().isEmpty()) {
        m_originXEdit->setText(QString::number(m_working.originX));
    }
    if (m_originYEdit->text().toInt() != m_working.originY || m_originYEdit->text().isEmpty()) {
        m_originYEdit->setText(QString::number(m_working.originY));
    }

    m_preciseCheck->setChecked(m_working.colKind == 0);
    m_sepMasksCheck->setChecked(m_working.separateMasks);
    const bool maskModified = (m_working.bboxMode != 0 || m_working.colKind > 1 || m_working.alphaTolerance > 0);
    m_modifiedLabel->setVisible(maskModified);

    if (m_isGms) {
        m_hTileCheck->setChecked(m_working.hTile);
        m_vTileCheck->setChecked(m_working.vTile);
        m_for3DCheck->setChecked(m_working.for3D);
        const int tg = m_working.textureGroups.isEmpty() ? 0 : m_working.textureGroups.first();
        m_texGroupCombo->setCurrentIndex(qBound(0, tg, m_texGroupCombo->count() - 1));
    }

    const QImage curImg = (n > 0) ? m_working.frames[m_showFrame] : QImage();
    m_preview->setPreview(curImg, m_working.originX, m_working.originY);
    m_syncing = false;
}

void SpriteEditorForm::onLoadSprite() {
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Load Sprite"), QString(),
        tr("Images (*.png *.bmp *.gif *.jpg *.jpeg);;All Files (*.*)"));
    if (path.isEmpty()) return;
    QImage img(path);
    if (img.isNull()) {
        VclMessageBox::warning(this, tr("Load Sprite"), tr("Failed to load image file."));
        return;
    }
    m_working.frames = {img.convertToFormat(QImage::Format_ARGB32)};
    m_showFrame = 0;
    if (m_working.bboxMode == 0) {
        const QRect r = computeSpriteAutoBBox(m_working);
        m_working.bboxLeft = r.left();
        m_working.bboxRight = r.right();
        m_working.bboxTop = r.top();
        m_working.bboxBottom = r.bottom();
    }
    setDirty(true);
    refreshUiFromWorking();
}

void SpriteEditorForm::onSaveSprite() {
    if (m_working.frames.isEmpty()) return;
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Save Sprite"), m_working.name + QStringLiteral(".png"),
        tr("PNG Images (*.png)"));
    if (path.isEmpty()) return;
    if (m_working.frames.size() == 1) {
        m_working.frames.first().save(path, "PNG");
    } else {
        const int w = m_working.width(), h = m_working.height();
        QImage strip(w * m_working.frames.size(), h, QImage::Format_ARGB32);
        strip.fill(Qt::transparent);
        QPainter p(&strip);
        for (int i = 0; i < m_working.frames.size(); ++i) p.drawImage(i * w, 0, m_working.frames[i]);
        strip.save(path, "PNG");
    }
}

void SpriteEditorForm::onEditSprite() {
    SpriteStripEditorForm dlg(m_working, m_project, this);
    if (dlg.exec() == QDialog::Accepted) {
        m_working.frames = dlg.resultFrames();
        m_working.originX = dlg.resultOriginX();
        m_working.originY = dlg.resultOriginY();
        if (m_working.bboxMode == 0) {
            const QRect r = computeSpriteAutoBBox(m_working);
            if (r.isValid() && !r.isEmpty()) {
                m_working.bboxLeft = r.left();
                m_working.bboxRight = r.right();
                m_working.bboxTop = r.top();
                m_working.bboxBottom = r.bottom();
            }
        }
        setDirty(true);
        refreshUiFromWorking();
    }
}

void SpriteEditorForm::onModifyMask() {
    MaskEditorDialog dlg(m_working, this);
    if (dlg.exec() == QDialog::Accepted) {
        m_working = dlg.resultSprite();
        setDirty(true);
        refreshUiFromWorking();
    }
}

void SpriteEditorForm::onCenterOrigin() {
    m_working.originX = m_working.width() / 2;
    m_working.originY = m_working.height() / 2;
    setDirty(true);
    refreshUiFromWorking();
}

bool SpriteEditorForm::validateAndCommit() {
    const QString newName = m_nameEdit->text().trimmed();
    if (newName.isEmpty()) {
        VclMessageBox::warning(this, tr("Sprite Properties"), tr("Sprite name cannot be empty."));
        return false;
    }
    if (newName != m_originalName && m_project && m_project->resourceNameExists(newName)) {
        VclMessageBox::warning(this, tr("Sprite Properties"),
                             tr("A resource named '%1' already exists.").arg(newName));
        return false;
    }
    m_working.name = newName;
    if (m_working.bboxMode == 0) {
        const QRect r = computeSpriteAutoBBox(m_working);
        if (r.isValid() && !r.isEmpty()) {
            m_working.bboxLeft = r.left();
            m_working.bboxRight = r.right();
            m_working.bboxTop = r.top();
            m_working.bboxBottom = r.bottom();
        }
    } else if (m_working.bboxMode == 1) {
        m_working.bboxLeft = 0;
        m_working.bboxTop = 0;
        m_working.bboxRight = qMax(0, m_working.width() - 1);
        m_working.bboxBottom = qMax(0, m_working.height() - 1);
    }
    const QString prevName = m_originalName;
    emit spriteCommitted(prevName, m_working);
    m_originalName = newName;
    return true;
}

void SpriteEditorForm::applyLiveEditsTo(Project& snapshot) const {
    QString targetName = m_originalName;
    const QString cand = m_nameEdit->text().trimmed();
    if (!cand.isEmpty() && cand != m_originalName && !snapshot.resourceNameExists(cand)) {
        if (snapshot.renameResource(ResourceCategory::Sprites, m_originalName, cand)) {
            targetName = cand;
        }
    }
    if (auto* dst = snapshot.sprites.findByName(targetName)) {
        SpriteResource live = m_working;
        live.name = targetName;
        if (live.bboxMode == 0) {
            const QRect r = computeSpriteAutoBBox(live);
            if (r.isValid() && !r.isEmpty()) {
                live.bboxLeft = r.left();
                live.bboxRight = r.right();
                live.bboxTop = r.top();
                live.bboxBottom = r.bottom();
            }
        } else if (live.bboxMode == 1) {
            live.bboxLeft = 0;
            live.bboxTop = 0;
            live.bboxRight = qMax(0, live.width() - 1);
            live.bboxBottom = qMax(0, live.height() - 1);
        }
        *dst = std::move(live);
    }
}

void SpriteEditorForm::onProjectResourceRenamed(ResourceCategory cat,
                                                const QString& oldName,
                                                const QString& newName) {
    if (cat == ResourceCategory::Sprites && oldName == m_originalName) {
        const bool matchesOrig = (m_nameEdit->text().trimmed() == m_originalName);
        m_originalName = newName;
        m_working.name = newName;
        if (matchesOrig) {
            const bool wasDirty = isDirty();
            m_nameEdit->blockSignals(true);
            m_nameEdit->setText(newName);
            m_nameEdit->blockSignals(false);
            setDirty(wasDirty);
        }
        setWindowTitle(tr("Sprite Properties: %1").arg(newName));
        setResourceKey(QStringLiteral("res:%1:%2").arg(static_cast<int>(ResourceCategory::Sprites)).arg(newName));
    }
}

bool SpriteEditorForm::onProjectResourceDeleted(ResourceCategory cat, const QString& name) {
    return (cat == ResourceCategory::Sprites && name == m_originalName);
}

} // namespace gmide

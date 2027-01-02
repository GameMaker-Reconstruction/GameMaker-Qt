#include "ui/editors/BackgroundEditorForm.h"
#include "skin/VclWindowFrame.h"
#include "skin/SkinManager.h"
#include "ui/dialogs/KeyBindingsRuntime.h"
#include "ui/editors/ImageEditorForm.h"
#include "ui/editors/ImageProcessing.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>

namespace gmide {

namespace {

class BgDivider : public QWidget {
public:
    explicit BgDivider(QWidget* parent = nullptr) : QWidget(parent) { setFixedWidth(3); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), SkinManager::instance().isDarkSkin() ? QColor(33, 33, 33) : QColor(200, 200, 200));
    }
};

} // namespace

class BackgroundEditorForm::BackgroundPreviewCanvas : public QWidget {
public:
    explicit BackgroundPreviewCanvas(QWidget* parent = nullptr) : QWidget(parent) {
        setFocusPolicy(Qt::ClickFocus);
    }

    void setBackground(const BackgroundResource& bg) {
        m_bg = bg;
        const int w = qMax(1, m_bg.image.width());
        const int h = qMax(1, m_bg.image.height());
        setMinimumSize(w, h);
        resize(w, h);
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), SkinManager::instance().colors().windowFace);
        if (m_bg.image.isNull()) return;

        const QRect dst(0, 0, m_bg.image.width(), m_bg.image.height());
        paintTransparencyBackground(p, dst);
        p.drawImage(0, 0, m_bg.image);

        // Live tileset grid overlay when "Use as tile set" is checked
        if (m_bg.isTileset && m_bg.tileWidth > 0 && m_bg.tileHeight > 0) {
            const int stepX = qMax(1, m_bg.tileWidth + qMax(0, m_bg.tileHSep));
            const int stepY = qMax(1, m_bg.tileHeight + qMax(0, m_bg.tileVSep));
            const int imgW = m_bg.image.width();
            const int imgH = m_bg.image.height();
            p.setClipRect(dst);
            for (int y = m_bg.tileVOffset; y + m_bg.tileHeight <= imgH; y += stepY) {
                for (int x = m_bg.tileHOffset; x + m_bg.tileWidth <= imgW; x += stepX) {
                    const QRect cell(x, y, m_bg.tileWidth, m_bg.tileHeight);
                    p.setPen(QColor(0, 0, 0, 180));
                    p.drawRect(cell.adjusted(0, 0, -1, -1));
                    p.setPen(QPen(QColor(255, 255, 255, 210), 1, Qt::DotLine));
                    p.drawRect(cell.adjusted(0, 0, -1, -1));
                }
            }
        }
    }

private:
    BackgroundResource m_bg;
};

BackgroundEditorForm::BackgroundEditorForm(const QString& resourceKey,
                                           const BackgroundResource& background,
                                           const Project* project,
                                           const AppSettings& settings,
                                           QWidget* parent)
    : ResourceEditorWindow(resourceKey, parent),
      m_originalName(background.name),
      m_working(background),
      m_project(project),
      m_settings(settings),
      m_isGms(!project || project->dialect == ProjectDialect::GMS14) {
    setWindowTitle(tr("Background Properties: %1").arg(background.name));
    // Exact TBackgroundForm.json dimensions (487x337 GMS / 487x249 GM8)
    resize(487, m_isGms ? 337 : 249);
    setMinimumSize(360, m_isGms ? 337 : 249);

    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    const QString flatEdit = dark
        ? QStringLiteral("QLineEdit { background-color: #212121; color: #FFFFFF; border: 1px solid #303030; padding: 0px 3px; }")
        : QStringLiteral("QLineEdit { padding: 0px 2px; }");

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // --- Left Panel1 (exact 302px with TileProperties or 148px without) ---
    m_panel1 = new QWidget(this);
    m_panel1->setMinimumHeight(m_isGms ? 337 : 249);

    auto* nameLbl = new QLabel(tr("&Name:"), m_panel1);
    nameLbl->setGeometry(8, 10, 36, 15);
    m_nameEdit = new QLineEdit(m_working.name, m_panel1);
    m_nameEdit->setGeometry(48, 8, 89, 19);
    m_nameEdit->setStyleSheet(flatEdit);
    nameLbl->setBuddy(m_nameEdit);

    auto* loadBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TBackgroundForm_BackgroundForm_TPanel_Panel1_TBitBtn_FileBtn_Glyph_Data.png")),
        tr("&Load Background"), m_panel1);
    loadBtn->setGeometry(16, 40, 121, 25);

    if (!m_isGms) {
        auto* saveBtn = new QPushButton(
            skin.dfmGlyph(QStringLiteral("TBackgroundForm_BackgroundForm_TPanel_Panel1_TBitBtn_SaveBtn_Glyph_Data.png")),
            tr("&Save Background"), m_panel1);
        saveBtn->setGeometry(16, 71, 121, 25);
        connect(saveBtn, &QPushButton::clicked, this, &BackgroundEditorForm::onSaveBackground);
    }

    auto* editBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TBackgroundForm_BackgroundForm_TPanel_Panel1_TBitBtn_EditBtn_Glyph_Data.png")),
        tr("&Edit Background"), m_panel1);
    editBtn->setGeometry(16, m_isGms ? 73 : 102, 121, 25);

    const int infoY = m_isGms ? 115 : 144;
    m_widthLabel = new QLabel(m_panel1);
    m_widthLabel->setGeometry(16, infoY, 64, 14);
    m_heightLabel = new QLabel(m_panel1);
    m_heightLabel->setGeometry(80, infoY, 68, 14);

    m_tilesetCheck = new QCheckBox(tr("&Use as tile set"), m_panel1);
    m_tilesetCheck->setGeometry(16, m_isGms ? 134 : 181, 112, 17);

    // GMS Texture Settings GroupBox (exact 4, 153, 142, 143)
    if (m_isGms) {
        auto* texGrp = new QGroupBox(tr("Texture Settings"), m_panel1);
        texGrp->setGeometry(4, 153, 142, 143);

        m_hTileCheck = new QCheckBox(tr("Tile: Horizontal"), texGrp);
        m_hTileCheck->setGeometry(8, 19, 120, 17);
        m_vTileCheck = new QCheckBox(tr("Tile: Vertical"), texGrp);
        m_vTileCheck->setGeometry(8, 39, 120, 17);
        m_for3DCheck = new QCheckBox(tr("Used for 3D"), texGrp);
        m_for3DCheck->setGeometry(8, 60, 100, 16);
        auto* powLbl = new QLabel(tr("(Must be a power of 2)"), texGrp);
        powLbl->setGeometry(18, 76, 116, 14);
        auto* tgLbl = new QLabel(tr("Texture Group:"), texGrp);
        tgLbl->setGeometry(6, 94, 100, 14);
        m_texGroupCombo = new QComboBox(texGrp);
        m_texGroupCombo->addItems({QStringLiteral("Default")});
        m_texGroupCombo->setGeometry(6, 113, 128, 21);

        connect(m_hTileCheck, &QCheckBox::toggled, this, [this](bool on) { m_working.hTile = on; setDirty(true); });
        connect(m_vTileCheck, &QCheckBox::toggled, this, [this](bool on) { m_working.vTile = on; setDirty(true); });
        connect(m_for3DCheck, &QCheckBox::toggled, this, [this](bool on) { m_working.for3D = on; setDirty(true); });
        connect(m_texGroupCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
            if (!m_syncing) { m_working.textureGroups = {qMax(0, idx)}; setDirty(true); }
        });
    }

    auto* okBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TBackgroundForm_BackgroundForm_TPanel_Panel1_TBitBtn_OKBtn_Glyph_Data.png")),
        tr("&OK"), m_panel1);
    okBtn->setGeometry(m_isGms ? 43 : 38, m_isGms ? 302 : 216, 75, 25);

    // --- Tile Properties GroupBox (exact 152, 8, 145, 233) ---
    m_tileGrp = new QGroupBox(tr(" Tile Properties "), m_panel1);
    m_tileGrp->setGeometry(152, 8, 145, 233);

    auto mkTileRow = [&](const QString& label, int ly, int ey, int minV) {
        auto* l = new QLabel(label, m_tileGrp);
        l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        l->setGeometry(4, ly, 87, 17);
        auto* e = new QLineEdit(m_tileGrp);
        e->setGeometry(95, ey, 42, 20);
        e->setValidator(new QIntValidator(minV, 32000, e));
        e->setStyleSheet(flatEdit);
        return e;
    };

    m_tileWEdit    = mkTileRow(tr("Tile Width:"),        21,  19, 1);
    m_tileHEdit    = mkTileRow(tr("Tile Height:"),       48,  46, 1);
    m_tileXOffEdit = mkTileRow(tr("Horizontal Offset:"), 85,  83, 0);
    m_tileYOffEdit = mkTileRow(tr("Vertical Offset:"),  112, 110, 0);
    m_tileHSepEdit = mkTileRow(tr("Horizontal Sep:"),   149, 147, 0);
    m_tileVSepEdit = mkTileRow(tr("Vertical Sep:"),     176, 174, 0);

    root->addWidget(m_panel1, 0);
    root->addWidget(new BgDivider(this), 0);

    // --- Right ScrollBox1 preview (exact 1px #ACA899 border & windowFace #3A3A3A background) ---
    auto* scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setStyleSheet(dark
        ? QStringLiteral("QScrollArea { border: 1px solid #ACA899; background-color: #3A3A3A; }")
        : QStringLiteral("QScrollArea { border: 1px solid #7A7A7A; background-color: #F0F0F0; }"));
    scroll->viewport()->setStyleSheet(dark ? QStringLiteral("background-color: #3A3A3A;")
                                           : QStringLiteral("background-color: #F0F0F0;"));
    m_preview = new BackgroundPreviewCanvas(scroll);
    scroll->setWidget(m_preview);
    root->addWidget(scroll, 1);

    // Wire signals
    connect(m_nameEdit, &QLineEdit::textEdited, this, [this]() { setDirty(true); });
    connect(loadBtn, &QPushButton::clicked, this, &BackgroundEditorForm::onLoadBackground);
    connect(editBtn, &QPushButton::clicked, this, &BackgroundEditorForm::onEditBackground);
    connect(okBtn, &QPushButton::clicked, this, &ResourceEditorWindow::acceptAndClose);

    connect(m_tilesetCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncing) return;
        m_working.isTileset = on;
        setDirty(true);
        updateTilesetPanelVisibility();
        m_preview->setBackground(m_working);
    });

    auto wireTileEdit = [&](QLineEdit* ed, int& field, int minV) {
        connect(ed, &QLineEdit::textEdited, this, [this, &field, minV](const QString& s) {
            if (m_syncing) return;
            field = qMax(minV, s.toInt());
            setDirty(true);
            m_preview->setBackground(m_working);
        });
    };
    wireTileEdit(m_tileWEdit,    m_working.tileWidth,   1);
    wireTileEdit(m_tileHEdit,    m_working.tileHeight,  1);
    wireTileEdit(m_tileXOffEdit, m_working.tileHOffset, 0);
    wireTileEdit(m_tileYOffEdit, m_working.tileVOffset, 0);
    wireTileEdit(m_tileHSepEdit, m_working.tileHSep,    0);
    wireTileEdit(m_tileVSepEdit, m_working.tileVSep,    0);

    refreshUiFromWorking();
    KeyBindingsRuntime::instance().autoBindFormAnchors(QStringLiteral("BackgroundForm"), this);
}

QSize BackgroundEditorForm::sizeHint() const {
    return QSize(487, m_isGms ? 337 : 249);
}

void BackgroundEditorForm::updateTilesetPanelVisibility() {
    m_tileGrp->setVisible(m_working.isTileset);
    m_panel1->setFixedWidth(m_working.isTileset ? 302 : 150);
}

void BackgroundEditorForm::refreshUiFromWorking() {
    m_syncing = true;
    m_widthLabel->setText(tr("Width: %1").arg(m_working.image.width()));
    m_heightLabel->setText(tr("Height: %1").arg(m_working.image.height()));
    m_tilesetCheck->setChecked(m_working.isTileset);

    m_tileWEdit->setText(QString::number(m_working.tileWidth));
    m_tileHEdit->setText(QString::number(m_working.tileHeight));
    m_tileXOffEdit->setText(QString::number(m_working.tileHOffset));
    m_tileYOffEdit->setText(QString::number(m_working.tileVOffset));
    m_tileHSepEdit->setText(QString::number(m_working.tileHSep));
    m_tileVSepEdit->setText(QString::number(m_working.tileVSep));

    if (m_isGms) {
        m_hTileCheck->setChecked(m_working.hTile);
        m_vTileCheck->setChecked(m_working.vTile);
        m_for3DCheck->setChecked(m_working.for3D);
        const int tg = m_working.textureGroups.isEmpty() ? 0 : m_working.textureGroups.first();
        m_texGroupCombo->setCurrentIndex(qBound(0, tg, m_texGroupCombo->count() - 1));
    }

    updateTilesetPanelVisibility();
    m_preview->setBackground(m_working);
    m_syncing = false;
}

void BackgroundEditorForm::onLoadBackground() {
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Load Background"), QString(),
        tr("Images (*.png *.bmp *.gif *.jpg *.jpeg);;All Files (*.*)"));
    if (path.isEmpty()) return;
    QImage img(path);
    if (img.isNull()) {
        VclMessageBox::warning(this, tr("Load Background"), tr("Failed to load background image."));
        return;
    }
    m_working.image = img.convertToFormat(QImage::Format_ARGB32);
    setDirty(true);
    refreshUiFromWorking();
}

void BackgroundEditorForm::onSaveBackground() {
    if (m_working.image.isNull()) return;
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Save Background"), m_working.name + QStringLiteral(".png"),
        tr("PNG Images (*.png)"));
    if (!path.isEmpty()) {
        m_working.image.save(path, "PNG");
    }
}

void BackgroundEditorForm::onEditBackground() {
    QImage init = m_working.image;
    if (init.isNull()) {
        init = QImage(64, 64, QImage::Format_ARGB32);
        init.fill(Qt::transparent);
    }
    ImageEditorForm dlg(init, tr("Image Editor - %1").arg(m_working.name), this);
    if (dlg.exec() == QDialog::Accepted) {
        m_working.image = dlg.resultImage();
        setDirty(true);
        refreshUiFromWorking();
    }
}

bool BackgroundEditorForm::validateAndCommit() {
    const QString newName = m_nameEdit->text().trimmed();
    if (newName.isEmpty()) {
        VclMessageBox::warning(this, tr("Background Properties"), tr("Background name cannot be empty."));
        return false;
    }
    if (newName != m_originalName && m_project && m_project->resourceNameExists(newName)) {
        VclMessageBox::warning(this, tr("Background Properties"),
                             tr("A resource named '%1' already exists.").arg(newName));
        return false;
    }
    m_working.name = newName;
    const QString prevName = m_originalName;
    emit backgroundCommitted(prevName, m_working);
    m_originalName = newName;
    return true;
}

void BackgroundEditorForm::applyLiveEditsTo(Project& snapshot) const {
    QString targetName = m_originalName;
    const QString cand = m_nameEdit->text().trimmed();
    if (!cand.isEmpty() && cand != m_originalName && !snapshot.resourceNameExists(cand)) {
        if (snapshot.renameResource(ResourceCategory::Backgrounds, m_originalName, cand)) {
            targetName = cand;
        }
    }
    if (auto* dst = snapshot.backgrounds.findByName(targetName)) {
        BackgroundResource live = m_working;
        live.name = targetName;
        *dst = std::move(live);
    }
}

void BackgroundEditorForm::onProjectResourceRenamed(ResourceCategory cat,
                                                    const QString& oldName,
                                                    const QString& newName) {
    if (cat == ResourceCategory::Backgrounds && oldName == m_originalName) {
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
        setWindowTitle(tr("Background Properties: %1").arg(newName));
        setResourceKey(QStringLiteral("res:%1:%2").arg(static_cast<int>(ResourceCategory::Backgrounds)).arg(newName));
    }
}

bool BackgroundEditorForm::onProjectResourceDeleted(ResourceCategory cat, const QString& name) {
    return (cat == ResourceCategory::Backgrounds && name == m_originalName);
}

} // namespace gmide

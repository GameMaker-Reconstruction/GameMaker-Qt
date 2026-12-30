#include "ui/editors/GlobalGameSettingsDialog.h"
#include "skin/VclWindowFrame.h"
#include "skin/SkinManager.h"
#include "ui/editors/ImageProcessing.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGroupBox>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QRandomGenerator>
#include <QTabBar>
#include <QTabWidget>
#include <QUuid>

namespace gmide {

namespace {

const QStringList kGmsTargetPlatforms = {
    QStringLiteral("Windows"),
    QStringLiteral("Windows (YYC)"),
    QStringLiteral("Mac OS X"),
    QStringLiteral("Ubuntu (Linux)"),
    QStringLiteral("HTML5"),
    QStringLiteral("Android"),
    QStringLiteral("iOS"),
    QStringLiteral("Windows Phone 8"),
    QStringLiteral("Windows 8 (JS)"),
    QStringLiteral("Windows 8 (Native)"),
    QStringLiteral("Windows UWP"),
    QStringLiteral("PlayStation 4"),
    QStringLiteral("PlayStation Vita"),
    QStringLiteral("Xbox One"),
};

const QStringList kTexPageSizes = {
    QStringLiteral("256x256"),
    QStringLiteral("512x512"),
    QStringLiteral("1024x1024"),
    QStringLiteral("2048x2048"),
    QStringLiteral("4096x4096"),
    QStringLiteral("8192x8192"),
};

const int kTexPageInts[] = {256, 512, 1024, 2048, 4096, 8192};

QColor bgrToQColor(quint32 bgr) {
    return QColor(int(bgr & 0xFFu), int((bgr >> 8) & 0xFFu), int((bgr >> 16) & 0xFFu));
}

quint32 qColorToBgr(const QColor& c) {
    return quint32(c.red()) | (quint32(c.green()) << 8) | (quint32(c.blue()) << 16);
}

QColor parseDelphiColorString(const QString& s) {
    const QString t = s.trimmed();
    if (t.compare(QStringLiteral("clBlack"), Qt::CaseInsensitive) == 0) return Qt::black;
    if (t.compare(QStringLiteral("clWhite"), Qt::CaseInsensitive) == 0) return Qt::white;
    if (t.compare(QStringLiteral("clGray"), Qt::CaseInsensitive) == 0) return QColor(128, 128, 128);
    if (t.compare(QStringLiteral("clSilver"), Qt::CaseInsensitive) == 0) return QColor(192, 192, 192);
    if (t.compare(QStringLiteral("clRed"), Qt::CaseInsensitive) == 0) return Qt::red;
    if (t.compare(QStringLiteral("clGreen"), Qt::CaseInsensitive) == 0) return Qt::darkGreen;
    if (t.compare(QStringLiteral("clBlue"), Qt::CaseInsensitive) == 0) return Qt::blue;
    if (t.startsWith(QLatin1Char('$'))) {
        bool ok = false;
        const quint32 bgr = t.mid(1).toUInt(&ok, 16);
        if (ok) return bgrToQColor(bgr);
    }
    if (t.startsWith(QLatin1Char('#'))) {
        QColor c(t);
        if (c.isValid()) return c;
    }
    bool ok = false;
    const quint32 num = t.toUInt(&ok);
    if (ok) return bgrToQColor(num);
    return Qt::black;
}

QString formatDelphiColorString(const QColor& c) {
    if (c == Qt::black) return QStringLiteral("clBlack");
    if (c == Qt::white) return QStringLiteral("clWhite");
    return QStringLiteral("$%1").arg(qColorToBgr(c), 6, 16, QLatin1Char('0')).toUpper();
}

void styleSwatch(QPushButton* btn, const QColor& c) {
    btn->setStyleSheet(QStringLiteral("QPushButton { background-color: %1; border: 1px solid #000000; padding: 0px; }")
                           .arg(c.name()));
}

bool optBool(const GmsConfig& cfg, const QString& key, bool def = false) {
    const QString v = cfg.optionValue(key);
    if (v.isEmpty()) return def;
    return v.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0 || v == QStringLiteral("-1") || v == QStringLiteral("1");
}

void setOptBool(GmsConfig& cfg, const QString& key, bool val) {
    cfg.setOptionValue(key, val ? QStringLiteral("true") : QStringLiteral("false"));
}

int texPageIndexFromOption(const QString& val) {
    const int n = val.toInt();
    for (int i = 0; i < 6; ++i) {
        if (kTexPageInts[i] == n) return i;
    }
    return 3; // 2048 default
}

qint64 parseTargetMaskString(const QString& s) {
    const QString t = s.trimmed();
    if (t.isEmpty()) return 0x7FFFFFFFFFFFFFFFLL;
    bool ok = false;
    if (t.startsWith(QLatin1Char('$'))) {
        const qulonglong u = t.mid(1).toULongLong(&ok, 16);
        if (ok) return static_cast<qint64>(u);
    }
    const qint64 n = t.toLongLong(&ok);
    return ok ? n : 0x7FFFFFFFFFFFFFFFLL;
}

QString formatTargetMaskHex(qint64 mask) {
    return QStringLiteral("$%1").arg(static_cast<qulonglong>(mask), 0, 16);
}

void loadPreviewLabel(QLabel* lbl, const QString& path, const QSize& boxSize) {
    lbl->setAlignment(Qt::AlignCenter);
    lbl->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    QPixmap pm(path);
    if (!pm.isNull()) {
        lbl->setPixmap(pm.scaled(boxSize - QSize(4, 4), Qt::KeepAspectRatio, Qt::SmoothTransformation));
    } else {
        lbl->setText(QObject::tr("(No image)"));
    }
}

} // namespace

// ============================================================================
// Exact 1:1 TAudioGroupsForm (412x159 client)
// ============================================================================
AssignAudioGroupDialog::AssignAudioGroupDialog(const QString& soundGroupName,
                                               const QStringList& audioGroupNames,
                                               int currentGroupIndex,
                                               QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false),
      m_selectedIndex(qMax(0, currentGroupIndex)) {
    setWindowTitle(tr("Assign Audio Group"));
    setClientFixedSize(412, 159);
    auto* body = contentWidget();
    auto& skin = SkinManager::instance();

    auto* grp = new QGroupBox(body);
    grp->setGeometry(6, 4, 400, 114);

    (new QLabel(tr("Assign all sounds in group:"), grp))->setGeometry(22, 13, 145, 13);
    auto* nameLbl = new QLabel(soundGroupName, grp);
    nameLbl->setGeometry(170, 13, 210, 13);
    nameLbl->setFont(SkinManager::uiFont(true));

    (new QLabel(tr("to Audio Group:"), grp))->setGeometry(22, 32, 100, 13);
    auto* combo = new QComboBox(grp);
    combo->setGeometry(22, 51, 249, 21);
    for (const QString& ag : audioGroupNames) combo->addItem(ag);
    if (combo->count() == 0) combo->addItem(QStringLiteral("Default"));
    combo->setCurrentIndex(qBound(0, currentGroupIndex, combo->count() - 1));

    auto* okBtn = new QPushButton(tr("&OK"), body);
    okBtn->setGeometry(8, 126, 75, 25);
    okBtn->setIcon(skin.dfmGlyph(QStringLiteral("TAudioGroupsForm_AudioGroupsForm_TBitBtn_AG_OKBtn_Glyph_Data.png")));
    okBtn->setDefault(true);

    auto* cancelBtn = new QPushButton(tr("&Cancel"), body);
    cancelBtn->setGeometry(329, 126, 75, 25);
    cancelBtn->setIcon(skin.dfmGlyph(QStringLiteral("TAudioGroupsForm_AudioGroupsForm_TBitBtn_AG_CancelBtn_Glyph_Data.png")));

    connect(okBtn, &QPushButton::clicked, this, [this, combo]() {
        m_selectedIndex = combo->currentIndex();
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
}

// ============================================================================
// GlobalGameSettingsDialog
// ============================================================================
GlobalGameSettingsDialog::GlobalGameSettingsDialog(const Project& project, QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false),
      m_projectRef(project),
      m_dialect(project.dialect),
      m_gameId(project.gameId),
      m_gm8(project.gm8Settings),
      m_gmsConfigs(project.gmsConfigs) {
    setWindowTitle(tr("Global Game Settings"));

    if (m_dialect == ProjectDialect::GMS14) {
        if (m_gmsConfigs.isEmpty()) {
            GmsConfig def;
            def.name = QStringLiteral("Default");
            m_gmsConfigs.append(def);
        }
        m_activeConfigIdx = 0;
        for (int i = 0; i < m_gmsConfigs.size(); ++i) {
            if (m_gmsConfigs[i].name == project.activeConfigName) {
                m_activeConfigIdx = i;
                break;
            }
        }
        if (m_gmsConfigs[m_activeConfigIdx].name.compare(QStringLiteral("Default"), Qt::CaseInsensitive) == 0) {
            setWindowTitle(tr("Global Game Settings"));
        } else {
            setWindowTitle(tr("Global Game Settings (%1)").arg(m_gmsConfigs[m_activeConfigIdx].name));
        }
        buildGmsUi();
    } else {
        buildGm8Ui();
    }
}

GmsConfig& GlobalGameSettingsDialog::activeConfig() {
    return m_gmsConfigs[m_activeConfigIdx];
}

const GmsConfig& GlobalGameSettingsDialog::activeConfig() const {
    return m_gmsConfigs[m_activeConfigIdx];
}

QString GlobalGameSettingsDialog::resolveConfigAssetPath(const QString& relPath) const {
    if (relPath.isEmpty() || relPath == QStringLiteral("nil")) return {};
    if (QFileInfo(relPath).isAbsolute()) return relPath;
    if (!m_projectRef.filePath.isEmpty()) {
        QString norm = relPath;
        norm.replace(QLatin1Char('\\'), QLatin1Char('/'));
        return QFileInfo(m_projectRef.filePath).dir().filePath(norm);
    }
    return {};
}

// ============================================================================
// GM 8.0 / 8.1 / 8.2 Exact 1:1 TOptionForm (411x464 client)
// ============================================================================
void GlobalGameSettingsDialog::buildGm8Ui() {
    setClientFixedSize(411, 464);
    auto* body = contentWidget();
    auto& skin = SkinManager::instance();

    auto* tabs = new QTabWidget(body);
    tabs->setGeometry(0, 0, 411, 425);

    // --- Tab 1: Graphics ---
    auto* tabGfx = new QWidget();
    auto* g1 = new QGroupBox(tabGfx);
    g1->setGeometry(2, 0, 401, 395);

    m_gm8Fullscreen = new QCheckBox(tr("Start in &full-screen mode"), g1);
    m_gm8Fullscreen->setGeometry(16, 16, 233, 17);
    m_gm8Fullscreen->setChecked(m_gm8.fullscreen);

    auto* scGrp = new QGroupBox(tr(" Scaling "), g1);
    scGrp->setGeometry(16, 40, 201, 89);
    m_gm8ScaleFixed = new QRadioButton(tr("Fixed scale (in %):"), scGrp);
    m_gm8ScaleFixed->setGeometry(16, 16, 113, 17);
    m_gm8ScaleVal = new QLineEdit(QString::number(m_gm8.scaling > 0 ? m_gm8.scaling : 100), scGrp);
    m_gm8ScaleVal->setGeometry(128, 16, 49, 21);
    m_gm8ScaleVal->setValidator(new QIntValidator(1, 999, m_gm8ScaleVal));
    m_gm8ScaleAspect = new QRadioButton(tr("Keep aspect ratio"), scGrp);
    m_gm8ScaleAspect->setGeometry(16, 40, 161, 17);
    m_gm8ScaleFull = new QRadioButton(tr("Full scale"), scGrp);
    m_gm8ScaleFull->setGeometry(16, 64, 161, 17);
    if (m_gm8.scaling == 0) m_gm8ScaleFull->setChecked(true);
    else if (m_gm8.scaling < 0) m_gm8ScaleAspect->setChecked(true);
    else m_gm8ScaleFixed->setChecked(true);

    m_gm8Interpolate = new QCheckBox(tr("&Interpolate colors between pixels"), g1);
    m_gm8Interpolate->setGeometry(16, 136, 233, 17);
    m_gm8Interpolate->setChecked(m_gm8.interpolatePixels);

    (new QLabel(tr("Color outside the room region:"), g1))->setGeometry(16, 160, 148, 17);
    m_gm8ClearColorBtn = new QPushButton(g1);
    m_gm8ClearColorBtn->setGeometry(168, 160, 73, 17);
    styleSwatch(m_gm8ClearColorBtn, bgrToQColor(m_gm8.clearColor));
    connect(m_gm8ClearColorBtn, &QPushButton::clicked, this, [this]() {
        const QColor c = QColorDialog::getColor(bgrToQColor(m_gm8.clearColor), this, tr("Window Color"));
        if (c.isValid()) {
            m_gm8.clearColor = qColorToBgr(c);
            styleSwatch(m_gm8ClearColorBtn, c);
        }
    });

    m_gm8AllowResize = new QCheckBox(tr("&Allow the player to resize the game window"), g1);
    m_gm8AllowResize->setGeometry(16, 184, 260, 17);
    m_gm8AllowResize->setChecked(m_gm8.allowResize);

    m_gm8AlwaysOnTop = new QCheckBox(tr("Le&t the game window always stay on top"), g1);
    m_gm8AlwaysOnTop->setGeometry(16, 208, 260, 17);
    m_gm8AlwaysOnTop->setChecked(m_gm8.alwaysOnTop);

    m_gm8DontDrawBorder = new QCheckBox(tr("Don't draw a &border in windowed mode"), g1);
    m_gm8DontDrawBorder->setGeometry(16, 232, 260, 17);
    m_gm8DontDrawBorder->setChecked(m_gm8.dontDrawBorder);

    m_gm8DontShowButtons = new QCheckBox(tr("Don't &show the buttons in the window caption"), g1);
    m_gm8DontShowButtons->setGeometry(16, 256, 270, 17);
    m_gm8DontShowButtons->setChecked(m_gm8.dontShowButtons);

    m_gm8DisplayCursor = new QCheckBox(tr("Display the c&ursor"), g1);
    m_gm8DisplayCursor->setGeometry(16, 280, 233, 17);
    m_gm8DisplayCursor->setChecked(m_gm8.displayCursor);

    m_gm8FreezeFocus = new QCheckBox(tr("&Freeze the game when the window loses focus"), g1);
    m_gm8FreezeFocus->setGeometry(16, 304, 280, 17);
    m_gm8FreezeFocus->setChecked(m_gm8.freezeOnLoseFocus);

    m_gm8DisableScreensaver = new QCheckBox(tr("&Disable screensavers and power saving actions"), g1);
    m_gm8DisableScreensaver->setGeometry(16, 327, 337, 17);
    m_gm8DisableScreensaver->setChecked(m_gm8.disableScreensaver);

    m_gm8SoftwareVertex = new QCheckBox(tr("Force Software &Vertex Processing"), g1);
    m_gm8SoftwareVertex->setGeometry(16, 350, 337, 17);
    if (m_dialect == ProjectDialect::GM82) {
        m_gm8SoftwareVertex->setVisible(false);
    }
    tabs->addTab(tabGfx, tr("&Graphics"));

    // --- Tab 2: Resolution ---
    auto* tabRes = new QWidget();
    auto* g5 = new QGroupBox(tabRes);
    g5->setGeometry(2, 0, 401, 395);

    m_gm8SetRes = new QCheckBox(tr("Set the &resolution of the screen"), g5);
    m_gm8SetRes->setGeometry(16, 16, 233, 17);
    m_gm8SetRes->setChecked(m_gm8.setResolution);

    m_gm8ResPanel = new QWidget(g5);
    m_gm8ResPanel->setGeometry(24, 40, 369, 193);
    m_gm8ResPanel->setEnabled(m_gm8.setResolution);
    connect(m_gm8SetRes, &QCheckBox::toggled, m_gm8ResPanel, &QWidget::setEnabled);

    auto* colGrp = new QGroupBox(tr(" Color Depth "), m_gm8ResPanel);
    colGrp->setGeometry(8, 0, 105, 85);
    const QString colNames[3] = {tr("No Change"), tr("16-bit"), tr("32-bit")};
    for (int i = 0; i < 3; ++i) {
        m_gm8ColDepth[i] = new QRadioButton(colNames[i], colGrp);
        m_gm8ColDepth[i]->setGeometry(10, 18 + i * 20, 88, 17);
        m_gm8ColDepth[i]->setChecked(m_gm8.colorDepth == i);
    }

    auto* resGrp = new QGroupBox(tr(" Resolution "), m_gm8ResPanel);
    resGrp->setGeometry(128, 0, 105, 169);
    const QString resNames[7] = {tr("No change"), tr("320x240"), tr("640x480"), tr("800x600"),
                                 tr("1024x768"), tr("1280x1024"), tr("1600x1200")};
    for (int i = 0; i < 7; ++i) {
        m_gm8ResOpt[i] = new QRadioButton(resNames[i], resGrp);
        m_gm8ResOpt[i]->setGeometry(10, 18 + i * 20, 90, 17);
        m_gm8ResOpt[i]->setChecked(m_gm8.resolution == i);
    }

    auto* freqGrp = new QGroupBox(tr(" Frequency "), m_gm8ResPanel);
    freqGrp->setGeometry(248, 0, 105, 145);
    const QString freqNames[6] = {tr("No Change"), tr("60"), tr("70"), tr("85"), tr("100"), tr("120")};
    for (int i = 0; i < 6; ++i) {
        m_gm8FreqOpt[i] = new QRadioButton(freqNames[i], freqGrp);
        m_gm8FreqOpt[i]->setGeometry(10, 18 + i * 20, 88, 17);
        m_gm8FreqOpt[i]->setChecked(m_gm8.frequency == i);
    }

    m_gm8Vsync = new QCheckBox(tr("&Use synchronization to avoid tearing"), g5);
    m_gm8Vsync->setGeometry(24, 240, 260, 17);
    m_gm8Vsync->setChecked(m_gm8.vsync);
    tabs->addTab(tabRes, tr("&Resolution"));

    // --- Tab 3: Other ---
    auto* tabOther = new QWidget();
    auto* go = new QGroupBox(tabOther);
    go->setGeometry(2, 0, 401, 395);

    auto* keysGrp = new QGroupBox(tr(" Default Keys "), go);
    keysGrp->setGeometry(8, 17, 385, 161);
    m_gm8EscClose = new QCheckBox(tr("Let <Esc> en&d the game"), keysGrp);
    m_gm8EscClose->setGeometry(8, 16, 305, 17);
    m_gm8EscClose->setChecked(m_gm8.escCloseGame);
    m_gm8CloseAsEsc = new QCheckBox(tr("&Treat the close button as <Esc> key"), keysGrp);
    m_gm8CloseAsEsc->setGeometry(32, 40, 305, 17);
    m_gm8CloseAsEsc->setChecked(m_gm8.treatCloseAsEsc);
    m_gm8F1Help = new QCheckBox(tr("Let <F1> show the game i&nformation"), keysGrp);
    m_gm8F1Help->setGeometry(8, 64, 305, 17);
    m_gm8F1Help->setChecked(m_gm8.f1HelpMenu);
    m_gm8F4Full = new QCheckBox(tr("Let <F4> s&witch between screen modes"), keysGrp);
    m_gm8F4Full->setGeometry(8, 88, 305, 17);
    m_gm8F4Full->setChecked(m_gm8.f4FullscreenToggle);
    m_gm8F5F6Save = new QCheckBox(tr("Let <F5> s&ave the game and <F6> load a game"), keysGrp);
    m_gm8F5F6Save->setGeometry(8, 112, 305, 17);
    m_gm8F5F6Save->setChecked(m_gm8.f5SaveF6Load);
    m_gm8F9Shot = new QCheckBox(tr("Let <F9> take a &screenshot of the game"), keysGrp);
    m_gm8F9Shot->setGeometry(8, 136, 305, 17);
    m_gm8F9Shot->setChecked(m_gm8.f9Screenshot);

    auto* prioGrp = new QGroupBox(tr("Game Process Priority "), go);
    prioGrp->setGeometry(8, 184, 385, 41);
    const QString prioNames[3] = {tr("Normal"), tr("High"), tr("Highest")};
    for (int i = 0; i < 3; ++i) {
        m_gm8Priority[i] = new QRadioButton(prioNames[i], prioGrp);
        m_gm8Priority[i]->setGeometry(12 + i * 124, 16, 110, 17);
        m_gm8Priority[i]->setChecked(m_gm8.priority == i);
    }

    auto* verGrp = new QGroupBox(tr(" Version Information "), go);
    verGrp->setGeometry(8, 232, 385, 153);
    (new QLabel(tr("Major:"), verGrp))->setGeometry(24, 24, 41, 17);
    m_gm8VerMajor = new QLineEdit(QString::number(m_gm8.versionMajor), verGrp);
    m_gm8VerMajor->setGeometry(72, 24, 33, 21);
    (new QLabel(tr("Minor:"), verGrp))->setGeometry(112, 24, 41, 17);
    m_gm8VerMinor = new QLineEdit(QString::number(m_gm8.versionMinor), verGrp);
    m_gm8VerMinor->setGeometry(160, 24, 33, 21);
    (new QLabel(tr("Release:"), verGrp))->setGeometry(200, 24, 45, 17);
    m_gm8VerRelease = new QLineEdit(QString::number(m_gm8.versionRelease), verGrp);
    m_gm8VerRelease->setGeometry(248, 24, 33, 21);
    (new QLabel(tr("Build:"), verGrp))->setGeometry(288, 24, 41, 17);
    m_gm8VerBuild = new QLineEdit(QString::number(m_gm8.versionBuild), verGrp);
    m_gm8VerBuild->setGeometry(336, 24, 33, 21);

    (new QLabel(tr("Company:"), verGrp))->setGeometry(8, 48, 60, 17);
    m_gm8Company = new QLineEdit(m_gm8.company, verGrp);
    m_gm8Company->setGeometry(72, 48, 305, 21);
    (new QLabel(tr("Product:"), verGrp))->setGeometry(8, 72, 60, 17);
    m_gm8Product = new QLineEdit(m_gm8.product, verGrp);
    m_gm8Product->setGeometry(72, 72, 305, 21);
    (new QLabel(tr("Copyright:"), verGrp))->setGeometry(8, 96, 60, 17);
    m_gm8Copyright = new QLineEdit(m_gm8.copyright, verGrp);
    m_gm8Copyright->setGeometry(72, 96, 305, 21);
    (new QLabel(tr("Description:"), verGrp))->setGeometry(8, 120, 62, 17);
    m_gm8Description = new QLineEdit(m_gm8.description, verGrp);
    m_gm8Description->setGeometry(72, 120, 305, 21);
    tabs->addTab(tabOther, tr("&Other"));

    // --- Tab 4: Loading ---
    auto* tabLoad = new QWidget();
    auto* gl = new QGroupBox(tabLoad);
    gl->setGeometry(2, 0, 401, 395);

    m_gm8CustomLoadImg = new QCheckBox(tr("Show your own i&mage while loading"), gl);
    m_gm8CustomLoadImg->setGeometry(16, 16, 230, 17);
    m_gm8CustomLoadImg->setChecked(m_gm8.customLoadImage);

    auto* chgLoadBtn = new QPushButton(tr("Ch&ange Image"), gl);
    chgLoadBtn->setGeometry(32, 40, 95, 25);
    connect(chgLoadBtn, &QPushButton::clicked, this, [this]() {
        const QString p = QFileDialog::getOpenFileName(this, tr("Select Loading Image"), {},
                                                       tr("Images (*.png *.bmp *.jpg *.gif)"));
        if (!p.isEmpty()) {
            QFile f(p);
            if (f.open(QIODevice::ReadOnly)) m_gm8.loadImageBytes = f.readAll();
        }
    });

    m_gm8LoadTransp = new QCheckBox(tr("Make image partially &transparent"), gl);
    m_gm8LoadTransp->setGeometry(32, 72, 233, 17);
    m_gm8LoadTransp->setChecked(m_gm8.loadTransparent);
    auto* lblLoadAlpha = new QLabel(tr("Make translucent with &alpha value:"), gl);
    lblLoadAlpha->setGeometry(32, 96, 169, 21);
    m_gm8LoadAlpha = new QLineEdit(QString::number(m_gm8.loadAlpha), gl);
    m_gm8LoadAlpha->setGeometry(200, 96, 41, 21);
    m_gm8LoadAlpha->setValidator(new QIntValidator(0, 255, m_gm8LoadAlpha));
    lblLoadAlpha->setBuddy(m_gm8LoadAlpha);

    auto* barGrp = new QGroupBox(gl);
    barGrp->setGeometry(16, 136, 369, 129);
    m_gm8NoBar = new QRadioButton(tr("No loading progress bar"), barGrp);
    m_gm8NoBar->setGeometry(8, 8, 190, 17);
    m_gm8DefBar = new QRadioButton(tr("Default loading progress bar"), barGrp);
    m_gm8DefBar->setGeometry(8, 32, 190, 17);
    m_gm8OwnBar = new QRadioButton(tr("Own loading progress bar"), barGrp);
    m_gm8OwnBar->setGeometry(8, 56, 190, 17);
    m_gm8NoBar->setChecked(m_gm8.loadingBarMode == 0);
    m_gm8DefBar->setChecked(m_gm8.loadingBarMode == 1);
    m_gm8OwnBar->setChecked(m_gm8.loadingBarMode == 2);

    auto* backBarBtn = new QPushButton(tr("&Back Image"), barGrp);
    backBarBtn->setGeometry(40, 74, 89, 25);
    connect(backBarBtn, &QPushButton::clicked, this, [this]() {
        const QString p = QFileDialog::getOpenFileName(this, tr("Back Progress Bar Image"), {}, tr("Images (*.png *.bmp)"));
        if (!p.isEmpty()) {
            QFile f(p);
            if (f.open(QIODevice::ReadOnly)) m_gm8.loadingBarBackPng = f.readAll();
        }
    });
    auto* frontBarBtn = new QPushButton(tr("&Front Image"), barGrp);
    frontBarBtn->setGeometry(144, 74, 89, 25);
    connect(frontBarBtn, &QPushButton::clicked, this, [this]() {
        const QString p = QFileDialog::getOpenFileName(this, tr("Front Progress Bar Image"), {}, tr("Images (*.png *.bmp)"));
        if (!p.isEmpty()) {
            QFile f(p);
            if (f.open(QIODevice::ReadOnly)) m_gm8.loadingBarFrontPng = f.readAll();
        }
    });
    m_gm8ScaleBar = new QCheckBox(tr("Scale progress bar image"), barGrp);
    m_gm8ScaleBar->setGeometry(40, 104, 195, 17);
    m_gm8ScaleBar->setChecked(m_gm8.scaleProgressBar);

    (new QLabel(tr("Game Icon:"), gl))->setGeometry(18, 296, 60, 17);
    m_gm8IconPreview = new QLabel(gl);
    m_gm8IconPreview->setGeometry(80, 288, 32, 32);
    m_gm8IconPreview->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    m_gm8IconPreview->setAlignment(Qt::AlignCenter);
    {
        QPixmap pm;
        if (!m_gm8.iconBytes.isEmpty()) {
            pm.loadFromData(m_gm8.iconBytes);
        } else {
            pm = QIcon(skin.resourcesRoot() + QStringLiteral("/icons/app_gm8.ico")).pixmap(32, 32);
        }
        if (!pm.isNull()) m_gm8IconPreview->setPixmap(pm.scaled(30, 30, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    auto* chgIconBtn = new QPushButton(tr("C&hange Icon"), gl);
    chgIconBtn->setGeometry(128, 296, 105, 25);
    connect(chgIconBtn, &QPushButton::clicked, this, [this]() {
        const QString p = QFileDialog::getOpenFileName(this, tr("Select Game Icon"), {}, tr("Icons (*.ico *.png)"));
        if (!p.isEmpty()) {
            QFile f(p);
            if (f.open(QIODevice::ReadOnly)) {
                m_gm8.iconBytes = f.readAll();
                QPixmap pm;
                pm.loadFromData(m_gm8.iconBytes);
                if (!pm.isNull()) m_gm8IconPreview->setPixmap(pm.scaled(30, 30, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            }
        }
    });

    auto* lblGm8Id = new QLabel(tr("Ga&me Identifier:"), gl);
    lblGm8Id->setGeometry(16, 336, 78, 17);
    m_gm8GameIdEdit = new QLineEdit(QString::number(m_gameId), gl);
    m_gm8GameIdEdit->setGeometry(96, 336, 89, 21);
    m_gm8GameIdEdit->setValidator(new QIntValidator(0, 999999999, m_gm8GameIdEdit));
    lblGm8Id->setBuddy(m_gm8GameIdEdit);
    tabs->addTab(tabLoad, tr("&Loading"));

    // --- Tab 5: Errors ---
    auto* tabErr = new QWidget();
    auto* ge = new QGroupBox(tabErr);
    ge->setGeometry(2, 0, 401, 395);
    m_gm8DisplayErr = new QCheckBox(tr("&Display error messages"), ge);
    m_gm8DisplayErr->setGeometry(16, 16, 260, 17);
    m_gm8DisplayErr->setChecked(m_gm8.showErrorMessages);
    m_gm8LogErr = new QCheckBox(tr("&Write error messages to file game_errors.log"), ge);
    m_gm8LogErr->setGeometry(16, 40, 290, 17);
    m_gm8LogErr->setChecked(m_gm8.logErrors);
    m_gm8AbortErr = new QCheckBox(tr("&Abort on all error messages"), ge);
    m_gm8AbortErr->setGeometry(16, 64, 260, 17);
    m_gm8AbortErr->setChecked(m_gm8.alwaysAbort);
    m_gm8ZeroUninit = new QCheckBox(tr("&Treat uninitialized variables as value 0"), ge);
    m_gm8ZeroUninit->setGeometry(16, 88, 280, 17);
    m_gm8ZeroUninit->setChecked(m_gm8.zeroUninitializedVars);
    m_gm8ArgErr = new QCheckBox(tr("Throw an error when arguments aren't initialised correctly."), ge);
    m_gm8ArgErr->setGeometry(16, 111, 330, 17);
    m_gm8ArgErr->setChecked(m_gm8.errorOnUninitializedArgs);
    if (m_dialect == ProjectDialect::GM82) {
        m_gm8SwapCreate = new QCheckBox(tr("Run instance Creation Code after Create events"), ge);
        m_gm8SwapCreate->setGeometry(16, 136, 350, 17);
        m_gm8SwapCreate->setChecked(m_gm8.swapCreationEvents);
    }
    tabs->addTab(tabErr, m_dialect == ProjectDialect::GM82 ? tr("&Code Options") : tr("&Errors"));

    // --- Tab 6: Info ---
    auto* tabInfo = new QWidget();
    auto* gi = new QGroupBox(tabInfo);
    gi->setGeometry(2, 0, 401, 395);
    (new QLabel(tr("Author:"), gi))->setGeometry(8, 16, 81, 17);
    m_gm8Author = new QLineEdit(m_gm8.author, gi);
    m_gm8Author->setGeometry(96, 16, 297, 21);
    (new QLabel(tr("Version:"), gi))->setGeometry(8, 48, 81, 17);
    m_gm8Version = new QLineEdit(m_gm8.version, gi);
    m_gm8Version->setGeometry(96, 48, 297, 21);
    (new QLabel(tr("Last changed:"), gi))->setGeometry(8, 80, 81, 17);
    m_gm8LastChanged = new QLineEdit(QString::number(m_gm8.lastChanged, 'f', 2), gi);
    m_gm8LastChanged->setGeometry(95, 80, 298, 21);
    m_gm8LastChanged->setReadOnly(true);
    (new QLabel(tr("Information:"), gi))->setGeometry(8, 104, 81, 17);
    m_gm8Info = new QPlainTextEdit(m_gm8.information, gi);
    m_gm8Info->setGeometry(8, 128, 385, 257);
    tabs->addTab(tabInfo, tr("In&fo"));

    // OK & Cancel buttons (exact 8,432 & 328,432)
    auto* okBtn = new QPushButton(tr("&OK"), body);
    okBtn->setGeometry(8, 432, 75, 25);
    okBtn->setIcon(skin.dfmGlyph(QStringLiteral("TOptionForm_OptionForm_TBitBtn_OKBtn_Glyph_Data.png")));
    okBtn->setDefault(true);
    auto* cancelBtn = new QPushButton(tr("&Cancel"), body);
    cancelBtn->setGeometry(328, 432, 75, 25);
    cancelBtn->setIcon(skin.dfmGlyph(QStringLiteral("TOptionForm_OptionForm_TBitBtn_CancelBtn_Glyph_Data.png")));

    connect(okBtn, &QPushButton::clicked, this, [this]() {
        commitGm8UiToModel();
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
}

void GlobalGameSettingsDialog::commitGm8UiToModel() {
    m_gm8.fullscreen = m_gm8Fullscreen->isChecked();
    if (m_gm8ScaleFull->isChecked()) m_gm8.scaling = 0;
    else if (m_gm8ScaleAspect->isChecked()) m_gm8.scaling = -1;
    else m_gm8.scaling = qMax(1, m_gm8ScaleVal->text().toInt());

    m_gm8.interpolatePixels = m_gm8Interpolate->isChecked();
    m_gm8.allowResize = m_gm8AllowResize->isChecked();
    m_gm8.alwaysOnTop = m_gm8AlwaysOnTop->isChecked();
    m_gm8.dontDrawBorder = m_gm8DontDrawBorder->isChecked();
    m_gm8.dontShowButtons = m_gm8DontShowButtons->isChecked();
    m_gm8.displayCursor = m_gm8DisplayCursor->isChecked();
    m_gm8.freezeOnLoseFocus = m_gm8FreezeFocus->isChecked();
    m_gm8.disableScreensaver = m_gm8DisableScreensaver->isChecked();

    m_gm8.setResolution = m_gm8SetRes->isChecked();
    for (int i = 0; i < 3; ++i) if (m_gm8ColDepth[i]->isChecked()) m_gm8.colorDepth = i;
    for (int i = 0; i < 7; ++i) if (m_gm8ResOpt[i]->isChecked()) m_gm8.resolution = i;
    for (int i = 0; i < 6; ++i) if (m_gm8FreqOpt[i]->isChecked()) m_gm8.frequency = i;
    m_gm8.vsync = m_gm8Vsync->isChecked();

    m_gm8.escCloseGame = m_gm8EscClose->isChecked();
    m_gm8.treatCloseAsEsc = m_gm8CloseAsEsc->isChecked();
    m_gm8.f1HelpMenu = m_gm8F1Help->isChecked();
    m_gm8.f4FullscreenToggle = m_gm8F4Full->isChecked();
    m_gm8.f5SaveF6Load = m_gm8F5F6Save->isChecked();
    m_gm8.f9Screenshot = m_gm8F9Shot->isChecked();
    for (int i = 0; i < 3; ++i) if (m_gm8Priority[i]->isChecked()) m_gm8.priority = i;
    m_gm8.versionMajor = m_gm8VerMajor->text().toUInt();
    m_gm8.versionMinor = m_gm8VerMinor->text().toUInt();
    m_gm8.versionRelease = m_gm8VerRelease->text().toUInt();
    m_gm8.versionBuild = m_gm8VerBuild->text().toUInt();
    m_gm8.company = m_gm8Company->text();
    m_gm8.product = m_gm8Product->text();
    m_gm8.copyright = m_gm8Copyright->text();
    m_gm8.description = m_gm8Description->text();

    m_gm8.customLoadImage = m_gm8CustomLoadImg->isChecked();
    m_gm8.loadTransparent = m_gm8LoadTransp->isChecked();
    m_gm8.loadAlpha = qBound(0, m_gm8LoadAlpha->text().toInt(), 255);
    if (m_gm8NoBar->isChecked()) m_gm8.loadingBarMode = 0;
    else if (m_gm8OwnBar->isChecked()) m_gm8.loadingBarMode = 2;
    else m_gm8.loadingBarMode = 1;
    m_gm8.scaleProgressBar = m_gm8ScaleBar->isChecked();
    m_gameId = m_gm8GameIdEdit->text().toUInt();

    m_gm8.showErrorMessages = m_gm8DisplayErr->isChecked();
    m_gm8.logErrors = m_gm8LogErr->isChecked();
    m_gm8.alwaysAbort = m_gm8AbortErr->isChecked();
    m_gm8.zeroUninitializedVars = m_gm8ZeroUninit->isChecked();
    m_gm8.errorOnUninitializedArgs = m_gm8ArgErr->isChecked();
    if (m_gm8SwapCreate) m_gm8.swapCreationEvents = m_gm8SwapCreate->isChecked();

    m_gm8.author = m_gm8Author->text();
    m_gm8.version = m_gm8Version->text();
    m_gm8.information = m_gm8Info->toPlainText();
}

// ============================================================================
// GMS 1.4 Exact 1:1 TOptionForm (678x484) + Embedded TOptionStudioForm Tabs
// ============================================================================
void GlobalGameSettingsDialog::buildGmsUi() {
    setClientFixedSize(678, 484);
    auto* body = contentWidget();
    auto& skin = SkinManager::instance();

    auto* tabs = new QTabWidget(body);
    tabs->setGeometry(0, 0, 678, 455);
    tabs->setUsesScrollButtons(true);

    auto addTabPage = [&](const QString& title, void (GlobalGameSettingsDialog::*builder)(QWidget*)) {
        auto* page = new QWidget();
        (this->*builder)(page);
        tabs->addTab(page, title);
    };

    // Exact GMS 1.4 TOptionForm tab order
    addTabPage(tr("&General"), &GlobalGameSettingsDialog::buildGmsGeneralTab);
    addTabPage(tr("&Texture Groups"), &GlobalGameSettingsDialog::buildGmsTextureGroupsTab);
    addTabPage(tr("Audio Groups"), &GlobalGameSettingsDialog::buildGmsAudioGroupsTab);
    addTabPage(tr("Project In&fo"), &GlobalGameSettingsDialog::buildGmsProjectInfoTab);
    addTabPage(tr("Windows"), &GlobalGameSettingsDialog::buildGmsWindowsTab);
    addTabPage(tr("Mac OS X"), &GlobalGameSettingsDialog::buildGmsMacTab);
    addTabPage(tr("Linux"), &GlobalGameSettingsDialog::buildGmsLinuxTab);
    addTabPage(tr("HTML5"), &GlobalGameSettingsDialog::buildGmsHtml5Tab);
    addTabPage(tr("Steam"), &GlobalGameSettingsDialog::buildGmsSteamTab);
    addTabPage(tr("Source Control"), &GlobalGameSettingsDialog::buildGmsSourceControlTab);

    auto* okBtn = new QPushButton(tr("&OK"), body);
    okBtn->setGeometry(8, 457, 75, 25);
    okBtn->setIcon(skin.dfmGlyph(QStringLiteral("TOptionForm_OptionForm_TBitBtn_OKBtn_Glyph_Data.png")));
    okBtn->setDefault(true);
    auto* cancelBtn = new QPushButton(tr("&Cancel"), body);
    cancelBtn->setGeometry(594, 456, 75, 25);
    cancelBtn->setIcon(skin.dfmGlyph(QStringLiteral("TOptionForm_OptionForm_TBitBtn_CancelBtn_Glyph_Data.png")));

    connect(okBtn, &QPushButton::clicked, this, [this]() {
        commitGmsUiToModel();
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
}

void GlobalGameSettingsDialog::buildGmsGeneralTab(QWidget* page) {
    const auto& cfg = activeConfig();
    auto* outer = new QGroupBox(page);
    outer->setGeometry(1, 2, 670, 424);

    auto* g2 = new QGroupBox(tr("Game Settings"), outer);
    g2->setGeometry(16, 12, 643, 229);

    auto* lblGmsId = new QLabel(tr("Ga&me Identifier:"), g2);
    lblGmsId->setGeometry(16, 27, 86, 15);
    m_gmsGameId = new QLineEdit(cfg.optionValue(QStringLiteral("option_gameid"), QString::number(m_gameId)), g2);
    m_gmsGameId->setGeometry(106, 25, 89, 19);
    m_gmsGameId->setValidator(new QIntValidator(0, 999999999, m_gmsGameId));
    lblGmsId->setBuddy(m_gmsGameId);

    auto* genBtn = new QPushButton(tr("Generate new GUID and Id"), g2);
    genBtn->setGeometry(16, 50, 150, 25);

    (new QLabel(tr("Game GUID:"), g2))->setGeometry(282, 27, 62, 15);
    QString guidStr = cfg.optionValue(QStringLiteral("option_gameguid"));
    if (guidStr.isEmpty()) guidStr = QUuid::createUuid().toString(QUuid::WithBraces).toUpper();
    m_gmsGuidLabel = new QLabel(guidStr, g2);
    m_gmsGuidLabel->setGeometry(347, 27, 280, 15);

    auto* copyBtn = new QPushButton(tr("Copy To Clipboard"), g2);
    copyBtn->setGeometry(282, 50, 99, 25);

    connect(genBtn, &QPushButton::clicked, this, [this]() {
        const quint32 id = QRandomGenerator::global()->bounded(100000u, 999999999u);
        m_gmsGameId->setText(QString::number(id));
        m_gmsGuidLabel->setText(QUuid::createUuid().toString(QUuid::WithBraces).toUpper());
    });
    connect(copyBtn, &QPushButton::clicked, this, [this]() {
        QApplication::clipboard()->setText(m_gmsGuidLabel->text());
    });

    (new QLabel(tr("Color outside the room region:"), g2))->setGeometry(282, 96, 150, 17);
    m_gmsWinColor = parseDelphiColorString(cfg.optionValue(QStringLiteral("option_windowcolor"), QStringLiteral("clBlack")));
    m_gmsWinColorBtn = new QPushButton(g2);
    m_gmsWinColorBtn->setGeometry(434, 96, 89, 17);
    styleSwatch(m_gmsWinColorBtn, m_gmsWinColor);
    connect(m_gmsWinColorBtn, &QPushButton::clicked, this, [this]() {
        const QColor picked = QColorDialog::getColor(m_gmsWinColor, this, tr("Window Color"));
        if (picked.isValid()) {
            m_gmsWinColor = picked;
            styleSwatch(m_gmsWinColorBtn, picked);
        }
    });

    m_gmsUseNewAudio = new QCheckBox(tr("Use New Audio Engine"), g2);
    m_gmsUseNewAudio->setGeometry(16, 92, 165, 17);
    m_gmsUseNewAudio->setChecked(optBool(cfg, QStringLiteral("option_use_new_audio"), false));

    m_gmsShortCircuit = new QCheckBox(tr("Short-Circuit evaluations"), g2);
    m_gmsShortCircuit->setGeometry(16, 115, 180, 17);
    m_gmsShortCircuit->setChecked(optBool(cfg, QStringLiteral("option_shortcircuit"), true));

    m_gmsFastCollision = new QCheckBox(tr("Use Fast Collision System"), g2);
    m_gmsFastCollision->setGeometry(16, 138, 180, 17);
    m_gmsFastCollision->setChecked(optBool(cfg, QStringLiteral("option_use_fast_collision"), false));

    m_gmsFastCollisionCompat = new QCheckBox(tr("Fast Collision System Compatibility Mode"), g2);
    m_gmsFastCollisionCompat->setGeometry(16, 161, 240, 17);
    m_gmsFastCollisionCompat->setChecked(optBool(cfg, QStringLiteral("option_fast_collision_compatibility"), false));
}

void GlobalGameSettingsDialog::buildGmsWindowsTab(QWidget* page) {
    const auto& cfg = activeConfig();
    auto* sub = new QTabWidget(page);
    sub->setTabPosition(QTabWidget::West);
    sub->setGeometry(0, 0, 672, 426);

    // --- Windows -> General ---
    auto* wGen = new QWidget();
    auto* outer = new QGroupBox(wGen);
    outer->setGeometry(2, 2, 639, 412);

    (new QLabel(tr("Display Name:"), outer))->setGeometry(15, 16, 72, 15);
    m_winDisplayName = new QLineEdit(cfg.optionValue(QStringLiteral("option_display_name"), m_projectRef.projectName), outer);
    m_winDisplayName->setGeometry(87, 13, 222, 19);

    auto* verGrp = new QGroupBox(tr("Version Information"), outer);
    verGrp->setGeometry(15, 38, 297, 159);
    (new QLabel(tr("Version:"), verGrp))->setGeometry(16, 23, 48, 17);
    m_winVerMajor = new QLineEdit(cfg.optionValue(QStringLiteral("option_windows_major_version"), QStringLiteral("1")), verGrp);
    m_winVerMajor->setGeometry(72, 23, 33, 19);
    m_winVerMinor = new QLineEdit(cfg.optionValue(QStringLiteral("option_windows_mainor_version"), QStringLiteral("0")), verGrp);
    m_winVerMinor->setGeometry(111, 23, 33, 19);
    m_winVerRelease = new QLineEdit(cfg.optionValue(QStringLiteral("option_windows_release_version"), QStringLiteral("0")), verGrp);
    m_winVerRelease->setGeometry(150, 23, 33, 19);
    m_winVerBuild = new QLineEdit(cfg.optionValue(QStringLiteral("option_windows_build_version"), QStringLiteral("0")), verGrp);
    m_winVerBuild->setGeometry(190, 23, 38, 19);

    (new QLabel(tr("Company:"), verGrp))->setGeometry(8, 48, 60, 17);
    m_winCompany = new QLineEdit(cfg.optionValue(QStringLiteral("option_windows_company_info")), verGrp);
    m_winCompany->setGeometry(72, 48, 217, 19);
    (new QLabel(tr("Product:"), verGrp))->setGeometry(8, 72, 60, 17);
    m_winProduct = new QLineEdit(cfg.optionValue(QStringLiteral("option_windows_product_info")), verGrp);
    m_winProduct->setGeometry(72, 72, 217, 19);
    (new QLabel(tr("Copyright:"), verGrp))->setGeometry(8, 96, 60, 17);
    m_winCopyright = new QLineEdit(cfg.optionValue(QStringLiteral("option_windows_copyright_info")), verGrp);
    m_winCopyright->setGeometry(72, 96, 217, 19);
    (new QLabel(tr("Description:"), verGrp))->setGeometry(8, 120, 62, 17);
    m_winDescription = new QLineEdit(cfg.optionValue(QStringLiteral("option_windows_description_info")), verGrp);
    m_winDescription->setGeometry(72, 120, 217, 19);

    auto* splashGrp = new QGroupBox(tr("Splash Screen"), outer);
    splashGrp->setGeometry(320, 10, 310, 250);
    m_winSplashPreview = new QLabel(splashGrp);
    m_winSplashPreview->setGeometry(7, 18, 232, 163);
    loadPreviewLabel(m_winSplashPreview, resolveConfigAssetPath(cfg.optionValue(QStringLiteral("option_windows_splash_screen"))), QSize(232, 163));
    auto* winSplashBtn = new QPushButton(tr("Update"), splashGrp);
    winSplashBtn->setGeometry(246, 18, 55, 25);
    connect(winSplashBtn, &QPushButton::clicked, this, [this]() {
        const QString p = QFileDialog::getOpenFileName(this, tr("Select Splash Screen"), {}, tr("Images (*.png *.bmp *.jpg)"));
        if (!p.isEmpty()) {
            activeConfig().setOptionValue(QStringLiteral("option_windows_splash_screen"), p);
            loadPreviewLabel(m_winSplashPreview, p, QSize(232, 163));
        }
    });
    m_winUseSplash = new QCheckBox(tr("Display Splash Screen"), splashGrp);
    m_winUseSplash->setGeometry(16, 210, 233, 17);
    m_winUseSplash->setChecked(optBool(cfg, QStringLiteral("option_windows_use_splash"), true));

    auto* optGrp = new QGroupBox(tr("Options"), outer);
    optGrp->setGeometry(15, 200, 297, 196);
    m_winShowCursor = new QCheckBox(tr("Display the c&ursor"), optGrp);
    m_winShowCursor->setGeometry(8, 20, 233, 17);
    m_winShowCursor->setChecked(optBool(cfg, QStringLiteral("option_showcursor"), true));
    (new QLabel(tr("Game icon:"), optGrp))->setGeometry(8, 46, 56, 15);
    m_winIconPreview = new QLabel(optGrp);
    m_winIconPreview->setGeometry(65, 44, 48, 48);
    loadPreviewLabel(m_winIconPreview, resolveConfigAssetPath(cfg.optionValue(QStringLiteral("option_windows_game_icon"))), QSize(48, 48));
    auto* iconBtn = new QPushButton(tr("Update"), optGrp);
    iconBtn->setGeometry(119, 46, 54, 23);
    connect(iconBtn, &QPushButton::clicked, this, [this]() {
        const QString p = QFileDialog::getOpenFileName(this, tr("Select Game Icon"), {}, tr("Icons (*.ico *.png)"));
        if (!p.isEmpty()) {
            activeConfig().setOptionValue(QStringLiteral("option_windows_game_icon"), p);
            loadPreviewLabel(m_winIconPreview, p, QSize(48, 48));
        }
    });
    auto* saveLocGrp = new QGroupBox(tr("Save Data location"), optGrp);
    saveLocGrp->setGeometry(8, 98, 210, 58);
    const int saveLoc = cfg.optionValue(QStringLiteral("option_windows_save_location"), QStringLiteral("0")).toInt();
    m_winSaveLocal = new QRadioButton(QStringLiteral("%localappdata%\\<GameName>"), saveLocGrp);
    m_winSaveLocal->setGeometry(10, 17, 192, 17);
    m_winSaveLocal->setChecked(saveLoc == 0);
    m_winSaveAppData = new QRadioButton(QStringLiteral("%appdata%\\<GameName>"), saveLocGrp);
    m_winSaveAppData->setGeometry(10, 36, 192, 17);
    m_winSaveAppData->setChecked(saveLoc != 0);

    (new QLabel(tr("Sleep Margin (advanced):"), optGrp))->setGeometry(8, 166, 128, 15);
    m_winSleepMargin = new QLineEdit(cfg.optionValue(QStringLiteral("option_windows_sleep_margin"), QStringLiteral("1")), optGrp);
    m_winSleepMargin->setGeometry(137, 164, 34, 19);
    m_winSleepMargin->setValidator(new QIntValidator(0, 30, m_winSleepMargin));
    (new QLabel(tr("ms"), optGrp))->setGeometry(176, 166, 18, 15);
    sub->addTab(wGen, tr("General"));

    // --- Windows -> Graphics ---
    auto* wGfx = new QWidget();
    auto* gOpt = new QGroupBox(tr("Options"), wGfx);
    gOpt->setGeometry(17, 10, 255, 246);
    m_winFullscreen = new QCheckBox(tr("Start in &fullscreen mode"), gOpt);
    m_winFullscreen->setGeometry(6, 17, 180, 17);
    m_winFullscreen->setChecked(optBool(cfg, QStringLiteral("option_fullscreen"), false));
    m_winInterpolate = new QCheckBox(tr("&Interpolate colors between pixels"), gOpt);
    m_winInterpolate->setGeometry(6, 40, 210, 17);
    m_winInterpolate->setChecked(optBool(cfg, QStringLiteral("option_interpolate"), true));
    m_winSoftVertex = new QCheckBox(tr("Force software &vertex processing"), gOpt);
    m_winSoftVertex->setGeometry(6, 63, 210, 17);
    m_winSoftVertex->setChecked(optBool(cfg, QStringLiteral("option_sync_vertex"), false));
    m_winSync = new QCheckBox(tr("&Use synchronization to avoid tearing"), gOpt);
    m_winSync->setGeometry(6, 86, 220, 17);
    m_winSync->setChecked(optBool(cfg, QStringLiteral("option_sync_vertex"), false));
    m_winSizeable = new QCheckBox(tr("&Allow the player to resize the game window"), gOpt);
    m_winSizeable->setGeometry(6, 109, 242, 17);
    m_winSizeable->setChecked(optBool(cfg, QStringLiteral("option_sizeable"), false));

    auto* wScGrp = new QGroupBox(tr(" Scaling "), gOpt);
    wScGrp->setGeometry(22, 130, 150, 62);
    const int winScale = cfg.optionValue(QStringLiteral("option_scale"), QStringLiteral("-1")).toInt();
    m_winScaleAspect = new QRadioButton(tr("Keep aspect ratio"), wScGrp);
    m_winScaleAspect->setGeometry(16, 17, 120, 17);
    m_winScaleAspect->setChecked(winScale != 0);
    m_winScaleFull = new QRadioButton(tr("Full scale"), wScGrp);
    m_winScaleFull->setGeometry(16, 38, 120, 17);
    m_winScaleFull->setChecked(winScale == 0);

    m_winScreenKey = new QCheckBox(tr("Allow switching to fullscreen"), gOpt);
    m_winScreenKey->setGeometry(6, 198, 190, 17);
    m_winScreenKey->setChecked(optBool(cfg, QStringLiteral("option_screenkey"), true));
    m_winBorderless = new QCheckBox(tr("Borderless Window"), gOpt);
    m_winBorderless->setGeometry(6, 221, 190, 17);
    m_winBorderless->setChecked(optBool(cfg, QStringLiteral("option_borderless"), false));

    auto* gTex = new QGroupBox(tr("Texture Pages"), wGfx);
    gTex->setGeometry(278, 10, 189, 110);
    (new QLabel(tr("Size:"), gTex))->setGeometry(10, 22, 30, 15);
    m_winTexPage = new QComboBox(gTex);
    m_winTexPage->setGeometry(10, 40, 145, 21);
    m_winTexPage->addItems(kTexPageSizes);
    m_winTexPage->setCurrentIndex(texPageIndexFromOption(cfg.optionValue(QStringLiteral("option_windows_texture_page"), QStringLiteral("2048"))));

    auto* gAdv = new QGroupBox(tr("Advanced"), wGfx);
    gAdv->setGeometry(17, 260, 255, 134);
    m_winTexOnDemand = new QCheckBox(tr("Create textures on demand"), gAdv);
    m_winTexOnDemand->setGeometry(6, 16, 180, 17);
    m_winTexOnDemand->setChecked(optBool(cfg, QStringLiteral("option_windows_create_textures_on_demand"), false));

    auto* vbGrp = new QGroupBox(tr("Vertex buffer method"), gAdv);
    vbGrp->setGeometry(6, 38, 192, 66);
    const int vbMode = cfg.optionValue(QStringLiteral("option_windows_vertex_buffer_method2"), QStringLiteral("1")).toInt();
    m_winVbFast = new QRadioButton(tr("Fast"), vbGrp);
    m_winVbFast->setGeometry(16, 15, 120, 16);
    m_winVbFast->setChecked(vbMode == 0);
    m_winVbCompat = new QRadioButton(tr("Compatible"), vbGrp);
    m_winVbCompat->setGeometry(16, 31, 120, 16);
    m_winVbCompat->setChecked(vbMode == 1);
    m_winVbMostCompat = new QRadioButton(tr("Most compatible"), vbGrp);
    m_winVbMostCompat->setGeometry(16, 47, 130, 16);
    m_winVbMostCompat->setChecked(vbMode == 2);

    m_winAltSync = new QCheckBox(tr("Alternate synchronization method"), gAdv);
    m_winAltSync->setGeometry(6, 108, 220, 17);
    m_winAltSync->setChecked(optBool(cfg, QStringLiteral("option_windows_alternate_sync_method"), false));
    sub->addTab(wGfx, tr("Graphics"));

    // --- Windows -> Installer ---
    auto* wInst = new QWidget();
    auto* gInstGfx = new QGroupBox(tr("Graphics"), wInst);
    gInstGfx->setGeometry(6, 3, 339, 374);
    (new QLabel(tr("Finished:"), gInstGfx))->setGeometry(15, 23, 55, 13);
    m_winInstFinished = new QLabel(gInstGfx);
    m_winInstFinished->setGeometry(15, 42, 140, 279);
    loadPreviewLabel(m_winInstFinished, resolveConfigAssetPath(cfg.optionValue(QStringLiteral("option_windows_runner_finished"))), QSize(140, 279));
    auto* updFin = new QPushButton(tr("Update"), gInstGfx);
    updFin->setGeometry(15, 330, 90, 25);
    (new QLabel(QStringLiteral("164x314"), gInstGfx))->setGeometry(110, 335, 46, 13);

    (new QLabel(tr("Header:"), gInstGfx))->setGeometry(179, 23, 45, 13);
    m_winInstHeader = new QLabel(gInstGfx);
    m_winInstHeader->setGeometry(179, 42, 150, 57);
    loadPreviewLabel(m_winInstHeader, resolveConfigAssetPath(cfg.optionValue(QStringLiteral("option_windows_runner_header"))), QSize(150, 57));
    auto* updHdr = new QPushButton(tr("Update"), gInstGfx);
    updHdr->setGeometry(179, 107, 97, 25);
    (new QLabel(QStringLiteral("150x57"), gInstGfx))->setGeometry(282, 112, 42, 13);

    connect(updFin, &QPushButton::clicked, this, [this]() {
        const QString p = QFileDialog::getOpenFileName(this, tr("Installer Finished Image"), {}, tr("Images (*.bmp *.png)"));
        if (!p.isEmpty()) {
            activeConfig().setOptionValue(QStringLiteral("option_windows_runner_finished"), p);
            loadPreviewLabel(m_winInstFinished, p, QSize(140, 279));
        }
    });
    connect(updHdr, &QPushButton::clicked, this, [this]() {
        const QString p = QFileDialog::getOpenFileName(this, tr("Installer Header Image"), {}, tr("Images (*.bmp *.png)"));
        if (!p.isEmpty()) {
            activeConfig().setOptionValue(QStringLiteral("option_windows_runner_header"), p);
            loadPreviewLabel(m_winInstHeader, p, QSize(150, 57));
        }
    });

    auto* gScripts = new QGroupBox(tr("Scripts"), wInst);
    gScripts->setGeometry(367, 3, 210, 99);
    (new QLabel(tr("Installer NSI script"), gScripts))->setGeometry(14, 23, 94, 15);
    auto* nsiBtn = new QPushButton(tr("Edit"), gScripts);
    nsiBtn->setGeometry(118, 18, 72, 25);
    (new QLabel(tr("License agreement"), gScripts))->setGeometry(14, 63, 96, 15);
    auto* licBtn = new QPushButton(tr("Edit"), gScripts);
    licBtn->setGeometry(118, 58, 72, 25);
    auto openTextFileModal = [this](const QString& title, const QString& optKey) {
        const QString fp = resolveConfigAssetPath(activeConfig().optionValue(optKey));
        QString text;
        if (!fp.isEmpty()) {
            QFile f(fp);
            if (f.open(QIODevice::ReadOnly)) text = QString::fromUtf8(f.readAll());
        }
        VclDialog dlg(this, VclTitleBar::CloseOnly, true);
        dlg.setWindowTitle(title);
        dlg.resize(560, 400);
        auto* body = dlg.contentWidget();
        auto* ed = new QPlainTextEdit(text, body);
        ed->setGeometry(8, 8, 544, 348);
        auto* ok = new QPushButton(tr("OK"), body);
        ok->setGeometry(8, 364, 75, 25);
        auto* can = new QPushButton(tr("Cancel"), body);
        can->setGeometry(477, 364, 75, 25);
        connect(ok, &QPushButton::clicked, &dlg, [&]() {
            if (!fp.isEmpty()) {
                QFile f(fp);
                if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(ed->toPlainText().toUtf8());
            }
            dlg.accept();
        });
        connect(can, &QPushButton::clicked, &dlg, &QDialog::reject);
        dlg.exec();
    };
    connect(nsiBtn, &QPushButton::clicked, this, [openTextFileModal]() {
        openTextFileModal(tr("Installer NSI Script"), QStringLiteral("option_windows_nsis_file"));
    });
    connect(licBtn, &QPushButton::clicked, this, [openTextFileModal]() {
        openTextFileModal(tr("License Agreement"), QStringLiteral("option_windows_license"));
    });
    sub->addTab(wInst, tr("Installer"));
}

void GlobalGameSettingsDialog::buildGmsMacTab(QWidget* page) {
    const auto& cfg = activeConfig();
    auto* sub = new QTabWidget(page);
    sub->setTabPosition(QTabWidget::West);
    sub->setGeometry(0, 0, 672, 426);

    auto* mGen = new QWidget();
    (new QLabel(tr("Display name"), mGen))->setGeometry(19, 16, 70, 15);
    m_macDisplayName = new QLineEdit(cfg.optionValue(QStringLiteral("option_mac_display_name"), m_projectRef.projectName), mGen);
    m_macDisplayName->setGeometry(92, 13, 180, 19);

    auto* vGrp = new QGroupBox(tr("Version Information"), mGen);
    vGrp->setGeometry(13, 38, 300, 141);
    (new QLabel(tr("Version"), vGrp))->setGeometry(16, 24, 42, 15);
    m_macVerMajor = new QLineEdit(cfg.optionValue(QStringLiteral("option_mac_major_version"), QStringLiteral("1")), vGrp);
    m_macVerMajor->setGeometry(65, 22, 39, 19);
    m_macVerMinor = new QLineEdit(cfg.optionValue(QStringLiteral("option_mac_minor_version"), QStringLiteral("0")), vGrp);
    m_macVerMinor->setGeometry(110, 22, 39, 19);
    m_macVerBuild = new QLineEdit(cfg.optionValue(QStringLiteral("option_mac_build_version"), QStringLiteral("0")), vGrp);
    m_macVerBuild->setGeometry(155, 22, 39, 19);
    (new QLabel(tr("Bundle Id"), vGrp))->setGeometry(10, 54, 52, 15);
    m_macBundleId = new QLineEdit(cfg.optionValue(QStringLiteral("option_mac_app_id")), vGrp);
    m_macBundleId->setGeometry(64, 52, 225, 19);
    (new QLabel(tr("App output"), vGrp))->setGeometry(5, 84, 56, 15);
    m_macOutputDir = new QLineEdit(cfg.optionValue(QStringLiteral("option_mac_output_dir")), vGrp);
    m_macOutputDir->setGeometry(64, 82, 225, 19);
    (new QLabel(tr("Copyright"), vGrp))->setGeometry(9, 113, 52, 15);
    m_macCopyright = new QLineEdit(cfg.optionValue(QStringLiteral("option_mac_copyright_info")), vGrp);
    m_macCopyright->setGeometry(64, 111, 225, 19);

    auto* oGrp = new QGroupBox(tr("Options"), mGen);
    oGrp->setGeometry(13, 184, 300, 140);
    m_macMenuDock = new QCheckBox(tr("Allow &menu and dock in fullscreen"), oGrp);
    m_macMenuDock->setGeometry(11, 24, 220, 17);
    m_macMenuDock->setChecked(optBool(cfg, QStringLiteral("option_mac_menu_dock"), false));
    m_macCursor = new QCheckBox(tr("Display the c&ursor"), oGrp);
    m_macCursor->setGeometry(11, 50, 180, 17);
    m_macCursor->setChecked(optBool(cfg, QStringLiteral("option_mac_showcursor"), true));
    (new QLabel(tr("Team Identifier"), oGrp))->setGeometry(8, 84, 78, 15);
    m_macTeamId = new QLineEdit(cfg.optionValue(QStringLiteral("option_mac_team_id")), oGrp);
    m_macTeamId->setGeometry(88, 82, 200, 19);
    sub->addTab(mGen, tr("General"));

    auto* mGfx = new QWidget();
    auto* go = new QGroupBox(tr("Options"), mGfx);
    go->setGeometry(16, 16, 245, 232);
    m_macFullscreen = new QCheckBox(tr("Start in &fullscreen mode"), go);
    m_macFullscreen->setGeometry(12, 19, 180, 17);
    m_macFullscreen->setChecked(optBool(cfg, QStringLiteral("option_mac_fullscreen"), false));
    m_macInterpolate = new QCheckBox(tr("&Interpolate colors between pixels"), go);
    m_macInterpolate->setGeometry(12, 42, 200, 17);
    m_macInterpolate->setChecked(optBool(cfg, QStringLiteral("option_mac_interpolate"), true));
    m_macSync = new QCheckBox(tr("&Use synchronization to avoid tearing"), go);
    m_macSync->setGeometry(12, 65, 215, 17);
    m_macSync->setChecked(cfg.optionValue(QStringLiteral("option_mac_sync"), QStringLiteral("0")).toInt() != 0);
    m_macResize = new QCheckBox(tr("&Allow the player to resize the game window"), go);
    m_macResize->setGeometry(12, 89, 226, 17);
    m_macResize->setChecked(optBool(cfg, QStringLiteral("option_mac_sizeable"), false));
    auto* sc = new QGroupBox(tr(" Scaling "), go);
    sc->setGeometry(12, 112, 221, 58);
    const int ms = cfg.optionValue(QStringLiteral("option_mac_scale"), QStringLiteral("-1")).toInt();
    m_macScaleAspect = new QRadioButton(tr("Keep aspect ratio"), sc);
    m_macScaleAspect->setGeometry(15, 15, 120, 17);
    m_macScaleAspect->setChecked(ms != 0);
    m_macScaleFull = new QRadioButton(tr("Full scale"), sc);
    m_macScaleFull->setGeometry(15, 35, 120, 17);
    m_macScaleFull->setChecked(ms == 0);
    m_macSwitchFs = new QCheckBox(tr("Allow switching to fullscreen"), go);
    m_macSwitchFs->setGeometry(12, 177, 190, 17);
    m_macSwitchFs->setChecked(optBool(cfg, QStringLiteral("option_mac_screenkey"), true));
    m_macRetina = new QCheckBox(tr("Enable Retina"), go);
    m_macRetina->setGeometry(12, 200, 190, 17);
    m_macRetina->setChecked(optBool(cfg, QStringLiteral("option_mac_enable_retina"), false));

    auto* gt = new QGroupBox(tr("Texture Pages"), mGfx);
    gt->setGeometry(267, 16, 182, 99);
    (new QLabel(tr("Size:"), gt))->setGeometry(17, 20, 30, 15);
    m_macTexPage = new QComboBox(gt);
    m_macTexPage->setGeometry(17, 39, 142, 21);
    m_macTexPage->addItems(kTexPageSizes);
    m_macTexPage->setCurrentIndex(texPageIndexFromOption(cfg.optionValue(QStringLiteral("option_mac_texture_page"), QStringLiteral("2048"))));
    sub->addTab(mGfx, tr("Graphics"));

    auto* mStore = new QWidget();
    auto* mas = new QGroupBox(tr("Mac App Store"), mStore);
    mas->setGeometry(11, 16, 401, 150);
    m_macAppStore = new QCheckBox(tr("Build for Mac App Store (Note: Gamepad support will be disabled)"), mas);
    m_macAppStore->setGeometry(12, 20, 375, 20);
    m_macAppStore->setChecked(optBool(cfg, QStringLiteral("option_mac_create_app_store"), false));
    m_macIncomingNet = new QCheckBox(tr("Allow Incoming Network Connections"), mas);
    m_macIncomingNet->setGeometry(31, 46, 250, 17);
    m_macIncomingNet->setChecked(optBool(cfg, QStringLiteral("option_mac_appstore_incoming_allow"), false));
    m_macOutgoingNet = new QCheckBox(tr("Allow Outgoing Network Connections"), mas);
    m_macOutgoingNet->setGeometry(31, 68, 250, 17);
    m_macOutgoingNet->setChecked(optBool(cfg, QStringLiteral("option_mac_appstore_outgoing_allow"), false));
    (new QLabel(tr("App category"), mas))->setGeometry(12, 104, 72, 15);
    m_macAppCategory = new QLineEdit(cfg.optionValue(QStringLiteral("option_mac_app_category")), mas);
    m_macAppCategory->setGeometry(90, 102, 290, 19);
    sub->addTab(mStore, tr("AppStore"));
}

void GlobalGameSettingsDialog::buildGmsLinuxTab(QWidget* page) {
    const auto& cfg = activeConfig();
    auto* sub = new QTabWidget(page);
    sub->setTabPosition(QTabWidget::West);
    sub->setGeometry(0, 0, 672, 426);

    auto* lGen = new QWidget();
    auto* pGrp = new QGroupBox(tr("Product Information"), lGen);
    pGrp->setGeometry(20, 6, 300, 360);
    (new QLabel(tr("Display name"), pGrp))->setGeometry(17, 21, 80, 15);
    m_linDisplayName = new QLineEdit(cfg.optionValue(QStringLiteral("option_linux_display_name"), m_projectRef.projectName), pGrp);
    m_linDisplayName->setGeometry(104, 19, 185, 19);
    (new QLabel(tr("Version"), pGrp))->setGeometry(17, 46, 80, 15);
    m_linVerMajor = new QLineEdit(cfg.optionValue(QStringLiteral("option_linux_version_major"), QStringLiteral("1")), pGrp);
    m_linVerMajor->setGeometry(104, 44, 51, 19);
    m_linVerMinor = new QLineEdit(cfg.optionValue(QStringLiteral("option_linux_version_minor"), QStringLiteral("0")), pGrp);
    m_linVerMinor->setGeometry(161, 44, 51, 19);
    m_linVerBuild = new QLineEdit(cfg.optionValue(QStringLiteral("option_linux_version_build"), QStringLiteral("0")), pGrp);
    m_linVerBuild->setGeometry(218, 44, 51, 19);
    (new QLabel(tr("Maintainer e-mail"), pGrp))->setGeometry(17, 70, 84, 15);
    m_linMaintainer = new QLineEdit(cfg.optionValue(QStringLiteral("option_linux_maintainer_email")), pGrp);
    m_linMaintainer->setGeometry(104, 69, 185, 19);
    (new QLabel(tr("Homepage"), pGrp))->setGeometry(17, 94, 80, 15);
    m_linHomepage = new QLineEdit(cfg.optionValue(QStringLiteral("option_linux_homepage")), pGrp);
    m_linHomepage->setGeometry(104, 94, 185, 19);
    (new QLabel(tr("Short description"), pGrp))->setGeometry(17, 121, 84, 15);
    m_linShortDesc = new QLineEdit(cfg.optionValue(QStringLiteral("option_linux_short_desc")), pGrp);
    m_linShortDesc->setGeometry(104, 119, 185, 19);
    (new QLabel(tr("Long description"), pGrp))->setGeometry(17, 146, 84, 15);
    m_linLongDesc = new QPlainTextEdit(cfg.optionValue(QStringLiteral("option_linux_long_desc")), pGrp);
    m_linLongDesc->setGeometry(104, 144, 185, 161);
    sub->addTab(lGen, tr("General"));

    auto* lGfx = new QWidget();
    auto* go = new QGroupBox(tr("Options"), lGfx);
    go->setGeometry(16, 16, 245, 210);
    m_linFullscreen = new QCheckBox(tr("Start in &fullscreen mode"), go);
    m_linFullscreen->setGeometry(12, 19, 180, 17);
    m_linFullscreen->setChecked(optBool(cfg, QStringLiteral("option_linux_fullscreen"), false));
    m_linInterpolate = new QCheckBox(tr("&Interpolate colors between pixels"), go);
    m_linInterpolate->setGeometry(12, 42, 200, 17);
    m_linInterpolate->setChecked(optBool(cfg, QStringLiteral("option_linux_interpolate"), true));
    m_linSync = new QCheckBox(tr("&Use synchronization to avoid tearing"), go);
    m_linSync->setGeometry(12, 65, 215, 17);
    m_linSync->setChecked(optBool(cfg, QStringLiteral("option_linux_sync"), false));
    m_linResize = new QCheckBox(tr("&Allow the player to resize the game window"), go);
    m_linResize->setGeometry(12, 89, 226, 17);
    m_linResize->setChecked(optBool(cfg, QStringLiteral("option_linux_sizeable"), false));
    auto* sc = new QGroupBox(tr(" Scaling "), go);
    sc->setGeometry(21, 109, 157, 58);
    const int ls = cfg.optionValue(QStringLiteral("option_linux_scale"), QStringLiteral("-1")).toInt();
    m_linScaleAspect = new QRadioButton(tr("Keep aspect ratio"), sc);
    m_linScaleAspect->setGeometry(15, 15, 120, 17);
    m_linScaleAspect->setChecked(ls != 0);
    m_linScaleFull = new QRadioButton(tr("Full scale"), sc);
    m_linScaleFull->setGeometry(15, 36, 120, 17);
    m_linScaleFull->setChecked(ls == 0);
    m_linSwitchFs = new QCheckBox(tr("Allow switching to fullscreen"), go);
    m_linSwitchFs->setGeometry(12, 177, 190, 17);
    m_linSwitchFs->setChecked(optBool(cfg, QStringLiteral("option_linux_screenkey"), true));

    auto* gt = new QGroupBox(tr("Texture Pages"), lGfx);
    gt->setGeometry(267, 16, 182, 99);
    (new QLabel(tr("Size:"), gt))->setGeometry(17, 20, 30, 15);
    m_linTexPage = new QComboBox(gt);
    m_linTexPage->setGeometry(17, 39, 142, 21);
    m_linTexPage->addItems(kTexPageSizes);
    m_linTexPage->setCurrentIndex(texPageIndexFromOption(cfg.optionValue(QStringLiteral("option_linux_texture_page"), QStringLiteral("2048"))));
    sub->addTab(lGfx, tr("Graphics"));
}

void GlobalGameSettingsDialog::buildGmsHtml5Tab(QWidget* page) {
    const auto& cfg = activeConfig();
    auto* sub = new QTabWidget(page);
    sub->setTabPosition(QTabWidget::West);
    sub->setGeometry(0, 0, 672, 426);

    auto* hGen = new QWidget();
    auto* g1 = new QGroupBox(tr("General"), hGen);
    g1->setGeometry(10, 8, 624, 360);
    (new QLabel(tr("Browser title:"), g1))->setGeometry(14, 24, 90, 15);
    m_h5Title = new QLineEdit(cfg.optionValue(QStringLiteral("option_html5_browser_title"), tr("Created with GameMaker: Studio")), g1);
    m_h5Title->setGeometry(110, 22, 280, 19);
    (new QLabel(tr("Output filename:"), g1))->setGeometry(14, 52, 90, 15);
    m_h5OutputName = new QLineEdit(cfg.optionValue(QStringLiteral("option_html5_outputname"), QStringLiteral("index.html")), g1);
    m_h5OutputName->setGeometry(110, 50, 280, 19);
    (new QLabel(tr("Folder name:"), g1))->setGeometry(14, 80, 90, 15);
    m_h5FolderName = new QLineEdit(cfg.optionValue(QStringLiteral("option_html5_foldername"), QStringLiteral("html5game")), g1);
    m_h5FolderName->setGeometry(110, 78, 280, 19);

    m_h5Center = new QCheckBox(tr("Center game in browser"), g1);
    m_h5Center->setGeometry(14, 114, 220, 17);
    m_h5Center->setChecked(optBool(cfg, QStringLiteral("option_html5_centergame"), false));
    m_h5DebugConsole = new QCheckBox(tr("Output debug to console"), g1);
    m_h5DebugConsole->setGeometry(14, 138, 220, 17);
    m_h5DebugConsole->setChecked(optBool(cfg, QStringLiteral("option_html5_outputdebugtoconsole"), true));
    m_h5Particles = new QCheckBox(tr("Use built-in particle system"), g1);
    m_h5Particles->setGeometry(14, 162, 220, 17);
    m_h5Particles->setChecked(optBool(cfg, QStringLiteral("option_html5_usebuiltinparticles"), true));
    m_h5AllowFs = new QCheckBox(tr("Allow switching to fullscreen"), g1);
    m_h5AllowFs->setGeometry(14, 186, 220, 17);
    m_h5AllowFs->setChecked(optBool(cfg, QStringLiteral("option_html5_allow_fullscreen"), true));
    m_h5UseSplash = new QCheckBox(tr("Use splash screen"), g1);
    m_h5UseSplash->setGeometry(14, 210, 220, 17);
    m_h5UseSplash->setChecked(optBool(cfg, QStringLiteral("option_html5_usesplash"), false));
    sub->addTab(hGen, tr("General"));

    auto* hGfx = new QWidget();
    auto* go = new QGroupBox(tr("Options"), hGfx);
    go->setGeometry(16, 16, 260, 195);
    m_h5Interpolate = new QCheckBox(tr("&Interpolate colors between pixels"), go);
    m_h5Interpolate->setGeometry(12, 22, 210, 17);
    m_h5Interpolate->setChecked(optBool(cfg, QStringLiteral("option_html5_interpolate"), true));
    (new QLabel(tr("WebGL:"), go))->setGeometry(12, 52, 50, 15);
    m_h5WebGl = new QComboBox(go);
    m_h5WebGl->setGeometry(66, 48, 160, 21);
    m_h5WebGl->addItems({tr("Disabled"), tr("Required"), tr("Auto-detect")});
    m_h5WebGl->setCurrentIndex(qBound(0, cfg.optionValue(QStringLiteral("option_html5_WebGL"), QStringLiteral("2")).toInt(), 2));
    auto* sc = new QGroupBox(tr(" Scaling "), go);
    sc->setGeometry(12, 86, 214, 62);
    const int hs = cfg.optionValue(QStringLiteral("option_html5_scale"), QStringLiteral("-1")).toInt();
    m_h5ScaleAspect = new QRadioButton(tr("Keep aspect ratio"), sc);
    m_h5ScaleAspect->setGeometry(14, 16, 140, 17);
    m_h5ScaleAspect->setChecked(hs != 0);
    m_h5ScaleFull = new QRadioButton(tr("Full scale"), sc);
    m_h5ScaleFull->setGeometry(14, 37, 140, 17);
    m_h5ScaleFull->setChecked(hs == 0);

    auto* gt = new QGroupBox(tr("Texture Pages"), hGfx);
    gt->setGeometry(286, 16, 182, 99);
    (new QLabel(tr("Size:"), gt))->setGeometry(17, 20, 30, 15);
    m_h5TexPage = new QComboBox(gt);
    m_h5TexPage->setGeometry(17, 39, 142, 21);
    m_h5TexPage->addItems(kTexPageSizes);
    m_h5TexPage->setCurrentIndex(texPageIndexFromOption(cfg.optionValue(QStringLiteral("option_html5_texture_page"), QStringLiteral("2048"))));
    sub->addTab(hGfx, tr("Graphics"));
}

void GlobalGameSettingsDialog::buildGmsTextureGroupsTab(QWidget* page) {
    const auto& cfg = activeConfig();
    const int count = qMax(1, cfg.optionValue(QStringLiteral("option_textureGroup_count"), QStringLiteral("1")).toInt());
    m_texGroups.clear();
    for (int i = 0; i < count; ++i) {
        TextureGroupEntry e;
        e.name = cfg.optionValue(QStringLiteral("option_textureGroup%1_name").arg(i),
                                 i == 0 ? QStringLiteral("Default") : QStringLiteral("Group %1").arg(i));
        e.notScaled = optBool(cfg, QStringLiteral("option_textureGroup%1_scaled").arg(i), false);
        e.noCropping = optBool(cfg, QStringLiteral("option_textureGroup%1_nocropping").arg(i), false);
        e.border = cfg.optionValue(QStringLiteral("option_textureGroup%1_border").arg(i), QStringLiteral("2")).toInt();
        e.parent = cfg.optionValue(QStringLiteral("option_textureGroup%1_parent").arg(i), QStringLiteral("<none>"));
        e.targetsMask = parseTargetMaskString(cfg.optionValue(QStringLiteral("option_textureGroup%1_targets").arg(i), QStringLiteral("$7fffffffffffffff")));
        m_texGroups.append(e);
    }

    auto* g9 = new QGroupBox(page);
    g9->setGeometry(3, 2, 664, 420);

    (new QLabel(tr("Texture groups:"), g9))->setGeometry(16, 9, 95, 13);
    (new QLabel(tr("Texture group contents:"), g9))->setGeometry(190, 9, 135, 13);
    (new QLabel(tr("Image preview:"), g9))->setGeometry(364, 9, 95, 13);

    m_texGroupList = new QListWidget(g9);
    m_texGroupList->setGeometry(16, 28, 149, 306);

    auto* addBtn = new QPushButton(tr("Add"), g9);
    addBtn->setGeometry(16, 344, 44, 25);
    auto* delBtn = new QPushButton(tr("Delete"), g9);
    delBtn->setGeometry(66, 344, 46, 25);
    auto* renBtn = new QPushButton(tr("Rename"), g9);
    renBtn->setGeometry(118, 344, 47, 25);
    auto* chkBtn = new QPushButton(tr("Check"), g9);
    chkBtn->setGeometry(173, 344, 54, 25);

    auto* copyBtn = new QPushButton(tr("Copy from Config"), g9);
    copyBtn->setGeometry(16, 378, 98, 25);
    m_texCopyCfgCombo = new QComboBox(g9);
    m_texCopyCfgCombo->setGeometry(118, 380, 123, 21);
    for (const auto& c : m_gmsConfigs) m_texCopyCfgCombo->addItem(c.name);

    m_texGroupContents = new QListWidget(g9);
    m_texGroupContents->setGeometry(190, 28, 150, 306);

    m_texPreview = new QLabel(g9);
    m_texPreview->setGeometry(364, 28, 256, 133);
    m_texPreview->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    m_texPreview->setAlignment(Qt::AlignCenter);

    auto* g4 = new QGroupBox(tr("Texture Group Settings"), g9);
    g4->setGeometry(365, 167, 255, 124);
    m_texNotScaled = new QCheckBox(tr("Texture group NOT scaled"), g4);
    m_texNotScaled->setGeometry(19, 17, 170, 17);
    m_texNoCropping = new QCheckBox(tr("No cropping"), g4);
    m_texNoCropping->setGeometry(19, 37, 120, 17);
    (new QLabel(tr("Texture border width (texels):"), g4))->setGeometry(19, 58, 150, 15);
    m_texBorder = new QComboBox(g4);
    m_texBorder->setGeometry(176, 55, 48, 21);
    for (int b = 0; b <= 16; ++b) m_texBorder->addItem(QString::number(b));
    (new QLabel(tr("Parent"), g4))->setGeometry(17, 94, 42, 15);
    m_texParent = new QComboBox(g4);
    m_texParent->setGeometry(69, 91, 178, 21);

    auto* g5 = new QGroupBox(tr("Targets Texture Group is Valid for"), g9);
    g5->setGeometry(365, 297, 255, 114);
    m_texTargetsList = new QListWidget(g5);
    m_texTargetsList->setGeometry(4, 18, 247, 90);
    for (const QString& plat : kGmsTargetPlatforms) {
        auto* it = new QListWidgetItem(plat, m_texTargetsList);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(Qt::Checked);
    }

    connect(m_texGroupList, &QListWidget::currentRowChanged, this, &GlobalGameSettingsDialog::refreshGmsTextureGroupDetail);
    connect(m_texGroupContents, &QListWidget::currentTextChanged, this, [this](const QString& label) {
        QPixmap pm;
        if (label.startsWith(QStringLiteral("[Sprite] "))) {
            if (const auto* s = m_projectRef.sprites.findByName(label.mid(9)); s && !s->frames.isEmpty()) {
                pm = QPixmap::fromImage(s->frames.first());
            }
        } else if (label.startsWith(QStringLiteral("[Bg] "))) {
            if (const auto* b = m_projectRef.backgrounds.findByName(label.mid(5)); b && !b->image.isNull()) {
                pm = QPixmap::fromImage(b->image);
            }
        } else if (label.startsWith(QStringLiteral("[Font] "))) {
            if (const auto* f = m_projectRef.fonts.findByName(label.mid(7)); f && !f->atlasImage.isNull()) {
                pm = QPixmap::fromImage(f->atlasImage);
            }
        }
        if (!pm.isNull()) {
            if (pm.width() > 248 || pm.height() > 125) {
                pm = pm.scaled(248, 125, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            }
            m_texPreview->setPixmap(pm);
        } else {
            m_texPreview->clear();
        }
    });

    auto saveCurTexGroup = [this]() {
        if (m_updatingTexUi) return;
        const int row = m_texGroupList->currentRow();
        if (row < 0 || row >= m_texGroups.size()) return;
        auto& tg = m_texGroups[row];
        tg.notScaled = m_texNotScaled->isChecked();
        tg.noCropping = m_texNoCropping->isChecked();
        tg.border = m_texBorder->currentText().toInt();
        tg.parent = m_texParent->currentText();
        qint64 mask = 0;
        for (int i = 0; i < m_texTargetsList->count(); ++i) {
            if (m_texTargetsList->item(i)->checkState() == Qt::Checked) mask |= (1LL << i);
        }
        tg.targetsMask = mask;
    };
    connect(m_texNotScaled, &QCheckBox::toggled, this, saveCurTexGroup);
    connect(m_texNoCropping, &QCheckBox::toggled, this, saveCurTexGroup);
    connect(m_texBorder, QOverload<int>::of(&QComboBox::currentIndexChanged), this, saveCurTexGroup);
    connect(m_texParent, QOverload<int>::of(&QComboBox::currentIndexChanged), this, saveCurTexGroup);
    connect(m_texTargetsList, &QListWidget::itemChanged, this, saveCurTexGroup);

    connect(addBtn, &QPushButton::clicked, this, [this]() {
        VclTextPromptDialog dlg(tr("Add Texture Group"), tr("Texture group name:"), this);
        if (dlg.exec() == QDialog::Accepted && !dlg.text().trimmed().isEmpty()) {
            TextureGroupEntry e;
            e.name = dlg.text().trimmed();
            m_texGroups.append(e);
            refreshGmsTextureGroupsUi();
            m_texGroupList->setCurrentRow(m_texGroups.size() - 1);
        }
    });
    connect(delBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_texGroupList->currentRow();
        if (row <= 0 || row >= m_texGroups.size()) {
            VclMessageBox::information(this, tr("Texture Groups"), tr("The Default texture group cannot be deleted."));
            return;
        }
        m_texGroups.removeAt(row);
        refreshGmsTextureGroupsUi();
        m_texGroupList->setCurrentRow(qMin(row, m_texGroups.size() - 1));
    });
    connect(renBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_texGroupList->currentRow();
        if (row <= 0 || row >= m_texGroups.size()) return;
        VclTextPromptDialog dlg(tr("Rename Texture Group"), tr("New texture group name:"), this);
        if (dlg.exec() == QDialog::Accepted && !dlg.text().trimmed().isEmpty()) {
            m_texGroups[row].name = dlg.text().trimmed();
            refreshGmsTextureGroupsUi();
            m_texGroupList->setCurrentRow(row);
        }
    });
    connect(chkBtn, &QPushButton::clicked, this, [this]() {
        VclMessageBox::information(this, tr("Check Texture Groups"),
                                 tr("All %1 texture group(s) are valid.").arg(m_texGroups.size()));
    });
    connect(copyBtn, &QPushButton::clicked, this, [this]() {
        const int idx = m_texCopyCfgCombo->currentIndex();
        if (idx < 0 || idx >= m_gmsConfigs.size()) return;
        const auto& src = m_gmsConfigs[idx];
        const int cnt = qMax(1, src.optionValue(QStringLiteral("option_textureGroup_count"), QStringLiteral("1")).toInt());
        m_texGroups.clear();
        for (int i = 0; i < cnt; ++i) {
            TextureGroupEntry e;
            e.name = src.optionValue(QStringLiteral("option_textureGroup%1_name").arg(i),
                                     i == 0 ? QStringLiteral("Default") : QStringLiteral("Group %1").arg(i));
            e.notScaled = optBool(src, QStringLiteral("option_textureGroup%1_scaled").arg(i), false);
            e.noCropping = optBool(src, QStringLiteral("option_textureGroup%1_nocropping").arg(i), false);
            e.border = src.optionValue(QStringLiteral("option_textureGroup%1_border").arg(i), QStringLiteral("2")).toInt();
            e.parent = src.optionValue(QStringLiteral("option_textureGroup%1_parent").arg(i), QStringLiteral("<none>"));
            e.targetsMask = parseTargetMaskString(src.optionValue(QStringLiteral("option_textureGroup%1_targets").arg(i)));
            m_texGroups.append(e);
        }
        refreshGmsTextureGroupsUi();
    });

    refreshGmsTextureGroupsUi();
}

void GlobalGameSettingsDialog::refreshGmsTextureGroupsUi() {
    m_updatingTexUi = true;
    m_texGroupList->clear();
    for (const auto& tg : m_texGroups) m_texGroupList->addItem(tg.name);
    m_updatingTexUi = false;
    if (m_texGroupList->count() > 0) {
        m_texGroupList->setCurrentRow(0);
        refreshGmsTextureGroupDetail(0);
    }
}

void GlobalGameSettingsDialog::refreshGmsTextureGroupDetail(int groupIdx) {
    if (groupIdx < 0 || groupIdx >= m_texGroups.size()) return;
    m_updatingTexUi = true;
    const auto& tg = m_texGroups[groupIdx];
    m_texNotScaled->setChecked(tg.notScaled);
    m_texNoCropping->setChecked(tg.noCropping);
    m_texBorder->setCurrentText(QString::number(qBound(0, tg.border, 16)));

    m_texParent->clear();
    m_texParent->addItem(QStringLiteral("<none>"));
    for (int i = 0; i < m_texGroups.size(); ++i) {
        if (i != groupIdx) m_texParent->addItem(m_texGroups[i].name);
    }
    const int pIdx = m_texParent->findText(tg.parent);
    m_texParent->setCurrentIndex(pIdx >= 0 ? pIdx : 0);

    for (int i = 0; i < m_texTargetsList->count(); ++i) {
        const bool checked = (tg.targetsMask & (1LL << i)) != 0;
        m_texTargetsList->item(i)->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
    }

    // Populate contents assigned to this group
    m_texGroupContents->clear();
    for (int i = 0; i < m_projectRef.sprites.slotCount(); ++i) {
        if (const auto* sp = m_projectRef.sprites.atSlot(i)) {
            if (sp->textureGroups.contains(groupIdx)) {
                m_texGroupContents->addItem(QStringLiteral("[Sprite] %1").arg(sp->name));
            }
        }
    }
    for (int i = 0; i < m_projectRef.backgrounds.slotCount(); ++i) {
        if (const auto* bg = m_projectRef.backgrounds.atSlot(i)) {
            if (bg->textureGroups.contains(groupIdx)) {
                m_texGroupContents->addItem(QStringLiteral("[Bg] %1").arg(bg->name));
            }
        }
    }
    for (int i = 0; i < m_projectRef.fonts.slotCount(); ++i) {
        if (const auto* fn = m_projectRef.fonts.atSlot(i)) {
            if (fn->texGroups.contains(groupIdx)) {
                m_texGroupContents->addItem(QStringLiteral("[Font] %1").arg(fn->name));
            }
        }
    }
    m_texPreview->clear();
    m_updatingTexUi = false;
    if (m_texGroupContents->count() > 0) {
        m_texGroupContents->setCurrentRow(0);
    }
}

void GlobalGameSettingsDialog::buildGmsAudioGroupsTab(QWidget* page) {
    const auto& cfg = activeConfig();
    const int count = qMax(1, cfg.optionValue(QStringLiteral("option_audioGroupCount"), QStringLiteral("1")).toInt());
    m_audioGroups.clear();
    for (int i = 0; i < count; ++i) {
        AudioGroupEntry e;
        e.name = cfg.optionValue(QStringLiteral("option_audioGroup%1_name").arg(i),
                                 i == 0 ? QStringLiteral("audiogroup_default") : QStringLiteral("audiogroup_%1").arg(i));
        e.targetsMask = parseTargetMaskString(cfg.optionValue(QStringLiteral("option_audioGroup%1_targets").arg(i), QStringLiteral("$7fffffffffffffff")));
        m_audioGroups.append(e);
    }

    auto* g = new QGroupBox(page);
    g->setGeometry(3, 0, 664, 422);

    (new QLabel(tr("Audio Groups:"), g))->setGeometry(16, 10, 90, 13);
    (new QLabel(tr("Audio Group sound list:"), g))->setGeometry(190, 10, 140, 13);

    m_audioGroupList = new QListWidget(g);
    m_audioGroupList->setGeometry(16, 30, 149, 306);

    auto* addBtn = new QPushButton(tr("Add"), g);
    addBtn->setGeometry(16, 353, 44, 25);
    auto* delBtn = new QPushButton(tr("Delete"), g);
    delBtn->setGeometry(66, 353, 46, 25);
    auto* renBtn = new QPushButton(tr("Rename"), g);
    renBtn->setGeometry(118, 353, 47, 25);

    m_audioGroupSounds = new QListWidget(g);
    m_audioGroupSounds->setGeometry(190, 30, 150, 306);

    auto* tGrp = new QGroupBox(tr("Targets Audio Group is Valid for"), g);
    tGrp->setGeometry(367, 9, 255, 330);
    m_audioTargetsList = new QListWidget(tGrp);
    m_audioTargetsList->setGeometry(3, 18, 249, 306);
    for (const QString& plat : kGmsTargetPlatforms) {
        auto* it = new QListWidgetItem(plat, m_audioTargetsList);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(Qt::Checked);
    }

    connect(m_audioGroupList, &QListWidget::currentRowChanged, this, &GlobalGameSettingsDialog::refreshGmsAudioGroupDetail);
    connect(m_audioTargetsList, &QListWidget::itemChanged, this, [this]() {
        if (m_updatingAudioUi) return;
        const int row = m_audioGroupList->currentRow();
        if (row < 0 || row >= m_audioGroups.size()) return;
        qint64 mask = 0;
        for (int i = 0; i < m_audioTargetsList->count(); ++i) {
            if (m_audioTargetsList->item(i)->checkState() == Qt::Checked) mask |= (1LL << i);
        }
        m_audioGroups[row].targetsMask = mask;
    });

    connect(addBtn, &QPushButton::clicked, this, [this]() {
        VclTextPromptDialog dlg(tr("Add Audio Group"), tr("Audio group name:"), this);
        if (dlg.exec() == QDialog::Accepted && !dlg.text().trimmed().isEmpty()) {
            AudioGroupEntry e;
            e.name = dlg.text().trimmed();
            m_audioGroups.append(e);
            refreshGmsAudioGroupsUi();
            m_audioGroupList->setCurrentRow(m_audioGroups.size() - 1);
        }
    });
    connect(delBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_audioGroupList->currentRow();
        if (row <= 0 || row >= m_audioGroups.size()) {
            VclMessageBox::information(this, tr("Audio Groups"), tr("The default audio group cannot be deleted."));
            return;
        }
        m_audioGroups.removeAt(row);
        refreshGmsAudioGroupsUi();
        m_audioGroupList->setCurrentRow(qMin(row, m_audioGroups.size() - 1));
    });
    connect(renBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_audioGroupList->currentRow();
        if (row <= 0 || row >= m_audioGroups.size()) return;
        VclTextPromptDialog dlg(tr("Rename Audio Group"), tr("New audio group name:"), this);
        if (dlg.exec() == QDialog::Accepted && !dlg.text().trimmed().isEmpty()) {
            m_audioGroups[row].name = dlg.text().trimmed();
            refreshGmsAudioGroupsUi();
            m_audioGroupList->setCurrentRow(row);
        }
    });

    refreshGmsAudioGroupsUi();
}

void GlobalGameSettingsDialog::refreshGmsAudioGroupsUi() {
    m_updatingAudioUi = true;
    m_audioGroupList->clear();
    for (const auto& ag : m_audioGroups) m_audioGroupList->addItem(ag.name);
    m_updatingAudioUi = false;
    if (m_audioGroupList->count() > 0) {
        m_audioGroupList->setCurrentRow(0);
        refreshGmsAudioGroupDetail(0);
    }
}

void GlobalGameSettingsDialog::refreshGmsAudioGroupDetail(int groupIdx) {
    if (groupIdx < 0 || groupIdx >= m_audioGroups.size()) return;
    m_updatingAudioUi = true;
    const auto& ag = m_audioGroups[groupIdx];
    for (int i = 0; i < m_audioTargetsList->count(); ++i) {
        const bool checked = (ag.targetsMask & (1LL << i)) != 0;
        m_audioTargetsList->item(i)->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
    }
    m_audioGroupSounds->clear();
    for (int i = 0; i < m_projectRef.sounds.slotCount(); ++i) {
        if (const auto* snd = m_projectRef.sounds.atSlot(i)) {
            if (snd->audioGroup == groupIdx) {
                m_audioGroupSounds->addItem(snd->name);
            }
        }
    }
    m_updatingAudioUi = false;
}

void GlobalGameSettingsDialog::buildGmsSteamTab(QWidget* page) {
    const auto& cfg = activeConfig();
    auto* sub = new QTabWidget(page);
    sub->setTabPosition(QTabWidget::West);
    sub->setGeometry(0, 0, 672, 426);

    auto makeSteamPage = [&](const QString& title, const QString& enKey, const QString& idKey,
                             QCheckBox*& outChk, QLineEdit*& outEdit) {
        auto* p = new QWidget();
        auto* grp = new QGroupBox(tr("Steam"), p);
        grp->setGeometry(15, 114, 615, 97);
        outChk = new QCheckBox(tr("Enable Steam"), grp);
        outChk->setGeometry(15, 25, 150, 17);
        outChk->setChecked(optBool(cfg, enKey, false));
        (new QLabel(tr("Steam App ID"), grp))->setGeometry(15, 58, 72, 15);
        outEdit = new QLineEdit(cfg.optionValue(idKey, QStringLiteral("0")), grp);
        outEdit->setGeometry(92, 56, 480, 19);
        sub->addTab(p, title);
    };
    makeSteamPage(tr("Windows"), QStringLiteral("option_windows_enable_steam"), QStringLiteral("option_windows_steam_app_id"), m_steamWinEnable, m_steamWinAppId);
    makeSteamPage(tr("Linux"), QStringLiteral("option_linux_enable_steam"), QStringLiteral("option_linux_steam_app_id"), m_steamLinEnable, m_steamLinAppId);
    makeSteamPage(tr("Mac"), QStringLiteral("option_mac_enable_steam"), QStringLiteral("option_mac_steam_app_id"), m_steamMacEnable, m_steamMacAppId);
}

void GlobalGameSettingsDialog::buildGmsSourceControlTab(QWidget* page) {
    const auto& cfg = activeConfig();
    auto* note = new QLabel(
        tr("Note: This tab is ONLY for adding non-versioned projects to a repository.\n"
           "Further source control commands can be found in the resource tree menu."),
        page);
    note->setGeometry(110, 24, 460, 32);

    (new QLabel(tr("Username:"), page))->setGeometry(15, 84, 55, 15);
    m_sciUser = new QLineEdit(page);
    m_sciUser->setGeometry(73, 82, 557, 19);

    (new QLabel(tr("Password:"), page))->setGeometry(17, 109, 55, 15);
    m_sciPass = new QLineEdit(page);
    m_sciPass->setGeometry(73, 107, 557, 19);
    m_sciPass->setEchoMode(QLineEdit::Password);

    m_sciShowPass = new QCheckBox(tr("Show Password"), page);
    m_sciShowPass->setGeometry(73, 132, 120, 17);
    connect(m_sciShowPass, &QCheckBox::toggled, this, [this](bool show) {
        m_sciPass->setEchoMode(show ? QLineEdit::Normal : QLineEdit::Password);
    });

    (new QLabel(tr("URL:"), page))->setGeometry(44, 157, 28, 15);
    m_sciUrl = new QLineEdit(cfg.optionValue(QStringLiteral("option_sci_serverLocation")), page);
    m_sciUrl->setGeometry(73, 155, 557, 19);

    m_sciRememberPass = new QCheckBox(tr("Remember Password"), page);
    m_sciRememberPass->setGeometry(44, 360, 160, 17);
    m_sciUse = new QCheckBox(tr("Use Source Control ( Save and Restart Required if Changed )"), page);
    m_sciUse->setGeometry(44, 384, 340, 17);
    m_sciUse->setChecked(optBool(cfg, QStringLiteral("option_sci_UseSCI"), false));
}

void GlobalGameSettingsDialog::buildGmsProjectInfoTab(QWidget* page) {
    const auto& cfg = activeConfig();
    auto* g3 = new QGroupBox(page);
    g3->setGeometry(2, 0, 668, 424);
    (new QLabel(tr("Author:"), g3))->setGeometry(8, 16, 81, 17);
    m_gmsAuthor = new QLineEdit(cfg.optionValue(QStringLiteral("option_author")), g3);
    m_gmsAuthor->setGeometry(95, 15, 558, 19);
    (new QLabel(tr("Version:"), g3))->setGeometry(8, 46, 81, 17);
    m_gmsVersion = new QLineEdit(cfg.optionValue(QStringLiteral("option_version"), QStringLiteral("100")), g3);
    m_gmsVersion->setGeometry(95, 45, 558, 19);
    (new QLabel(tr("Last changed:"), g3))->setGeometry(8, 75, 81, 17);
    m_gmsLastChanged = new QLineEdit(cfg.optionValue(QStringLiteral("option_lastchanged")), g3);
    m_gmsLastChanged->setGeometry(95, 75, 558, 19);
    m_gmsLastChanged->setReadOnly(true);
    (new QLabel(tr("Information:"), g3))->setGeometry(8, 104, 81, 17);
    m_gmsInfo = new QPlainTextEdit(cfg.optionValue(QStringLiteral("option_information")), g3);
    m_gmsInfo->setGeometry(9, 127, 653, 285);
}

void GlobalGameSettingsDialog::commitGmsUiToModel() {
    auto& cfg = activeConfig();

    // General
    m_gameId = m_gmsGameId->text().toUInt();
    cfg.setOptionValue(QStringLiteral("option_gameid"), m_gmsGameId->text());
    cfg.setOptionValue(QStringLiteral("option_gameguid"), m_gmsGuidLabel->text());
    cfg.setOptionValue(QStringLiteral("option_windowcolor"), formatDelphiColorString(m_gmsWinColor));
    setOptBool(cfg, QStringLiteral("option_use_new_audio"), m_gmsUseNewAudio->isChecked());
    setOptBool(cfg, QStringLiteral("option_shortcircuit"), m_gmsShortCircuit->isChecked());
    setOptBool(cfg, QStringLiteral("option_use_fast_collision"), m_gmsFastCollision->isChecked());
    setOptBool(cfg, QStringLiteral("option_fast_collision_compatibility"), m_gmsFastCollisionCompat->isChecked());

    // Windows
    cfg.setOptionValue(QStringLiteral("option_display_name"), m_winDisplayName->text());
    cfg.setOptionValue(QStringLiteral("option_windows_major_version"), m_winVerMajor->text());
    cfg.setOptionValue(QStringLiteral("option_windows_mainor_version"), m_winVerMinor->text());
    cfg.setOptionValue(QStringLiteral("option_windows_release_version"), m_winVerRelease->text());
    cfg.setOptionValue(QStringLiteral("option_windows_build_version"), m_winVerBuild->text());
    cfg.setOptionValue(QStringLiteral("option_windows_company_info"), m_winCompany->text());
    cfg.setOptionValue(QStringLiteral("option_windows_product_info"), m_winProduct->text());
    cfg.setOptionValue(QStringLiteral("option_windows_copyright_info"), m_winCopyright->text());
    cfg.setOptionValue(QStringLiteral("option_windows_description_info"), m_winDescription->text());
    setOptBool(cfg, QStringLiteral("option_windows_use_splash"), m_winUseSplash->isChecked());
    setOptBool(cfg, QStringLiteral("option_showcursor"), m_winShowCursor->isChecked());
    cfg.setOptionValue(QStringLiteral("option_windows_save_location"), m_winSaveAppData->isChecked() ? QStringLiteral("1") : QStringLiteral("0"));
    cfg.setOptionValue(QStringLiteral("option_windows_sleep_margin"), m_winSleepMargin->text());

    setOptBool(cfg, QStringLiteral("option_fullscreen"), m_winFullscreen->isChecked());
    setOptBool(cfg, QStringLiteral("option_interpolate"), m_winInterpolate->isChecked());
    cfg.setOptionValue(QStringLiteral("option_sync_vertex"), m_winSync->isChecked() ? QStringLiteral("1") : QStringLiteral("0"));
    setOptBool(cfg, QStringLiteral("option_sizeable"), m_winSizeable->isChecked());
    cfg.setOptionValue(QStringLiteral("option_scale"), m_winScaleFull->isChecked() ? QStringLiteral("0") : QStringLiteral("-1"));
    setOptBool(cfg, QStringLiteral("option_screenkey"), m_winScreenKey->isChecked());
    setOptBool(cfg, QStringLiteral("option_borderless"), m_winBorderless->isChecked());
    cfg.setOptionValue(QStringLiteral("option_windows_texture_page"), QString::number(kTexPageInts[qBound(0, m_winTexPage->currentIndex(), 5)]));
    setOptBool(cfg, QStringLiteral("option_windows_create_textures_on_demand"), m_winTexOnDemand->isChecked());
    cfg.setOptionValue(QStringLiteral("option_windows_vertex_buffer_method2"),
                       m_winVbFast->isChecked() ? QStringLiteral("0") : (m_winVbMostCompat->isChecked() ? QStringLiteral("2") : QStringLiteral("1")));
    setOptBool(cfg, QStringLiteral("option_windows_alternate_sync_method"), m_winAltSync->isChecked());

    // Mac
    cfg.setOptionValue(QStringLiteral("option_mac_display_name"), m_macDisplayName->text());
    cfg.setOptionValue(QStringLiteral("option_mac_major_version"), m_macVerMajor->text());
    cfg.setOptionValue(QStringLiteral("option_mac_minor_version"), m_macVerMinor->text());
    cfg.setOptionValue(QStringLiteral("option_mac_build_version"), m_macVerBuild->text());
    cfg.setOptionValue(QStringLiteral("option_mac_app_id"), m_macBundleId->text());
    cfg.setOptionValue(QStringLiteral("option_mac_output_dir"), m_macOutputDir->text());
    cfg.setOptionValue(QStringLiteral("option_mac_copyright_info"), m_macCopyright->text());
    setOptBool(cfg, QStringLiteral("option_mac_menu_dock"), m_macMenuDock->isChecked());
    setOptBool(cfg, QStringLiteral("option_mac_showcursor"), m_macCursor->isChecked());
    cfg.setOptionValue(QStringLiteral("option_mac_team_id"), m_macTeamId->text());
    setOptBool(cfg, QStringLiteral("option_mac_fullscreen"), m_macFullscreen->isChecked());
    setOptBool(cfg, QStringLiteral("option_mac_interpolate"), m_macInterpolate->isChecked());
    cfg.setOptionValue(QStringLiteral("option_mac_sync"), m_macSync->isChecked() ? QStringLiteral("1") : QStringLiteral("0"));
    setOptBool(cfg, QStringLiteral("option_mac_sizeable"), m_macResize->isChecked());
    cfg.setOptionValue(QStringLiteral("option_mac_scale"), m_macScaleFull->isChecked() ? QStringLiteral("0") : QStringLiteral("-1"));
    setOptBool(cfg, QStringLiteral("option_mac_screenkey"), m_macSwitchFs->isChecked());
    setOptBool(cfg, QStringLiteral("option_mac_enable_retina"), m_macRetina->isChecked());
    cfg.setOptionValue(QStringLiteral("option_mac_texture_page"), QString::number(kTexPageInts[qBound(0, m_macTexPage->currentIndex(), 5)]));
    setOptBool(cfg, QStringLiteral("option_mac_create_app_store"), m_macAppStore->isChecked());
    setOptBool(cfg, QStringLiteral("option_mac_appstore_incoming_allow"), m_macIncomingNet->isChecked());
    setOptBool(cfg, QStringLiteral("option_mac_appstore_outgoing_allow"), m_macOutgoingNet->isChecked());
    cfg.setOptionValue(QStringLiteral("option_mac_app_category"), m_macAppCategory->text());

    // Linux
    cfg.setOptionValue(QStringLiteral("option_linux_display_name"), m_linDisplayName->text());
    cfg.setOptionValue(QStringLiteral("option_linux_version_major"), m_linVerMajor->text());
    cfg.setOptionValue(QStringLiteral("option_linux_version_minor"), m_linVerMinor->text());
    cfg.setOptionValue(QStringLiteral("option_linux_version_build"), m_linVerBuild->text());
    cfg.setOptionValue(QStringLiteral("option_linux_maintainer_email"), m_linMaintainer->text());
    cfg.setOptionValue(QStringLiteral("option_linux_homepage"), m_linHomepage->text());
    cfg.setOptionValue(QStringLiteral("option_linux_short_desc"), m_linShortDesc->text());
    cfg.setOptionValue(QStringLiteral("option_linux_long_desc"), m_linLongDesc->toPlainText());
    setOptBool(cfg, QStringLiteral("option_linux_fullscreen"), m_linFullscreen->isChecked());
    setOptBool(cfg, QStringLiteral("option_linux_interpolate"), m_linInterpolate->isChecked());
    setOptBool(cfg, QStringLiteral("option_linux_sync"), m_linSync->isChecked());
    setOptBool(cfg, QStringLiteral("option_linux_sizeable"), m_linResize->isChecked());
    cfg.setOptionValue(QStringLiteral("option_linux_scale"), m_linScaleFull->isChecked() ? QStringLiteral("0") : QStringLiteral("-1"));
    setOptBool(cfg, QStringLiteral("option_linux_screenkey"), m_linSwitchFs->isChecked());
    cfg.setOptionValue(QStringLiteral("option_linux_texture_page"), QString::number(kTexPageInts[qBound(0, m_linTexPage->currentIndex(), 5)]));

    // HTML5
    cfg.setOptionValue(QStringLiteral("option_html5_browser_title"), m_h5Title->text());
    cfg.setOptionValue(QStringLiteral("option_html5_outputname"), m_h5OutputName->text());
    cfg.setOptionValue(QStringLiteral("option_html5_foldername"), m_h5FolderName->text());
    setOptBool(cfg, QStringLiteral("option_html5_centergame"), m_h5Center->isChecked());
    setOptBool(cfg, QStringLiteral("option_html5_outputdebugtoconsole"), m_h5DebugConsole->isChecked());
    setOptBool(cfg, QStringLiteral("option_html5_usebuiltinparticles"), m_h5Particles->isChecked());
    setOptBool(cfg, QStringLiteral("option_html5_allow_fullscreen"), m_h5AllowFs->isChecked());
    setOptBool(cfg, QStringLiteral("option_html5_usesplash"), m_h5UseSplash->isChecked());
    setOptBool(cfg, QStringLiteral("option_html5_interpolate"), m_h5Interpolate->isChecked());
    cfg.setOptionValue(QStringLiteral("option_html5_WebGL"), QString::number(m_h5WebGl->currentIndex()));
    cfg.setOptionValue(QStringLiteral("option_html5_scale"), m_h5ScaleFull->isChecked() ? QStringLiteral("0") : QStringLiteral("-1"));
    cfg.setOptionValue(QStringLiteral("option_html5_texture_page"), QString::number(kTexPageInts[qBound(0, m_h5TexPage->currentIndex(), 5)]));

    // Texture Groups
    cfg.setOptionValue(QStringLiteral("option_textureGroup_count"), QString::number(m_texGroups.size()));
    for (int i = 0; i < m_texGroups.size(); ++i) {
        const auto& tg = m_texGroups[i];
        cfg.setOptionValue(QStringLiteral("option_textureGroup%1_name").arg(i), tg.name);
        setOptBool(cfg, QStringLiteral("option_textureGroup%1_scaled").arg(i), tg.notScaled);
        setOptBool(cfg, QStringLiteral("option_textureGroup%1_nocropping").arg(i), tg.noCropping);
        cfg.setOptionValue(QStringLiteral("option_textureGroup%1_border").arg(i), QString::number(tg.border));
        cfg.setOptionValue(QStringLiteral("option_textureGroup%1_parent").arg(i), tg.parent);
        cfg.setOptionValue(QStringLiteral("option_textureGroup%1_targets").arg(i), formatTargetMaskHex(tg.targetsMask));
    }

    // Audio Groups
    cfg.setOptionValue(QStringLiteral("option_audioGroupCount"), QString::number(m_audioGroups.size()));
    for (int i = 0; i < m_audioGroups.size(); ++i) {
        const auto& ag = m_audioGroups[i];
        cfg.setOptionValue(QStringLiteral("option_audioGroup%1_name").arg(i), ag.name);
        cfg.setOptionValue(QStringLiteral("option_audioGroup%1_targets").arg(i), formatTargetMaskHex(ag.targetsMask));
    }

    // Steam
    setOptBool(cfg, QStringLiteral("option_windows_enable_steam"), m_steamWinEnable->isChecked());
    cfg.setOptionValue(QStringLiteral("option_windows_steam_app_id"), m_steamWinAppId->text());
    setOptBool(cfg, QStringLiteral("option_linux_enable_steam"), m_steamLinEnable->isChecked());
    cfg.setOptionValue(QStringLiteral("option_linux_steam_app_id"), m_steamLinAppId->text());
    setOptBool(cfg, QStringLiteral("option_mac_enable_steam"), m_steamMacEnable->isChecked());
    cfg.setOptionValue(QStringLiteral("option_mac_steam_app_id"), m_steamMacAppId->text());

    // Source Control
    setOptBool(cfg, QStringLiteral("option_sci_UseSCI"), m_sciUse->isChecked());
    cfg.setOptionValue(QStringLiteral("option_sci_serverLocation"), m_sciUrl->text());

    // Project Info
    cfg.setOptionValue(QStringLiteral("option_author"), m_gmsAuthor->text());
    cfg.setOptionValue(QStringLiteral("option_version"), m_gmsVersion->text());
    cfg.setOptionValue(QStringLiteral("option_information"), m_gmsInfo->toPlainText());
}

} // namespace gmide

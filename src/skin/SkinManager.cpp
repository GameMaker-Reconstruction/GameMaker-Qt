#include "skin/SkinManager.h"
#include "skin/GmProxyStyle.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPalette>
#include <QSettings>
#include <QStyleFactory>
#include <QWidget>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>
#endif

namespace gmide {

namespace {

QColor parseRgbString(const QString& value, const QColor& fallback) {
    const QStringList parts = value.trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (parts.size() == 3) {
        bool okR = false, okG = false, okB = false;
        const int r = parts[0].toInt(&okR);
        const int g = parts[1].toInt(&okG);
        const int b = parts[2].toInt(&okB);
        if (okR && okG && okB) {
            return QColor(r, g, b);
        }
    }
    return fallback;
}

QString findCaseInsensitiveFile(const QString& dirPath, const QString& bmpName) {
    if (bmpName.isEmpty()) {
        return {};
    }
    QString stem = bmpName;
    if (stem.endsWith(QStringLiteral(".bmp"), Qt::CaseInsensitive)) {
        stem.chop(4);
    }
    const QString targetPng = (stem + QStringLiteral(".png")).toLower();
    QDir dir(dirPath);
    const QStringList entries = dir.entryList(QDir::Files);
    for (const QString& e : entries) {
        if (e.toLower() == targetPng) {
            return dir.filePath(e);
        }
    }
    return {};
}

} // namespace

SkinManager& SkinManager::instance() {
    static SkinManager mgr;
    return mgr;
}

SkinManager::SkinManager(QObject* parent) : QObject(parent) {}

void SkinManager::initialize(const QString& resourcesRoot) {
    m_resourcesRoot = resourcesRoot;
    loadCursorMetadata();
}

QStringList SkinManager::availableSkins() const {
    return {QStringLiteral("GMGreen"), QStringLiteral("GMHTML5"), QStringLiteral("GM8")};
}

void SkinManager::loadCursorMetadata() {
    m_cursorMeta.clear();
    const QString metaPath = QDir(m_resourcesRoot).filePath(QStringLiteral("cursors/gms/cursors.json"));
    QFile f(metaPath);
    if (!f.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) {
        return;
    }
    const QJsonObject root = doc.object();
    for (auto it = root.begin(); it != root.end(); ++it) {
        const QJsonObject obj = it.value().toObject();
        m_cursorMeta.insert(it.key(), {obj.value(QStringLiteral("hotspot_x")).toInt(),
                                       obj.value(QStringLiteral("hotspot_y")).toInt()});
    }
}

QPixmap SkinManager::loadSkinPixmap(const QString& filePath, bool magentaTransparent) const {
    if (filePath.isEmpty() || !QFile::exists(filePath)) {
        return {};
    }
    QImage img(filePath);
    if (img.isNull()) {
        return {};
    }
    img = img.convertToFormat(QImage::Format_ARGB32);
    if (magentaTransparent) {
        for (int y = 0; y < img.height(); ++y) {
            QRgb* line = reinterpret_cast<QRgb*>(img.scanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                if (qRed(line[x]) == 255 && qGreen(line[x]) == 0 && qBlue(line[x]) == 255) {
                    line[x] = qRgba(0, 0, 0, 0);
                }
            }
        }
    }
    return QPixmap::fromImage(img);
}

void SkinManager::loadSkinIni(const QString& skinDir) {
    m_bitmaps = SkinBitmaps{};

    const QString iniPath = QDir(skinDir).filePath(QStringLiteral("skin.ini"));
    if (!QFile::exists(iniPath)) {
        // GM8 classic Windows light skin
        m_isDark = false;
        m_colors.windowFace = QColor(240, 240, 240);
        m_colors.textPrimary = QColor(0, 0, 0);
        m_colors.textSecondary = QColor(64, 64, 64);
        m_colors.inputBackground = QColor(255, 255, 255);
        m_colors.darkSurface = QColor(240, 240, 240);
        m_colors.menuBackground = QColor(240, 240, 240);
        m_colors.menuText = QColor(0, 0, 0);
        m_colors.menuBarText = QColor(0, 0, 0);
        m_colors.accent = QColor(51, 153, 255);
        m_colors.borderMuted = QColor(160, 160, 160);
        m_colors.mdiBackground = QColor(240, 240, 240);
        m_colors.selectionBg = QColor(51, 153, 255);
        m_colors.selectionText = QColor(255, 255, 255);
        m_colors.titleTextActive = QColor(0, 0, 0);
        m_colors.titleTextInactive = QColor(90, 90, 90);
        return;
    }

    m_isDark = true;
    QSettings ini(iniPath, QSettings::IniFormat);

    ini.beginGroup(QStringLiteral("Colours"));
    m_colors.windowFace = parseRgbString(ini.value(QStringLiteral("ButtonFace")).toString(), QColor(58, 58, 58));
    m_colors.textPrimary = parseRgbString(ini.value(QStringLiteral("ButtonText")).toString(), QColor(255, 255, 255));
    m_colors.darkSurface = parseRgbString(ini.value(QStringLiteral("Menubar")).toString(), QColor(21, 21, 21));
    m_colors.menuBackground = parseRgbString(ini.value(QStringLiteral("Menu")).toString(), QColor(58, 58, 58));
    m_colors.menuText = parseRgbString(ini.value(QStringLiteral("MenuText")).toString(), QColor(255, 255, 255));
    m_colors.menuBarText = parseRgbString(ini.value(QStringLiteral("MenuBarText")).toString(), QColor(80, 135, 22));
    m_colors.titleTextActive = parseRgbString(ini.value(QStringLiteral("TitleTextActive")).toString(), QColor(255, 255, 255));
    m_colors.titleTextInactive = parseRgbString(ini.value(QStringLiteral("TitleTextNoActive")).toString(), QColor(231, 233, 237));
    ini.endGroup();

    ini.beginGroup(QStringLiteral("Customcolors"));
    m_colors.textSecondary = parseRgbString(ini.value(QStringLiteral("Color2")).toString(), QColor(221, 221, 221));
    m_colors.textPrimary = m_colors.textSecondary; // Exact GMS 1.4 client text color (#DDDDDD / Color2)
    m_colors.inputBackground = parseRgbString(ini.value(QStringLiteral("Color3")).toString(), QColor(33, 33, 33));
    m_colors.accent = parseRgbString(ini.value(QStringLiteral("Color5")).toString(), QColor(80, 135, 22));
    m_colors.borderMuted = parseRgbString(ini.value(QStringLiteral("Color6")).toString(), QColor(128, 128, 128));
    ini.endGroup();

    m_colors.mdiBackground = QColor(42, 42, 42);
    m_colors.selectionBg = QColor(0, 120, 215);
    m_colors.selectionText = QColor(255, 255, 255);

    const QString uiDir = QDir(skinDir).filePath(QStringLiteral("ui"));

    ini.beginGroup(QStringLiteral("Buttons"));
    m_bitmaps.buttons = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("Bitmap")).toString()), true);
    m_bitmaps.buttonsMargins = {
        ini.value(QStringLiteral("LeftWidth"), 5).toInt(),
        ini.value(QStringLiteral("TopHeight"), 4).toInt(),
        ini.value(QStringLiteral("Rightwidth"), 5).toInt(),
        ini.value(QStringLiteral("BottomHeight"), 4).toInt(),
    };
    m_bitmaps.checkBox = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("CheckButton")).toString()), true);
    m_bitmaps.checkBoxFrames = ini.value(QStringLiteral("CheckButtonFrame"), 12).toInt();
    m_bitmaps.radioButton = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("RadioButton")).toString()), true);
    m_bitmaps.radioButtonFrames = ini.value(QStringLiteral("RadioButtonFrame"), 8).toInt();
    ini.endGroup();

    ini.beginGroup(QStringLiteral("Tabs"));
    m_bitmaps.tab = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("Image")).toString()), false);
    m_bitmaps.tabMargins = {
        ini.value(QStringLiteral("LeftWidth"), 4).toInt(),
        ini.value(QStringLiteral("TopHeight"), 3).toInt(),
        ini.value(QStringLiteral("Rightwidth"), 5).toInt(),
        ini.value(QStringLiteral("BottomHeight"), 0).toInt(),
    };
    ini.endGroup();

    ini.beginGroup(QStringLiteral("Tab.Pane"));
    m_bitmaps.tabPane = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("Image")).toString()), false);
    m_bitmaps.tabPaneMargins = {
        ini.value(QStringLiteral("LeftWidth"), 4).toInt(),
        ini.value(QStringLiteral("TopHeight"), 4).toInt(),
        ini.value(QStringLiteral("RightWidth"), 4).toInt(),
        ini.value(QStringLiteral("BottomHeight"), 4).toInt(),
    };
    ini.endGroup();

    ini.beginGroup(QStringLiteral("ComboButton"));
    m_bitmaps.comboButton = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("Image")).toString()), false);
    ini.endGroup();

    ini.beginGroup(QStringLiteral("Headerbar"));
    m_bitmaps.header = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("Image")).toString()), true);
    ini.endGroup();

    ini.beginGroup(QStringLiteral("Progress"));
    m_bitmaps.progress = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("Bitmap")).toString()), false);
    ini.endGroup();

    ini.beginGroup(QStringLiteral("Progress.Chunk"));
    m_bitmaps.progressChunk = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("Image")).toString()), true);
    ini.endGroup();

    ini.beginGroup(QStringLiteral("Scrollbar"));
    m_bitmaps.scrollArrow = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("Image")).toString()), true);
    ini.endGroup();

    ini.beginGroup(QStringLiteral("VertScrollThumb"));
    m_bitmaps.scrollVThumb = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("Image")).toString()), false);
    m_bitmaps.scrollVThumbMargins = {
        ini.value(QStringLiteral("LeftWidth"), 5).toInt(),
        ini.value(QStringLiteral("TopHeight"), 5).toInt(),
        ini.value(QStringLiteral("RightWidth"), 5).toInt(),
        ini.value(QStringLiteral("BottomHeight"), 5).toInt(),
    };
    ini.endGroup();

    ini.beginGroup(QStringLiteral("HorzScrollThumb"));
    m_bitmaps.scrollHThumb = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("Image")).toString()), false);
    m_bitmaps.scrollHThumbMargins = {
        ini.value(QStringLiteral("LeftWidth"), 5).toInt(),
        ini.value(QStringLiteral("TopHeight"), 5).toInt(),
        ini.value(QStringLiteral("Rightwidth"), 5).toInt(),
        ini.value(QStringLiteral("BottomHeight"), 5).toInt(),
    };
    ini.endGroup();

    ini.beginGroup(QStringLiteral("VertScroll"));
    m_bitmaps.scrollVBar = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("Image")).toString()), false);
    ini.endGroup();

    ini.beginGroup(QStringLiteral("HorzScroll"));
    m_bitmaps.scrollHBar = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("Image")).toString()), false);
    ini.endGroup();

    ini.beginGroup(QStringLiteral("Trackbar.ThumbHorz"));
    m_bitmaps.trackThumbH = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("Image")).toString()), true);
    ini.endGroup();

    ini.beginGroup(QStringLiteral("Personality"));
    m_bitmaps.frameTop = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("Top")).toString()), true);
    m_bitmaps.frameBottom = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("Bottom")).toString()), true);
    m_bitmaps.frameLeft = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("Left")).toString()), true);
    m_bitmaps.frameRight = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("Right")).toString()), true);
    ini.endGroup();

    ini.beginGroup(QStringLiteral("Button0"));
    m_bitmaps.closeBtn = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("ButtonImage")).toString()), true);
    ini.endGroup();
    ini.beginGroup(QStringLiteral("Button1"));
    m_bitmaps.maxBtn = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("ButtonImage")).toString()), true);
    ini.endGroup();
    ini.beginGroup(QStringLiteral("Button2"));
    m_bitmaps.minBtn = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("ButtonImage")).toString()), true);
    ini.endGroup();
    ini.beginGroup(QStringLiteral("Button3"));
    m_bitmaps.restoreBtn = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("ButtonImage")).toString()), true);
    ini.endGroup();

    ini.beginGroup(QStringLiteral("MDICONTROLS"));
    m_bitmaps.mdiButtons = loadSkinPixmap(findCaseInsensitiveFile(uiDir, ini.value(QStringLiteral("Image")).toString()), true);
    ini.endGroup();

    m_bitmaps.loaded = !m_bitmaps.buttons.isNull();
}

QString SkinManager::buildStyleSheet() const {
    if (!m_isDark) {
        // GM8 Classic Win32 look
        return QStringLiteral(R"(
QMainWindow {
    background-color: #F0F0F0;
}
QMenuBar {
    background-color: #F0F0F0;
    color: #000000;
    border-bottom: 1px solid #C8C8C8;
}
QToolBar {
    background-color: #F0F0F0;
    border-bottom: 1px solid #C0C0C0;
    spacing: 0px;
    padding: 1px 3px;
}
QToolBar::separator {
    width: 1px;
    background-color: #A0A0A0;
    margin: 3px 3px 3px 4px;
}
QToolButton {
    padding: 0px;
    margin: 0px;
    border: 1px solid transparent;
}
QToolButton:hover {
    background-color: #E5F3FF;
    border: 1px solid #CCE8FF;
}
QToolButton:pressed, QToolButton:checked {
    background-color: #CCE8FF;
    border: 1px solid #99D1FF;
}
QToolBar QToolButton {
    background-color: transparent;
    border: 1px solid transparent;
    border-radius: 3px;
    padding: 0px;
    margin: 0px;
    min-width: 21px;
    min-height: 19px;
}
QToolBar QToolButton:hover {
    background-color: #E5F3FF;
    border: 1px solid #CCE8FF;
}
QToolBar QToolButton:checked, QToolBar QToolButton:pressed, QToolBar QToolButton:open {
    background-color: #CCE8FF;
    border: 1px solid #99D1FF;
}
QToolBar QToolButton:checked:hover {
    background-color: #CCE8FF;
    border: 1px solid #99D1FF;
}
QTreeView#ResourceTree {
    background-color: #FFFFFF;
    color: #000000;
    border: 1px solid #828790;
    show-decoration-selected: 0;
}
QSplitter::handle {
    background-color: #C8C8C8;
}
QSplitter::handle:horizontal {
    width: 3px;
}
QSplitter::handle:vertical {
    height: 3px;
}
QMdiArea {
    background-color: #F0F0F0;
}
QPlainTextEdit#CompileOutput, QPlainTextEdit#SourceControlOutput {
    background-color: #FFFFFF;
    color: #000000;
    border: 1px solid #828790;
}
)");
    }

    const QString face = m_colors.windowFace.name();
    const QString dark = m_colors.darkSurface.name();
    const QString input = m_colors.inputBackground.name();
    const QString text = m_colors.textPrimary.name();
    const QString text2 = m_colors.textSecondary.name();
    const QString menuBarText = m_colors.menuBarText.name();
    const QString accent = m_colors.accent.name();
    const QString border = m_colors.borderMuted.name();
    const QString mdiBg = m_colors.mdiBackground.name();

    return QStringLiteral(R"(
QMainWindow, QDialog {
    background-color: %1;
}
QMenuBar {
    background-color: %2;
    color: %6;
    border-bottom: 1px solid #2A2A2A;
    padding: 1px 2px;
}
QMenuBar::item {
    background: transparent;
    color: %6;
    padding: 2px 6px;
    border: 1px solid transparent;
}
QMenuBar::item:selected, QMenuBar::item:pressed {
    background-color: %2;
    color: %6;
    border: 1px solid #D0D0D0;
}
QMenu {
    background-color: %1;
    color: %4;
    border: 1px solid #C8C8C8;
    padding: 2px 1px;
}
QMenu::item {
    padding: 3px 20px 3px 6px;
    margin: 0px 1px;
}
QMenu::icon {
    padding-left: 4px;
}
QMenu::item:selected {
    background-color: #3E4652;
    color: #FFFFFF;
}
QMenu::item:disabled {
    color: #888888;
}
QMenu::separator {
    height: 1px;
    background-color: #C0C0C0;
    margin: 3px 6px 3px 26px;
}
QToolBar {
    background-color: %1;
    border-top: 1px solid #4A4A4A;
    border-bottom: 1px solid #202020;
    spacing: 0px;
    padding: 1px 3px;
}
QToolBar::separator {
    width: 1px;
    background-color: #757575;
    border-left: 1px solid #212121;
    margin: 3px 4px 3px 4px;
}
QLineEdit {
    background-color: #151515;
    color: %4;
    border: 1px solid #6E6E6E;
    selection-background-color: #3399FF;
    selection-color: #FFFFFF;
    padding: 1px 3px;
}
QPlainTextEdit, QTextEdit {
    background-color: %3;
    color: %4;
    border: 1px solid #6E6E6E;
    selection-background-color: #3399FF;
    selection-color: #FFFFFF;
    padding: 1px 3px;
}
QLineEdit:focus, QPlainTextEdit:focus {
    border: 1px solid %7;
}
QComboBox {
    color: %4;
}
QComboBox QAbstractItemView {
    background-color: #151515;
    color: #FFFFFF;
    border: 1px solid #0078D7;
    selection-background-color: #0078D7;
    selection-color: #FFFFFF;
    outline: none;
}
QComboBox QAbstractItemView::item {
    min-height: 15px;
    padding: 0px 4px;
}
QListWidget, QListView, QTreeView, QTableWidget, QTableView {
    background-color: %3;
    color: %4;
    border: 1px solid #ACA899;
    alternate-background-color: %2;
    gridline-color: #3E3E3E;
}
QHeaderView::section {
    background-color: #2E2E2E;
    color: %4;
    border: 1px solid #555555;
    padding: 2px 6px;
}
QTreeView#ResourceTree {
    background-color: %3;
    color: %4;
    border: 1px solid #555555;
    outline: none;
    show-decoration-selected: 0;
}
QTreeView#ResourceTree::item {
    height: 17px;
    padding: 0px 2px;
    background: transparent;
}
QTreeView#ResourceTree::item:selected {
    background: transparent;
}
QListWidget::item:selected {
    background-color: #0078D7;
    color: #FFFFFF;
}
QGroupBox {
    border: 1px solid #ACA899;
    border-radius: 2px;
    margin-top: 6px;
    padding-top: 4px;
    color: %4;
}
QGroupBox[title=""] {
    margin-top: 0px;
    padding-top: 0px;
}
QGroupBox::title {
    subcontrol-origin: margin;
    subcontrol-position: top left;
    left: 6px;
    padding: 0 2px;
    background-color: %1;
}
QSplitter::handle {
    background-color: #212121;
}
QSplitter::handle:horizontal {
    width: 3px;
}
QSplitter::handle:vertical {
    height: 3px;
}
QMdiArea {
    background-color: %9;
}
QDockWidget {
    color: %4;
    titlebar-close-icon: none;
}
QDockWidget::title {
    background-color: #2B2B2B;
    color: %5;
    padding: 3px 6px;
    border-top: 1px solid #555555;
    border-bottom: 1px solid #1C1C1C;
    text-align: left;
}
QStatusBar {
    background-color: #242424;
    color: %5;
    border-top: 1px solid #4A4A4A;
}
QCheckBox, QRadioButton {
    spacing: 5px;
    background: transparent;
}
QLabel {
    background: transparent;
}
QPlainTextEdit#CompileOutput, QPlainTextEdit#SourceControlOutput {
    background-color: #0E0E0E;
    color: #E0E0E0;
    border: 1px solid #505050;
    font-family: "Consolas", "Courier New", monospace;
    font-size: 9pt;
}
QFrame#VerticalDivider {
    color: %8;
}
QWidget#LogoPanel {
    background-color: #151515;
}
)")
        .arg(face, dark, input, text, text2, menuBarText, accent, border, mdiBg);
}

QFont SkinManager::uiFont(bool bold) {
    QFont f;
    f.setFamilies({QStringLiteral("Microsoft Sans Serif"), QStringLiteral("Tahoma"),
                   QStringLiteral("Arial"), QStringLiteral("Liberation Sans"),
                   QStringLiteral("DejaVu Sans"), QStringLiteral("Helvetica Neue")});
    f.setPointSize(8);
    f.setBold(bold);
#ifdef Q_OS_WIN
    f.setStyleStrategy(QFont::NoAntialias);
    f.setHintingPreference(QFont::PreferFullHinting);
#else
    f.setStyleStrategy(QFont::PreferAntialias);
    f.setHintingPreference(QFont::PreferDefaultHinting);
#endif
    return f;
}

QFont SkinManager::titleBarFont() {
    QFont f;
    f.setFamilies({QStringLiteral("Segoe UI"), QStringLiteral("Tahoma"),
                   QStringLiteral("Arial"), QStringLiteral("Noto Sans"),
                   QStringLiteral("DejaVu Sans"), QStringLiteral("Helvetica Neue")});
    f.setPointSize(9);
    f.setStyleStrategy(QFont::PreferAntialias);
    f.setHintingPreference(QFont::PreferDefaultHinting);
    return f;
}

void SkinManager::applySkin(const QString& skinName, QApplication* app) {
    m_currentSkin = availableSkins().contains(skinName) ? skinName : QStringLiteral("GMGreen");
    m_iconCache.clear();

    const QString skinDir = QDir(m_resourcesRoot).filePath(QStringLiteral("skins/%1").arg(m_currentSkin));
    loadSkinIni(skinDir);
    m_colPalette.loadFromFile(QDir(skinDir).filePath(QStringLiteral("palette.col")));

    if (app) {
        if (m_isDark) {
            app->setStyle(new GmProxyStyle(QStyleFactory::create(QStringLiteral("Fusion")), this));
        } else {
#ifdef Q_OS_WIN
            QStyle* base = QStyleFactory::create(QStringLiteral("windowsvista"));
            if (!base) {
                base = QStyleFactory::create(QStringLiteral("Fusion"));
            }
            app->setStyle(base);
#else
            app->setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
#endif
        }

        QPalette pal;
        pal.setColor(QPalette::Window, m_colors.windowFace);
        pal.setColor(QPalette::WindowText, m_colors.textPrimary);
        pal.setColor(QPalette::Base, m_colors.inputBackground);
        pal.setColor(QPalette::AlternateBase, m_colors.darkSurface);
        pal.setColor(QPalette::ToolTipBase, m_isDark ? QColor(36, 36, 36) : QColor(255, 255, 225));
        pal.setColor(QPalette::ToolTipText, m_colors.textPrimary);
        pal.setColor(QPalette::Text, m_colors.textPrimary);
        pal.setColor(QPalette::Button, m_colors.windowFace);
        pal.setColor(QPalette::ButtonText, m_colors.textPrimary);
        pal.setColor(QPalette::BrightText, Qt::red);
        pal.setColor(QPalette::Highlight, m_colors.selectionBg);
        pal.setColor(QPalette::HighlightedText, m_colors.selectionText);
        pal.setColor(QPalette::Disabled, QPalette::Text, QColor(128, 128, 128));
        pal.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(128, 128, 128));
        app->setPalette(pal);

        app->setStyleSheet(buildStyleSheet());
        QApplication::setEffectEnabled(Qt::UI_AnimateCombo, true);

        // Apply fonts AFTER setStyle() and setStyleSheet(), because QApplication::setStyle()
        // runs QApplicationPrivate::initializeWidgetFontHash() which resets Qt6 class-specific
        // fonts (QAbstractItemView, QListView, QTreeView, QTableView, QComboBoxListView, etc.)
        // back to Windows's Segoe UI 9pt.
        const QFont baseFont = uiFont();
        app->setFont(baseFont);
        static constexpr const char* kUiFontClasses[] = {
            "QWidget", "QFrame", "QAbstractScrollArea", "QScrollArea", "QSplitter",
            "QAbstractItemView", "QListView", "QListWidget", "QTreeView", "QTreeWidget",
            "QTableView", "QTableWidget", "QColumnView", "QHeaderView",
            "QComboBox", "QComboBoxListView", "QComboMenuItem",
            "QLineEdit", "QPlainTextEdit", "QTextEdit", "QSpinBox", "QDoubleSpinBox",
            "QAbstractButton", "QPushButton", "QToolButton", "QCheckBox", "QRadioButton",
            "QGroupBox", "QLabel", "QTabBar", "QTabWidget", "QToolBox", "QToolBar",
            "QStatusBar", "QDockWidget", "QDockWidgetTitle",
            "QMdiSubWindow", "QMdiSubWindowTitleBar",
            "QDialog", "QDialogButtonBox", "QMessageBox"
        };
        for (const char* cls : kUiFontClasses) {
            app->setFont(baseFont, cls);
        }
        // Native Win32 chrome (MenuBar, popup Menus, ToolTips) uses smooth Segoe UI 9pt (matching GMS 1.4)
        const QFont chromeFont = titleBarFont();
        app->setFont(chromeFont, "QMenuBar");
        app->setFont(chromeFont, "QMenu");
        app->setFont(chromeFont, "QMenuItem");
        app->setFont(chromeFont, "QTipLabel");
        app->setFont(chromeFont, "QToolTip");
    }

    emit skinChanged(m_currentSkin);
}

void SkinManager::applyWindowChrome(QWidget* window) const {
    if (!window) {
        return;
    }
#ifdef Q_OS_WIN
    const HWND hwnd = reinterpret_cast<HWND>(window->winId());
    if (hwnd) {
        const BOOL dark = m_isDark ? TRUE : FALSE;
        // DWMWA_USE_IMMERSIVE_DARK_MODE (20 on Win10 2004+/Win11, 19 on earlier Win10)
        if (FAILED(DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark)))) {
            DwmSetWindowAttribute(hwnd, 19, &dark, sizeof(dark));
        }
    }
#else
    Q_UNUSED(window);
#endif
}

namespace {

// Matches GMS 1.4's exact GMGreen icon colorization (verified against GMS 1.4 reference):
// maps base GMHTML5 orange pixels (e.g. folder RGB(183,82,20) H=22.8 S=0.80 L=0.40)
// to GMS olive-green (RGB(80,148,20) H=91.9 S=0.76 L=0.33).
QImage shiftOrangeToGmsGreen(const QImage& src) {
    QImage out = src.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < out.height(); ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const int a = qAlpha(line[x]);
            if (a == 0) {
                continue;
            }
            const QColor c = QColor::fromRgba(line[x]);
            int h = 0, s = 0, l = 0;
            c.getHsl(&h, &s, &l);
            if (h >= 0 && h <= 50 && s >= 40) {
                // Direct target hue ~91 deg (with slight variation preserved), exact muted olive-green L
                const int newH = 91 + (h - 24) / 4;
                const int newS = qBound(0, int(s * 0.95), 255);
                const int newL = (l < 140) ? qBound(0, int(l * 0.83), 255) : l;
                QColor shifted = QColor::fromHsl(newH, newS, newL, a);
                line[x] = shifted.rgba();
            }
        }
    }
    return out;
}

} // namespace

QIcon SkinManager::iconByName(const QString& name) const {
    const QString pack = m_isDark ? QStringLiteral("gms") : QStringLiteral("gm8");
    const QString cacheKey = m_currentSkin + QLatin1Char('/') + name;
    auto it = m_iconCache.constFind(cacheKey);
    if (it != m_iconCache.constEnd()) {
        return it.value();
    }

    QString path = QDir(m_resourcesRoot).filePath(QStringLiteral("icons/%1/%2.png").arg(pack, name));
    if (!QFile::exists(path)) {
        path = QDir(m_resourcesRoot).filePath(QStringLiteral("icons/gms/%1.png").arg(name));
    }

    QIcon icon;
    if (QFile::exists(path)) {
        icon = QIcon(path);
    }
    m_iconCache.insert(cacheKey, icon);
    return icon;
}

QIcon SkinManager::iconById(int id) const {
    return iconByName(QString::number(id));
}

QIcon SkinManager::toolbarIcon(int toolbarImageIndex) const {
    if (!m_isDark) {
        // GM8 classic skin uses GM8.dll (1..332)
        if (toolbarImageIndex == 51) {
            return iconById(332);
        }
        return iconById(22 + toolbarImageIndex);
    }

    const QString cacheKey = QStringLiteral("%1/tb/%2").arg(m_currentSkin).arg(toolbarImageIndex);
    auto it = m_iconCache.constFind(cacheKey);
    if (it != m_iconCache.constEnd()) {
        return it.value();
    }

    QIcon icon;
    const QString p = QDir(m_resourcesRoot).filePath(
        QStringLiteral("imagelists/gms/TImagesForm_ToolbarImages/%1.png")
            .arg(toolbarImageIndex, 3, 10, QLatin1Char('0')));
    QImage img(p);
    if (!img.isNull()) {
        // In GMGreen, ONLY Debug (10) and Stop (44) retain their orange accent;
        // Clean build broom (68) and all other icons shift +60 deg to GMS olive-green.
        const bool isGreenSkin = (m_currentSkin.compare(QStringLiteral("GMGreen"), Qt::CaseInsensitive) == 0);
        const bool keepWarmAccent = (toolbarImageIndex == 10 || toolbarImageIndex == 44);
        if (isGreenSkin && !keepWarmAccent) {
            img = shiftOrangeToGmsGreen(img);
        }
        icon = QIcon(QPixmap::fromImage(img));
    } else {
        icon = iconById(22 + toolbarImageIndex);
    }
    m_iconCache.insert(cacheKey, icon);
    return icon;
}

QIcon SkinManager::resourceTreeIcon(int resIndex, bool bigIcons) const {
    if (!m_isDark) {
        // GM8.dll icon table swaps Normal Sound (10) <-> 3D Sound (14) relative to GMS,
        // and uses gm81 ResourceImages/005.png for the classic blue sphere Object icon.
        if (resIndex == 14) return iconById(10);
        if (resIndex == 10) return iconById(14);
        if (resIndex == 5) {
            const QString objPath = QDir(m_resourcesRoot).filePath(
                QStringLiteral("imagelists/gm81/TImagesForm_ResourceImages/005.png"));
            if (QFile::exists(objPath)) return QIcon(objPath);
        }
        return iconById(resIndex);
    }

    const QString cacheKey = QStringLiteral("%1/res/%2/%3").arg(m_currentSkin).arg(resIndex).arg(bigIcons ? 1 : 0);
    auto it = m_iconCache.constFind(cacheKey);
    if (it != m_iconCache.constEnd()) {
        return it.value();
    }

    const QString sub = bigIcons
                            ? QStringLiteral("imagelists/gms/TImagesForm_ResourceImagesBig/%1.png")
                            : QStringLiteral("imagelists/gms/TImagesForm_ResourceImages/%1.png");
    const QString p = QDir(m_resourcesRoot).filePath(sub.arg(resIndex, 3, 10, QLatin1Char('0')));
    QImage img(p);
    QIcon icon;
    if (!img.isNull()) {
        const bool keepOriginalHue = (resIndex == 17 || resIndex >= 30);
        if (m_currentSkin.compare(QStringLiteral("GMGreen"), Qt::CaseInsensitive) == 0 && !keepOriginalHue) {
            img = shiftOrangeToGmsGreen(img);
        }
        icon = QIcon(QPixmap::fromImage(img));
    } else {
        icon = iconById(resIndex);
    }
    m_iconCache.insert(cacheKey, icon);
    return icon;
}

QIcon SkinManager::eventIcon(int eventIconIndex) const {
    if (!m_isDark) {
        return iconById(140 + eventIconIndex);
    }
    const QString p = QDir(m_resourcesRoot).filePath(
        QStringLiteral("imagelists/gms/TImagesForm_EventImages/%1.png")
            .arg(eventIconIndex, 3, 10, QLatin1Char('0')));
    QImage img(p);
    if (!img.isNull()) {
        if (m_currentSkin.compare(QStringLiteral("GMGreen"), Qt::CaseInsensitive) == 0) {
            img = shiftOrangeToGmsGreen(img);
        }
        return QIcon(QPixmap::fromImage(img));
    }
    return iconById(140 + eventIconIndex);
}

QIcon SkinManager::resourcePickerIcon() const {
    return dfmGlyph(QStringLiteral(
        "TObjectForm_ObjectForm_TPanel_Panel1_TGroupBox_GroupBox1_"
        "TSpeedButton_SpriteMenu_Glyph_Data.png"), false);
}

QIcon SkinManager::buttonIcon(int buttonImageIndex) const {
    const QString cacheKey = QStringLiteral("%1/btn/%2").arg(m_currentSkin).arg(buttonImageIndex);
    auto it = m_iconCache.constFind(cacheKey);
    if (it != m_iconCache.constEnd()) {
        return it.value();
    }

    const QString pack = m_isDark ? QStringLiteral("gms") : QStringLiteral("gm81");
    const QString p = QDir(m_resourcesRoot).filePath(
        QStringLiteral("imagelists/%1/TImagesForm_ButtonImages/%2.png")
            .arg(pack)
            .arg(buttonImageIndex, 3, 10, QLatin1Char('0')));
    QImage img(p);
    QIcon icon;
    if (!img.isNull()) {
        if (m_currentSkin.compare(QStringLiteral("GMGreen"), Qt::CaseInsensitive) == 0) {
            img = shiftOrangeToGmsGreen(img);
        }
        icon = QIcon(QPixmap::fromImage(img));
    }
    m_iconCache.insert(cacheKey, icon);
    return icon;
}

QIcon SkinManager::dfmGlyph(const QString& pngFileName, bool shiftGreen) const {
    if (m_isDark && shiftGreen) {
        if (pngFileName.endsWith(QStringLiteral("OKBtn_Glyph_Data.png"), Qt::CaseInsensitive) ||
            pngFileName.endsWith(QStringLiteral("OKButton_Glyph_Data.png"), Qt::CaseInsensitive)) {
            const QIcon crispOk = buttonIcon(25);
            if (!crispOk.isNull()) {
                return crispOk;
            }
        } else if (pngFileName.endsWith(QStringLiteral("CancelBtn_Glyph_Data.png"), Qt::CaseInsensitive) ||
                   pngFileName.endsWith(QStringLiteral("CancelButton_Glyph_Data.png"), Qt::CaseInsensitive)) {
            const QIcon crispCancel = buttonIcon(2);
            if (!crispCancel.isNull()) {
                return crispCancel;
            }
        }
    }
    const QString cacheKey = QStringLiteral("%1/dfm/%2/%3").arg(m_currentSkin, pngFileName).arg(shiftGreen ? 1 : 0);
    auto it = m_iconCache.constFind(cacheKey);
    if (it != m_iconCache.constEnd()) {
        return it.value();
    }

    const QString primary = QDir(m_resourcesRoot).filePath(
        QStringLiteral("imagelists/%1/_pictures/%2")
            .arg(m_isDark ? QStringLiteral("gms") : QStringLiteral("gm81"), pngFileName));
    const QString fallback = QDir(m_resourcesRoot).filePath(
        QStringLiteral("imagelists/%1/_pictures/%2")
            .arg(m_isDark ? QStringLiteral("gm81") : QStringLiteral("gms"), pngFileName));

    const QString path = QFile::exists(primary) ? primary : (QFile::exists(fallback) ? fallback : QString());
    QIcon icon;
    if (!path.isEmpty()) {
        QImage img(path);
        if (!img.isNull()) {
            if (shiftGreen && m_currentSkin.compare(QStringLiteral("GMGreen"), Qt::CaseInsensitive) == 0) {
                img = shiftOrangeToGmsGreen(img);
            }
            const int w = img.width();
            const int h = img.height();
            if (h > 0 && w == h * 4) {
                const int frames = 4;
                icon.addPixmap(QPixmap::fromImage(img.copy(0, 0, h, h)), QIcon::Normal, QIcon::Off);
                if (frames >= 2) {
                    icon.addPixmap(QPixmap::fromImage(img.copy(h, 0, h, h)), QIcon::Disabled, QIcon::Off);
                }
                if (frames >= 3) {
                    const QPixmap onPm = QPixmap::fromImage(img.copy(2 * h, 0, h, h));
                    icon.addPixmap(onPm, QIcon::Normal, QIcon::On);
                    icon.addPixmap(onPm, QIcon::Active, QIcon::On);
                }
            } else {
                icon = QIcon(QPixmap::fromImage(img));
            }
        }
    }
    m_iconCache.insert(cacheKey, icon);
    return icon;
}

QPixmap SkinManager::skinizeActionIcon(const QImage& rawLibImage) const {
    if (rawLibImage.isNull()) {
        return {};
    }
    if (m_currentSkin.compare(QStringLiteral("GMGreen"), Qt::CaseInsensitive) == 0) {
        return QPixmap::fromImage(shiftOrangeToGmsGreen(rawLibImage));
    }
    return QPixmap::fromImage(rawLibImage);
}

QIcon SkinManager::appIcon() const {
    const QString path = QDir(m_resourcesRoot).filePath(
        m_isDark ? QStringLiteral("icons/app_gms.ico") : QStringLiteral("icons/app_gm8.ico"));
    return QIcon(path);
}

QPixmap SkinManager::yoyoLogo() const {
    if (m_isDark) {
        // Authentic GMS 1.4 325x39 geometric YoYo Games logo (extracted from GMS TMainForm TJPEGImage)
        const QString gmsLogo = QDir(m_resourcesRoot).filePath(
            QStringLiteral("imagelists/gms/_pictures/"
                           "TMainForm_MainForm_TPanel_Panel1_TPanel_LogoPanel_TImage_LogoImage_Picture_Data.png"));
        QPixmap pm(gmsLogo);
        if (!pm.isNull()) {
            return pm;
        }
    }
    // Classic GM 8.1 YoYo Games logo
    const QString gm8Logo = QDir(m_resourcesRoot).filePath(
        QStringLiteral("imagelists/gm81/_pictures/"
                       "TMainForm_MainForm_TPanel_Panel1_TPanel_LogoPanel_TImage_LogoImage_Picture_Data.png"));
    return QPixmap(gm8Logo);
}

QCursor SkinManager::customCursor(const QString& cursorName) const {
    const QString path = QDir(m_resourcesRoot).filePath(
        QStringLiteral("cursors/gms/%1.png").arg(cursorName));
    QPixmap pm(path);
    if (pm.isNull()) {
        return QCursor(Qt::ArrowCursor);
    }
    const CursorMeta meta = m_cursorMeta.value(cursorName);
    return QCursor(pm, meta.hx, meta.hy);
}

} // namespace gmide

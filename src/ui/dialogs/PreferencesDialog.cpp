#include "ui/dialogs/PreferencesDialog.h"
#include "core/LocalizationManager.h"
#include "skin/SkinManager.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFontDialog>
#include <QFrame>
#include <QGroupBox>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>

namespace gmide {

namespace {

// Classic Win32/VCL bsLeftLine vertical bevel (1px dark + 1px light shadow)
QWidget* makeVerticalBevel(QWidget* parent, int x, int y, int h) {
    auto* bevel = new QWidget(parent);
    bevel->setGeometry(x, y, 2, h);
    const bool dark = SkinManager::instance().isDarkSkin();
    auto* leftLine = new QFrame(bevel);
    leftLine->setGeometry(0, 0, 1, h);
    leftLine->setStyleSheet(dark ? QStringLiteral("background-color: #212121;")
                                 : QStringLiteral("background-color: #808080;"));
    auto* rightLine = new QFrame(bevel);
    rightLine->setGeometry(1, 0, 1, h);
    rightLine->setStyleSheet(dark ? QStringLiteral("background-color: #7A7A7A;")
                                  : QStringLiteral("background-color: #FFFFFF;"));
    return bevel;
}

QLineEdit* makeIntEdit(QWidget* parent, int x, int y, int w, int h, int minV, int maxV) {
    auto* ed = new QLineEdit(parent);
    ed->setGeometry(x, y, w, h);
    ed->setValidator(new QIntValidator(minV, maxV, ed));
    return ed;
}

} // namespace

// ============================================================================
// Exact 1:1 GMS TPreferencesForm (611x448 client)
// ============================================================================
PreferencesDialog::PreferencesDialog(const AppSettings& settings, QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false),
      m_settings(settings),
      m_original(settings),
      m_workingPalette(SkinManager::instance().codePalette()) {
    setWindowTitle(tr("Preferences"));
    setClientFixedSize(611, 448);

    auto* body = contentWidget();
    auto& skin = SkinManager::instance();

    m_tabs = new QTabWidget(body);
    m_tabs->setGeometry(0, 0, 611, 407);
    m_tabs->setUsesScrollButtons(true);
    m_tabs->addTab(createGeneralTab(), tr("&General"));
    m_tabs->addTab(createFormsTab(), tr("&Forms"));
    m_tabs->addTab(createScriptsAndCodeTab(), tr("&Scripts and Code"));
    m_tabs->addTab(createEditorsTab(), tr("&Editors"));
    m_tabs->addTab(createWebServerTab(), tr("Web Server"));
    m_tabs->addTab(createGmsToolchainTab(), tr("GMS 1.4 Toolchain"));
    m_tabs->addTab(createGm8ToolchainTab(), tr("GM 8.x Toolchain"));

    // Exact TPreferencesForm.json OKBtn (8,415,75,25) & CancelBtn (518,415,75,25)
    auto* okBtn = new QPushButton(tr("&OK"), body);
    okBtn->setGeometry(8, 415, 75, 25);
    okBtn->setIcon(skin.dfmGlyph(QStringLiteral("TPreferencesForm_PreferencesForm_TBitBtn_OKBtn_Glyph_Data.png")));
    okBtn->setDefault(true);

    auto* cancelBtn = new QPushButton(tr("&Cancel"), body);
    cancelBtn->setGeometry(518, 415, 75, 25);
    cancelBtn->setIcon(skin.dfmGlyph(QStringLiteral("TPreferencesForm_PreferencesForm_TBitBtn_CancelBtn_Glyph_Data.png")));

    connect(okBtn, &QPushButton::clicked, this, &PreferencesDialog::onOkClicked);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    populateFromSettings();
}

void PreferencesDialog::selectTab(int index) {
    if (m_tabs && index >= 0 && index < m_tabs->count()) {
        m_tabs->setCurrentIndex(index);
    }
}

// ============================================================================
// Tab 1: General (exact TPreferencesForm.json TabSheet1 / GroupBox1)
// ============================================================================
QWidget* PreferencesDialog::createGeneralTab() {
    auto* page = new QWidget();
    auto* grp = new QGroupBox(page);
    grp->setGeometry(1, 1, 603, 378);

    makeVerticalBevel(grp, 304, 12, 354);

    // Left column checkboxes (exact DFM Y coordinates)
    m_showRecent = new QCheckBox(tr("&Show recently edited games in the file menu"), grp);
    m_showRecent->setGeometry(8, 10, 290, 17);

    m_closeCompile = new QCheckBox(tr("Close compile form after execution"), grp);
    m_closeCompile->setGeometry(8, 29, 272, 17);

    m_deleteFromDisk = new QCheckBox(tr("Delete from resource tree deletes from disk"), grp);
    m_deleteFromDisk->setGeometry(8, 49, 240, 17);

    m_neverFullscreen = new QCheckBox(tr("Do not launch game in fullscreen (overrides game setting)"), grp);
    m_neverFullscreen->setGeometry(8, 68, 292, 17);

    m_showCommands = new QCheckBox(tr("Show commands in compile window"), grp);
    m_showCommands->setGeometry(8, 88, 256, 17);

    m_verboseCommands = new QCheckBox(tr("Show commands with verbose flag"), grp);
    m_verboseCommands->setGeometry(8, 106, 233, 17);

    m_compileOnStartup = new QCheckBox(tr("Show compile form on startup"), grp);
    m_compileOnStartup->setGeometry(8, 126, 256, 17);

    m_backupOnSave = new QCheckBox(tr("Enable backup on save"), grp);
    m_backupOnSave->setGeometry(8, 147, 170, 17);

    m_backupOnCompile = new QCheckBox(tr("Enable backup on run/debug/create"), grp);
    m_backupOnCompile->setGeometry(8, 168, 290, 17);

    m_resourceScoping = new QCheckBox(tr("Toggle resource scoping on resource tree"), grp);
    m_resourceScoping->setGeometry(8, 186, 290, 17);

    // Left column directory rows (exact DFM coordinates — generous gap below checkboxes)
    (new QLabel(tr("Temp directory:"), grp))->setGeometry(9, 224, 120, 15);
    m_tempDirEdit = new QLineEdit(grp);
    m_tempDirEdit->setGeometry(7, 243, 257, 19);
    auto* tempBrowseBtn = new QPushButton(QStringLiteral("..."), grp);
    tempBrowseBtn->setGeometry(270, 243, 26, 19);
    connect(tempBrowseBtn, &QPushButton::clicked, this, [this]() {
        browseDirectory(m_tempDirEdit, tr("Select Temp Directory"));
    });

    (new QLabel(tr("Asset Cache directory:"), grp))->setGeometry(9, 266, 140, 15);
    auto* clearTempBtn = new QPushButton(tr("Clear Temp Data"), grp);
    clearTempBtn->setGeometry(197, 263, 99, 19);
    connect(clearTempBtn, &QPushButton::clicked, this, [this]() {
        onClearDirectory(m_tempDirEdit, tr("Clear Temp Data"));
    });
    m_cacheDirEdit = new QLineEdit(grp);
    m_cacheDirEdit->setGeometry(8, 283, 257, 19);
    auto* cacheBrowseBtn = new QPushButton(QStringLiteral("..."), grp);
    cacheBrowseBtn->setGeometry(270, 283, 26, 19);
    connect(cacheBrowseBtn, &QPushButton::clicked, this, [this]() {
        browseDirectory(m_cacheDirEdit, tr("Select Asset Cache Directory"));
    });

    (new QLabel(tr("Backup directory:"), grp))->setGeometry(8, 308, 120, 15);
    auto* clearCacheBtn = new QPushButton(tr("Clear Asset Cache"), grp);
    clearCacheBtn->setGeometry(197, 305, 99, 19);
    connect(clearCacheBtn, &QPushButton::clicked, this, [this]() {
        onClearDirectory(m_cacheDirEdit, tr("Clear Asset Cache"));
    });
    m_backupDirEdit = new QLineEdit(grp);
    m_backupDirEdit->setGeometry(7, 325, 257, 19);
    auto* backupBrowseBtn = new QPushButton(QStringLiteral("..."), grp);
    backupBrowseBtn->setGeometry(270, 325, 26, 19);
    connect(backupBrowseBtn, &QPushButton::clicked, this, [this]() {
        browseDirectory(m_backupDirEdit, tr("Select Backup Directory"));
    });

    (new QLabel(tr("Number of backups:"), grp))->setGeometry(8, 354, 100, 15);
    m_numBackupsEdit = makeIntEdit(grp, 110, 352, 47, 19, 0, 999);
    auto* clearBackupBtn = new QPushButton(tr("Clear Backup Data"), grp);
    clearBackupBtn->setGeometry(197, 346, 99, 19);
    connect(clearBackupBtn, &QPushButton::clicked, this, [this]() {
        onClearDirectory(m_backupDirEdit, tr("Clear Backup Data"));
    });

    // Right column checkboxes (exact DFM coordinates)
    m_showNews = new QCheckBox(tr("Show &news on startup"), grp);
    m_showNews->setGeometry(311, 10, 265, 17);

    m_newsInBrowser = new QCheckBox(tr("Show news in default &browser"), grp);
    m_newsInBrowser->setGeometry(311, 28, 265, 17);

    m_alwaysReload = new QCheckBox(tr("Always reload changed files"), grp);
    m_alwaysReload->setGeometry(311, 46, 222, 17);

    m_autoIncrementBuild = new QCheckBox(tr("Automatically increase build number"), grp);
    m_autoIncrementBuild->setGeometry(311, 65, 265, 17);

    m_addConfigVersion = new QCheckBox(tr("Add config and version to filename on create executable"), grp);
    m_addConfigVersion->setGeometry(311, 83, 288, 17);

    m_hideYoYoLogo = new QCheckBox(tr("Do not show YoYo Games logo on main form"), grp);
    m_hideYoYoLogo->setGeometry(311, 101, 265, 17);

    m_noPromptCode = new QCheckBox(tr("Do not show prompt on closing code editor"), grp);
    m_noPromptCode->setGeometry(311, 120, 265, 17);

    m_bigTreeIcons = new QCheckBox(tr("Big Resource Tree Icons (A restart will be required)"), grp);
    m_bigTreeIcons->setGeometry(311, 139, 275, 17);

    m_popOutWindows = new QCheckBox(tr("Enable Pop Out Windows (A restart will be required)"), grp);
    m_popOutWindows->setGeometry(311, 157, 275, 17);

    m_cleanTempShutdown = new QCheckBox(tr("Automatically clean Temp Data on Shutdown"), grp);
    m_cleanTempShutdown->setGeometry(311, 174, 265, 17);

    m_openPropsOnDuplicate = new QCheckBox(tr("Open Properties on Duplicate"), grp);
    m_openPropsOnDuplicate->setGeometry(311, 193, 200, 17);

    m_disableThumbnails = new QCheckBox(tr("Disable Thumbnail Icon Generation"), grp);
    m_disableThumbnails->setGeometry(311, 212, 233, 17);

    m_showFilterTree = new QCheckBox(tr("Show Filter Tree options on main form"), grp);
    m_showFilterTree->setGeometry(311, 229, 233, 17);

    // Home directory (exact DFM coordinates)
    (new QLabel(tr("Home directory:"), grp))->setGeometry(311, 246, 100, 15);
    m_homeDirEdit = new QLineEdit(grp);
    m_homeDirEdit->setGeometry(311, 262, 250, 19);
    auto* homeBrowseBtn = new QPushButton(QStringLiteral("..."), grp);
    homeBrowseBtn->setGeometry(565, 262, 26, 19);
    connect(homeBrowseBtn, &QPushButton::clicked, this, [this]() {
        browseDirectory(m_homeDirEdit, tr("Select Home Directory"));
    });

    // Skin selector (aligned with Home directory right edge) & reserved Language picker
    auto* skinLbl = new QLabel(tr("Select Skin:\n(A restart will\nbe required)"), grp);
    skinLbl->setGeometry(314, 286, 118, 42);
    skinLbl->setAlignment(Qt::AlignLeft | Qt::AlignTop);

    (new QLabel(tr("Language:"), grp))->setGeometry(314, 336, 118, 14);
    m_languageCombo = new QComboBox(grp);
    m_languageCombo->setGeometry(314, 352, 118, 21);
    for (const auto& entry : LocalizationManager::instance().availableLanguages()) {
        m_languageCombo->addItem(entry.displayName, entry.code);
    }

    m_skinList = new QListWidget(grp);
    m_skinList->setGeometry(438, 283, 153, 90);
    if (SkinManager::instance().isDarkSkin()) {
        m_skinList->setStyleSheet(QStringLiteral(
            "QListWidget { background-color: #151515; border: 1px solid #6E6E6E; }"
            "QListWidget::item:selected { background-color: #3E4652; color: #FFFFFF; }"));
    }
    for (const QString& skinName : SkinManager::instance().availableSkins()) {
        m_skinList->addItem(skinName);
    }

    return page;
}

// ============================================================================
// Tab 2: Forms (exact TPreferencesForm.json TabSheet5 / GroupBox3)
// ============================================================================
QWidget* PreferencesDialog::createFormsTab() {
    auto* page = new QWidget();
    auto* grp = new QGroupBox(page);
    grp->setGeometry(1, 1, 603, 378);

    auto* spriteGrp = new QGroupBox(tr(" Sprite Form "), grp);
    spriteGrp->setGeometry(11, 10, 574, 57);
    m_spriteOriginCheck = new QCheckBox(tr("S&how the origin in the sprite image"), spriteGrp);
    m_spriteOriginCheck->setGeometry(16, 24, 297, 17);

    auto* objGrp = new QGroupBox(tr(" Object Form "), grp);
    objGrp->setGeometry(11, 73, 574, 68);
    m_actionHintsCheck = new QCheckBox(tr("&In object properties, show hints for the actions"), objGrp);
    m_actionHintsCheck->setGeometry(16, 17, 297, 17);
    m_actionHintsCheck->setChecked(true);
    (new QLabel(tr("Default TAB to select:"), objGrp))->setGeometry(32, 41, 112, 15);
    m_defaultObjTabEdit = makeIntEdit(objGrp, 146, 39, 48, 19, 0, 12);
    m_defaultObjTabEdit->setText(QStringLiteral("0"));

    auto* roomGrp = new QGroupBox(tr(" Room Form "), grp);
    roomGrp->setGeometry(11, 147, 574, 139);
    m_removeOutsideCheck = new QCheckBox(tr("&When closing, remove instances outside the room"), roomGrp);
    m_removeOutsideCheck->setGeometry(16, 16, 280, 17);
    m_rememberRoomCheck = new QCheckBox(tr("R&emember room settings when closing the form"), roomGrp);
    m_rememberRoomCheck->setGeometry(16, 40, 280, 17);
    m_roomGridDefaultCheck = new QCheckBox(tr("Room Grid ON by default"), roomGrp);
    m_roomGridDefaultCheck->setGeometry(16, 63, 257, 17);
    m_fillRoomBgCheck = new QCheckBox(tr("Fill room with color when no background color selected. (Editor only)"), roomGrp);
    m_fillRoomBgCheck->setGeometry(16, 86, 360, 17);
    m_roomBgColorBtn = new QPushButton(roomGrp);
    m_roomBgColorBtn->setGeometry(383, 78, 73, 25);
    connect(m_roomBgColorBtn, &QPushButton::clicked, this, &PreferencesDialog::onPickRoomBgColorClicked);
    m_roomMinimapCheck = new QCheckBox(tr("Show Minimap in Room Editor"), roomGrp);
    m_roomMinimapCheck->setGeometry(16, 109, 200, 17);

    auto* genGrp = new QGroupBox(tr("General"), grp);
    genGrp->setGeometry(11, 292, 574, 80);
    m_openFormsMaxCheck = new QCheckBox(tr("Open Forms as Maximised by default."), genGrp);
    m_openFormsMaxCheck->setGeometry(16, 16, 220, 17);
    (new QLabel(tr("Resource Tree Group Open/Close Hover Delay (ms)"), genGrp))->setGeometry(15, 39, 250, 15);
    m_treeHoverDelayEdit = makeIntEdit(genGrp, 268, 37, 48, 19, 0, 5000);
    m_treeHoverDelayEdit->setText(QStringLiteral("500"));
    (new QLabel(tr("(Restart Required)"), genGrp))->setGeometry(323, 39, 100, 15);
    m_restoreTreeEmptySearchCheck = new QCheckBox(tr("Restore Resource Tree on empty search. (Restart Required)"), genGrp);
    m_restoreTreeEmptySearchCheck->setGeometry(16, 56, 340, 17);

    return page;
}

// ============================================================================
// Tab 3: Scripts and Code (exact TPreferencesForm.json TabSheet4 / GroupBox4)
// ============================================================================
QWidget* PreferencesDialog::createScriptsAndCodeTab() {
    auto* page = new QWidget();
    auto* grp = new QGroupBox(page);
    grp->setGeometry(1, 1, 603, 378);

    makeVerticalBevel(grp, 304, 12, 308);

    // Left column (exact DFM coordinates)
    m_groupUndoCheck = new QCheckBox(tr("&Group undo operations"), grp);
    m_groupUndoCheck->setGeometry(16, 8, 180, 17);
    auto* lblUndo = new QLabel(tr("&Number of undo:"), grp);
    lblUndo->setGeometry(32, 28, 110, 15);
    m_undoCountEdit = makeIntEdit(grp, 151, 26, 105, 19, 1, 9999);
    lblUndo->setBuddy(m_undoCountEdit);

    m_autoIndentCheck = new QCheckBox(tr("&Automatic indentation"), grp);
    m_autoIndentCheck->setGeometry(16, 47, 160, 17);
    auto* lblIndent = new QLabel(tr("&Indent amount:"), grp);
    lblIndent->setGeometry(32, 65, 110, 15);
    m_indentEdit = makeIntEdit(grp, 151, 63, 105, 19, 1, 16);
    lblIndent->setBuddy(m_indentEdit);

    m_smartTabsCheck = new QCheckBox(tr("Smart &tabs"), grp);
    m_smartTabsCheck->setGeometry(16, 88, 205, 17);
    m_cursorBeyondEolCheck = new QCheckBox(tr("Allow c&ursor beyond end of line"), grp);
    m_cursorBeyondEolCheck->setGeometry(16, 109, 220, 17);
    m_autoCompleteCheck = new QCheckBox(tr("Show a&uto-completion options"), grp);
    m_autoCompleteCheck->setGeometry(16, 131, 249, 17);

    auto* lblDelay = new QLabel(tr("Initial Dela&y (msec):"), grp);
    lblDelay->setGeometry(32, 154, 114, 15);
    m_initialDelayEdit = makeIntEdit(grp, 151, 152, 105, 19, 0, 5000);
    lblDelay->setBuddy(m_initialDelayEdit);

    (new QLabel(tr("Update Delay (msec):"), grp))->setGeometry(24, 178, 122, 15);
    m_updateDelayEdit = makeIntEdit(grp, 151, 175, 105, 19, 0, 5000);

    (new QLabel(tr("Syntax Check (msec):"), grp))->setGeometry(26, 203, 120, 15);
    m_syntaxDelayEdit = makeIntEdit(grp, 151, 200, 105, 19, 100, 10000);

    m_argHelpCheck = new QCheckBox(tr("Show &function argument help"), grp);
    m_argHelpCheck->setGeometry(16, 227, 249, 17);
    m_showFindCheck = new QCheckBox(tr("Show fin&d strings"), grp);
    m_showFindCheck->setGeometry(16, 250, 249, 17);
    m_lineNumbersCheck = new QCheckBox(tr("Show &line numbers"), grp);
    m_lineNumbersCheck->setGeometry(16, 272, 205, 17);
    m_snippetsF2Check = new QCheckBox(tr("Show code sni&ppets with F2"), grp);
    m_snippetsF2Check->setGeometry(16, 293, 205, 17);
    m_debugManualIpCheck = new QCheckBox(tr("Debugger manual IP entry"), grp);
    m_debugManualIpCheck->setGeometry(16, 316, 205, 17);

    (new QLabel(tr("Debugger Port"), grp))->setGeometry(32, 339, 72, 15);
    m_debugPortEdit = makeIntEdit(grp, 105, 336, 57, 19, 1024, 65535);

    (new QLabel(tr("Tooltip display time (msec):"), grp))->setGeometry(32, 358, 134, 15);
    m_tooltipTimeEdit = makeIntEdit(grp, 167, 355, 42, 19, 1, 10000);

    // Right column (exact DFM coordinates)
    m_matchingBracketsCheck = new QCheckBox(tr("Show matching &brackets"), grp);
    m_matchingBracketsCheck->setGeometry(316, 17, 205, 17);
    m_checkCodeTypingCheck = new QCheckBox(tr("Chec&k code while typing"), grp);
    m_checkCodeTypingCheck->setGeometry(316, 40, 205, 17);
    m_boldKeywordsCheck = new QCheckBox(tr("Enable BOLD on script keywords."), grp);
    m_boldKeywordsCheck->setGeometry(316, 61, 215, 17);
    m_colorCodeCheck = new QCheckBox(tr("&Use color coding"), grp);
    m_colorCodeCheck->setGeometry(316, 83, 205, 17);

    auto* colorsGrp = new QGroupBox(tr(" Colors "), grp);
    colorsGrp->setGeometry(316, 104, 242, 193);

    m_colorSlotList = new QListWidget(colorsGrp);
    m_colorSlotList->setGeometry(5, 19, 149, 160);
    m_colorSlotList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    for (int i = 0; i < ColPalette::kColorCount; ++i) {
        m_colorSlotList->addItem(ColPalette::slotName(i));
    }

    m_colorSwatchBtn = new QPushButton(colorsGrp);
    m_colorSwatchBtn->setGeometry(160, 19, 75, 25);
    auto* changeBtn = new QPushButton(tr("C&hange"), colorsGrp);
    changeBtn->setGeometry(160, 50, 75, 25);
    auto* exportBtn = new QPushButton(tr("Export"), colorsGrp);
    exportBtn->setGeometry(160, 84, 75, 25);
    auto* importBtn = new QPushButton(tr("Import"), colorsGrp);
    importBtn->setGeometry(160, 118, 75, 25);
    auto* resetBtn = new QPushButton(tr("&Reset"), colorsGrp);
    resetBtn->setGeometry(160, 152, 75, 25);

    connect(m_colorSlotList, &QListWidget::currentRowChanged, this, &PreferencesDialog::onColorSlotChanged);
    connect(m_colorSwatchBtn, &QPushButton::clicked, this, &PreferencesDialog::onChangeColorClicked);
    connect(changeBtn, &QPushButton::clicked, this, &PreferencesDialog::onChangeColorClicked);
    connect(exportBtn, &QPushButton::clicked, this, &PreferencesDialog::onExportColorsClicked);
    connect(importBtn, &QPushButton::clicked, this, &PreferencesDialog::onImportColorsClicked);
    connect(resetBtn, &QPushButton::clicked, this, &PreferencesDialog::onResetColorsClicked);

    auto* fontBtn = new QPushButton(tr("&Font"), grp);
    fontBtn->setGeometry(316, 305, 75, 25);
    connect(fontBtn, &QPushButton::clicked, this, &PreferencesDialog::onPickCodeFontClicked);

    (new QLabel(tr("Compiler Max Parallel jobs"), grp))->setGeometry(312, 339, 145, 15);
    m_maxParallelJobsEdit = makeIntEdit(grp, 476, 336, 75, 19, 1, 64);

    return page;
}

// ============================================================================
// Tab 4: Editors (exact TPreferencesForm.json TabSheet3 / GroupBox2)
// ============================================================================
QWidget* PreferencesDialog::createEditorsTab() {
    auto* page = new QWidget();
    auto* grp = new QGroupBox(page);
    grp->setGeometry(1, 1, 603, 378);

    auto wireBrowse = [&](QPushButton* btn, QLineEdit* edit, const QString& title) {
        connect(btn, &QPushButton::clicked, this, [this, edit, title]() {
            browseExecutable(edit, title);
        });
    };

    auto* codeGrp = new QGroupBox(tr(" Code Editor "), grp);
    codeGrp->setGeometry(13, 20, 276, 58);
    m_codeEditorEdit = new QLineEdit(codeGrp);
    m_codeEditorEdit->setGeometry(11, 25, 230, 19);
    auto* codeBtn = new QPushButton(QStringLiteral("..."), codeGrp);
    codeBtn->setGeometry(243, 24, 25, 21);
    wireBrowse(codeBtn, m_codeEditorEdit, tr("Select External Code Editor"));

    auto* imgGrp = new QGroupBox(tr(" Image Editor "), grp);
    imgGrp->setGeometry(13, 89, 276, 82);
    m_extImgDefaultCheck = new QCheckBox(tr("Use external image editor as default"), imgGrp);
    m_extImgDefaultCheck->setGeometry(11, 23, 230, 17);
    m_imageEditorEdit = new QLineEdit(imgGrp);
    m_imageEditorEdit->setGeometry(11, 48, 230, 19);
    auto* imgBtn = new QPushButton(QStringLiteral("..."), imgGrp);
    imgBtn->setGeometry(243, 47, 25, 21);
    wireBrowse(imgBtn, m_imageEditorEdit, tr("Select External Image Editor"));

    auto* swfGrp = new QGroupBox(tr("SWF Viewer"), grp);
    swfGrp->setGeometry(13, 185, 276, 58);
    m_swfViewerEdit = new QLineEdit(swfGrp);
    m_swfViewerEdit->setGeometry(11, 25, 230, 19);
    auto* swfBtn = new QPushButton(QStringLiteral("..."), swfGrp);
    swfBtn->setGeometry(243, 24, 25, 21);
    wireBrowse(swfBtn, m_swfViewerEdit, tr("Select SWF Viewer"));

    auto* spineGrp = new QGroupBox(tr("Spine Editor"), grp);
    spineGrp->setGeometry(13, 257, 276, 58);
    m_spineEditorEdit = new QLineEdit(spineGrp);
    m_spineEditorEdit->setGeometry(11, 25, 230, 19);
    auto* spineBtn = new QPushButton(QStringLiteral("..."), spineGrp);
    spineBtn->setGeometry(243, 24, 25, 21);
    wireBrowse(spineBtn, m_spineEditorEdit, tr("Select Spine Editor"));

    auto* sndGrp = new QGroupBox(tr(" Sound Editors "), grp);
    sndGrp->setGeometry(311, 20, 274, 209);
    (new QLabel(tr("External sound editor for WAV files:"), sndGrp))->setGeometry(8, 24, 210, 15);
    m_wavEditorEdit = new QLineEdit(sndGrp);
    m_wavEditorEdit->setGeometry(10, 43, 230, 19);
    auto* wavBtn = new QPushButton(QStringLiteral("..."), sndGrp);
    wavBtn->setGeometry(242, 42, 25, 21);
    wireBrowse(wavBtn, m_wavEditorEdit, tr("Select WAV Editor"));

    (new QLabel(tr("External sound editor for MP3 and OGG files:"), sndGrp))->setGeometry(8, 84, 235, 15);
    m_mp3EditorEdit = new QLineEdit(sndGrp);
    m_mp3EditorEdit->setGeometry(10, 102, 230, 19);
    auto* mp3Btn = new QPushButton(QStringLiteral("..."), sndGrp);
    mp3Btn->setGeometry(242, 101, 25, 21);
    wireBrowse(mp3Btn, m_mp3EditorEdit, tr("Select MP3/OGG Editor"));

    (new QLabel(tr("External sound player:"), sndGrp))->setGeometry(10, 143, 160, 15);
    m_soundPlayerEdit = new QLineEdit(sndGrp);
    m_soundPlayerEdit->setGeometry(10, 162, 230, 19);
    auto* sndPlayBtn = new QPushButton(QStringLiteral("..."), sndGrp);
    sndPlayBtn->setGeometry(242, 161, 25, 21);
    wireBrowse(sndPlayBtn, m_soundPlayerEdit, tr("Select External Sound Player"));

    return page;
}

// ============================================================================
// Tab 5: Web Server (exact TPreferencesForm.json TabSheet2 / GroupBox9)
// ============================================================================
QWidget* PreferencesDialog::createWebServerTab() {
    auto* page = new QWidget();
    auto* grp = new QGroupBox(page);
    grp->setGeometry(1, 1, 603, 378);

    (new QLabel(tr("Web Root Directory"), grp))->setGeometry(54, 25, 96, 15);
    m_webRootEdit = new QLineEdit(grp);
    m_webRootEdit->setGeometry(154, 23, 392, 19);
    auto* webRootBtn = new QPushButton(QStringLiteral("..."), grp);
    webRootBtn->setGeometry(552, 22, 25, 21);
    connect(webRootBtn, &QPushButton::clicked, this, [this]() {
        browseDirectory(m_webRootEdit, tr("Select Web Root Directory"));
    });

    (new QLabel(tr("Web Browser Location"), grp))->setGeometry(40, 49, 110, 15);
    m_webBrowserEdit = new QLineEdit(grp);
    m_webBrowserEdit->setGeometry(154, 48, 392, 19);
    auto* webBrowserBtn = new QPushButton(QStringLiteral("..."), grp);
    webBrowserBtn->setGeometry(552, 47, 25, 21);
    connect(webBrowserBtn, &QPushButton::clicked, this, [this]() {
        browseExecutable(m_webBrowserEdit, tr("Select Web Browser"));
    });

    (new QLabel(tr("Web Server Port"), grp))->setGeometry(69, 79, 82, 15);
    m_webPortFromEdit = makeIntEdit(grp, 154, 77, 57, 19, 1024, 65535);
    (new QLabel(tr("To"), grp))->setGeometry(226, 80, 20, 15);
    m_webPortToEdit = makeIntEdit(grp, 257, 77, 57, 19, 1024, 65535);

    m_webAllowedIpsEdit = new QPlainTextEdit(grp);
    m_webAllowedIpsEdit->setGeometry(337, 77, 234, 68);
    (new QLabel(tr("IP allowed list (CIDR format)"), grp))->setGeometry(337, 151, 160, 15);

    return page;
}

// ============================================================================
// Tab 6: GMS 1.4 Toolchain
// ============================================================================
QWidget* PreferencesDialog::createGmsToolchainTab() {
    auto* page = new QWidget();
    auto* outer = new QGroupBox(page);
    outer->setGeometry(1, 1, 603, 378);

    auto* grp = new QGroupBox(tr(" GameMaker: Studio 1.4 Compiler && Runner "), outer);
    grp->setGeometry(13, 14, 575, 196);

    m_useBuiltInGmsCompiler = new QCheckBox(tr("Use built-in C++ compiler (gm-compiler)"), grp);
    m_useBuiltInGmsCompiler->setGeometry(14, 24, 340, 17);

    auto addExeRow = [&](int y, const QString& lbl, QLineEdit*& edit, const QString& title) -> QPushButton* {
        (new QLabel(lbl, grp))->setGeometry(14, y + 2, 180, 15);
        edit = new QLineEdit(grp);
        edit->setGeometry(198, y, 332, 19);
        auto* btn = new QPushButton(QStringLiteral("..."), grp);
        btn->setGeometry(535, y - 1, 25, 21);
        connect(btn, &QPushButton::clicked, this, [this, edit, title]() {
            browseExecutable(edit, title);
        });
        return btn;
    };

    m_gmsCompilerBrowseBtn = addExeRow(54, tr("External Compiler (GMAssetCompiler):"), m_gmsCompilerEdit, tr("Select GMAssetCompiler Executable"));
    addExeRow(86, tr("Windows Runner (Runner.exe):"), m_gmsRunnerEdit, tr("Select GMS Runner Executable"));
    addExeRow(118, tr("Debugger (GMDebug):"), m_gmsDebuggerEdit, tr("Select GMS Debugger Executable"));

    (new QLabel(tr("Extra Compiler Arguments:"), grp))->setGeometry(14, 152, 180, 15);
    m_gmsExtraArgsEdit = new QLineEdit(grp);
    m_gmsExtraArgsEdit->setGeometry(198, 150, 362, 19);
    m_gmsExtraArgsEdit->setPlaceholderText(tr("Optional extra compiler arguments"));

    connect(m_useBuiltInGmsCompiler, &QCheckBox::toggled, this, [this](bool builtIn) {
        if (m_gmsCompilerEdit) m_gmsCompilerEdit->setEnabled(!builtIn);
        if (m_gmsCompilerBrowseBtn) m_gmsCompilerBrowseBtn->setEnabled(!builtIn);
    });

    return page;
}

// ============================================================================
// Tab 7: GM 8.x Toolchain
// ============================================================================
QWidget* PreferencesDialog::createGm8ToolchainTab() {
    auto* page = new QWidget();
    auto* outer = new QGroupBox(page);
    outer->setGeometry(1, 1, 603, 378);

    auto* grp = new QGroupBox(tr(" GameMaker 8.0 / 8.1 / 8.2 Compiler && Runner "), outer);
    grp->setGeometry(13, 14, 575, 226);

    m_useBuiltInGm8Compiler = new QCheckBox(tr("Use built-in C++ compiler (gm-compiler)"), grp);
    m_useBuiltInGm8Compiler->setGeometry(14, 24, 340, 17);

    auto addExeRow = [&](int y, const QString& lbl, QLineEdit*& edit, const QString& title, bool allowAll = false) -> QPushButton* {
        (new QLabel(lbl, grp))->setGeometry(14, y + 2, 180, 15);
        edit = new QLineEdit(grp);
        edit->setGeometry(198, y, 332, 19);
        auto* btn = new QPushButton(QStringLiteral("..."), grp);
        btn->setGeometry(535, y - 1, 25, 21);
        connect(btn, &QPushButton::clicked, this, [this, edit, title, allowAll]() {
            if (allowAll) {
                const QString path = QFileDialog::getOpenFileName(
                    this, title, edit->text(),
                    tr("Runner Data / Executables (rundata *.exe);;All Files (*.*)"));
                if (!path.isEmpty()) {
                    edit->setText(QDir::toNativeSeparators(path));
                }
            } else {
                browseExecutable(edit, title);
            }
        });
        return btn;
    };

    m_gm8CompilerBrowseBtn = addExeRow(54, tr("External GM 8.0 / 8.1 IDE:"), m_gm8CompilerEdit, tr("Select GM 8.x Compiler Executable"));
    addExeRow(86, tr("GM 8.x Runner / rundata:"), m_gm8RunnerEdit, tr("Select GM 8.x rundata or Runner"), true);
    m_gm82CompilerBrowseBtn = addExeRow(118, tr("External GM 8.2 Compiler:"), m_gm82CompilerEdit, tr("Select GM 8.2 Compiler Executable"));

    (new QLabel(tr("Extra Compiler Arguments:"), grp))->setGeometry(14, 152, 180, 15);
    m_gm8ExtraArgsEdit = new QLineEdit(grp);
    m_gm8ExtraArgsEdit->setGeometry(198, 150, 362, 19);
    m_gm8ExtraArgsEdit->setPlaceholderText(tr("Optional extra compiler arguments"));

    (new QLabel(tr("Legacy .gmk (v800) Text Encoding:"), grp))->setGeometry(14, 186, 180, 15);
    m_gmkEncodingCombo = new QComboBox(grp);
    m_gmkEncodingCombo->setGeometry(198, 183, 175, 21);
    m_gmkEncodingCombo->addItems({
        QStringLiteral("System"),
        QStringLiteral("UTF-8"),
        QStringLiteral("Windows-1252"),
        QStringLiteral("GBK"),
        QStringLiteral("Shift-JIS"),
        QStringLiteral("EUC-KR"),
        QStringLiteral("Windows-1251"),
    });

    connect(m_useBuiltInGm8Compiler, &QCheckBox::toggled, this, [this](bool builtIn) {
        if (m_gm8CompilerEdit) m_gm8CompilerEdit->setEnabled(!builtIn);
        if (m_gm8CompilerBrowseBtn) m_gm8CompilerBrowseBtn->setEnabled(!builtIn);
        if (m_gm82CompilerEdit) m_gm82CompilerEdit->setEnabled(!builtIn);
        if (m_gm82CompilerBrowseBtn) m_gm82CompilerBrowseBtn->setEnabled(!builtIn);
    });

    return page;
}

void PreferencesDialog::populateFromSettings() {
    m_showRecent->setChecked(m_settings.showRecentGames);
    m_closeCompile->setChecked(m_settings.closeCompileAfterExec);
    m_deleteFromDisk->setChecked(m_settings.deleteFromDisk);
    m_neverFullscreen->setChecked(m_settings.neverLaunchFullscreen);
    m_showCommands->setChecked(m_settings.showCommandsInCompile);
    m_verboseCommands->setChecked(m_settings.verboseCompileCommands);
    m_compileOnStartup->setChecked(m_settings.showCompileFormOnStartup);
    m_backupOnSave->setChecked(m_settings.enableBackupOnSave);
    m_backupOnCompile->setChecked(m_settings.enableBackupOnCompile);
    m_resourceScoping->setChecked(m_settings.toggleResourceScoping);

    m_showNews->setChecked(m_settings.showNewsOnStartup);
    m_newsInBrowser->setChecked(m_settings.showNewsInBrowser);
    m_alwaysReload->setChecked(m_settings.alwaysReloadChangedFiles);
    m_autoIncrementBuild->setChecked(m_settings.autoIncrementBuildNumber);
    m_addConfigVersion->setChecked(m_settings.addConfigVersionToExe);
    m_hideYoYoLogo->setChecked(m_settings.hideYoYoLogo);
    m_noPromptCode->setChecked(m_settings.noPromptClosingCodeEditor);
    m_bigTreeIcons->setChecked(m_settings.bigResourceTreeIcons);
    m_popOutWindows->setChecked(m_settings.enablePopOutWindows);
    m_cleanTempShutdown->setChecked(m_settings.cleanTempOnShutdown);
    m_openPropsOnDuplicate->setChecked(m_settings.openPropertiesOnDuplicate);
    m_disableThumbnails->setChecked(m_settings.disableThumbnailGeneration);
    m_showFilterTree->setChecked(m_settings.showFilterTreeOptions);

    m_tempDirEdit->setText(m_settings.tempDirectory);
    m_cacheDirEdit->setText(m_settings.assetCacheDirectory);
    m_backupDirEdit->setText(m_settings.backupDirectory);
    m_homeDirEdit->setText(m_settings.homeDirectory);
    m_numBackupsEdit->setText(QString::number(m_settings.numberOfBackups));

    for (int i = 0; i < m_skinList->count(); ++i) {
        if (m_skinList->item(i)->text().compare(m_settings.skinName, Qt::CaseInsensitive) == 0) {
            m_skinList->setCurrentRow(i);
            break;
        }
    }
    const int langIdx = m_languageCombo->findData(m_settings.languageCode);
    m_languageCombo->setCurrentIndex(langIdx >= 0 ? langIdx : 0);

    m_spriteOriginCheck->setChecked(m_settings.showSpriteOrigin);
    m_removeOutsideCheck->setChecked(m_settings.removeOutsideInstances);
    m_rememberRoomCheck->setChecked(m_settings.rememberRoomSettings);
    m_roomGridDefaultCheck->setChecked(m_settings.roomGridOnByDefault);
    m_fillRoomBgCheck->setChecked(m_settings.fillRoomWithBackground);
    m_roomMinimapCheck->setChecked(m_settings.showRoomMinimap);
    updateColorSwatch(m_roomBgColorBtn, m_settings.roomBackgroundColor);

    m_groupUndoCheck->setChecked(m_settings.groupUndo);
    m_undoCountEdit->setText(QString::number(m_settings.undoCount));
    m_autoIndentCheck->setChecked(m_settings.autoIndent);
    m_indentEdit->setText(QString::number(m_settings.indentAmount));
    m_smartTabsCheck->setChecked(m_settings.smartTabs);
    m_cursorBeyondEolCheck->setChecked(m_settings.cursorBeyondEol);
    m_autoCompleteCheck->setChecked(m_settings.showAutoCompletion);
    m_initialDelayEdit->setText(QString::number(m_settings.autoCompleteInitialDelayMs));
    m_updateDelayEdit->setText(QString::number(m_settings.autoCompleteUpdateDelayMs));
    m_syntaxDelayEdit->setText(QString::number(m_settings.syntaxCheckDelayMs));
    m_argHelpCheck->setChecked(m_settings.showFunctionArgHelp);
    m_showFindCheck->setChecked(m_settings.showFindStrings);
    m_lineNumbersCheck->setChecked(m_settings.showLineNumbers);
    m_snippetsF2Check->setChecked(m_settings.showSnippetsWithF2);
    m_debugManualIpCheck->setChecked(m_settings.debuggerManualIp);
    m_debugPortEdit->setText(QString::number(m_settings.debuggerPort));
    m_tooltipTimeEdit->setText(QString::number(m_settings.tooltipDisplayTimeMs));
    m_matchingBracketsCheck->setChecked(m_settings.showMatchingBrackets);
    m_checkCodeTypingCheck->setChecked(m_settings.checkCodeWhileTyping);
    m_boldKeywordsCheck->setChecked(m_settings.boldKeywords);
    m_colorCodeCheck->setChecked(m_settings.useColorCoding);
    m_maxParallelJobsEdit->setText(QString::number(m_settings.maxParallelJobs));
    m_colorSlotList->setCurrentRow(0);

    m_codeEditorEdit->setText(m_settings.externalCodeEditor);
    m_extImgDefaultCheck->setChecked(m_settings.externalImageEditorDefault);
    m_imageEditorEdit->setText(m_settings.externalImageEditor);
    m_wavEditorEdit->setText(m_settings.externalWavEditor);
    m_mp3EditorEdit->setText(m_settings.externalMp3OggEditor);
    m_soundPlayerEdit->setText(m_settings.externalSoundPlayer);
    m_swfViewerEdit->setText(m_settings.externalSwfViewer);
    m_spineEditorEdit->setText(m_settings.externalSpineEditor);

    m_webRootEdit->setText(m_settings.webRootDirectory);
    m_webBrowserEdit->setText(m_settings.webBrowserLocation);
    m_webPortFromEdit->setText(QString::number(m_settings.webServerPortFrom));
    m_webPortToEdit->setText(QString::number(m_settings.webServerPortTo));
    m_webAllowedIpsEdit->setPlainText(m_settings.webAllowedIps);

    m_useBuiltInGmsCompiler->setChecked(m_settings.useBuiltInGmsCompiler);
    m_gmsCompilerEdit->setEnabled(!m_settings.useBuiltInGmsCompiler);
    if (m_gmsCompilerBrowseBtn) m_gmsCompilerBrowseBtn->setEnabled(!m_settings.useBuiltInGmsCompiler);
    m_gmsCompilerEdit->setText(m_settings.gmsAssetCompilerPath);
    m_gmsRunnerEdit->setText(m_settings.gmsRunnerPath);
    m_gmsDebuggerEdit->setText(m_settings.gmsDebuggerPath);
    m_gmsExtraArgsEdit->setText(m_settings.gmsExtraCompilerArgs);

    m_useBuiltInGm8Compiler->setChecked(m_settings.useBuiltInGm8Compiler);
    m_gm8CompilerEdit->setEnabled(!m_settings.useBuiltInGm8Compiler);
    if (m_gm8CompilerBrowseBtn) m_gm8CompilerBrowseBtn->setEnabled(!m_settings.useBuiltInGm8Compiler);
    m_gm82CompilerEdit->setEnabled(!m_settings.useBuiltInGm8Compiler);
    if (m_gm82CompilerBrowseBtn) m_gm82CompilerBrowseBtn->setEnabled(!m_settings.useBuiltInGm8Compiler);
    m_gm8CompilerEdit->setText(m_settings.gm8CompilerPath);
    m_gm8RunnerEdit->setText(m_settings.gm8RunnerPath);
    m_gm82CompilerEdit->setText(m_settings.gm82CompilerPath);
    m_gm8ExtraArgsEdit->setText(m_settings.gm8ExtraCompilerArgs);
    const int encIdx = m_gmkEncodingCombo->findText(m_settings.gmkLegacyEncoding);
    m_gmkEncodingCombo->setCurrentIndex(encIdx >= 0 ? encIdx : 0);
}

void PreferencesDialog::collectIntoSettings() {
    auto readInt = [](QLineEdit* ed, int fallback, int minV, int maxV) {
        bool ok = false;
        const int v = ed->text().toInt(&ok);
        return ok ? qBound(minV, v, maxV) : fallback;
    };

    m_settings.showRecentGames = m_showRecent->isChecked();
    m_settings.closeCompileAfterExec = m_closeCompile->isChecked();
    m_settings.deleteFromDisk = m_deleteFromDisk->isChecked();
    m_settings.neverLaunchFullscreen = m_neverFullscreen->isChecked();
    m_settings.showCommandsInCompile = m_showCommands->isChecked();
    m_settings.verboseCompileCommands = m_verboseCommands->isChecked();
    m_settings.showCompileFormOnStartup = m_compileOnStartup->isChecked();
    m_settings.enableBackupOnSave = m_backupOnSave->isChecked();
    m_settings.enableBackupOnCompile = m_backupOnCompile->isChecked();
    m_settings.toggleResourceScoping = m_resourceScoping->isChecked();

    m_settings.showNewsOnStartup = m_showNews->isChecked();
    m_settings.showNewsInBrowser = m_newsInBrowser->isChecked();
    m_settings.alwaysReloadChangedFiles = m_alwaysReload->isChecked();
    m_settings.autoIncrementBuildNumber = m_autoIncrementBuild->isChecked();
    m_settings.addConfigVersionToExe = m_addConfigVersion->isChecked();
    m_settings.hideYoYoLogo = m_hideYoYoLogo->isChecked();
    m_settings.noPromptClosingCodeEditor = m_noPromptCode->isChecked();
    m_settings.bigResourceTreeIcons = m_bigTreeIcons->isChecked();
    m_settings.enablePopOutWindows = m_popOutWindows->isChecked();
    m_settings.cleanTempOnShutdown = m_cleanTempShutdown->isChecked();
    m_settings.openPropertiesOnDuplicate = m_openPropsOnDuplicate->isChecked();
    m_settings.disableThumbnailGeneration = m_disableThumbnails->isChecked();
    m_settings.showFilterTreeOptions = m_showFilterTree->isChecked();

    m_settings.tempDirectory = m_tempDirEdit->text().trimmed();
    m_settings.assetCacheDirectory = m_cacheDirEdit->text().trimmed();
    m_settings.backupDirectory = m_backupDirEdit->text().trimmed();
    m_settings.homeDirectory = m_homeDirEdit->text().trimmed();
    m_settings.numberOfBackups = readInt(m_numBackupsEdit, m_settings.numberOfBackups, 0, 999);

    if (auto* item = m_skinList->currentItem()) {
        m_settings.skinName = item->text();
    }
    m_settings.languageCode = m_languageCombo->currentData().toString();

    m_settings.showSpriteOrigin = m_spriteOriginCheck->isChecked();
    m_settings.removeOutsideInstances = m_removeOutsideCheck->isChecked();
    m_settings.rememberRoomSettings = m_rememberRoomCheck->isChecked();
    m_settings.roomGridOnByDefault = m_roomGridDefaultCheck->isChecked();
    m_settings.fillRoomWithBackground = m_fillRoomBgCheck->isChecked();
    m_settings.showRoomMinimap = m_roomMinimapCheck->isChecked();

    m_settings.groupUndo = m_groupUndoCheck->isChecked();
    m_settings.undoCount = readInt(m_undoCountEdit, m_settings.undoCount, 1, 9999);
    m_settings.autoIndent = m_autoIndentCheck->isChecked();
    m_settings.indentAmount = readInt(m_indentEdit, m_settings.indentAmount, 1, 16);
    m_settings.smartTabs = m_smartTabsCheck->isChecked();
    m_settings.cursorBeyondEol = m_cursorBeyondEolCheck->isChecked();
    m_settings.showAutoCompletion = m_autoCompleteCheck->isChecked();
    m_settings.autoCompleteInitialDelayMs = readInt(m_initialDelayEdit, m_settings.autoCompleteInitialDelayMs, 0, 5000);
    m_settings.autoCompleteUpdateDelayMs = readInt(m_updateDelayEdit, m_settings.autoCompleteUpdateDelayMs, 0, 5000);
    m_settings.syntaxCheckDelayMs = readInt(m_syntaxDelayEdit, m_settings.syntaxCheckDelayMs, 100, 10000);
    m_settings.showFunctionArgHelp = m_argHelpCheck->isChecked();
    m_settings.showFindStrings = m_showFindCheck->isChecked();
    m_settings.showLineNumbers = m_lineNumbersCheck->isChecked();
    m_settings.showSnippetsWithF2 = m_snippetsF2Check->isChecked();
    m_settings.debuggerManualIp = m_debugManualIpCheck->isChecked();
    m_settings.debuggerPort = readInt(m_debugPortEdit, m_settings.debuggerPort, 1024, 65535);
    m_settings.tooltipDisplayTimeMs = readInt(m_tooltipTimeEdit, m_settings.tooltipDisplayTimeMs, 1, 10000);
    m_settings.showMatchingBrackets = m_matchingBracketsCheck->isChecked();
    m_settings.checkCodeWhileTyping = m_checkCodeTypingCheck->isChecked();
    m_settings.boldKeywords = m_boldKeywordsCheck->isChecked();
    m_settings.useColorCoding = m_colorCodeCheck->isChecked();
    m_settings.maxParallelJobs = readInt(m_maxParallelJobsEdit, m_settings.maxParallelJobs, 1, 64);

    m_settings.externalCodeEditor = m_codeEditorEdit->text().trimmed();
    m_settings.externalImageEditorDefault = m_extImgDefaultCheck->isChecked();
    m_settings.externalImageEditor = m_imageEditorEdit->text().trimmed();
    m_settings.externalWavEditor = m_wavEditorEdit->text().trimmed();
    m_settings.externalMp3OggEditor = m_mp3EditorEdit->text().trimmed();
    m_settings.externalSoundPlayer = m_soundPlayerEdit->text().trimmed();
    m_settings.externalSwfViewer = m_swfViewerEdit->text().trimmed();
    m_settings.externalSpineEditor = m_spineEditorEdit->text().trimmed();

    m_settings.webRootDirectory = m_webRootEdit->text().trimmed();
    m_settings.webBrowserLocation = m_webBrowserEdit->text().trimmed();
    m_settings.webServerPortFrom = readInt(m_webPortFromEdit, m_settings.webServerPortFrom, 1024, 65535);
    m_settings.webServerPortTo = readInt(m_webPortToEdit, m_settings.webServerPortTo, 1024, 65535);
    m_settings.webAllowedIps = m_webAllowedIpsEdit->toPlainText();

    m_settings.useBuiltInGmsCompiler = m_useBuiltInGmsCompiler->isChecked();
    m_settings.gmsAssetCompilerPath = m_gmsCompilerEdit->text().trimmed();
    m_settings.gmsRunnerPath = m_gmsRunnerEdit->text().trimmed();
    m_settings.gmsDebuggerPath = m_gmsDebuggerEdit->text().trimmed();
    m_settings.gmsExtraCompilerArgs = m_gmsExtraArgsEdit->text().trimmed();

    m_settings.useBuiltInGm8Compiler = m_useBuiltInGm8Compiler->isChecked();
    m_settings.gm8CompilerPath = m_gm8CompilerEdit->text().trimmed();
    m_settings.gm8RunnerPath = m_gm8RunnerEdit->text().trimmed();
    m_settings.gm82CompilerPath = m_gm82CompilerEdit->text().trimmed();
    m_settings.gm8ExtraCompilerArgs = m_gm8ExtraArgsEdit->text().trimmed();
    m_settings.gmkLegacyEncoding = m_gmkEncodingCombo->currentText();

    m_restartRecommended =
        (m_settings.enablePopOutWindows != m_original.enablePopOutWindows) ||
        (m_settings.languageCode != m_original.languageCode);
}

AppSettings PreferencesDialog::resultSettings() const {
    return m_settings;
}

void PreferencesDialog::onOkClicked() {
    collectIntoSettings();
    accept();
}

void PreferencesDialog::onColorSlotChanged(int row) {
    if (row >= 0 && row < ColPalette::kColorCount) {
        updateColorSwatch(m_colorSwatchBtn, m_workingPalette.colors[row]);
    }
}

void PreferencesDialog::onChangeColorClicked() {
    const int row = m_colorSlotList->currentRow();
    if (row < 0 || row >= ColPalette::kColorCount) {
        return;
    }
    const QColor chosen = QColorDialog::getColor(m_workingPalette.colors[row], this, tr("Select Color"));
    if (chosen.isValid()) {
        m_workingPalette.colors[row] = chosen;
        updateColorSwatch(m_colorSwatchBtn, chosen);
    }
}

void PreferencesDialog::onExportColorsClicked() {
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Export Color Scheme"), QString(), tr("GameMaker Color Schemes (*.col)"));
    if (!path.isEmpty()) {
        m_workingPalette.saveToFile(path);
    }
}

void PreferencesDialog::onImportColorsClicked() {
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Import Color Scheme"), QString(), tr("GameMaker Color Schemes (*.col)"));
    if (!path.isEmpty() && m_workingPalette.loadFromFile(path)) {
        onColorSlotChanged(m_colorSlotList->currentRow());
    }
}

void PreferencesDialog::onResetColorsClicked() {
    m_workingPalette = SkinManager::instance().codePalette();
    onColorSlotChanged(m_colorSlotList->currentRow());
}

void PreferencesDialog::onPickCodeFontClicked() {
    bool ok = false;
    const QFont current(m_settings.codeFontFamily, m_settings.codeFontSize);
    const QFont chosen = QFontDialog::getFont(&ok, current, this, tr("Select Code Editor Font"));
    if (ok) {
        m_settings.codeFontFamily = chosen.family();
        m_settings.codeFontSize = chosen.pointSize();
    }
}

void PreferencesDialog::onPickRoomBgColorClicked() {
    const QColor chosen = QColorDialog::getColor(
        m_settings.roomBackgroundColor, this, tr("Select Room Editor Background Color"));
    if (chosen.isValid()) {
        m_settings.roomBackgroundColor = chosen;
        updateColorSwatch(m_roomBgColorBtn, chosen);
    }
}

void PreferencesDialog::onClearDirectory(QLineEdit* edit, const QString& label) {
    if (!edit || edit->text().trimmed().isEmpty()) {
        return;
    }
    const auto ans = VclMessageBox::question(
        this, label,
        tr("Clear all temporary files inside:\n%1").arg(edit->text()),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (ans == QMessageBox::Yes) {
        QDir dir(edit->text());
        if (dir.exists()) {
            const auto entries = dir.entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries);
            for (const auto& info : entries) {
                if (info.isDir()) {
                    QDir(info.absoluteFilePath()).removeRecursively();
                } else {
                    QFile::remove(info.absoluteFilePath());
                }
            }
        }
    }
}

void PreferencesDialog::browseDirectory(QLineEdit* target, const QString& title) {
    const QString dir = QFileDialog::getExistingDirectory(this, title, target->text());
    if (!dir.isEmpty()) {
        target->setText(QDir::toNativeSeparators(dir));
    }
}

void PreferencesDialog::browseExecutable(QLineEdit* target, const QString& title) {
    const QString path = QFileDialog::getOpenFileName(
        this, title, target->text(),
#ifdef Q_OS_WIN
        tr("Executables (*.exe *.bat *.cmd);;All Files (*.*)")
#else
        tr("All Files (*)")
#endif
    );
    if (!path.isEmpty()) {
        target->setText(QDir::toNativeSeparators(path));
    }
}

void PreferencesDialog::updateColorSwatch(QPushButton* swatch, const QColor& color) {
    if (!swatch) {
        return;
    }
    swatch->setStyleSheet(QStringLiteral("background-color: %1; border: 1px solid #808080;")
                              .arg(color.name()));
}

} // namespace gmide

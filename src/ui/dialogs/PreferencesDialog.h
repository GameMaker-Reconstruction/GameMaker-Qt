#pragma once

#include "core/AppSettings.h"
#include "skin/ColPalette.h"
#include "skin/VclWindowFrame.h"

class QCheckBox;
class QComboBox;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;

namespace gmide {

// Exact 1:1 recreation of GMS TPreferencesForm (611x448 client) with General,
// Forms, Scripts and Code, Editors, Web Server, and separate GM 8.x / GMS 1.4
// External Toolchain tabs.
class PreferencesDialog : public VclDialog {
    Q_OBJECT
public:
    explicit PreferencesDialog(const AppSettings& settings, QWidget* parent = nullptr);

    AppSettings resultSettings() const;
    const ColPalette& resultPalette() const { return m_workingPalette; }
    bool restartRecommended() const { return m_restartRecommended; }
    void selectTab(int index);

private slots:
    void onOkClicked();
    void onColorSlotChanged(int row);
    void onChangeColorClicked();
    void onExportColorsClicked();
    void onImportColorsClicked();
    void onResetColorsClicked();
    void onPickCodeFontClicked();
    void onPickRoomBgColorClicked();
    void onClearDirectory(QLineEdit* edit, const QString& label);

private:
    QWidget* createGeneralTab();
    QWidget* createFormsTab();
    QWidget* createScriptsAndCodeTab();
    QWidget* createEditorsTab();
    QWidget* createWebServerTab();
    QWidget* createGmsToolchainTab();
    QWidget* createGm8ToolchainTab();

    void populateFromSettings();
    void collectIntoSettings();
    void browseDirectory(QLineEdit* target, const QString& title);
    void browseExecutable(QLineEdit* target, const QString& title);
    void updateColorSwatch(QPushButton* swatch, const QColor& color);

    AppSettings m_settings;
    AppSettings m_original;
    ColPalette m_workingPalette;
    bool m_restartRecommended = false;

    QTabWidget* m_tabs = nullptr;

    // General tab widgets
    QCheckBox* m_showRecent = nullptr;
    QCheckBox* m_closeCompile = nullptr;
    QCheckBox* m_deleteFromDisk = nullptr;
    QCheckBox* m_neverFullscreen = nullptr;
    QCheckBox* m_showCommands = nullptr;
    QCheckBox* m_verboseCommands = nullptr;
    QCheckBox* m_compileOnStartup = nullptr;
    QCheckBox* m_backupOnSave = nullptr;
    QCheckBox* m_backupOnCompile = nullptr;
    QCheckBox* m_resourceScoping = nullptr;

    QCheckBox* m_showNews = nullptr;
    QCheckBox* m_newsInBrowser = nullptr;
    QCheckBox* m_alwaysReload = nullptr;
    QCheckBox* m_autoIncrementBuild = nullptr;
    QCheckBox* m_addConfigVersion = nullptr;
    QCheckBox* m_hideYoYoLogo = nullptr;
    QCheckBox* m_noPromptCode = nullptr;
    QCheckBox* m_bigTreeIcons = nullptr;
    QCheckBox* m_popOutWindows = nullptr;
    QCheckBox* m_cleanTempShutdown = nullptr;
    QCheckBox* m_openPropsOnDuplicate = nullptr;
    QCheckBox* m_disableThumbnails = nullptr;
    QCheckBox* m_showFilterTree = nullptr;

    QLineEdit* m_tempDirEdit = nullptr;
    QLineEdit* m_cacheDirEdit = nullptr;
    QLineEdit* m_backupDirEdit = nullptr;
    QLineEdit* m_homeDirEdit = nullptr;
    QLineEdit* m_numBackupsEdit = nullptr;
    QListWidget* m_skinList = nullptr;
    QComboBox* m_languageCombo = nullptr;

    // Forms tab widgets
    QCheckBox* m_spriteOriginCheck = nullptr;
    QCheckBox* m_actionHintsCheck = nullptr;
    QLineEdit* m_defaultObjTabEdit = nullptr;
    QCheckBox* m_removeOutsideCheck = nullptr;
    QCheckBox* m_rememberRoomCheck = nullptr;
    QCheckBox* m_roomGridDefaultCheck = nullptr;
    QCheckBox* m_fillRoomBgCheck = nullptr;
    QCheckBox* m_roomMinimapCheck = nullptr;
    QPushButton* m_roomBgColorBtn = nullptr;
    QCheckBox* m_openFormsMaxCheck = nullptr;
    QLineEdit* m_treeHoverDelayEdit = nullptr;
    QCheckBox* m_restoreTreeEmptySearchCheck = nullptr;

    // Scripts and Code tab widgets
    QCheckBox* m_groupUndoCheck = nullptr;
    QLineEdit* m_undoCountEdit = nullptr;
    QCheckBox* m_autoIndentCheck = nullptr;
    QLineEdit* m_indentEdit = nullptr;
    QCheckBox* m_smartTabsCheck = nullptr;
    QCheckBox* m_cursorBeyondEolCheck = nullptr;
    QCheckBox* m_autoCompleteCheck = nullptr;
    QLineEdit* m_initialDelayEdit = nullptr;
    QLineEdit* m_updateDelayEdit = nullptr;
    QLineEdit* m_syntaxDelayEdit = nullptr;
    QCheckBox* m_argHelpCheck = nullptr;
    QCheckBox* m_showFindCheck = nullptr;
    QCheckBox* m_lineNumbersCheck = nullptr;
    QCheckBox* m_snippetsF2Check = nullptr;
    QCheckBox* m_debugManualIpCheck = nullptr;
    QLineEdit* m_debugPortEdit = nullptr;
    QLineEdit* m_tooltipTimeEdit = nullptr;
    QCheckBox* m_matchingBracketsCheck = nullptr;
    QCheckBox* m_checkCodeTypingCheck = nullptr;
    QCheckBox* m_boldKeywordsCheck = nullptr;
    QCheckBox* m_colorCodeCheck = nullptr;
    QListWidget* m_colorSlotList = nullptr;
    QPushButton* m_colorSwatchBtn = nullptr;
    QLineEdit* m_maxParallelJobsEdit = nullptr;

    // Editors tab widgets
    QLineEdit* m_codeEditorEdit = nullptr;
    QCheckBox* m_extImgDefaultCheck = nullptr;
    QLineEdit* m_imageEditorEdit = nullptr;
    QLineEdit* m_wavEditorEdit = nullptr;
    QLineEdit* m_mp3EditorEdit = nullptr;
    QLineEdit* m_soundPlayerEdit = nullptr;
    QLineEdit* m_swfViewerEdit = nullptr;
    QLineEdit* m_spineEditorEdit = nullptr;

    // Web Server tab widgets
    QLineEdit* m_webRootEdit = nullptr;
    QLineEdit* m_webBrowserEdit = nullptr;
    QLineEdit* m_webPortFromEdit = nullptr;
    QLineEdit* m_webPortToEdit = nullptr;
    QPlainTextEdit* m_webAllowedIpsEdit = nullptr;

    // GMS 1.4 Toolchain tab widgets
    QCheckBox* m_useBuiltInGmsCompiler = nullptr;
    QLineEdit* m_gmsCompilerEdit = nullptr;
    QPushButton* m_gmsCompilerBrowseBtn = nullptr;
    QLineEdit* m_gmsRunnerEdit = nullptr;
    QLineEdit* m_gmsDebuggerEdit = nullptr;
    QLineEdit* m_gmsExtraArgsEdit = nullptr;

    // GM 8.x Toolchain tab widgets
    QCheckBox* m_useBuiltInGm8Compiler = nullptr;
    QLineEdit* m_gm8CompilerEdit = nullptr;
    QPushButton* m_gm8CompilerBrowseBtn = nullptr;
    QLineEdit* m_gm8RunnerEdit = nullptr;
    QLineEdit* m_gm82CompilerEdit = nullptr;
    QPushButton* m_gm82CompilerBrowseBtn = nullptr;
    QLineEdit* m_gm8ExtraArgsEdit = nullptr;
    QComboBox* m_gmkEncodingCombo = nullptr;
};

} // namespace gmide

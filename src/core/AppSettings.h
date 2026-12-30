#pragma once

#include <QColor>
#include <QString>
#include <QStringList>

namespace gmide {

struct AppSettings {
    // --- General (matches GMS TPreferencesForm General tab 1:1) ---
    bool showRecentGames = true;
    bool closeCompileAfterExec = false;
    bool deleteFromDisk = false;
    bool neverLaunchFullscreen = false;
    bool showCommandsInCompile = true;
    bool verboseCompileCommands = true;
    bool showCompileFormOnStartup = true;
    bool enableBackupOnSave = false;
    bool enableBackupOnCompile = false;
    bool toggleResourceScoping = false;

    bool showNewsOnStartup = false;
    bool showNewsInBrowser = false;
    bool alwaysReloadChangedFiles = true;
    bool autoIncrementBuildNumber = false;
    bool addConfigVersionToExe = false;
    bool hideYoYoLogo = false;
    bool noPromptClosingCodeEditor = false;
    bool bigResourceTreeIcons = false;
    bool enablePopOutWindows = false;
    bool cleanTempOnShutdown = false;
    bool openPropertiesOnDuplicate = true;
    bool disableThumbnailGeneration = false;
    bool showFilterTreeOptions = true;

    QString tempDirectory;
    QString assetCacheDirectory;
    QString backupDirectory;
    QString homeDirectory;
    int numberOfBackups = 5;

    QString skinName = QStringLiteral("GMGreen"); // GMGreen, GMHTML5, GM8
    QString languageCode;                         // Empty = English (en_US)

    // --- Forms ---
    bool showSpriteOrigin = true;
    bool removeOutsideInstances = false;
    bool rememberRoomSettings = true;
    bool roomGridOnByDefault = true;
    bool fillRoomWithBackground = false;
    QColor roomBackgroundColor = QColor(192, 192, 192);
    bool showRoomMinimap = true;

    // --- Scripts and Code ---
    bool groupUndo = true;
    int undoCount = 100;
    bool autoIndent = true;
    int indentAmount = 4;
    bool smartTabs = true;
    bool cursorBeyondEol = true;
    bool showAutoCompletion = true;
    int autoCompleteInitialDelayMs = 500;
    int autoCompleteUpdateDelayMs = 50;
    int syntaxCheckDelayMs = 1000;
    bool showFunctionArgHelp = true;
    bool showFindStrings = true;
    bool showLineNumbers = true;
    bool showSnippetsWithF2 = true;
    bool showMatchingBrackets = true;
    bool checkCodeWhileTyping = true;
    bool boldKeywords = false;
    bool useColorCoding = true;
    QString codeFontFamily = QStringLiteral("Courier New");
    int codeFontSize = 10;
    bool debuggerManualIp = false;
    int debuggerPort = 6509;
    int tooltipDisplayTimeMs = 10;
    int maxParallelJobs = 4;

    // --- External Editors ---
    QString externalCodeEditor;
    bool externalImageEditorDefault = false;
    QString externalImageEditor;
    QString externalWavEditor;
    QString externalMp3OggEditor;
    QString externalSoundPlayer;
    QString externalSwfViewer;
    QString externalSpineEditor;

    // --- Web Server ---
    QString webRootDirectory;
    QString webBrowserLocation;
    int webServerPortFrom = 51268;
    int webServerPortTo = 51299;
    QString webAllowedIps = QStringLiteral("127.0.0.1/8");

    // --- External Toolchains (GM 8.x and GMS 1.4 configured separately) ---
    bool useBuiltInGmsCompiler = true;
    QString gmsAssetCompilerPath;
    QString gmsRunnerPath;
    QString gmsDebuggerPath;
    QString gmsExtraCompilerArgs;

    bool useBuiltInGm8Compiler = true;
    QString gm8CompilerPath;
    QString gm8RunnerPath;
    QString gm82CompilerPath;
    QString gm8ExtraCompilerArgs;
    QString gmkLegacyEncoding = QStringLiteral("System");

    // --- Session ---
    QStringList recentProjects;

    static AppSettings load();
    void save() const;
    void applyDefaultPaths();
};

} // namespace gmide

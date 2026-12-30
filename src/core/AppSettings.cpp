#include "core/AppSettings.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

namespace gmide {

void AppSettings::applyDefaultPaths() {
    const QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString gmDocs = QDir(docs).filePath(QStringLiteral("GameMaker"));

    if (tempDirectory.isEmpty()) {
        tempDirectory = QDir::toNativeSeparators(
            QStandardPaths::writableLocation(QStandardPaths::TempLocation));
    }
    if (assetCacheDirectory.isEmpty()) {
        assetCacheDirectory = QDir::toNativeSeparators(QDir(gmDocs).filePath(QStringLiteral("Cache")));
    }
    if (backupDirectory.isEmpty()) {
        backupDirectory = QDir::toNativeSeparators(QDir(gmDocs).filePath(QStringLiteral("Backups")));
    }
    if (homeDirectory.isEmpty()) {
        homeDirectory = QDir::toNativeSeparators(QDir(gmDocs).filePath(QStringLiteral("Projects")));
    }
#ifdef Q_OS_WIN
    if (gm82CompilerPath.isEmpty()) {
        const QString roaming = qEnvironmentVariable("APPDATA");
        if (!roaming.isEmpty()) {
            const QString cand = QDir(roaming).filePath(QStringLiteral("GameMaker8.2/GameMaker.exe"));
            if (QFileInfo::exists(cand)) {
                gm82CompilerPath = QDir::toNativeSeparators(cand);
            }
        }
    }
#endif
}

AppSettings AppSettings::load() {
    QSettings s(QStringLiteral("GameMakerQt"), QStringLiteral("GameMakerIDE"));
    AppSettings cfg;

    s.beginGroup(QStringLiteral("General"));
    cfg.showRecentGames = s.value(QStringLiteral("ShowRecentGames"), cfg.showRecentGames).toBool();
    cfg.closeCompileAfterExec = s.value(QStringLiteral("CloseCompileAfterExec"), cfg.closeCompileAfterExec).toBool();
    cfg.deleteFromDisk = s.value(QStringLiteral("DeleteFromDisk"), cfg.deleteFromDisk).toBool();
    cfg.neverLaunchFullscreen = s.value(QStringLiteral("NeverLaunchFullscreen"), cfg.neverLaunchFullscreen).toBool();
    cfg.showCommandsInCompile = s.value(QStringLiteral("ShowCommandsInCompile"), cfg.showCommandsInCompile).toBool();
    cfg.verboseCompileCommands = s.value(QStringLiteral("VerboseCompileCommands"), cfg.verboseCompileCommands).toBool();
    cfg.showCompileFormOnStartup = s.value(QStringLiteral("ShowCompileFormOnStartup"), cfg.showCompileFormOnStartup).toBool();
    cfg.enableBackupOnSave = s.value(QStringLiteral("EnableBackupOnSave"), cfg.enableBackupOnSave).toBool();
    cfg.enableBackupOnCompile = s.value(QStringLiteral("EnableBackupOnCompile"), cfg.enableBackupOnCompile).toBool();
    cfg.toggleResourceScoping = s.value(QStringLiteral("ToggleResourceScoping"), cfg.toggleResourceScoping).toBool();
    cfg.showNewsOnStartup = s.value(QStringLiteral("ShowNewsOnStartup"), cfg.showNewsOnStartup).toBool();
    cfg.showNewsInBrowser = s.value(QStringLiteral("ShowNewsInBrowser"), cfg.showNewsInBrowser).toBool();
    cfg.alwaysReloadChangedFiles = s.value(QStringLiteral("AlwaysReloadChangedFiles"), cfg.alwaysReloadChangedFiles).toBool();
    cfg.autoIncrementBuildNumber = s.value(QStringLiteral("AutoIncrementBuildNumber"), cfg.autoIncrementBuildNumber).toBool();
    cfg.addConfigVersionToExe = s.value(QStringLiteral("AddConfigVersionToExe"), cfg.addConfigVersionToExe).toBool();
    cfg.hideYoYoLogo = s.value(QStringLiteral("HideYoYoLogo"), cfg.hideYoYoLogo).toBool();
    cfg.noPromptClosingCodeEditor = s.value(QStringLiteral("NoPromptClosingCodeEditor"), cfg.noPromptClosingCodeEditor).toBool();
    cfg.bigResourceTreeIcons = s.value(QStringLiteral("BigResourceTreeIcons"), cfg.bigResourceTreeIcons).toBool();
    cfg.enablePopOutWindows = s.value(QStringLiteral("EnablePopOutWindows"), cfg.enablePopOutWindows).toBool();
    cfg.cleanTempOnShutdown = s.value(QStringLiteral("CleanTempOnShutdown"), cfg.cleanTempOnShutdown).toBool();
    cfg.openPropertiesOnDuplicate = s.value(QStringLiteral("OpenPropertiesOnDuplicate"), cfg.openPropertiesOnDuplicate).toBool();
    cfg.disableThumbnailGeneration = s.value(QStringLiteral("DisableThumbnailGeneration"), cfg.disableThumbnailGeneration).toBool();
    cfg.showFilterTreeOptions = s.value(QStringLiteral("ShowFilterTreeOptions"), cfg.showFilterTreeOptions).toBool();
    cfg.tempDirectory = s.value(QStringLiteral("TempDirectory")).toString();
    cfg.assetCacheDirectory = s.value(QStringLiteral("AssetCacheDirectory")).toString();
    cfg.backupDirectory = s.value(QStringLiteral("BackupDirectory")).toString();
    cfg.homeDirectory = s.value(QStringLiteral("HomeDirectory")).toString();
    cfg.numberOfBackups = s.value(QStringLiteral("NumberOfBackups"), cfg.numberOfBackups).toInt();
    cfg.skinName = s.value(QStringLiteral("SkinName"), cfg.skinName).toString();
    cfg.languageCode = s.value(QStringLiteral("LanguageCode"), cfg.languageCode).toString();
    s.endGroup();

    s.beginGroup(QStringLiteral("Forms"));
    cfg.showSpriteOrigin = s.value(QStringLiteral("ShowSpriteOrigin"), cfg.showSpriteOrigin).toBool();
    cfg.removeOutsideInstances = s.value(QStringLiteral("RemoveOutsideInstances"), cfg.removeOutsideInstances).toBool();
    cfg.rememberRoomSettings = s.value(QStringLiteral("RememberRoomSettings"), cfg.rememberRoomSettings).toBool();
    cfg.roomGridOnByDefault = s.value(QStringLiteral("RoomGridOnByDefault"), cfg.roomGridOnByDefault).toBool();
    cfg.fillRoomWithBackground = s.value(QStringLiteral("FillRoomWithBackground"), cfg.fillRoomWithBackground).toBool();
    cfg.roomBackgroundColor = s.value(QStringLiteral("RoomBackgroundColor"), cfg.roomBackgroundColor).value<QColor>();
    cfg.showRoomMinimap = s.value(QStringLiteral("ShowRoomMinimap"), cfg.showRoomMinimap).toBool();
    s.endGroup();

    s.beginGroup(QStringLiteral("Code"));
    cfg.groupUndo = s.value(QStringLiteral("GroupUndo"), cfg.groupUndo).toBool();
    cfg.undoCount = s.value(QStringLiteral("UndoCount"), cfg.undoCount).toInt();
    cfg.autoIndent = s.value(QStringLiteral("AutoIndent"), cfg.autoIndent).toBool();
    cfg.indentAmount = s.value(QStringLiteral("IndentAmount"), cfg.indentAmount).toInt();
    cfg.smartTabs = s.value(QStringLiteral("SmartTabs"), cfg.smartTabs).toBool();
    cfg.cursorBeyondEol = s.value(QStringLiteral("CursorBeyondEol"), cfg.cursorBeyondEol).toBool();
    cfg.showAutoCompletion = s.value(QStringLiteral("ShowAutoCompletion"), cfg.showAutoCompletion).toBool();
    cfg.autoCompleteInitialDelayMs = s.value(QStringLiteral("AutoCompleteInitialDelayMs"), cfg.autoCompleteInitialDelayMs).toInt();
    cfg.autoCompleteUpdateDelayMs = s.value(QStringLiteral("AutoCompleteUpdateDelayMs"), cfg.autoCompleteUpdateDelayMs).toInt();
    cfg.syntaxCheckDelayMs = s.value(QStringLiteral("SyntaxCheckDelayMs"), cfg.syntaxCheckDelayMs).toInt();
    cfg.showFunctionArgHelp = s.value(QStringLiteral("ShowFunctionArgHelp"), cfg.showFunctionArgHelp).toBool();
    cfg.showFindStrings = s.value(QStringLiteral("ShowFindStrings"), cfg.showFindStrings).toBool();
    cfg.showLineNumbers = s.value(QStringLiteral("ShowLineNumbers"), cfg.showLineNumbers).toBool();
    cfg.showSnippetsWithF2 = s.value(QStringLiteral("ShowSnippetsWithF2"), cfg.showSnippetsWithF2).toBool();
    cfg.showMatchingBrackets = s.value(QStringLiteral("ShowMatchingBrackets"), cfg.showMatchingBrackets).toBool();
    cfg.checkCodeWhileTyping = s.value(QStringLiteral("CheckCodeWhileTyping"), cfg.checkCodeWhileTyping).toBool();
    cfg.boldKeywords = s.value(QStringLiteral("BoldKeywords"), cfg.boldKeywords).toBool();
    cfg.useColorCoding = s.value(QStringLiteral("UseColorCoding"), cfg.useColorCoding).toBool();
    cfg.codeFontFamily = s.value(QStringLiteral("CodeFontFamily"), cfg.codeFontFamily).toString();
    cfg.codeFontSize = s.value(QStringLiteral("CodeFontSize"), cfg.codeFontSize).toInt();
    cfg.debuggerManualIp = s.value(QStringLiteral("DebuggerManualIp"), cfg.debuggerManualIp).toBool();
    cfg.debuggerPort = s.value(QStringLiteral("DebuggerPort"), cfg.debuggerPort).toInt();
    cfg.tooltipDisplayTimeMs = s.value(QStringLiteral("TooltipDisplayTimeMs"), cfg.tooltipDisplayTimeMs).toInt();
    cfg.maxParallelJobs = s.value(QStringLiteral("MaxParallelJobs"), cfg.maxParallelJobs).toInt();
    s.endGroup();

    s.beginGroup(QStringLiteral("Editors"));
    cfg.externalCodeEditor = s.value(QStringLiteral("CodeEditor")).toString();
    cfg.externalImageEditorDefault = s.value(QStringLiteral("ImageEditorDefault"), cfg.externalImageEditorDefault).toBool();
    cfg.externalImageEditor = s.value(QStringLiteral("ImageEditor")).toString();
    cfg.externalWavEditor = s.value(QStringLiteral("WavEditor")).toString();
    cfg.externalMp3OggEditor = s.value(QStringLiteral("Mp3OggEditor")).toString();
    cfg.externalSoundPlayer = s.value(QStringLiteral("SoundPlayer")).toString();
    cfg.externalSwfViewer = s.value(QStringLiteral("SwfViewer")).toString();
    cfg.externalSpineEditor = s.value(QStringLiteral("SpineEditor")).toString();
    s.endGroup();

    s.beginGroup(QStringLiteral("WebServer"));
    cfg.webRootDirectory = s.value(QStringLiteral("RootDirectory")).toString();
    cfg.webBrowserLocation = s.value(QStringLiteral("BrowserLocation")).toString();
    cfg.webServerPortFrom = s.value(QStringLiteral("PortFrom"), cfg.webServerPortFrom).toInt();
    cfg.webServerPortTo = s.value(QStringLiteral("PortTo"), cfg.webServerPortTo).toInt();
    cfg.webAllowedIps = s.value(QStringLiteral("AllowedIps"), cfg.webAllowedIps).toString();
    s.endGroup();

    s.beginGroup(QStringLiteral("ToolchainGMS14"));
    cfg.useBuiltInGmsCompiler = s.value(QStringLiteral("UseBuiltInCompiler"), cfg.useBuiltInGmsCompiler).toBool();
    cfg.gmsAssetCompilerPath = s.value(QStringLiteral("AssetCompilerPath")).toString();
    cfg.gmsRunnerPath = s.value(QStringLiteral("RunnerPath")).toString();
    cfg.gmsDebuggerPath = s.value(QStringLiteral("DebuggerPath")).toString();
    cfg.gmsExtraCompilerArgs = s.value(QStringLiteral("ExtraCompilerArgs")).toString();
    s.endGroup();

    s.beginGroup(QStringLiteral("ToolchainGM8"));
    cfg.useBuiltInGm8Compiler = s.value(QStringLiteral("UseBuiltInCompiler"), cfg.useBuiltInGm8Compiler).toBool();
    cfg.gm8CompilerPath = s.value(QStringLiteral("CompilerPath")).toString();
    cfg.gm8RunnerPath = s.value(QStringLiteral("RunnerPath")).toString();
    cfg.gm82CompilerPath = s.value(QStringLiteral("Gm82CompilerPath")).toString();
    cfg.gm8ExtraCompilerArgs = s.value(QStringLiteral("ExtraCompilerArgs")).toString();
    cfg.gmkLegacyEncoding = s.value(QStringLiteral("GmkLegacyEncoding"), cfg.gmkLegacyEncoding).toString();
    s.endGroup();

    s.beginGroup(QStringLiteral("Session"));
    cfg.recentProjects = s.value(QStringLiteral("RecentProjects")).toStringList();
    s.endGroup();

    cfg.applyDefaultPaths();
    return cfg;
}

void AppSettings::save() const {
    QSettings s(QStringLiteral("GameMakerQt"), QStringLiteral("GameMakerIDE"));

    s.beginGroup(QStringLiteral("General"));
    s.setValue(QStringLiteral("ShowRecentGames"), showRecentGames);
    s.setValue(QStringLiteral("CloseCompileAfterExec"), closeCompileAfterExec);
    s.setValue(QStringLiteral("DeleteFromDisk"), deleteFromDisk);
    s.setValue(QStringLiteral("NeverLaunchFullscreen"), neverLaunchFullscreen);
    s.setValue(QStringLiteral("ShowCommandsInCompile"), showCommandsInCompile);
    s.setValue(QStringLiteral("VerboseCompileCommands"), verboseCompileCommands);
    s.setValue(QStringLiteral("ShowCompileFormOnStartup"), showCompileFormOnStartup);
    s.setValue(QStringLiteral("EnableBackupOnSave"), enableBackupOnSave);
    s.setValue(QStringLiteral("EnableBackupOnCompile"), enableBackupOnCompile);
    s.setValue(QStringLiteral("ToggleResourceScoping"), toggleResourceScoping);
    s.setValue(QStringLiteral("ShowNewsOnStartup"), showNewsOnStartup);
    s.setValue(QStringLiteral("ShowNewsInBrowser"), showNewsInBrowser);
    s.setValue(QStringLiteral("AlwaysReloadChangedFiles"), alwaysReloadChangedFiles);
    s.setValue(QStringLiteral("AutoIncrementBuildNumber"), autoIncrementBuildNumber);
    s.setValue(QStringLiteral("AddConfigVersionToExe"), addConfigVersionToExe);
    s.setValue(QStringLiteral("HideYoYoLogo"), hideYoYoLogo);
    s.setValue(QStringLiteral("NoPromptClosingCodeEditor"), noPromptClosingCodeEditor);
    s.setValue(QStringLiteral("BigResourceTreeIcons"), bigResourceTreeIcons);
    s.setValue(QStringLiteral("EnablePopOutWindows"), enablePopOutWindows);
    s.setValue(QStringLiteral("CleanTempOnShutdown"), cleanTempOnShutdown);
    s.setValue(QStringLiteral("OpenPropertiesOnDuplicate"), openPropertiesOnDuplicate);
    s.setValue(QStringLiteral("DisableThumbnailGeneration"), disableThumbnailGeneration);
    s.setValue(QStringLiteral("ShowFilterTreeOptions"), showFilterTreeOptions);
    s.setValue(QStringLiteral("TempDirectory"), tempDirectory);
    s.setValue(QStringLiteral("AssetCacheDirectory"), assetCacheDirectory);
    s.setValue(QStringLiteral("BackupDirectory"), backupDirectory);
    s.setValue(QStringLiteral("HomeDirectory"), homeDirectory);
    s.setValue(QStringLiteral("NumberOfBackups"), numberOfBackups);
    s.setValue(QStringLiteral("SkinName"), skinName);
    s.setValue(QStringLiteral("LanguageCode"), languageCode);
    s.endGroup();

    s.beginGroup(QStringLiteral("Forms"));
    s.setValue(QStringLiteral("ShowSpriteOrigin"), showSpriteOrigin);
    s.setValue(QStringLiteral("RemoveOutsideInstances"), removeOutsideInstances);
    s.setValue(QStringLiteral("RememberRoomSettings"), rememberRoomSettings);
    s.setValue(QStringLiteral("RoomGridOnByDefault"), roomGridOnByDefault);
    s.setValue(QStringLiteral("FillRoomWithBackground"), fillRoomWithBackground);
    s.setValue(QStringLiteral("RoomBackgroundColor"), roomBackgroundColor);
    s.setValue(QStringLiteral("ShowRoomMinimap"), showRoomMinimap);
    s.endGroup();

    s.beginGroup(QStringLiteral("Code"));
    s.setValue(QStringLiteral("GroupUndo"), groupUndo);
    s.setValue(QStringLiteral("UndoCount"), undoCount);
    s.setValue(QStringLiteral("AutoIndent"), autoIndent);
    s.setValue(QStringLiteral("IndentAmount"), indentAmount);
    s.setValue(QStringLiteral("SmartTabs"), smartTabs);
    s.setValue(QStringLiteral("CursorBeyondEol"), cursorBeyondEol);
    s.setValue(QStringLiteral("ShowAutoCompletion"), showAutoCompletion);
    s.setValue(QStringLiteral("AutoCompleteInitialDelayMs"), autoCompleteInitialDelayMs);
    s.setValue(QStringLiteral("AutoCompleteUpdateDelayMs"), autoCompleteUpdateDelayMs);
    s.setValue(QStringLiteral("SyntaxCheckDelayMs"), syntaxCheckDelayMs);
    s.setValue(QStringLiteral("ShowFunctionArgHelp"), showFunctionArgHelp);
    s.setValue(QStringLiteral("ShowFindStrings"), showFindStrings);
    s.setValue(QStringLiteral("ShowLineNumbers"), showLineNumbers);
    s.setValue(QStringLiteral("ShowSnippetsWithF2"), showSnippetsWithF2);
    s.setValue(QStringLiteral("ShowMatchingBrackets"), showMatchingBrackets);
    s.setValue(QStringLiteral("CheckCodeWhileTyping"), checkCodeWhileTyping);
    s.setValue(QStringLiteral("BoldKeywords"), boldKeywords);
    s.setValue(QStringLiteral("UseColorCoding"), useColorCoding);
    s.setValue(QStringLiteral("CodeFontFamily"), codeFontFamily);
    s.setValue(QStringLiteral("CodeFontSize"), codeFontSize);
    s.setValue(QStringLiteral("DebuggerManualIp"), debuggerManualIp);
    s.setValue(QStringLiteral("DebuggerPort"), debuggerPort);
    s.setValue(QStringLiteral("TooltipDisplayTimeMs"), tooltipDisplayTimeMs);
    s.setValue(QStringLiteral("MaxParallelJobs"), maxParallelJobs);
    s.endGroup();

    s.beginGroup(QStringLiteral("Editors"));
    s.setValue(QStringLiteral("CodeEditor"), externalCodeEditor);
    s.setValue(QStringLiteral("ImageEditorDefault"), externalImageEditorDefault);
    s.setValue(QStringLiteral("ImageEditor"), externalImageEditor);
    s.setValue(QStringLiteral("WavEditor"), externalWavEditor);
    s.setValue(QStringLiteral("Mp3OggEditor"), externalMp3OggEditor);
    s.setValue(QStringLiteral("SoundPlayer"), externalSoundPlayer);
    s.setValue(QStringLiteral("SwfViewer"), externalSwfViewer);
    s.setValue(QStringLiteral("SpineEditor"), externalSpineEditor);
    s.endGroup();

    s.beginGroup(QStringLiteral("WebServer"));
    s.setValue(QStringLiteral("RootDirectory"), webRootDirectory);
    s.setValue(QStringLiteral("BrowserLocation"), webBrowserLocation);
    s.setValue(QStringLiteral("PortFrom"), webServerPortFrom);
    s.setValue(QStringLiteral("PortTo"), webServerPortTo);
    s.setValue(QStringLiteral("AllowedIps"), webAllowedIps);
    s.endGroup();

    s.beginGroup(QStringLiteral("ToolchainGMS14"));
    s.setValue(QStringLiteral("UseBuiltInCompiler"), useBuiltInGmsCompiler);
    s.setValue(QStringLiteral("AssetCompilerPath"), gmsAssetCompilerPath);
    s.setValue(QStringLiteral("RunnerPath"), gmsRunnerPath);
    s.setValue(QStringLiteral("DebuggerPath"), gmsDebuggerPath);
    s.setValue(QStringLiteral("ExtraCompilerArgs"), gmsExtraCompilerArgs);
    s.endGroup();

    s.beginGroup(QStringLiteral("ToolchainGM8"));
    s.setValue(QStringLiteral("UseBuiltInCompiler"), useBuiltInGm8Compiler);
    s.setValue(QStringLiteral("CompilerPath"), gm8CompilerPath);
    s.setValue(QStringLiteral("RunnerPath"), gm8RunnerPath);
    s.setValue(QStringLiteral("Gm82CompilerPath"), gm82CompilerPath);
    s.setValue(QStringLiteral("ExtraCompilerArgs"), gm8ExtraCompilerArgs);
    s.setValue(QStringLiteral("GmkLegacyEncoding"), gmkLegacyEncoding);
    s.endGroup();

    s.beginGroup(QStringLiteral("Session"));
    s.setValue(QStringLiteral("RecentProjects"), recentProjects);
    s.endGroup();
}

} // namespace gmide

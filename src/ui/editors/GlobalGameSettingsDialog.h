#pragma once

#include "core/ProjectModel.h"
#include "skin/VclWindowFrame.h"

#include <QColor>
#include <QString>
#include <QVector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QRadioButton;
class QTabWidget;

namespace gmide {

// ============================================================================
// Exact 1:1 TAudioGroupsForm (412x159 client) - Assign Audio Group
// ============================================================================
class AssignAudioGroupDialog : public VclDialog {
    Q_OBJECT
public:
    AssignAudioGroupDialog(const QString& soundGroupName,
                           const QStringList& audioGroupNames,
                           int currentGroupIndex,
                           QWidget* parent = nullptr);

    int selectedAudioGroupIndex() const { return m_selectedIndex; }

private:
    int m_selectedIndex = 0;
};

// ============================================================================
// Exact 1:1 Global Game Settings Dialog:
//   - GMS 1.4: TOptionForm (678x484) + embedded TOptionStudioForm platform tabs
//              (General, Windows, Mac OS X, Ubuntu/Linux, HTML5, Texture Groups,
//               Audio Groups, Steam, Source Control, Project Info)
//   - GM 8.0/8.1/8.2: gm81/TOptionForm (411x464)
//              (Graphics, Resolution, Other, Loading, Errors, Info)
// ============================================================================
class GlobalGameSettingsDialog : public VclDialog {
    Q_OBJECT
public:
    explicit GlobalGameSettingsDialog(const Project& project, QWidget* parent = nullptr);

    // Results to apply back into Project on QDialog::Accepted
    quint32 resultGameId() const { return m_gameId; }
    const Gm8GameSettings& resultGm8Settings() const { return m_gm8; }
    const QVector<GmsConfig>& resultGmsConfigs() const { return m_gmsConfigs; }

private:
    void buildGm8Ui();
    void buildGmsUi();

    // GMS tab builders (exact TOptionForm + TOptionStudioForm pixel layouts)
    void buildGmsGeneralTab(QWidget* page);
    void buildGmsWindowsTab(QWidget* page);
    void buildGmsMacTab(QWidget* page);
    void buildGmsLinuxTab(QWidget* page);
    void buildGmsHtml5Tab(QWidget* page);
    void buildGmsTextureGroupsTab(QWidget* page);
    void buildGmsAudioGroupsTab(QWidget* page);
    void buildGmsSteamTab(QWidget* page);
    void buildGmsSourceControlTab(QWidget* page);
    void buildGmsProjectInfoTab(QWidget* page);

    GmsConfig& activeConfig();
    const GmsConfig& activeConfig() const;
    QString resolveConfigAssetPath(const QString& relPath) const;

    void refreshGmsTextureGroupsUi();
    void refreshGmsTextureGroupDetail(int groupIdx);
    void refreshGmsAudioGroupsUi();
    void refreshGmsAudioGroupDetail(int groupIdx);

    void commitGm8UiToModel();
    void commitGmsUiToModel();

    const Project& m_projectRef;
    ProjectDialect m_dialect;
    quint32 m_gameId = 100000;
    Gm8GameSettings m_gm8;
    QVector<GmsConfig> m_gmsConfigs;
    int m_activeConfigIdx = 0;

    // --- GM 8.x controls ---
    QCheckBox* m_gm8Fullscreen = nullptr;
    QRadioButton* m_gm8ScaleFixed = nullptr;
    QLineEdit* m_gm8ScaleVal = nullptr;
    QRadioButton* m_gm8ScaleAspect = nullptr;
    QRadioButton* m_gm8ScaleFull = nullptr;
    QCheckBox* m_gm8Interpolate = nullptr;
    QPushButton* m_gm8ClearColorBtn = nullptr;
    QCheckBox* m_gm8AllowResize = nullptr;
    QCheckBox* m_gm8AlwaysOnTop = nullptr;
    QCheckBox* m_gm8DontDrawBorder = nullptr;
    QCheckBox* m_gm8DontShowButtons = nullptr;
    QCheckBox* m_gm8DisplayCursor = nullptr;
    QCheckBox* m_gm8FreezeFocus = nullptr;
    QCheckBox* m_gm8DisableScreensaver = nullptr;
    QCheckBox* m_gm8SoftwareVertex = nullptr;

    QCheckBox* m_gm8SetRes = nullptr;
    QWidget* m_gm8ResPanel = nullptr;
    QRadioButton* m_gm8ColDepth[3] = {};
    QRadioButton* m_gm8ResOpt[7] = {};
    QRadioButton* m_gm8FreqOpt[6] = {};
    QCheckBox* m_gm8Vsync = nullptr;

    QCheckBox* m_gm8EscClose = nullptr;
    QCheckBox* m_gm8CloseAsEsc = nullptr;
    QCheckBox* m_gm8F1Help = nullptr;
    QCheckBox* m_gm8F4Full = nullptr;
    QCheckBox* m_gm8F5F6Save = nullptr;
    QCheckBox* m_gm8F9Shot = nullptr;
    QRadioButton* m_gm8Priority[3] = {};
    QLineEdit* m_gm8VerMajor = nullptr;
    QLineEdit* m_gm8VerMinor = nullptr;
    QLineEdit* m_gm8VerRelease = nullptr;
    QLineEdit* m_gm8VerBuild = nullptr;
    QLineEdit* m_gm8Company = nullptr;
    QLineEdit* m_gm8Product = nullptr;
    QLineEdit* m_gm8Copyright = nullptr;
    QLineEdit* m_gm8Description = nullptr;

    QCheckBox* m_gm8CustomLoadImg = nullptr;
    QCheckBox* m_gm8LoadTransp = nullptr;
    QLineEdit* m_gm8LoadAlpha = nullptr;
    QRadioButton* m_gm8NoBar = nullptr;
    QRadioButton* m_gm8DefBar = nullptr;
    QRadioButton* m_gm8OwnBar = nullptr;
    QCheckBox* m_gm8ScaleBar = nullptr;
    QLabel* m_gm8IconPreview = nullptr;
    QLineEdit* m_gm8GameIdEdit = nullptr;

    QCheckBox* m_gm8DisplayErr = nullptr;
    QCheckBox* m_gm8LogErr = nullptr;
    QCheckBox* m_gm8AbortErr = nullptr;
    QCheckBox* m_gm8ZeroUninit = nullptr;
    QCheckBox* m_gm8ArgErr = nullptr;
    QCheckBox* m_gm8SwapCreate = nullptr;

    QLineEdit* m_gm8Author = nullptr;
    QLineEdit* m_gm8Version = nullptr;
    QLineEdit* m_gm8LastChanged = nullptr;
    QPlainTextEdit* m_gm8Info = nullptr;

    // --- GMS 1.4 controls ---
    // General
    QLineEdit* m_gmsGameId = nullptr;
    QLabel* m_gmsGuidLabel = nullptr;
    QPushButton* m_gmsWinColorBtn = nullptr;
    QColor m_gmsWinColor = Qt::black;
    QCheckBox* m_gmsUseNewAudio = nullptr;
    QCheckBox* m_gmsShortCircuit = nullptr;
    QCheckBox* m_gmsFastCollision = nullptr;
    QCheckBox* m_gmsFastCollisionCompat = nullptr;

    // Windows
    QLineEdit* m_winDisplayName = nullptr;
    QLineEdit* m_winVerMajor = nullptr;
    QLineEdit* m_winVerMinor = nullptr;
    QLineEdit* m_winVerRelease = nullptr;
    QLineEdit* m_winVerBuild = nullptr;
    QLineEdit* m_winCompany = nullptr;
    QLineEdit* m_winProduct = nullptr;
    QLineEdit* m_winCopyright = nullptr;
    QLineEdit* m_winDescription = nullptr;
    QLabel* m_winSplashPreview = nullptr;
    QCheckBox* m_winUseSplash = nullptr;
    QCheckBox* m_winShowCursor = nullptr;
    QLabel* m_winIconPreview = nullptr;
    QRadioButton* m_winSaveLocal = nullptr;
    QRadioButton* m_winSaveAppData = nullptr;
    QLineEdit* m_winSleepMargin = nullptr;
    QCheckBox* m_winFullscreen = nullptr;
    QCheckBox* m_winInterpolate = nullptr;
    QCheckBox* m_winSoftVertex = nullptr;
    QCheckBox* m_winSync = nullptr;
    QCheckBox* m_winSizeable = nullptr;
    QRadioButton* m_winScaleAspect = nullptr;
    QRadioButton* m_winScaleFull = nullptr;
    QCheckBox* m_winScreenKey = nullptr;
    QCheckBox* m_winBorderless = nullptr;
    QComboBox* m_winTexPage = nullptr;
    QCheckBox* m_winTexOnDemand = nullptr;
    QRadioButton* m_winVbFast = nullptr;
    QRadioButton* m_winVbCompat = nullptr;
    QRadioButton* m_winVbMostCompat = nullptr;
    QCheckBox* m_winAltSync = nullptr;
    QLabel* m_winInstFinished = nullptr;
    QLabel* m_winInstHeader = nullptr;

    // Mac
    QLineEdit* m_macDisplayName = nullptr;
    QLineEdit* m_macVerMajor = nullptr;
    QLineEdit* m_macVerMinor = nullptr;
    QLineEdit* m_macVerBuild = nullptr;
    QLineEdit* m_macBundleId = nullptr;
    QLineEdit* m_macOutputDir = nullptr;
    QLineEdit* m_macCopyright = nullptr;
    QCheckBox* m_macMenuDock = nullptr;
    QCheckBox* m_macCursor = nullptr;
    QLineEdit* m_macTeamId = nullptr;
    QCheckBox* m_macFullscreen = nullptr;
    QCheckBox* m_macInterpolate = nullptr;
    QCheckBox* m_macSync = nullptr;
    QCheckBox* m_macResize = nullptr;
    QRadioButton* m_macScaleAspect = nullptr;
    QRadioButton* m_macScaleFull = nullptr;
    QCheckBox* m_macSwitchFs = nullptr;
    QCheckBox* m_macRetina = nullptr;
    QComboBox* m_macTexPage = nullptr;
    QCheckBox* m_macAppStore = nullptr;
    QCheckBox* m_macIncomingNet = nullptr;
    QCheckBox* m_macOutgoingNet = nullptr;
    QLineEdit* m_macAppCategory = nullptr;

    // Linux
    QLineEdit* m_linDisplayName = nullptr;
    QLineEdit* m_linVerMajor = nullptr;
    QLineEdit* m_linVerMinor = nullptr;
    QLineEdit* m_linVerBuild = nullptr;
    QLineEdit* m_linMaintainer = nullptr;
    QLineEdit* m_linHomepage = nullptr;
    QLineEdit* m_linShortDesc = nullptr;
    QPlainTextEdit* m_linLongDesc = nullptr;
    QCheckBox* m_linFullscreen = nullptr;
    QCheckBox* m_linInterpolate = nullptr;
    QCheckBox* m_linSync = nullptr;
    QCheckBox* m_linResize = nullptr;
    QRadioButton* m_linScaleAspect = nullptr;
    QRadioButton* m_linScaleFull = nullptr;
    QCheckBox* m_linSwitchFs = nullptr;
    QComboBox* m_linTexPage = nullptr;

    // HTML5
    QLineEdit* m_h5Title = nullptr;
    QLineEdit* m_h5OutputName = nullptr;
    QLineEdit* m_h5FolderName = nullptr;
    QCheckBox* m_h5Center = nullptr;
    QCheckBox* m_h5DebugConsole = nullptr;
    QCheckBox* m_h5Particles = nullptr;
    QCheckBox* m_h5AllowFs = nullptr;
    QCheckBox* m_h5UseSplash = nullptr;
    QCheckBox* m_h5Interpolate = nullptr;
    QComboBox* m_h5WebGl = nullptr;
    QRadioButton* m_h5ScaleAspect = nullptr;
    QRadioButton* m_h5ScaleFull = nullptr;
    QComboBox* m_h5TexPage = nullptr;

    // Texture Groups
    struct TextureGroupEntry {
        QString name;
        bool notScaled = false;
        bool noCropping = false;
        int border = 2;
        QString parent = QStringLiteral("<none>");
        qint64 targetsMask = 0x7FFFFFFFFFFFFFFFLL;
    };
    QVector<TextureGroupEntry> m_texGroups;
    QListWidget* m_texGroupList = nullptr;
    QListWidget* m_texGroupContents = nullptr;
    QLabel* m_texPreview = nullptr;
    QCheckBox* m_texNotScaled = nullptr;
    QCheckBox* m_texNoCropping = nullptr;
    QComboBox* m_texBorder = nullptr;
    QComboBox* m_texParent = nullptr;
    QListWidget* m_texTargetsList = nullptr;
    QComboBox* m_texCopyCfgCombo = nullptr;
    bool m_updatingTexUi = false;

    // Audio Groups
    struct AudioGroupEntry {
        QString name;
        qint64 targetsMask = 0x7FFFFFFFFFFFFFFFLL;
    };
    QVector<AudioGroupEntry> m_audioGroups;
    QListWidget* m_audioGroupList = nullptr;
    QListWidget* m_audioGroupSounds = nullptr;
    QListWidget* m_audioTargetsList = nullptr;
    bool m_updatingAudioUi = false;

    // Steam
    QCheckBox* m_steamWinEnable = nullptr;
    QLineEdit* m_steamWinAppId = nullptr;
    QCheckBox* m_steamLinEnable = nullptr;
    QLineEdit* m_steamLinAppId = nullptr;
    QCheckBox* m_steamMacEnable = nullptr;
    QLineEdit* m_steamMacAppId = nullptr;

    // Source Control
    QCheckBox* m_sciUse = nullptr;
    QLineEdit* m_sciUrl = nullptr;
    QLineEdit* m_sciUser = nullptr;
    QLineEdit* m_sciPass = nullptr;
    QCheckBox* m_sciShowPass = nullptr;
    QCheckBox* m_sciRememberPass = nullptr;

    // Project Info
    QLineEdit* m_gmsAuthor = nullptr;
    QLineEdit* m_gmsVersion = nullptr;
    QLineEdit* m_gmsLastChanged = nullptr;
    QPlainTextEdit* m_gmsInfo = nullptr;
};

} // namespace gmide

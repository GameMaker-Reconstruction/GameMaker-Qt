#pragma once

#include "core/AppSettings.h"
#include "core/ProjectDialect.h"
#include "core/ProjectModel.h"
#include "ui/dialogs/SearchInScriptsDialog.h"
#include "ui/main/ResourceTreeWidget.h"

#include <QMainWindow>
#include <memory>

class QAction;
class QComboBox;
class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;
class QSplitter;
class QToolBar;
class QTreeWidgetItem;

namespace gmide {

struct CodeEditorLaunchRequest;
class CompileForm;
class GmsDebuggerWindow;
class ToolchainRunner;
class VclTitleBar;
class VclWindowBorderController;
class WorkspaceWindowManager;

// 1:1 recreation of GMS 1.4 / GM 8.1 TMainForm.
// Adapts visible menus, toolbar items, resource tree roots, and compile dock
// dynamically based on the active ProjectDialect while honoring GMS skins.
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(const AppSettings& settings, QWidget* parent = nullptr);
    ~MainWindow() override;

    void setProjectDialect(ProjectDialect dialect);
    ProjectDialect projectDialect() const { return m_profile.dialect; }
    bool openProjectFile(const QString& path);

protected:
    void closeEvent(QCloseEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private slots:
    void onNewProject(ProjectDialect dialect);
    void onOpenProject();
    void onSaveProject();
    void onSaveProjectAs();
    void onPreferences(int initialTab = -1);
    void onAbout();
    void onRunGame(bool debugMode);
    void onStopGame();
    void onCleanBuild();
    void onCreateExecutable();
    void onRebuildWindowMenu();
    void onSkinChanged();

    void onCreateResource(ResourceCategory cat, QTreeWidgetItem* parentGroup = nullptr);
    QString createResourceAndOpen(ResourceCategory cat, QTreeWidgetItem* parentGroup = nullptr);
    void onAddExistingResource(ResourceCategory cat, QTreeWidgetItem* parentGroup = nullptr);
    void onDuplicateResource(ResourceCategory cat, const QString& sourceName, QTreeWidgetItem* parentGroup);
    void onCreateGroup(ResourceCategory cat, QTreeWidgetItem* parentGroup);
    void onDeleteTreeItem(QTreeWidgetItem* item);
    void onRenameResourceAttempted(ResourceCategory cat, const QString& oldName, const QString& newName, QTreeWidgetItem* item);
    void onTreeStructureChanged(ResourceCategory cat);
    void onCheckReferences(ResourceCategory cat, const QString& resourceName);
    void onOpenInExplorer(ResourceCategory cat, const QString& resourceName);
    void onExternalFilesDropped(const QStringList& filePaths, ResourceCategory targetCategory,
                                QTreeWidgetItem* targetGroup, const QString& targetExtensionName);
    void onOpenResource(ResourceCategory cat, const QString& resourceName);
    void onOpenSpecialNode(ResourceCategory cat);
    void onEditTriggers(const QString& selectTrigger = QString());
    void onEditMacros();
    void onManageIncludedFiles();
    void onManageConfigurations();
    void onFindResource();
    void onShowBuiltInVariables();
    void onShowBuiltInFunctions();
    void onShowExtensionFunctions();
    void onShowConstants();
    void onShowResourceNames();
    void onClearAllBookmarks();
    void onCheckResourceNames();
    void onCheckAllScripts();
    void onSearchInScripts();
    void onShowAllObjectInfo();

private:
    void buildMenus();
    void buildToolbar();
    void buildCentralWorkspace();
    void applySettings(const AppSettings& settings);
    void applyDialectToUi();
    void bindProjectToUi();
    void refreshRecentProjectsMenu();
    void recordRecentProject(const QString& path);
    bool confirmDiscardUnsavedChanges();
    bool saveProjectToPath(const QString& path);
    bool prepareProjectForBuild(bool createBackup);
    std::shared_ptr<Project> buildProjectSnapshotForCompile();
    void openResourceFromCode(ResourceCategory cat, const QString& resourceName, const QString& subScriptName = QString());
    void openSearchMatch(const ScriptSearchMatch& match);
    void openCodeEditorWindow(const CodeEditorLaunchRequest& req);
    void createProjectBackup(const QString& sourceProjectPath, const QString& tag);
    void cleanupIdeTempDirectories();
    void updateToolchainActionStates();
    void syncAllTreesToProject();
    void importExternalFiles(const QStringList& filePaths, ResourceCategory targetCategory,
                             QTreeWidgetItem* targetGroup, const QString& targetExtensionName,
                             bool promptResourceType);
    void markProjectDirty();
    void refreshAllIcons();
    void updateWindowTitle();

    AppSettings m_settings;
    DialectFeatureProfile m_profile;
    Project m_project;
    bool m_destroying = false;
    QStringList m_importedExtTempDirs;
    ScriptSearchOptions m_lastSearchOptions;

    // VCLSkin window chrome (active on GMGreen / GMHTML5, hidden on GM8)
    VclTitleBar* m_titleBar = nullptr;
    VclWindowBorderController* m_borderCtrl = nullptr;
    QMenuBar* m_menuBar = nullptr;

    // Central widgets matching TMainForm layout
    QSplitter* m_splitter = nullptr;
    QSplitter* m_rightSplitter = nullptr;
    ResourceTreeWidget* m_resourceTree = nullptr;
    WorkspaceWindowManager* m_workspace = nullptr;
    CompileForm* m_compileForm = nullptr;
    ToolchainRunner* m_toolchain = nullptr;
    GmsDebuggerWindow* m_debuggerWindow = nullptr;

    // Toolbar widgets (matching GMS ToolBar + ToolBar1)
    QToolBar* m_mainToolBar = nullptr;
    QAction* m_actNew = nullptr;
    QAction* m_actNewToolbar = nullptr;
    QAction* m_actOpen = nullptr;
    QAction* m_actSave = nullptr;
    QAction* m_actSaveAs = nullptr;
    QAction* m_actCreateExec = nullptr;
    QAction* m_actPreferences = nullptr;
    QAction* m_actExit = nullptr;

    // Edit menu actions
    QAction* m_actEditCreate = nullptr;
    QAction* m_actEditDuplicate = nullptr;
    QAction* m_actEditCreateGroup = nullptr;
    QAction* m_actEditDelete = nullptr;
    QAction* m_actEditRename = nullptr;
    QAction* m_actEditProperties = nullptr;
    QAction* m_actEditFindResource = nullptr;
    QAction* m_actEditShowObjInfo = nullptr;

    QAction* m_actRun = nullptr;
    QAction* m_actDebug = nullptr;
    QAction* m_actStop = nullptr;
    QAction* m_actClean = nullptr;

    QAction* m_actAddSprite = nullptr;
    QAction* m_actAddSound = nullptr;
    QAction* m_actAddBackground = nullptr;
    QAction* m_actAddPath = nullptr;
    QAction* m_actAddScript = nullptr;
    QAction* m_actAddShader = nullptr;
    QAction* m_actAddFont = nullptr;
    QAction* m_actAddTimeline = nullptr;
    QAction* m_actAddObject = nullptr;
    QAction* m_actAddRoom = nullptr;
    QAction* m_actAddTrigger = nullptr;
    QAction* m_actGameOptions = nullptr;
    QAction* m_actMacrosOrConstants = nullptr;
    QAction* m_actIncludedFiles = nullptr;
    QAction* m_actExtensionPackages = nullptr;
    QAction* m_actHelp = nullptr;

    // GMS Target / Configuration / Knowledge Base toolbar controls
    QAction* m_actTargetGroup = nullptr;
    QComboBox* m_targetCombo = nullptr;
    QComboBox* m_configCombo = nullptr;
    QPushButton* m_manageConfigsBtn = nullptr;
    QAction* m_actKbGroup = nullptr;
    QLineEdit* m_kbSearchEdit = nullptr;

    // Menus needing dynamic updates
    QMenu* m_recentMenu = nullptr;
    QMenu* m_windowMenu = nullptr;
    QAction* m_actShowCompileForm = nullptr;
    QAction* m_actCascade = nullptr;
    QAction* m_actTile = nullptr;
    QAction* m_actCloseAll = nullptr;
};

} // namespace gmide

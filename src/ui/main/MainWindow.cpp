#include "ui/main/MainWindow.h"
#include "compiler/frontend/DnDTranspiler.h"
#include "compiler/frontend/GmlParser.h"
#include "core/LocalizationManager.h"
#include "core/ToolchainRunner.h"
#include "formats/ArchiveExtractor.h"
#include "formats/GmxBackend.h"
#include "formats/ProjectIO.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"
#include "ui/code/CodeEditorWidget.h"
#include "ui/code/GmlDictionary.h"
#include "ui/dialogs/ConfigManagerDialog.h"
#include "ui/dialogs/KeyBindingsDialog.h"
#include "ui/dialogs/KeyBindingsRuntime.h"
#include "ui/dialogs/PreferencesDialog.h"
#include "ui/dialogs/ProgressDialog.h"
#include "ui/dialogs/ProjectCheckWindows.h"
#include "ui/editors/BackgroundEditorForm.h"
#include "ui/editors/CodeActionEditorForm.h"
#include "ui/editors/DnDActionWidgets.h"
#include "ui/editors/ExtensionEditorForm.h"
#include "ui/editors/FontEditorForm.h"
#include "ui/editors/GameInfoEditorForm.h"
#include "ui/editors/GlobalGameSettingsDialog.h"
#include "ui/editors/IncludedFileEditorForm.h"
#include "ui/editors/MacrosEditorDialog.h"
#include "ui/editors/ObjectEditorForm.h"
#include "ui/editors/PathEditorForm.h"
#include "ui/editors/ResourceEditorWindow.h"
#include "ui/editors/RoomEditorForm.h"
#include "ui/editors/ScriptEditorForm.h"
#include "ui/editors/ShaderEditorForm.h"
#include "ui/editors/SoundEditorForm.h"
#include "ui/editors/SpriteEditorForm.h"
#include "ui/editors/TimelineEditorForm.h"
#include "ui/editors/TriggerEditorDialog.h"
#include "ui/main/CompileForm.h"
#include "ui/debugger/GmsDebuggerWindow.h"
#include "ui/main/WorkspaceWindowManager.h"

#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QDirIterator>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSplitter>
#include <QStandardPaths>
#include <QTimer>
#include <QToolBar>
#include <QTreeWidgetItem>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>
#include <functional>
#include <optional>

namespace gmide {

MainWindow::MainWindow(const AppSettings& settings, QWidget* parent)
    : QMainWindow(parent),
      m_settings(settings),
      m_profile(DialectFeatureProfile::forDialect(ProjectDialect::GMS14)),
      m_project(Project::createEmpty(ProjectDialect::GMS14)) {
    resize(1362, 821); // Exact GMS TMainForm default ClientWidth x ClientHeight
    setWindowIcon(SkinManager::instance().appIcon());
    setAcceptDrops(true);

    buildCentralWorkspace();
    buildMenus();
    buildToolbar();

    m_toolchain = new ToolchainRunner(this);
    connect(m_toolchain, &ToolchainRunner::outputLine, this, [this](const QString& line) {
        if (m_compileForm) m_compileForm->appendCompileLine(line);
    });
    connect(m_toolchain, &ToolchainRunner::statusChanged, this, [this](const QString& status) {
        if (m_compileForm) m_compileForm->setCompileStatus(status);
    });
    connect(m_toolchain, &ToolchainRunner::busyChanged, this, [this](bool) {
        updateToolchainActionStates();
    });
    connect(m_toolchain, &ToolchainRunner::finished, this, [this](bool success, int /*exitCode*/, const QString&) {
        updateToolchainActionStates();
        if (success && m_settings.closeCompileAfterExec && m_compileForm &&
            (m_toolchain->activeMode() == BuildMode::Run || m_toolchain->activeMode() == BuildMode::Debug)) {
            m_compileForm->setUserVisible(false);
        }
    });
    connect(m_toolchain, &ToolchainRunner::toolchainMissing, this, [this](ProjectDialect /*dialect*/, const QString& detail) {
        const auto reply = VclMessageBox::question(
            this,
            tr("Runtime Not Configured"),
            tr("%1\n\nWould you like to open Preferences to configure it now?").arg(detail),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::Yes);
        if (reply == QMessageBox::Yes) {
            onPreferences(5);
        }
    });
    connect(m_toolchain, &ToolchainRunner::debugSessionReady, this,
            [this](const QString& host, int port, const QString& yydebugPath, const QString& projectName) {
                if (!m_debuggerWindow) {
                    m_debuggerWindow = new GmsDebuggerWindow(m_settings, nullptr);
                    m_debuggerWindow->setWindowIcon(SkinManager::instance().appIcon());
                    connect(m_debuggerWindow, &GmsDebuggerWindow::stopTargetRequested,
                            this, &MainWindow::onStopGame);
                }
                m_debuggerWindow->startSession(host, port, yydebugPath, projectName);
            });
    connect(m_toolchain, &ToolchainRunner::debugSessionEnded, this, [this]() {
        if (m_debuggerWindow) {
            m_debuggerWindow->detachSession();
        }
    });
    updateToolchainActionStates();

    m_borderCtrl = new VclWindowBorderController(this, m_titleBar, true, this);
    m_borderCtrl->applyCurrentSkin();

    applySettings(m_settings);
    bindProjectToUi();
    if (m_debuggerWindow) {
        m_debuggerWindow->updateSettings(m_settings);
    }
    refreshRecentProjectsMenu();
    refreshAllIcons();

    connect(&SkinManager::instance(), &SkinManager::skinChanged, this, &MainWindow::onSkinChanged);

    // Restore saved window geometry if present
    QSettings st(QStringLiteral("GameMakerQt"), QStringLiteral("GameMakerIDE"));
    if (st.contains(QStringLiteral("MainWindow/Geometry"))) {
        restoreGeometry(st.value(QStringLiteral("MainWindow/Geometry")).toByteArray());
    }
    if (st.contains(QStringLiteral("MainWindow/Splitter"))) {
        m_splitter->restoreState(st.value(QStringLiteral("MainWindow/Splitter")).toByteArray());
    }
}

MainWindow::~MainWindow() {
    m_destroying = true;
    if (m_debuggerWindow) {
        m_debuggerWindow->detachSession();
        delete m_debuggerWindow;
        m_debuggerWindow = nullptr;
    }
    if (m_toolchain) {
        m_toolchain->stop();
    }
    if (m_borderCtrl) {
        removeEventFilter(m_borderCtrl);
    }
    for (const QString& tmpDir : m_importedExtTempDirs) {
        if (!tmpDir.isEmpty()) {
            QDir(tmpDir).removeRecursively();
        }
    }
    m_importedExtTempDirs.clear();
}

void MainWindow::buildCentralWorkspace() {
    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_splitter->setChildrenCollapsible(false);

    m_resourceTree = new ResourceTreeWidget(m_splitter);
    m_resourceTree->setMinimumWidth(180);

    // Right side stacks MDI Workspace above CompileForm (exact GMS layout:
    // ResourceTree + Search + YoYo logo span the full left height).
    m_rightSplitter = new QSplitter(Qt::Vertical, m_splitter);
    m_rightSplitter->setChildrenCollapsible(false);

    m_workspace = new WorkspaceWindowManager(m_rightSplitter);
    m_workspace->setBackground(QBrush(SkinManager::instance().colors().mdiBackground));

    m_compileForm = new CompileForm(m_rightSplitter, this, m_rightSplitter);

    m_rightSplitter->addWidget(m_workspace);
    m_rightSplitter->addWidget(m_compileForm);
    m_rightSplitter->setSizes({590, 170});
    m_rightSplitter->setStretchFactor(0, 1);
    m_rightSplitter->setStretchFactor(1, 0);

    m_splitter->addWidget(m_resourceTree);
    m_splitter->addWidget(m_rightSplitter);
    m_splitter->setSizes({245, 1117});
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);

    setCentralWidget(m_splitter);

    connect(m_workspace, &WorkspaceWindowManager::openWindowsChanged,
            this, &MainWindow::onRebuildWindowMenu);
    connect(m_workspace, &WorkspaceWindowManager::dirtyStateChanged,
            this, &MainWindow::updateWindowTitle);

    connect(m_resourceTree, &ResourceTreeWidget::createResourceRequested,
            this, &MainWindow::onCreateResource);
    connect(m_resourceTree, &ResourceTreeWidget::addExistingResourceRequested,
            this, &MainWindow::onAddExistingResource);
    connect(m_resourceTree, &ResourceTreeWidget::duplicateRequested,
            this, &MainWindow::onDuplicateResource);
    connect(m_resourceTree, &ResourceTreeWidget::createGroupRequested,
            this, &MainWindow::onCreateGroup);
    connect(m_resourceTree, &ResourceTreeWidget::deleteRequested,
            this, &MainWindow::onDeleteTreeItem);
    connect(m_resourceTree, &ResourceTreeWidget::resourceRenameAttempted,
            this, &MainWindow::onRenameResourceAttempted);
    connect(m_resourceTree, &ResourceTreeWidget::groupRenamed,
            this, &MainWindow::onTreeStructureChanged);
    connect(m_resourceTree, &ResourceTreeWidget::sortGroupRequested,
            m_resourceTree, &ResourceTreeWidget::sortGroupChildren);
    connect(m_resourceTree, &ResourceTreeWidget::treeStructureChanged,
            this, &MainWindow::onTreeStructureChanged);
    connect(m_resourceTree, &ResourceTreeWidget::checkReferencesRequested,
            this, &MainWindow::onCheckReferences);
    connect(m_resourceTree, &ResourceTreeWidget::openInExplorerRequested,
            this, &MainWindow::onOpenInExplorer);
    connect(m_resourceTree, &ResourceTreeWidget::externalFilesDropped,
            this, &MainWindow::onExternalFilesDropped);
    connect(m_resourceTree, &ResourceTreeWidget::openResourceRequested,
            this, &MainWindow::onOpenResource);
    connect(m_resourceTree, &ResourceTreeWidget::openSpecialNodeRequested,
            this, &MainWindow::onOpenSpecialNode);

    auto findExtByName = [this](const QString& extName) -> ExtensionResource* {
        for (auto& e : m_project.gmsExtensions) {
            if (e.name == extName) return &e;
        }
        return nullptr;
    };

    connect(m_resourceTree, &ResourceTreeWidget::openExtensionFileRequested, this,
            [this, findExtByName](const QString& extName, int fileIdx) {
                auto* ext = findExtByName(extName);
                if (!ext || fileIdx < 0 || fileIdx >= ext->files.size()) return;
                ExtensionFileDialog dlg(ext->files[fileIdx], m_project.activeConfigName, this);
                if (dlg.exec() == QDialog::Accepted) {
                    ext->files[fileIdx] = dlg.resultFile();
                    ext->rawXml.clear();
                    m_project.dirtyState.markResourceDirty(ResourceCategory::Extensions, ext->name);
                    m_resourceTree->updateResourceItem(ResourceCategory::Extensions, ext->name, ext->name);
                    markProjectDirty();
                }
            });
    connect(m_resourceTree, &ResourceTreeWidget::openExtensionFunctionRequested, this,
            [this, findExtByName](const QString& extName, int fileIdx, int funcIdx) {
                auto* ext = findExtByName(extName);
                if (!ext || fileIdx < 0 || fileIdx >= ext->files.size()) return;
                auto& f = ext->files[fileIdx];
                if (funcIdx < 0 || funcIdx >= f.functions.size()) return;
                ExtensionFunctionDialog dlg(f.functions[funcIdx], this);
                if (dlg.exec() == QDialog::Accepted) {
                    f.functions[funcIdx] = dlg.resultFunction();
                    ext->rawXml.clear();
                    m_project.dirtyState.markResourceDirty(ResourceCategory::Extensions, ext->name);
                    m_resourceTree->updateResourceItem(ResourceCategory::Extensions, ext->name, ext->name);
                    markProjectDirty();
                }
            });
    connect(m_resourceTree, &ResourceTreeWidget::openExtensionConstantRequested, this,
            [this, findExtByName](const QString& extName, int fileIdx, int constIdx) {
                auto* ext = findExtByName(extName);
                if (!ext || fileIdx < 0 || fileIdx >= ext->files.size()) return;
                auto& f = ext->files[fileIdx];
                if (constIdx < 0 || constIdx >= f.constants.size()) return;
                ExtensionConstantDialog dlg(f.constants[constIdx], this);
                if (dlg.exec() == QDialog::Accepted) {
                    f.constants[constIdx] = dlg.resultConstant();
                    ext->rawXml.clear();
                    m_project.dirtyState.markResourceDirty(ResourceCategory::Extensions, ext->name);
                    m_resourceTree->updateResourceItem(ResourceCategory::Extensions, ext->name, ext->name);
                    markProjectDirty();
                }
            });
    connect(m_resourceTree, &ResourceTreeWidget::addExtensionFileRequested, this,
            [this, findExtByName](const QString& extName) {
                auto* ext = findExtByName(extName);
                if (!ext) return;
                const QString path = QFileDialog::getOpenFileName(
                    this, tr("Add Extension File"), {},
                    tr("Extension Files (*.dll *.gml *.js *.so *.dylib *.jar *.m *.mm *.h *.cpp);;All Files (*.*)"));
                if (path.isEmpty()) return;
                ExtensionFile ef;
                ef.filename = QFileInfo(path).fileName();
                ef.origName = path;
                const QString lower = ef.filename.toLower();
                if (lower.endsWith(QStringLiteral(".gml"))) ef.kind = 2;
                else if (lower.endsWith(QStringLiteral(".js"))) ef.kind = 5;
                else if (lower.endsWith(QStringLiteral(".dll")) || lower.endsWith(QStringLiteral(".so")) ||
                         lower.endsWith(QStringLiteral(".dylib"))) ef.kind = 1;
                else ef.kind = 4;
                ExtensionFileDialog dlg(ef, m_project.activeConfigName, this);
                if (dlg.exec() == QDialog::Accepted) {
                    ext->files.append(dlg.resultFile());
                    ext->rawXml.clear();
                    m_project.dirtyState.markResourceDirty(ResourceCategory::Extensions, ext->name);
                    m_resourceTree->updateResourceItem(ResourceCategory::Extensions, ext->name, ext->name);
                    markProjectDirty();
                }
            });
    connect(m_resourceTree, &ResourceTreeWidget::addExtensionPlaceholderRequested, this,
            [this, findExtByName](const QString& extName, int kind) {
                auto* ext = findExtByName(extName);
                if (!ext) return;
                ExtensionFile ef;
                ef.kind = kind;
                const QString extSuffix = (kind == 2) ? QStringLiteral(".gml")
                                        : ((kind == 5) ? QStringLiteral(".js") : QStringLiteral(".ext"));
                ef.filename = QStringLiteral("placeholder_%1%2").arg(ext->files.size() + 1).arg(extSuffix);
                ExtensionFileDialog dlg(ef, m_project.activeConfigName, this);
                if (dlg.exec() == QDialog::Accepted) {
                    ext->files.append(dlg.resultFile());
                    ext->rawXml.clear();
                    m_project.dirtyState.markResourceDirty(ResourceCategory::Extensions, ext->name);
                    m_resourceTree->updateResourceItem(ResourceCategory::Extensions, ext->name, ext->name);
                    markProjectDirty();
                }
            });
    connect(m_resourceTree, &ResourceTreeWidget::openExtensionDirRequested, this,
            [this, findExtByName](const QString& extName) {
                QString dirPath;
                if (auto* ext = findExtByName(extName); ext && !ext->payloadSourceDir.isEmpty()) {
                    dirPath = ext->payloadSourceDir;
                } else if (!m_project.filePath.isEmpty()) {
                    dirPath = QFileInfo(m_project.filePath).dir().filePath(QStringLiteral("extensions/%1").arg(extName));
                }
                if (!dirPath.isEmpty() && QDir(dirPath).exists()) {
                    QDesktopServices::openUrl(QUrl::fromLocalFile(dirPath));
                } else if (!m_project.filePath.isEmpty()) {
                    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(m_project.filePath).absolutePath()));
                } else {
                    VclMessageBox::information(this, tr("Open Extension Directory"),
                                               tr("Save the project first before opening the extension directory."));
                }
            });
    connect(m_resourceTree, &ResourceTreeWidget::addExtensionFunctionRequested, this,
            [this, findExtByName](const QString& extName, int fileIdx) {
                auto* ext = findExtByName(extName);
                if (!ext || fileIdx < 0 || fileIdx >= ext->files.size()) return;
                ExtensionFunction fn;
                fn.name = QStringLiteral("new_function");
                ExtensionFunctionDialog dlg(fn, this);
                if (dlg.exec() == QDialog::Accepted) {
                    ext->files[fileIdx].functions.append(dlg.resultFunction());
                    ext->rawXml.clear();
                    m_project.dirtyState.markResourceDirty(ResourceCategory::Extensions, ext->name);
                    m_resourceTree->updateResourceItem(ResourceCategory::Extensions, ext->name, ext->name);
                    markProjectDirty();
                }
            });
    connect(m_resourceTree, &ResourceTreeWidget::addExtensionConstantRequested, this,
            [this, findExtByName](const QString& extName, int fileIdx) {
                auto* ext = findExtByName(extName);
                if (!ext || fileIdx < 0 || fileIdx >= ext->files.size()) return;
                ExtensionConstant c;
                c.name = QStringLiteral("NEW_MACRO");
                ExtensionConstantDialog dlg(c, this);
                if (dlg.exec() == QDialog::Accepted) {
                    ext->files[fileIdx].constants.append(dlg.resultConstant());
                    ext->rawXml.clear();
                    m_project.dirtyState.markResourceDirty(ResourceCategory::Extensions, ext->name);
                    m_resourceTree->updateResourceItem(ResourceCategory::Extensions, ext->name, ext->name);
                    markProjectDirty();
                }
            });
    connect(m_resourceTree, &ResourceTreeWidget::deleteExtensionFileRequested, this,
            [this, findExtByName](const QString& extName, int fileIdx) {
                auto* ext = findExtByName(extName);
                if (!ext || fileIdx < 0 || fileIdx >= ext->files.size()) return;
                const QString fname = ext->files[fileIdx].filename;
                if (VclMessageBox::question(this, tr("Confirm"),
                                            tr("Delete extension file '%1'?").arg(fname),
                                            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
                    return;
                }
                ext->files.removeAt(fileIdx);
                ext->rawXml.clear();
                m_project.dirtyState.markResourceDirty(ResourceCategory::Extensions, ext->name);
                m_resourceTree->updateResourceItem(ResourceCategory::Extensions, ext->name, ext->name);
                markProjectDirty();
            });
    connect(m_resourceTree, &ResourceTreeWidget::deleteExtensionFunctionRequested, this,
            [this, findExtByName](const QString& extName, int fileIdx, int funcIdx) {
                auto* ext = findExtByName(extName);
                if (!ext || fileIdx < 0 || fileIdx >= ext->files.size()) return;
                auto& f = ext->files[fileIdx];
                if (funcIdx < 0 || funcIdx >= f.functions.size()) return;
                if (VclMessageBox::question(this, tr("Confirm"),
                                            tr("Delete function '%1'?").arg(f.functions[funcIdx].name),
                                            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
                    return;
                }
                f.functions.removeAt(funcIdx);
                ext->rawXml.clear();
                m_project.dirtyState.markResourceDirty(ResourceCategory::Extensions, ext->name);
                m_resourceTree->updateResourceItem(ResourceCategory::Extensions, ext->name, ext->name);
                markProjectDirty();
            });
    connect(m_resourceTree, &ResourceTreeWidget::deleteExtensionConstantRequested, this,
            [this, findExtByName](const QString& extName, int fileIdx, int constIdx) {
                auto* ext = findExtByName(extName);
                if (!ext || fileIdx < 0 || fileIdx >= ext->files.size()) return;
                auto& f = ext->files[fileIdx];
                if (constIdx < 0 || constIdx >= f.constants.size()) return;
                if (VclMessageBox::question(this, tr("Confirm"),
                                            tr("Delete macro '%1'?").arg(f.constants[constIdx].name),
                                            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
                    return;
                }
                f.constants.removeAt(constIdx);
                ext->rawXml.clear();
                m_project.dirtyState.markResourceDirty(ResourceCategory::Extensions, ext->name);
                m_resourceTree->updateResourceItem(ResourceCategory::Extensions, ext->name, ext->name);
                markProjectDirty();
            });
}

void MainWindow::buildMenus() {
    auto* headerHost = new QWidget(this);
    auto* headerLay = new QVBoxLayout(headerHost);
    headerLay->setContentsMargins(0, 0, 0, 0);
    headerLay->setSpacing(0);

    m_titleBar = new VclTitleBar(this, VclTitleBar::AllButtons, false, headerHost);
    m_menuBar = new QMenuBar(headerHost);
    m_menuBar->setNativeMenuBar(false);
    headerLay->addWidget(m_titleBar, 0);
    headerLay->addWidget(m_menuBar, 0);
    setMenuWidget(headerHost);

    // --- File menu (matches TMainForm.json 1:1) ---
    QMenu* fileMenu = m_menuBar->addMenu(tr("&File"));

    QMenu* newSubMenu = fileMenu->addMenu(tr("&New Project"));
    m_actNew = newSubMenu->menuAction();
    connect(newSubMenu->addAction(tr("GameMaker: Studio 1.4 (.project.gmx)")), &QAction::triggered,
            this, [this]() { onNewProject(ProjectDialect::GMS14); });
    connect(newSubMenu->addAction(tr("GameMaker 8.2 (.gm82)")), &QAction::triggered,
            this, [this]() { onNewProject(ProjectDialect::GM82); });
    connect(newSubMenu->addAction(tr("GameMaker 8.1 (.gm81)")), &QAction::triggered,
            this, [this]() { onNewProject(ProjectDialect::GM81); });
    connect(newSubMenu->addAction(tr("Game Maker 8.0 (.gmk)")), &QAction::triggered,
            this, [this]() { onNewProject(ProjectDialect::GM80); });

    m_actNewToolbar = new QAction(tr("New"), this);
    m_actNewToolbar->setToolTip(tr("Create a new game"));
    connect(m_actNewToolbar, &QAction::triggered, this, [this]() { onNewProject(m_profile.dialect); });

    m_actOpen = fileMenu->addAction(tr("&Open Project..."), QKeySequence::Open, this, &MainWindow::onOpenProject);
    QAction* actImportProj = fileMenu->addAction(tr("&Import Project..."), QKeySequence(Qt::CTRL | Qt::Key_I), this, &MainWindow::onOpenProject);

    m_recentMenu = fileMenu->addMenu(tr("&Recent Projects"));

    fileMenu->addSeparator();
    m_actSave = fileMenu->addAction(tr("&Save"), QKeySequence::Save, this, &MainWindow::onSaveProject);
    m_actSaveAs = fileMenu->addAction(tr("Save &As..."), this, &MainWindow::onSaveProjectAs);
    QAction* actSaveAll = fileMenu->addAction(tr("Sa&ve All"), this, &MainWindow::onSaveProject);
    QAction* actExportProj = fileMenu->addAction(tr("Export Project..."), this, &MainWindow::onSaveProjectAs);
    fileMenu->addSeparator();
    m_actCreateExec = fileMenu->addAction(tr("&Create Application..."), this, &MainWindow::onCreateExecutable);
    fileMenu->addSeparator();
    m_actPreferences = fileMenu->addAction(tr("&Preferences..."), this, [this]() { onPreferences(-1); });
    fileMenu->addSeparator();
    m_actExit = fileMenu->addAction(tr("E&xit"), QKeySequence(Qt::ALT | Qt::Key_F4), this, &QWidget::close);

    // --- Edit menu (exact TMainForm.json items & icons) ---
    QMenu* editMenu = m_menuBar->addMenu(tr("&Edit"));
    m_actEditCreate = editMenu->addAction(tr("&Create"), this, [this]() {
        const ResourceCategory cat = m_resourceTree->selectedCategory();
        if (cat == ResourceCategory::GameInfo || cat == ResourceCategory::GlobalSettings) {
            return;
        }
        onCreateResource(cat, m_resourceTree->targetGroupForSelection(cat));
    });
    m_actEditDuplicate = editMenu->addAction(tr("D&uplicate"), QKeySequence(Qt::ALT | Qt::Key_Insert), this, [this]() {
        if (m_resourceTree->isSelectedResource()) {
            const ResourceCategory cat = m_resourceTree->selectedCategory();
            onDuplicateResource(cat, m_resourceTree->selectedResourceName(), m_resourceTree->targetGroupForSelection(cat));
        }
    });
    editMenu->addSeparator();
    m_actEditCreateGroup = editMenu->addAction(tr("Create &Group"), QKeySequence(Qt::SHIFT | Qt::Key_Insert), this, [this]() {
        const ResourceCategory cat = m_resourceTree->selectedCategory();
        if (cat == ResourceCategory::GameInfo || cat == ResourceCategory::GlobalSettings) {
            return;
        }
        onCreateGroup(cat, m_resourceTree->targetGroupForSelection(cat));
    });
    editMenu->addSeparator();
    m_actEditDelete = editMenu->addAction(tr("&Delete"), QKeySequence(Qt::SHIFT | Qt::Key_Delete), this, [this]() {
        if (QTreeWidgetItem* item = m_resourceTree->selectedItem()) {
            onDeleteTreeItem(item);
        }
    });
    editMenu->addSeparator();
    m_actEditRename = editMenu->addAction(tr("&Rename"), QKeySequence(Qt::Key_F2), this, [this]() {
        if (QTreeWidgetItem* item = m_resourceTree->selectedItem()) {
            m_resourceTree->beginInlineRename(item);
        }
    });
    editMenu->addSeparator();
    m_actEditProperties = editMenu->addAction(tr("&Properties..."), QKeySequence(Qt::ALT | Qt::Key_Return), this, [this]() {
        if (m_resourceTree->isSelectedResource()) {
            onOpenResource(m_resourceTree->selectedCategory(), m_resourceTree->selectedResourceName());
        } else if (m_resourceTree->isSelectedSpecialLeaf()) {
            onOpenSpecialNode(m_resourceTree->selectedCategory());
        }
    });
    editMenu->addSeparator();
    m_actEditFindResource = editMenu->addAction(tr("&Find Resource..."), QKeySequence(Qt::CTRL | Qt::Key_R),
                                                this, &MainWindow::onFindResource);
    QAction* actExpandTree = editMenu->addAction(tr("&Expand Resource Tree"), m_resourceTree, &ResourceTreeWidget::expandAllNodes);
    QAction* actCollapseTree = editMenu->addAction(tr("C&ollapse Resource Tree"), m_resourceTree, &ResourceTreeWidget::collapseAllNodes);
    editMenu->addSeparator();
    m_actEditShowObjInfo = editMenu->addAction(tr("Show &Object Information"), this, &MainWindow::onShowAllObjectInfo);

    // --- Window menu ---
    m_windowMenu = m_menuBar->addMenu(tr("&Window"));
    m_actCascade = m_windowMenu->addAction(tr("C&ascade"), m_workspace, &WorkspaceWindowManager::cascadeAllWindows);
    m_actTile = m_windowMenu->addAction(tr("&Tile"), m_workspace, &WorkspaceWindowManager::tileAllWindows);
    m_windowMenu->addSeparator();
    m_actShowCompileForm = m_windowMenu->addAction(tr("&Show Compile Form"));
    m_actShowCompileForm->setCheckable(true);
    connect(m_actShowCompileForm, &QAction::triggered, m_compileForm, &CompileForm::setUserVisible);
    connect(m_compileForm, &CompileForm::userVisibilityChanged, m_actShowCompileForm, &QAction::setChecked);
    QAction* actToggleFloatCompile = m_windowMenu->addAction(tr("Float / Dock Compile Form"));
    connect(actToggleFloatCompile, &QAction::triggered, this, [this]() {
        m_compileForm->setUserVisible(true);
        m_compileForm->setFloating(!m_compileForm->isFloating());
    });
    m_windowMenu->addSeparator();
    m_actCloseAll = m_windowMenu->addAction(tr("&Close All"), m_workspace, &WorkspaceWindowManager::closeAllEditors);
    m_windowMenu->addSeparator();

    // --- Resources menu ---
    QMenu* resMenu = m_menuBar->addMenu(tr("&Resources"));
    auto wireCreate = [&](QAction* act, ResourceCategory cat) {
        connect(act, &QAction::triggered, this, [this, cat]() {
            onCreateResource(cat, m_resourceTree->targetGroupForSelection(cat));
        });
    };
    m_actAddSprite = resMenu->addAction(tr("Create &Sprite"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_S));
    m_actAddSound = resMenu->addAction(tr("Create So&und"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_U));
    m_actAddBackground = resMenu->addAction(tr("Create &Background"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_B));
    m_actAddPath = resMenu->addAction(tr("Create &Path"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_P));
    m_actAddScript = resMenu->addAction(tr("Create S&cript"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_C));
    m_actAddShader = resMenu->addAction(tr("Create Sh&ader"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_A));
    m_actAddFont = resMenu->addAction(tr("Create &Font"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_F));
    m_actAddTimeline = resMenu->addAction(tr("Create &Time Line"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_T));
    m_actAddObject = resMenu->addAction(tr("Create &Object"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_O));
    m_actAddRoom = resMenu->addAction(tr("Create &Room"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_R));
    m_actAddTrigger = resMenu->addAction(tr("Define &Triggers..."));

    wireCreate(m_actAddSprite, ResourceCategory::Sprites);
    wireCreate(m_actAddSound, ResourceCategory::Sounds);
    wireCreate(m_actAddBackground, ResourceCategory::Backgrounds);
    wireCreate(m_actAddPath, ResourceCategory::Paths);
    wireCreate(m_actAddScript, ResourceCategory::Scripts);
    wireCreate(m_actAddShader, ResourceCategory::Shaders);
    wireCreate(m_actAddFont, ResourceCategory::Fonts);
    wireCreate(m_actAddTimeline, ResourceCategory::Timelines);
    wireCreate(m_actAddObject, ResourceCategory::Objects);
    wireCreate(m_actAddRoom, ResourceCategory::Rooms);
    connect(m_actAddTrigger, &QAction::triggered, this, [this]() { onEditTriggers(); });

    resMenu->addSeparator();
    m_actGameOptions = resMenu->addAction(tr("Change &Global Game Settings"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_G),
                                          this, [this]() { onOpenSpecialNode(ResourceCategory::GlobalSettings); });
    resMenu->addSeparator();
    m_actMacrosOrConstants = resMenu->addAction(tr("Define Macros..."), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_N),
                                                this, &MainWindow::onEditMacros);
    m_actIncludedFiles = resMenu->addAction(tr("Inc&luded Files..."), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_L),
                                            this, &MainWindow::onManageIncludedFiles);
    m_actExtensionPackages = resMenu->addAction(tr("Select &Extension Packages..."),
                                                this, [this]() { onOpenSpecialNode(ResourceCategory::Extensions); });

    // --- Scripts menu ---
    QMenu* scriptsMenu = m_menuBar->addMenu(tr("&Scripts"));
    QAction* actBuiltInVars = scriptsMenu->addAction(tr("Show Built-in &Variables"), this, &MainWindow::onShowBuiltInVariables);
    QAction* actBuiltInFuncs = scriptsMenu->addAction(tr("Show Built-in &Functions"), this, &MainWindow::onShowBuiltInFunctions);
    QAction* actExtFuncs = scriptsMenu->addAction(tr("Show &Extension Functions"), this, &MainWindow::onShowExtensionFunctions);
    QAction* actShowConsts = scriptsMenu->addAction(tr("Show &Constants"), this, &MainWindow::onShowConstants);
    scriptsMenu->addSeparator();
    QAction* actShowResNames = scriptsMenu->addAction(tr("&Show Resource Names"), this, &MainWindow::onShowResourceNames);
    QAction* actSearchScripts = scriptsMenu->addAction(
        tr("S&earch in Scripts..."), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F),
        this, &MainWindow::onSearchInScripts);
    actSearchScripts->setShortcutContext(Qt::ApplicationShortcut);
    scriptsMenu->addSeparator();
    QAction* actCheckResNames = scriptsMenu->addAction(tr("Check &Resource Names"), this, &MainWindow::onCheckResourceNames);
    QAction* actCheckAllScripts = scriptsMenu->addAction(tr("Check &All Scripts"), this, &MainWindow::onCheckAllScripts);
    scriptsMenu->addSeparator();
    QAction* actClearBreakpoints = scriptsMenu->addAction(tr("Clear All Breakpoints"), this, [this]() {
        if (m_debuggerWindow) {
            m_debuggerWindow->clearAllBreakpoints();
        }
    });
    QAction* actClearBookmarks = scriptsMenu->addAction(tr("Clear All Bookmarks"), this, &MainWindow::onClearAllBookmarks);

    // --- Run menu ---
    QMenu* runMenu = m_menuBar->addMenu(tr("R&un"));
    m_actRun = runMenu->addAction(tr("&Run normally"), QKeySequence(Qt::Key_F5), this, [this]() { onRunGame(false); });
    m_actRun->setShortcutContext(Qt::WindowShortcut);
    m_actDebug = runMenu->addAction(tr("Run in &Debug mode"), QKeySequence(Qt::Key_F6), this, [this]() { onRunGame(true); });
    m_actDebug->setShortcutContext(Qt::WindowShortcut);
    m_actStop = runMenu->addAction(tr("&Stop"), this, &MainWindow::onStopGame);
    m_actClean = runMenu->addAction(tr("&Clean build"), QKeySequence(Qt::Key_F7), this, &MainWindow::onCleanBuild);
    runMenu->addSeparator();
    QAction* actConfigMgr = runMenu->addAction(tr("Configuration Manager..."), this, &MainWindow::onManageConfigurations);

    // --- Help menu ---
    QMenu* helpMenu = m_menuBar->addMenu(tr("&Help"));
    m_actHelp = helpMenu->addAction(tr("Open the &Manual"), QKeySequence(Qt::Key_F1));
    helpMenu->addSeparator();
    helpMenu->addAction(tr("Key Bindings..."), this, [this]() {
        KeyBindingsDialog dlg(this);
        dlg.exec();
    });
    helpMenu->addSeparator();
    helpMenu->addAction(tr("&About GameMaker-Qt..."), this, &MainWindow::onAbout);

    // Bind MainWindow menus & actions to customizable GMS 1.4 KeyBindings ("MainForm")
    {
        auto& kb = KeyBindingsRuntime::instance();
        const QString f = QStringLiteral("MainForm");
        kb.bindMenu(f, QStringLiteral("File1"), fileMenu);
        kb.bindMenu(f, QStringLiteral("New1"), newSubMenu);
        kb.bindAction(f, QStringLiteral("New1"), m_actNewToolbar, true, false, QKeySequence::New);
        kb.bindAction(f, QStringLiteral("Open1"), m_actOpen);
        kb.bindAction(f, QStringLiteral("Import1"), actImportProj);
        kb.bindMenu(f, QStringLiteral("RecentFiles1"), m_recentMenu);
        kb.bindAction(f, QStringLiteral("Save1"), m_actSave);
        kb.bindAction(f, QStringLiteral("SaveAs1"), m_actSaveAs);
        kb.bindAction(f, QStringLiteral("SaveAll1"), actSaveAll);
        kb.bindAction(f, QStringLiteral("ExportProject1"), actExportProj);
        kb.bindAction(f, QStringLiteral("Createstandalone1"), m_actCreateExec);
        kb.bindAction(f, QStringLiteral("Preferences1"), m_actPreferences);
        kb.bindAction(f, QStringLiteral("Exit1"), m_actExit);

        kb.bindMenu(f, QStringLiteral("Edit1"), editMenu);
        kb.bindAction(f, QStringLiteral("Add3"), m_actEditCreate);
        kb.bindAction(f, QStringLiteral("Duplicate2"), m_actEditDuplicate);
        kb.bindAction(f, QStringLiteral("AddGroup2"), m_actEditCreateGroup);
        kb.bindAction(f, QStringLiteral("Delete2"), m_actEditDelete);
        kb.bindAction(f, QStringLiteral("Rename2"), m_actEditRename);
        kb.bindAction(f, QStringLiteral("Properties2"), m_actEditProperties);
        kb.bindAction(f, QStringLiteral("FindResource1"), m_actEditFindResource);
        kb.bindAction(f, QStringLiteral("ExpandResourceTree1"), actExpandTree);
        kb.bindAction(f, QStringLiteral("CollapseResourceTree1"), actCollapseTree);
        kb.bindAction(f, QStringLiteral("ShowObjectInformation1"), m_actEditShowObjInfo);

        kb.bindMenu(f, QStringLiteral("Window1"), m_windowMenu);
        kb.bindAction(f, QStringLiteral("Cascade1"), m_actCascade);
        kb.bindAction(f, QStringLiteral("ShowCompileForm1"), m_actShowCompileForm);
        kb.bindAction(f, QStringLiteral("CloseAll1"), m_actCloseAll);

        kb.bindMenu(f, QStringLiteral("Add2"), resMenu);
        kb.bindAction(f, QStringLiteral("AddSprite1"), m_actAddSprite);
        kb.bindAction(f, QStringLiteral("AddSound1"), m_actAddSound);
        kb.bindAction(f, QStringLiteral("AddBackground1"), m_actAddBackground);
        kb.bindAction(f, QStringLiteral("AddPath1"), m_actAddPath);
        kb.bindAction(f, QStringLiteral("AddScript1"), m_actAddScript);
        kb.bindAction(f, QStringLiteral("CreateShader1"), m_actAddShader);
        kb.bindAction(f, QStringLiteral("AddFont1"), m_actAddFont);
        kb.bindAction(f, QStringLiteral("AddTimeLine1"), m_actAddTimeline);
        kb.bindAction(f, QStringLiteral("AddObject1"), m_actAddObject);
        kb.bindAction(f, QStringLiteral("AddRoom1"), m_actAddRoom);
        kb.bindAction(f, QStringLiteral("ChangeGameOptions1"), m_actGameOptions);
        kb.bindAction(f, QStringLiteral("DefineConstants1"), m_actMacrosOrConstants);
        kb.bindAction(f, QStringLiteral("IncludedFiles1"), m_actIncludedFiles);

        kb.bindMenu(f, QStringLiteral("Scripts1"), scriptsMenu);
        kb.bindAction(f, QStringLiteral("ShowBuiltinVariables1"), actBuiltInVars);
        kb.bindAction(f, QStringLiteral("ShowBuiltinFunctions1"), actBuiltInFuncs);
        kb.bindAction(f, QStringLiteral("ShowExtensionFunctions1"), actExtFuncs);
        kb.bindAction(f, QStringLiteral("ShowConstants1"), actShowConsts);
        kb.bindAction(f, QStringLiteral("ShowResourceNames1"), actShowResNames);
        kb.bindAction(f, QStringLiteral("SearchinScripts1"), actSearchScripts);
        kb.bindAction(f, QStringLiteral("CheckResourceNames1"), actCheckResNames);
        kb.bindAction(f, QStringLiteral("CheckAllScripts1"), actCheckAllScripts);
        kb.bindAction(f, QStringLiteral("ClearAllBreakpoints1"), actClearBreakpoints);
        kb.bindAction(f, QStringLiteral("ClearAllBookmarks1"), actClearBookmarks);

        kb.bindMenu(f, QStringLiteral("Play1"), runMenu);
        kb.bindAction(f, QStringLiteral("Run1"), m_actRun);
        kb.bindAction(f, QStringLiteral("Debug1"), m_actDebug);
        kb.bindAction(f, QStringLiteral("Cleanbuild1"), m_actClean);
        kb.bindAction(f, QStringLiteral("ConfigurationManager1"), actConfigMgr);

        kb.bindMenu(f, QStringLiteral("Help1"), helpMenu);
        kb.bindAction(f, QStringLiteral("Contents1"), m_actHelp);
    }

    // Share IDE-wide shortcut actions with pop-out resource/code editor windows and floating CompileForm
    // so Ctrl+S, F5, F6, F7, Ctrl+O, Ctrl+R, Shift+Ctrl+* work regardless of which editor window has focus,
    // while avoiding conflicts with GmsDebuggerWindow (F5 Continue) or modal dialogs (ImageEditor Ctrl+S).
    const QList<QAction*> sharedEditorActions = {
        m_actNewToolbar,
        m_actSave,
        m_actOpen,
        m_actCreateExec,
        m_actRun,
        m_actDebug,
        m_actClean,
        m_actEditFindResource,
        m_actAddSprite,
        m_actAddSound,
        m_actAddBackground,
        m_actAddPath,
        m_actAddScript,
        m_actAddShader,
        m_actAddFont,
        m_actAddTimeline,
        m_actAddObject,
        m_actAddRoom,
        m_actGameOptions,
        m_actMacrosOrConstants,
        m_actIncludedFiles,
        m_actHelp,
    };
    if (m_workspace) {
        m_workspace->setSharedPopOutActions(sharedEditorActions);
    }
    if (m_compileForm) {
        auto syncCompileDockShortcuts = [this, sharedEditorActions](bool floating) {
            if (!m_compileForm) return;
            for (QAction* act : sharedEditorActions) {
                if (!act) continue;
                if (floating) {
                    m_compileForm->addAction(act);
                } else {
                    m_compileForm->removeAction(act);
                }
            }
        };
        connect(m_compileForm, &CompileForm::floatingChanged, this, syncCompileDockShortcuts);
        if (m_compileForm->isFloating()) {
            syncCompileDockShortcuts(true);
        }
    }
}

void MainWindow::buildToolbar() {
    m_mainToolBar = addToolBar(tr("Main Toolbar"));
    m_mainToolBar->setObjectName(QStringLiteral("MainToolBar"));
    m_mainToolBar->setMovable(false);
    m_mainToolBar->setFloatable(false);
    m_mainToolBar->setIconSize(QSize(16, 16));
    m_mainToolBar->setFixedHeight(27);

    m_mainToolBar->addAction(m_actNewToolbar);
    m_mainToolBar->addAction(m_actOpen);
    m_mainToolBar->addAction(m_actSave);
    m_mainToolBar->addSeparator();
    m_mainToolBar->addAction(m_actCreateExec);
    m_mainToolBar->addSeparator();
    m_mainToolBar->addAction(m_actRun);
    m_mainToolBar->addAction(m_actDebug);
    m_mainToolBar->addAction(m_actStop);
    m_mainToolBar->addAction(m_actClean);
    m_mainToolBar->addSeparator();
    m_mainToolBar->addAction(m_actAddSprite);
    m_mainToolBar->addAction(m_actAddSound);
    m_mainToolBar->addAction(m_actAddBackground);
    m_mainToolBar->addAction(m_actAddPath);
    m_mainToolBar->addAction(m_actAddScript);
    m_mainToolBar->addAction(m_actAddShader);
    m_mainToolBar->addAction(m_actAddFont);
    m_mainToolBar->addAction(m_actAddTimeline);
    m_mainToolBar->addAction(m_actAddObject);
    m_mainToolBar->addAction(m_actAddRoom);
    m_mainToolBar->addSeparator();
    m_mainToolBar->addAction(m_actGameOptions);
    m_mainToolBar->addSeparator();
    m_mainToolBar->addAction(m_actHelp);

    auto makeTbSep = [](QWidget* parentW) {
        auto* line = new QFrame(parentW);
        line->setFixedSize(1, 17);
        line->setStyleSheet(QStringLiteral("background-color: #606060;"));
        return line;
    };

    auto* targetHost = new QWidget(m_mainToolBar);
    targetHost->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    auto* targetLay = new QHBoxLayout(targetHost);
    targetLay->setContentsMargins(4, 0, 4, 0);
    targetLay->setSpacing(6);

    targetLay->addWidget(makeTbSep(targetHost));
    targetLay->addWidget(new QLabel(tr("Target:"), targetHost));
    m_targetCombo = new QComboBox(targetHost);
    m_targetCombo->setFixedSize(157, 21);
    m_targetCombo->addItems({
        QStringLiteral("Windows"),
        QStringLiteral("Mac OS X"),
        QStringLiteral("Ubuntu (Linux)"),
    });
#if defined(Q_OS_MACOS)
    m_targetCombo->setCurrentText(QStringLiteral("Mac OS X"));
#elif defined(Q_OS_UNIX)
    m_targetCombo->setCurrentText(QStringLiteral("Ubuntu (Linux)"));
#else
    m_targetCombo->setCurrentText(QStringLiteral("Windows"));
#endif
    targetLay->addWidget(m_targetCombo);

    targetLay->addWidget(makeTbSep(targetHost));
    targetLay->addWidget(new QLabel(tr("Configuration:"), targetHost));
    m_configCombo = new QComboBox(targetHost);
    m_configCombo->setFixedSize(145, 21);
    m_configCombo->addItem(QStringLiteral("Default"));
    connect(m_configCombo, &QComboBox::currentTextChanged, this, [this](const QString& cfg) {
        if (!cfg.isEmpty() && m_project.activeConfigName != cfg) {
            m_project.activeConfigName = cfg;
            if (m_profile.hasMacros) {
                m_resourceTree->rebuildCategory(ResourceCategory::Macros);
            }
        }
    });
    targetLay->addWidget(m_configCombo);

    targetLay->addWidget(makeTbSep(targetHost));
    m_manageConfigsBtn = new QPushButton(tr("Manage"), targetHost);
    m_manageConfigsBtn->setFixedSize(52, 22);
    connect(m_manageConfigsBtn, &QPushButton::clicked, this, &MainWindow::onManageConfigurations);
    targetLay->addWidget(m_manageConfigsBtn);

    m_actTargetGroup = m_mainToolBar->addWidget(targetHost);

    auto* spacer = new QWidget(m_mainToolBar);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_mainToolBar->addWidget(spacer);

    auto* kbHost = new QWidget(m_mainToolBar);
    kbHost->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    auto* kbLay = new QHBoxLayout(kbHost);
    kbLay->setContentsMargins(4, 0, 4, 0);
    kbLay->setSpacing(4);
    auto* kbLbl = new QLabel(tr("Knowledge Base:"), kbHost);
    kbLbl->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    kbLay->addWidget(kbLbl);
    m_kbSearchEdit = new QLineEdit(kbHost);
    m_kbSearchEdit->setFixedSize(172, 19);
    m_kbSearchEdit->setToolTip(tr("Search Knowledgebase"));
    kbLay->addWidget(m_kbSearchEdit);
    m_actKbGroup = m_mainToolBar->addWidget(kbHost);
}

void MainWindow::setProjectDialect(ProjectDialect dialect) {
    m_project = Project::createEmpty(dialect);
    bindProjectToUi();
}

void MainWindow::applyDialectToUi() {
    m_actAddShader->setVisible(m_profile.hasShaders);
    m_actAddTrigger->setVisible(m_profile.hasTriggers);
    m_actExtensionPackages->setVisible(!m_profile.hasEmbeddedExtensions);
    m_actMacrosOrConstants->setText(m_profile.hasMacros ? tr("Define Macros...") : tr("Define &Constants..."));

    m_actStop->setVisible(true);
    m_actClean->setVisible(true);
    m_actTargetGroup->setVisible(m_profile.hasConfigsAndTargets);
    m_actKbGroup->setVisible(m_profile.hasConfigsAndTargets);

    if (!m_profile.hasCompileDock) {
        m_compileForm->setUserVisible(false);
    } else if (m_settings.showCompileFormOnStartup) {
        m_compileForm->setUserVisible(true);
    }
}

void MainWindow::bindProjectToUi() {
    m_profile = DialectFeatureProfile::forDialect(m_project.dialect);
    applyDialectToUi();
    m_resourceTree->applyDialectProfile(m_profile);
    m_resourceTree->bindProject(&m_project);

    // Populate GMS Configurations combobox
    m_configCombo->blockSignals(true);
    m_configCombo->clear();
    for (const auto& cfg : m_project.gmsConfigs) {
        m_configCombo->addItem(cfg.name);
    }
    if (m_configCombo->count() == 0) {
        m_configCombo->addItem(QStringLiteral("Default"));
    }
    const int idx = m_configCombo->findText(m_project.activeConfigName);
    m_configCombo->setCurrentIndex(idx >= 0 ? idx : 0);
    m_configCombo->blockSignals(false);

    updateWindowTitle();
}

void MainWindow::applySettings(const AppSettings& settings) {
    m_settings = settings;
    m_workspace->setPopOutMode(m_settings.enablePopOutWindows);
    m_resourceTree->setBigIcons(m_settings.bigResourceTreeIcons);
    m_resourceTree->setDisableThumbnails(m_settings.disableThumbnailGeneration);
    m_resourceTree->setSearchPanelVisible(m_settings.showFilterTreeOptions);
    m_resourceTree->setLogoVisible(!m_settings.hideYoYoLogo);
    m_compileForm->setUserVisible(m_profile.hasCompileDock && m_settings.showCompileFormOnStartup);
    if (m_workspace) {
        for (ResourceEditorWindow* ed : m_workspace->openEditors()) {
            if (auto* sc = qobject_cast<ScriptEditorForm*>(ed)) {
                sc->applySkinAndSettings(m_settings);
            } else if (auto* ca = qobject_cast<CodeActionEditorForm*>(ed)) {
                ca->applySkinAndSettings(m_settings);
            }
        }
    }
    if (m_debuggerWindow) {
        m_debuggerWindow->updateSettings(m_settings);
    }
    refreshRecentProjectsMenu();
}

void MainWindow::refreshRecentProjectsMenu() {
    if (!m_recentMenu) {
        return;
    }
    m_recentMenu->clear();
    if (!m_settings.showRecentGames || m_settings.recentProjects.isEmpty()) {
        m_recentMenu->addAction(tr("(Empty)"))->setEnabled(false);
        return;
    }
    for (const QString& path : m_settings.recentProjects) {
        QAction* act = m_recentMenu->addAction(QDir::toNativeSeparators(path));
        connect(act, &QAction::triggered, this, [this, path]() {
            openProjectFile(path);
        });
    }
    m_recentMenu->addSeparator();
    QAction* clearAct = m_recentMenu->addAction(tr("Clear Recent List"));
    connect(clearAct, &QAction::triggered, this, [this]() {
        m_settings.recentProjects.clear();
        m_settings.save();
        if (m_debuggerWindow) {
        m_debuggerWindow->updateSettings(m_settings);
    }
    refreshRecentProjectsMenu();
    });
}

void MainWindow::recordRecentProject(const QString& path) {
    const QString norm = QFileInfo(path).absoluteFilePath();
    m_settings.recentProjects.removeAll(norm);
    m_settings.recentProjects.prepend(norm);
    while (m_settings.recentProjects.size() > 12) {
        m_settings.recentProjects.removeLast();
    }
    m_settings.save();
    if (m_debuggerWindow) {
        m_debuggerWindow->updateSettings(m_settings);
    }
    refreshRecentProjectsMenu();
}

bool MainWindow::confirmDiscardUnsavedChanges() {
    if (!m_workspace->closeAllEditors()) {
        return false;
    }
    if (!m_project.dirty) {
        return true;
    }
    const auto reply = VclMessageBox::question(
        this,
        tr("Confirm"),
        tr("Game has been changed. Save Changes?"),
        QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel,
        QMessageBox::Yes);
    if (reply == QMessageBox::Cancel) {
        return false;
    }
    if (reply == QMessageBox::Yes) {
        onSaveProject();
        return !m_project.dirty;
    }
    return true;
}

bool MainWindow::openProjectFile(const QString& path) {
    if (path.isEmpty() || !confirmDiscardUnsavedChanges()) {
        return false;
    }

    ProjectDialect detectedDialect = ProjectDialect::GMS14;
    ProjectIO::detectDialectFromPath(path, detectedDialect);
    QWidget* hostParent = isVisible() ? this : nullptr;
    ProgressDialog progressDlg(ProgressDialog::formatTitle(path, detectedDialect, false), hostParent);
    progressDlg.setProgress(0, QFileInfo(path).fileName(), true);

    Project loaded;
    ProjectIoOptions opts;
    opts.gmkLegacyEncoding = m_settings.gmkLegacyEncoding;
    opts.onProgress = [&progressDlg](int pct, const QString& label) {
        progressDlg.setProgress(qBound(0, (pct * 95) / 100, 95), label);
    };
    const ProjectIoResult res = ProjectIO::loadProject(path, loaded, opts);
    if (!res.ok) {
        progressDlg.finishAndClose();
        VclMessageBox::critical(this, tr("Open Project Failed"), res.errorMessage);
        m_compileForm->appendCompileLine(tr("ERROR: %1").arg(res.errorMessage));
        return false;
    }

    progressDlg.setProgress(97, tr("Building resource tree..."), true);
    m_project = std::move(loaded);
    bindProjectToUi();
    recordRecentProject(m_project.filePath);
    progressDlg.setProgress(100, tr("Done"), true);
    progressDlg.finishAndClose();

    m_compileForm->appendCompileLine(
        tr("Loaded %1 (%2): %3 sprites, %4 sounds, %5 backgrounds, %6 paths, %7 scripts, "
           "%8 shaders, %9 fonts, %10 timelines, %11 objects, %12 rooms, %13 triggers, "
           "%14 macros, %15 included files, %16 extensions.")
            .arg(QFileInfo(m_project.filePath).fileName(),
                 DialectFeatureProfile::displayName(m_project.dialect))
            .arg(m_project.sprites.activeCount())
            .arg(m_project.sounds.activeCount())
            .arg(m_project.backgrounds.activeCount())
            .arg(m_project.paths.activeCount())
            .arg(m_project.scripts.activeCount())
            .arg(m_project.shaders.activeCount())
            .arg(m_project.fonts.activeCount())
            .arg(m_project.timelines.activeCount())
            .arg(m_project.objects.activeCount())
            .arg(m_project.rooms.activeCount())
            .arg(m_project.triggers.activeCount())
            .arg(m_project.macros.size())
            .arg(m_project.includedFiles.size())
            .arg(m_project.gmsExtensions.size() + m_project.gm8ExtensionPackages.size()));

    for (const QString& w : res.warnings) {
        m_compileForm->appendCompileLine(tr("WARNING: %1").arg(w));
    }
    return true;
}

void MainWindow::syncAllTreesToProject() {
    const QList<ResourceCategory> cats = {
        ResourceCategory::Sprites, ResourceCategory::Sounds, ResourceCategory::Backgrounds,
        ResourceCategory::Paths, ResourceCategory::Scripts, ResourceCategory::Shaders,
        ResourceCategory::Fonts, ResourceCategory::Timelines, ResourceCategory::Objects,
        ResourceCategory::Rooms, ResourceCategory::Triggers, ResourceCategory::IncludedFiles,
        ResourceCategory::Extensions, ResourceCategory::Macros
    };
    for (ResourceCategory cat : cats) {
        if (m_resourceTree->categoryRoot(cat)) {
            m_project.trees.insert(cat, m_resourceTree->exportCategoryTree(cat));
        }
    }
}

bool MainWindow::saveProjectToPath(const QString& path) {
    ProjectDialect targetDialect = m_project.dialect;
    if (!ProjectIO::detectDialectFromPath(path, targetDialect)) {
        VclMessageBox::warning(this, tr("Save Project"), tr("Unsupported project file extension: %1").arg(path));
        return false;
    }

    // Warn on cross-format lossy conversion before writing
    if (targetDialect != m_project.dialect) {
        const QStringList warnings = m_project.collectConversionWarnings(targetDialect);
        if (!warnings.isEmpty()) {
            const auto reply = VclMessageBox::warning(
                this,
                tr("Format Conversion Warnings"),
                tr("Converting from %1 to %2 has the following compatibility notes:\n\n- %3\n\nContinue saving?")
                    .arg(DialectFeatureProfile::displayName(m_project.dialect),
                         DialectFeatureProfile::displayName(targetDialect),
                         warnings.join(QStringLiteral("\n- "))),
                QMessageBox::Yes | QMessageBox::No,
                QMessageBox::Yes);
            if (reply != QMessageBox::Yes) {
                return false;
            }
        }
    }

    // Commit any open dirty editors (code/child editors first, then parent resource editors)
    // without closing them, so Ctrl+S while editing code/objects/rooms saves live changes too.
    if (m_workspace) {
        QList<ResourceEditorWindow*> editors = m_workspace->openEditors();
        std::stable_sort(editors.begin(), editors.end(),
                         [](const ResourceEditorWindow* a, const ResourceEditorWindow* b) {
                             return a->liveOverlayPriority() > b->liveOverlayPriority();
                         });
        for (ResourceEditorWindow* ed : editors) {
            if (ed && (ed->isDirty() || ed->hasDirtyChildEditors())) {
                if (!ed->commitWithoutClosing()) {
                    return false;
                }
            }
        }
    }

    syncAllTreesToProject();

    const QString prevCanon = m_project.filePath.isEmpty() ? QString() : QFileInfo(m_project.filePath).canonicalFilePath();
    const QFileInfo dstFi(path);
    const QString nextCanon = dstFi.exists() ? dstFi.canonicalFilePath() : dstFi.absoluteFilePath();
    const bool isSameFile = !prevCanon.isEmpty() && !nextCanon.isEmpty() &&
                            (prevCanon.compare(nextCanon, Qt::CaseInsensitive) == 0);
    const bool useIncremental = isSameFile &&
                                (targetDialect == m_project.dialect) &&
                                !m_project.dirtyState.fullSaveRequired;

    QWidget* hostParent = isVisible() ? this : nullptr;
    ProgressDialog progressDlg(ProgressDialog::formatTitle(path, targetDialect, true), hostParent);
    progressDlg.setProgress(0, QFileInfo(path).fileName(), true);

    ProjectIoOptions opts;
    opts.gmkLegacyEncoding = m_settings.gmkLegacyEncoding;
    opts.targetDialect = targetDialect;
    opts.incremental = useIncremental;
    opts.onProgress = [&progressDlg](int pct, const QString& label) {
        progressDlg.setProgress(pct, label);
    };
    const ProjectIoResult res = ProjectIO::saveProject(path, m_project, opts);
    progressDlg.finishAndClose();
    if (!res.ok) {
        VclMessageBox::critical(this, tr("Save Project Failed"), res.errorMessage);
        m_compileForm->appendCompileLine(tr("ERROR: %1").arg(res.errorMessage));
        return false;
    }

    m_project.filePath = QFileInfo(path).absoluteFilePath();
    m_project.dialect = targetDialect;
    m_project.projectName = QFileInfo(path).fileName();
    if (m_project.projectName.endsWith(QStringLiteral(".project.gmx"), Qt::CaseInsensitive)) {
        m_project.projectName.chop(12);
    } else {
        m_project.projectName = QFileInfo(path).completeBaseName();
    }
    if (targetDialect == ProjectDialect::GMS14) {
        const QDir savedRoot = QFileInfo(m_project.filePath).dir();
        for (auto& cfg : m_project.gmsConfigs) {
            const QString cfgDir = savedRoot.filePath(QStringLiteral("Configs/%1").arg(cfg.name));
            if (QDir(cfgDir).exists()) {
                cfg.assetSourceDir = cfgDir;
            }
        }
        for (auto& ext : m_project.gmsExtensions) {
            const QString extDir = savedRoot.filePath(QStringLiteral("extensions/%1").arg(ext.name));
            if (QDir(extDir).exists()) {
                ext.payloadSourceDir = extDir;
            }
        }
    }
    m_project.dirty = false;
    m_project.dirtyState.clearAllClean();
    recordRecentProject(m_project.filePath);

    if (m_profile.dialect != targetDialect) {
        bindProjectToUi();
    } else {
        updateWindowTitle();
    }

    m_compileForm->appendCompileLine(tr("Saved project to %1.").arg(QDir::toNativeSeparators(m_project.filePath)));
    if (m_settings.enableBackupOnSave) {
        createProjectBackup(m_project.filePath, QStringLiteral("save"));
    }
    return true;
}

void MainWindow::updateToolchainActionStates() {
    const bool busy = m_toolchain && m_toolchain->isBusy();
    if (m_actRun) m_actRun->setEnabled(!busy);
    if (m_actDebug) m_actDebug->setEnabled(!busy);
    if (m_actCreateExec) m_actCreateExec->setEnabled(!busy);
    if (m_actClean) m_actClean->setEnabled(!busy);
    if (m_actStop) m_actStop->setEnabled(busy);
}

void MainWindow::createProjectBackup(const QString& sourceProjectPath, const QString& tag) {
    if (sourceProjectPath.isEmpty() || !QFileInfo::exists(sourceProjectPath)) {
        return;
    }
    const QString backupBase = m_settings.backupDirectory.isEmpty()
                                   ? QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
                                         .filePath(QStringLiteral("GameMaker/Backups"))
                                   : m_settings.backupDirectory;
    const QString safeName = ToolchainRunner::sanitizeGameName(m_project.projectName);
    const QString projBackupRoot = QDir(backupBase).filePath(safeName);
    QDir().mkpath(projBackupRoot);

    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    const QString snapDir = QDir(projBackupRoot).filePath(QStringLiteral("%1_%2").arg(stamp, tag));
    QDir().mkpath(snapDir);

    const QString ext = m_project.defaultFileName();
    ProjectIoOptions opts;
    opts.gmkLegacyEncoding = m_settings.gmkLegacyEncoding;
    opts.targetDialect = m_project.dialect;
    const QString dstPath = QDir(snapDir).filePath(ext);
    const ProjectIoResult res = ProjectIO::saveProject(dstPath, m_project, opts);
    if (res.ok) {
        m_compileForm->appendCompileLine(tr("Backup saved to %1.").arg(QDir::toNativeSeparators(dstPath)));
    }

    // Prune oldest backups beyond configured numberOfBackups
    const int keep = qMax(1, m_settings.numberOfBackups);
    QDir rootDir(projBackupRoot);
    const QFileInfoList entries = rootDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    const int excess = entries.size() - keep;
    for (int i = 0; i < excess; ++i) {
        QDir(entries[i].absoluteFilePath()).removeRecursively();
    }
}

bool MainWindow::prepareProjectForBuild(bool createBackup) {
    syncAllTreesToProject();

    // Compilation runs directly from an in-memory Project snapshot (including live un-committed
    // editor edits), so never overwrite the user's project file on disk before running/building.
    if (createBackup && m_settings.enableBackupOnCompile && !m_project.filePath.isEmpty()) {
        createProjectBackup(m_project.filePath, QStringLiteral("compile"));
    }
    return true;
}

std::shared_ptr<Project> MainWindow::buildProjectSnapshotForCompile() {
    syncAllTreesToProject();
    // Qt implicit sharing makes copying m_project ~1 ms (zero deep copy of images/audio).
    auto snapshot = std::make_shared<Project>(m_project);

    if (m_workspace) {
        QList<ResourceEditorWindow*> editors = m_workspace->openEditors();
        std::stable_sort(editors.begin(), editors.end(),
                         [](const ResourceEditorWindow* a, const ResourceEditorWindow* b) {
                             return a->liveOverlayPriority() < b->liveOverlayPriority();
                         });
        for (ResourceEditorWindow* ed : editors) {
            if (ed) {
                ed->applyLiveEditsTo(*snapshot);
            }
        }
    }
    return snapshot;
}

void MainWindow::openResourceFromCode(ResourceCategory cat,
                                      const QString& resourceName,
                                      const QString& subScriptName) {
    onOpenResource(cat, resourceName);
    if (cat == ResourceCategory::Scripts && !subScriptName.isEmpty() && m_workspace) {
        const QString key = QStringLiteral("res:%1:%2").arg(static_cast<int>(cat)).arg(resourceName);
        if (auto* scriptEd = qobject_cast<ScriptEditorForm*>(m_workspace->findEditor(key))) {
            scriptEd->selectTabByName(subScriptName);
        }
    }
}

void MainWindow::openCodeEditorWindow(const CodeEditorLaunchRequest& req) {
    if (m_workspace->focusEditor(req.resourceKey)) {
        if (auto* existing = qobject_cast<CodeActionEditorForm*>(m_workspace->findEditor(req.resourceKey))) {
            if (req.parentEditor) {
                req.parentEditor->registerChildEditor(existing);
            }
            if (req.jumpLine1Based > 0 && existing->codeEditor()) {
                existing->codeEditor()->jumpToLineColumn(req.jumpLine1Based, qMax(1, req.jumpColumn1Based));
            }
        }
        return;
    }

    auto commitFn = [this, req](const QString& code, const QString& whoName) {
        if (req.parentEditor) {
            if (req.onParentCommit) {
                req.onParentCommit(code, whoName);
            }
        } else if (req.onLiveOverlay) {
            // Parent resource editor was already closed; apply directly to m_project
            req.onLiveOverlay(m_project, code, whoName);
            if (req.ownerTrackedName && !req.ownerTrackedName->isEmpty()) {
                m_project.dirtyState.markResourceDirty(req.ownerCategory, *req.ownerTrackedName);
            } else {
                m_project.dirtyState.markFullSave();
            }
            markProjectDirty();
        }
    };

    auto* ed = new CodeActionEditorForm(
        req.resourceKey,
        req.title,
        req.initialCode,
        req.initialWhoName,
        req.showAppliesTo,
        &m_project,
        m_settings,
        std::move(commitFn),
        req.onLiveOverlay);
    ed->setOwnerInfo(req.ownerCategory, req.ownerTrackedName);
    if (req.parentEditor) {
        req.parentEditor->registerChildEditor(ed);
    }
    connect(ed, &CodeActionEditorForm::openResourceRequested, this,
            [this](ResourceCategory targetCat, const QString& targetName, const QString& subScriptName) {
                QTimer::singleShot(0, this, [this, targetCat, targetName, subScriptName]() {
                    openResourceFromCode(targetCat, targetName, subScriptName);
                });
            });
    m_workspace->openEditor(ed, SkinManager::instance().resourceTreeIcon(11));
    if (req.jumpLine1Based > 0 && ed->codeEditor()) {
        ed->codeEditor()->jumpToLineColumn(req.jumpLine1Based, qMax(1, req.jumpColumn1Based));
    }
}

void MainWindow::cleanupIdeTempDirectories() {
    const QString baseTemp = m_settings.tempDirectory.isEmpty()
                                 ? QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                                 : m_settings.tempDirectory;
    QDir td(baseTemp);
    if (!td.exists()) {
        return;
    }
    const QStringList patterns = {
        QStringLiteral("gm_qt_build_*"),
        QStringLiteral("gm_qt_gm8_*"),
        QStringLiteral("gm_qt_stage_*"),
    };
    const QFileInfoList dirs = td.entryInfoList(patterns, QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo& fi : dirs) {
        QDir(fi.absoluteFilePath()).removeRecursively();
    }
}

void MainWindow::onRunGame(bool debugMode) {
    if (!m_toolchain) return;
    if (m_toolchain->isBusy()) {
        VclMessageBox::information(this, tr("Run"), tr("A build or game session is already running."));
        return;
    }

    m_compileForm->setUserVisible(true);
    m_compileForm->showCompileTab();
    m_compileForm->clearCompileOutput();
    m_compileForm->appendCompileLine(debugMode ? tr("Starting debug build...") : tr("Starting build..."));

    if (!prepareProjectForBuild(true)) {
        return;
    }

    BuildRequest req;
    req.dialect = m_project.dialect;
    req.mode = debugMode ? BuildMode::Debug : BuildMode::Run;
    req.projectPath = m_project.filePath;
    req.projectName = m_project.projectName;
#if defined(Q_OS_MACOS)
    const QString defaultTarget = QStringLiteral("Mac OS X");
#elif defined(Q_OS_UNIX)
    const QString defaultTarget = QStringLiteral("Ubuntu (Linux)");
#else
    const QString defaultTarget = QStringLiteral("Windows");
#endif
    req.targetName = m_targetCombo ? m_targetCombo->currentText() : defaultTarget;
    req.configName = m_project.activeConfigName.isEmpty() ? QStringLiteral("Default") : m_project.activeConfigName;
    req.settings = m_settings;
    req.projectSnapshot = buildProjectSnapshotForCompile();

    if (m_project.dialect == ProjectDialect::GMS14) {
        const GmsConfig* activeCfg = nullptr;
        for (const auto& c : m_project.gmsConfigs) {
            if (c.name == req.configName) { activeCfg = &c; break; }
        }
        if (!activeCfg && !m_project.gmsConfigs.isEmpty()) activeCfg = &m_project.gmsConfigs.first();
        if (activeCfg) {
            req.versionString = activeCfg->optionValue(QStringLiteral("option_windows_version"), QStringLiteral("1.0.0.0"));
            req.texturePageSize = activeCfg->optionValue(QStringLiteral("option_windows_texture_page"), QStringLiteral("2048")).toInt();
            req.shortCircuit = (activeCfg->optionValue(QStringLiteral("option_shortcircuit"), QStringLiteral("true")).toLower() != QStringLiteral("false"));
        }
    } else {
        const auto& gs = m_project.gm8Settings;
        req.versionString = QStringLiteral("%1.%2.%3.%4")
                                .arg(gs.versionMajor).arg(gs.versionMinor)
                                .arg(gs.versionRelease).arg(gs.versionBuild);
    }

    m_toolchain->start(req);
}

void MainWindow::onStopGame() {
    if (m_toolchain) {
        m_toolchain->stop();
    }
}

void MainWindow::onCleanBuild() {
    if (!m_toolchain) return;
    m_compileForm->setUserVisible(true);
    m_compileForm->showCompileTab();
    m_compileForm->appendCompileLine(tr("Cleaning build cache..."));

    BuildRequest req;
    req.dialect = m_project.dialect;
    req.mode = BuildMode::Clean;
    req.projectName = m_project.projectName;
    req.settings = m_settings;
    m_toolchain->cleanCache(req);
}

void MainWindow::onCreateExecutable() {
    if (!m_toolchain) return;
    if (m_toolchain->isBusy()) {
        VclMessageBox::information(this, tr("Create Application"),
                                   tr("A build or game session is already running."));
        return;
    }

    // Increment build number if configured in Preferences
    QString versionStr = QStringLiteral("1.0.0.0");
    const QString cfgName = m_project.activeConfigName.isEmpty() ? QStringLiteral("Default") : m_project.activeConfigName;
    if (m_project.dialect == ProjectDialect::GMS14) {
        GmsConfig* activeCfg = nullptr;
        for (auto& c : m_project.gmsConfigs) {
            if (c.name == cfgName) { activeCfg = &c; break; }
        }
        if (!activeCfg && !m_project.gmsConfigs.isEmpty()) activeCfg = &m_project.gmsConfigs.first();
        if (activeCfg) {
            auto hasWinOpt = [&](const QString& key) {
                for (const auto& kv : activeCfg->options) {
                    if (kv.first == key) return true;
                }
                return false;
            };
            const bool hasSplitWinVer =
                hasWinOpt(QStringLiteral("option_windows_major_version")) ||
                hasWinOpt(QStringLiteral("option_windows_mainor_version")) ||
                hasWinOpt(QStringLiteral("option_windows_release_version")) ||
                hasWinOpt(QStringLiteral("option_windows_build_version"));
            if (hasSplitWinVer) {
                const int maj = activeCfg->optionValue(QStringLiteral("option_windows_major_version"), QStringLiteral("1")).toInt();
                const int min = activeCfg->optionValue(QStringLiteral("option_windows_mainor_version"), QStringLiteral("0")).toInt();
                const int rel = activeCfg->optionValue(QStringLiteral("option_windows_release_version"), QStringLiteral("0")).toInt();
                int bld = activeCfg->optionValue(QStringLiteral("option_windows_build_version"), QStringLiteral("0")).toInt();
                if (m_settings.autoIncrementBuildNumber) {
                    ++bld;
                    activeCfg->setOptionValue(QStringLiteral("option_windows_build_version"), QString::number(bld));
                    m_project.dirtyState.dirtyConfigs.insert(activeCfg->name);
                    markProjectDirty();
                }
                versionStr = QStringLiteral("%1.%2.%3.%4").arg(maj).arg(min).arg(rel).arg(bld);
            } else {
                versionStr = activeCfg->optionValue(QStringLiteral("option_windows_version"), QStringLiteral("1.0.0.0"));
                if (m_settings.autoIncrementBuildNumber) {
                    QStringList parts = versionStr.split(QLatin1Char('.'));
                    while (parts.size() < 4) parts.append(QStringLiteral("0"));
                    parts[3] = QString::number(parts[3].toInt() + 1);
                    versionStr = parts.join(QLatin1Char('.'));
                    activeCfg->setOptionValue(QStringLiteral("option_windows_version"), versionStr);
                    m_project.dirtyState.dirtyConfigs.insert(activeCfg->name);
                    markProjectDirty();
                }
            }
        }
    } else {
        auto& gs = m_project.gm8Settings;
        if (m_settings.autoIncrementBuildNumber) {
            ++gs.versionBuild;
            m_project.dirtyState.settingsDirty = true;
            markProjectDirty();
        }
        versionStr = QStringLiteral("%1.%2.%3.%4")
                         .arg(gs.versionMajor).arg(gs.versionMinor)
                         .arg(gs.versionRelease).arg(gs.versionBuild);
    }

    const QString safeName = ToolchainRunner::sanitizeGameName(m_project.projectName);
#if defined(Q_OS_MACOS)
    const QString defaultTarget = QStringLiteral("Mac OS X");
#elif defined(Q_OS_UNIX)
    const QString defaultTarget = QStringLiteral("Ubuntu (Linux)");
#else
    const QString defaultTarget = QStringLiteral("Windows");
#endif
    const QString targetName = m_targetCombo ? m_targetCombo->currentText() : defaultTarget;
    const bool isWindowsTarget = (m_project.dialect != ProjectDialect::GMS14) ||
                                 targetName.contains(QStringLiteral("Windows"), Qt::CaseInsensitive);

    QString baseFile = safeName;
    if (m_settings.addConfigVersionToExe) {
        baseFile += QStringLiteral("_%1_%2").arg(ToolchainRunner::sanitizeGameName(cfgName), versionStr);
    }
    const QString startDir = m_project.filePath.isEmpty()
                                 ? m_settings.homeDirectory
                                 : QFileInfo(m_project.filePath).absolutePath();

    QString outPath;
    WindowsPackageFormat winPkgFmt = WindowsPackageFormat::SingleExecutable;
    if (isWindowsTarget && m_project.dialect == ProjectDialect::GMS14) {
        const QString fZip = tr("Compressed Applications zip (*.zip)");
        const QString fLoose = tr("Unpacked Windows Executable (*.exe)");
#ifdef Q_OS_WIN
        const QString fSingle = tr("Single runtime executable (*.exe)");
        QString selectedFilter = fSingle;
        outPath = QFileDialog::getSaveFileName(
            this,
            tr("Create Application"),
            QDir(startDir).filePath(baseFile + QStringLiteral(".exe")),
            fSingle + QStringLiteral(";;") + fZip + QStringLiteral(";;") + fLoose,
            &selectedFilter);
        if (!outPath.isEmpty()) {
            if (selectedFilter == fZip || outPath.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive)) {
                winPkgFmt = WindowsPackageFormat::CompressedZip;
                if (!outPath.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive)) {
                    outPath += QStringLiteral(".zip");
                }
            } else if (selectedFilter == fLoose) {
                winPkgFmt = WindowsPackageFormat::LooseExecutable;
                if (!outPath.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) {
                    outPath += QStringLiteral(".exe");
                }
            } else {
                winPkgFmt = WindowsPackageFormat::SingleExecutable;
                if (!outPath.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) {
                    outPath += QStringLiteral(".exe");
                }
            }
        }
#else
        QString selectedFilter = fZip;
        outPath = QFileDialog::getSaveFileName(
            this,
            tr("Create Application"),
            QDir(startDir).filePath(baseFile + QStringLiteral(".zip")),
            fZip + QStringLiteral(";;") + fLoose,
            &selectedFilter);
        if (!outPath.isEmpty()) {
            if (selectedFilter == fLoose || outPath.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) {
                winPkgFmt = WindowsPackageFormat::LooseExecutable;
                if (!outPath.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) {
                    outPath += QStringLiteral(".exe");
                }
            } else {
                winPkgFmt = WindowsPackageFormat::CompressedZip;
                if (!outPath.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive)) {
                    outPath += QStringLiteral(".zip");
                }
            }
        }
#endif
    } else if (isWindowsTarget) {
        outPath = QFileDialog::getSaveFileName(
            this,
            tr("Create Application"),
            QDir(startDir).filePath(baseFile + QStringLiteral(".exe")),
            tr("Windows Executable (*.exe);;All Files (*.*)"));
    } else {
        outPath = QFileDialog::getExistingDirectory(
            this,
            tr("Select Export Output Directory (%1)").arg(targetName),
            startDir);
    }
    if (outPath.isEmpty()) {
        return;
    }

    m_compileForm->setUserVisible(true);
    m_compileForm->showCompileTab();
    m_compileForm->clearCompileOutput();
    m_compileForm->appendCompileLine(tr("Creating application -> %1").arg(QDir::toNativeSeparators(outPath)));

    if (!prepareProjectForBuild(true)) {
        return;
    }

    BuildRequest req;
    req.dialect = m_project.dialect;
    req.mode = BuildMode::CreateExecutable;
    req.windowsPackageFormat = winPkgFmt;
    req.projectPath = m_project.filePath;
    req.projectName = m_project.projectName;
    req.targetName = targetName;
    req.configName = cfgName;
    req.outputTargetPath = outPath;
    req.versionString = versionStr;
    req.settings = m_settings;
    req.projectSnapshot = buildProjectSnapshotForCompile();

    if (m_project.dialect == ProjectDialect::GMS14) {
        const GmsConfig* activeCfg = nullptr;
        for (const auto& c : m_project.gmsConfigs) {
            if (c.name == cfgName) { activeCfg = &c; break; }
        }
        if (!activeCfg && !m_project.gmsConfigs.isEmpty()) activeCfg = &m_project.gmsConfigs.first();
        if (activeCfg) {
            req.texturePageSize = activeCfg->optionValue(QStringLiteral("option_windows_texture_page"), QStringLiteral("2048")).toInt();
            req.shortCircuit = (activeCfg->optionValue(QStringLiteral("option_shortcircuit"), QStringLiteral("true")).toLower() != QStringLiteral("false"));
        }
    }

    m_toolchain->start(req);
}

void MainWindow::markProjectDirty() {
    if (!m_project.dirty) {
        m_project.dirty = true;
        updateWindowTitle();
    }
}

void MainWindow::refreshAllIcons() {
    auto& skin = SkinManager::instance();
    setWindowIcon(skin.appIcon());

    m_actNew->setIcon(skin.toolbarIcon(47));
    m_actNewToolbar->setIcon(skin.toolbarIcon(47));
    m_actOpen->setIcon(skin.toolbarIcon(1));
    m_actSave->setIcon(skin.toolbarIcon(2));
    m_actCreateExec->setIcon(skin.toolbarIcon(52));
    m_actPreferences->setIcon(skin.toolbarIcon(46));
    m_actExit->setIcon(skin.toolbarIcon(44));

    m_actEditCreate->setIcon(skin.toolbarIcon(63));
    m_actEditDuplicate->setIcon(skin.toolbarIcon(6));
    m_actEditCreateGroup->setIcon(skin.toolbarIcon(64));
    m_actEditDelete->setIcon(skin.toolbarIcon(65));
    m_actEditRename->setIcon(skin.toolbarIcon(66));
    m_actEditProperties->setIcon(skin.toolbarIcon(56));
    m_actEditFindResource->setIcon(skin.toolbarIcon(40));
    m_actEditShowObjInfo->setIcon(skin.toolbarIcon(67));

    m_actRun->setIcon(skin.toolbarIcon(9));
    m_actDebug->setIcon(skin.toolbarIcon(10));
    m_actStop->setIcon(skin.toolbarIcon(44));
    m_actClean->setIcon(skin.toolbarIcon(68));

    m_actAddSprite->setIcon(skin.toolbarIcon(13));
    m_actAddSound->setIcon(skin.toolbarIcon(14));
    m_actAddBackground->setIcon(skin.toolbarIcon(15));
    m_actAddPath->setIcon(skin.toolbarIcon(37));
    m_actAddScript->setIcon(skin.toolbarIcon(16));
    m_actAddShader->setIcon(skin.toolbarIcon(51));
    m_actAddFont->setIcon(skin.toolbarIcon(35));
    m_actAddTimeline->setIcon(skin.toolbarIcon(59));
    m_actAddObject->setIcon(skin.toolbarIcon(11));
    m_actAddRoom->setIcon(skin.toolbarIcon(12));
    m_actAddTrigger->setIcon(skin.iconById(135));
    m_actGameOptions->setIcon(skin.toolbarIcon(39));
    m_actMacrosOrConstants->setIcon(skin.toolbarIcon(117));
    m_actIncludedFiles->setIcon(skin.toolbarIcon(43));
    m_actExtensionPackages->setIcon(skin.iconById(20));
    m_actHelp->setIcon(skin.toolbarIcon(8));

    m_actCascade->setIcon(skin.toolbarIcon(57));
    m_actCloseAll->setIcon(skin.toolbarIcon(58));

    m_resourceTree->refreshSkinIcons();
}

void MainWindow::updateWindowTitle() {
    QString projName = m_project.projectName.trimmed();
    if (projName.isEmpty()) {
        if (!m_project.filePath.isEmpty()) {
            const QString fn = QFileInfo(m_project.filePath).fileName();
            if (fn.endsWith(QStringLiteral(".project.gmx"), Qt::CaseInsensitive)) {
                projName = fn.left(fn.size() - 12);
            } else {
                projName = QFileInfo(m_project.filePath).completeBaseName();
            }
        } else {
            projName = tr("Untitled");
        }
    }
    const bool isModified = m_project.dirty || (m_workspace && m_workspace->hasDirtyEditors());
    const QString dirtyMark = isModified ? QStringLiteral("*") : QString();
    setWindowTitle(QStringLiteral("%1%2 - GameMaker: Qt").arg(projName, dirtyMark));
    if (m_titleBar) {
        m_titleBar->update();
    }
}

void MainWindow::onNewProject(ProjectDialect dialect) {
    if (!confirmDiscardUnsavedChanges()) {
        return;
    }
    m_project = Project::createEmpty(dialect);
    bindProjectToUi();
    m_compileForm->appendCompileLine(
        tr("Created new project (%1).").arg(DialectFeatureProfile::displayName(dialect)));
}

void MainWindow::onOpenProject() {
    const QString startDir = m_project.filePath.isEmpty()
                                 ? m_settings.homeDirectory
                                 : QFileInfo(m_project.filePath).absolutePath();
    const QString path = QFileDialog::getOpenFileName(
        this,
        tr("Open GameMaker Project"),
        startDir,
        tr("All GameMaker Projects (*.project.gmx *.gm82 *.gm81 *.gmk);;"
           "GameMaker: Studio (*.project.gmx);;"
           "GameMaker 8.2 (*.gm82);;"
           "GameMaker 8.1 (*.gm81);;"
           "Game Maker 8.0 (*.gmk)"));
    if (!path.isEmpty()) {
        openProjectFile(path);
    }
}

void MainWindow::onSaveProject() {
    if (m_project.filePath.isEmpty()) {
        onSaveProjectAs();
        return;
    }
    saveProjectToPath(m_project.filePath);
}

void MainWindow::onSaveProjectAs() {
    const QString defaultDir = m_project.filePath.isEmpty()
                                   ? QDir(m_settings.homeDirectory).filePath(m_project.defaultFileName())
                                   : m_project.filePath;
    QString selectedFilter;
    const QString path = QFileDialog::getSaveFileName(
        this,
        tr("Save GameMaker Project As"),
        defaultDir,
        tr("GameMaker: Studio (*.project.gmx);;"
           "GameMaker 8.2 (*.gm82);;"
           "GameMaker 8.1 (*.gm81);;"
           "Game Maker 8.0 (*.gmk)"),
        &selectedFilter);
    if (!path.isEmpty()) {
        saveProjectToPath(path);
    }
}

QString MainWindow::createResourceAndOpen(ResourceCategory cat, QTreeWidgetItem* parentGroup) {
    const QString name = m_project.createResource(cat);
    if (name.isEmpty()) {
        return {};
    }
    m_resourceTree->addResourceItem(cat, name, parentGroup);
    m_project.trees.insert(cat, m_resourceTree->exportCategoryTree(cat));
    markProjectDirty();
    onOpenResource(cat, name);
    return name;
}

void MainWindow::onCreateResource(ResourceCategory cat, QTreeWidgetItem* parentGroup) {
    if (cat == ResourceCategory::IncludedFiles && m_profile.hasIncludedFilesTree) {
        onAddExistingResource(ResourceCategory::IncludedFiles, parentGroup);
        return;
    }
    createResourceAndOpen(cat, parentGroup);
}

void MainWindow::onDuplicateResource(ResourceCategory cat, const QString& sourceName, QTreeWidgetItem* parentGroup) {
    const QString copyName = m_project.duplicateResource(cat, sourceName);
    if (copyName.isEmpty()) {
        return;
    }
    m_resourceTree->addResourceItem(cat, copyName, parentGroup);
    m_project.trees.insert(cat, m_resourceTree->exportCategoryTree(cat));
    markProjectDirty();
    if (m_settings.openPropertiesOnDuplicate) {
        onOpenResource(cat, copyName);
    }
}

void MainWindow::onCreateGroup(ResourceCategory cat, QTreeWidgetItem* parentGroup) {
    QTreeWidgetItem* grp = m_resourceTree->addGroupItem(parentGroup, tr("New Group"));
    if (!grp) {
        return;
    }
    m_project.trees.insert(cat, m_resourceTree->exportCategoryTree(cat));
    m_project.dirtyState.markCategoryTreeDirty(cat);
    markProjectDirty();
    m_resourceTree->beginInlineRename(grp);
}

void MainWindow::onDeleteTreeItem(QTreeWidgetItem* item) {
    if (!item || !item->parent()) {
        return; // Never delete top-level category roots or special leaves
    }
    const ResourceCategory cat = m_resourceTree->selectedCategory();
    const QString label = item->text(0);
    const auto reply = VclMessageBox::question(
        this,
        tr("Delete"),
        tr("Are you sure you want to permanently delete '%1'?").arg(label),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);
    if (reply != QMessageBox::Yes) {
        return;
    }

    // Recursively delete any resource leaves (including expandable Extensions with child files)
    QStringList deletedNames;
    std::function<void(QTreeWidgetItem*)> deleteRec = [&](QTreeWidgetItem* node) {
        const int kind = node->data(0, Qt::UserRole + 1).toInt();
        if (kind == 3) { // NodeResource
            const QString resName = node->text(0);
            if (m_project.deleteResource(cat, resName)) {
                deletedNames.append(resName);
            }
            return;
        }
        for (int i = 0; i < node->childCount(); ++i) {
            deleteRec(node->child(i));
        }
    };
    deleteRec(item);

    delete item;
    m_project.trees.insert(cat, m_resourceTree->exportCategoryTree(cat));
    if (m_workspace) {
        for (const QString& delName : deletedNames) {
            m_workspace->notifyResourceDeleted(cat, delName);
        }
    }
    if (cat == ResourceCategory::Sprites && !deletedNames.isEmpty()) {
        m_resourceTree->refreshLoadedObjectIcons();
    }
    markProjectDirty();
}

void MainWindow::onRenameResourceAttempted(ResourceCategory cat,
                                           const QString& oldName,
                                           const QString& newName,
                                           QTreeWidgetItem* item) {
    if (!item) {
        return;
    }
    if (newName.isEmpty() || !m_project.renameResource(cat, oldName, newName)) {
        // Revert invalid or colliding rename
        m_resourceTree->revertItemText(item, oldName);
        if (!newName.isEmpty()) {
            VclMessageBox::warning(this, tr("Rename Resource"),
                                 tr("A resource named '%1' already exists.").arg(newName));
        }
        return;
    }
    item->setData(0, Qt::UserRole + 4, newName);
    m_project.trees.insert(cat, m_resourceTree->exportCategoryTree(cat));
    if (m_workspace) {
        m_workspace->notifyResourceRenamed(cat, oldName, newName);
    }
    markProjectDirty();
}

void MainWindow::onTreeStructureChanged(ResourceCategory cat) {
    m_project.trees.insert(cat, m_resourceTree->exportCategoryTree(cat));
    if (cat == ResourceCategory::IncludedFiles) {
        // Sync each included file's relative filePath with its current folder path in the tree
        const auto* dfTree = m_project.findCategoryTree(ResourceCategory::IncludedFiles);
        if (dfTree) {
            QVector<QPair<QString, QString>> treeEntries; // (name, subdir)
            std::function<void(const QString&, const QVector<ResourceTreeNode>&)> walk =
                [&](const QString& sub, const QVector<ResourceTreeNode>& nodes) {
                    for (const auto& n : nodes) {
                        if (n.isGroup) {
                            const QString childSub = sub.isEmpty() ? n.name : (sub + QLatin1Char('/') + n.name);
                            walk(childSub, n.children);
                        } else if (!n.name.isEmpty()) {
                            treeEntries.append({n.name, sub});
                        }
                    }
                };
            walk(QString(), dfTree->children);

            QVector<bool> entryClaimed(treeEntries.size(), false);
            QVector<bool> incMatched(m_project.includedFiles.size(), false);

            // First pass: keep included files whose current subdir/name still matches a tree entry
            for (int i = 0; i < m_project.includedFiles.size(); ++i) {
                const auto& inc = m_project.includedFiles[i];
                QString curFp = inc.filePath;
                curFp.replace(QLatin1Char('\\'), QLatin1Char('/'));
                const int slash = curFp.lastIndexOf(QLatin1Char('/'));
                const QString curSub = (slash > 0) ? curFp.left(slash) : QString();
                for (int j = 0; j < treeEntries.size(); ++j) {
                    if (!entryClaimed[j] && treeEntries[j].first == inc.name &&
                        treeEntries[j].second.compare(curSub, Qt::CaseInsensitive) == 0) {
                        entryClaimed[j] = true;
                        incMatched[i] = true;
                        break;
                    }
                }
            }

            // Second pass: update moved/regrouped included files to their new tree subdir
            for (int i = 0; i < m_project.includedFiles.size(); ++i) {
                if (incMatched[i]) continue;
                auto& inc = m_project.includedFiles[i];
                int matchIdx = -1;
                for (int j = 0; j < treeEntries.size(); ++j) {
                    if (!entryClaimed[j] && treeEntries[j].first == inc.name) {
                        matchIdx = j;
                        break;
                    }
                }
                if (matchIdx < 0) continue;
                entryClaimed[matchIdx] = true;
                const QString sub = treeEntries[matchIdx].second;
                const QString bare = QFileInfo(inc.origName.isEmpty() ? inc.name : inc.origName).fileName();
                const QString leaf = bare.isEmpty() ? inc.name : bare;
                const QString nextRel = sub.isEmpty() ? leaf : (sub + QLatin1Char('/') + leaf);
                const QString prevRel = inc.filePath.isEmpty() ? leaf : inc.filePath;
                if (prevRel.compare(nextRel, Qt::CaseInsensitive) != 0) {
                    m_project.dirtyState.markResourceDeleted(ResourceCategory::IncludedFiles, prevRel);
                    inc.filePath = nextRel;
                    inc.origName = leaf;
                    m_project.dirtyState.includedFilesDirty = true;
                }
            }
        }
    }
    m_project.dirtyState.markCategoryTreeDirty(cat);
    markProjectDirty();
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData() && event->mimeData()->hasUrls()) {
        for (const QUrl& u : event->mimeData()->urls()) {
            if (u.isLocalFile()) {
                event->acceptProposedAction();
                return;
            }
        }
    }
    QMainWindow::dragEnterEvent(event);
}

void MainWindow::dropEvent(QDropEvent* event) {
    if (event->mimeData() && event->mimeData()->hasUrls()) {
        QStringList paths;
        for (const QUrl& u : event->mimeData()->urls()) {
            if (u.isLocalFile()) {
                paths.append(u.toLocalFile());
            }
        }
        if (!paths.isEmpty()) {
            onExternalFilesDropped(paths, ResourceCategory::Sprites, nullptr, QString());
            event->acceptProposedAction();
            return;
        }
    }
    QMainWindow::dropEvent(event);
}

void MainWindow::onAddExistingResource(ResourceCategory cat, QTreeWidgetItem* parentGroup) {
    QString filter;
    QString title;
    switch (cat) {
    case ResourceCategory::Sprites:
        title = tr("Add Existing Sprite");
        filter = tr("GameMaker Sprites (*.sprite.gmx);;Images (*.png *.bmp *.jpg *.jpeg *.gif *.ico *.tif *.tiff);;All Files (*.*)");
        break;
    case ResourceCategory::Sounds:
        title = tr("Add Existing Sound");
        filter = tr("GameMaker Sounds (*.sound.gmx);;Audio Files (*.wav *.ogg *.mp3 *.mid *.midi);;All Files (*.*)");
        break;
    case ResourceCategory::Backgrounds:
        title = tr("Add Existing Background");
        filter = tr("GameMaker Backgrounds (*.background.gmx);;Images (*.png *.bmp *.jpg *.jpeg *.gif *.ico *.tif *.tiff);;All Files (*.*)");
        break;
    case ResourceCategory::Paths:
        title = tr("Add Existing Path");
        filter = tr("GameMaker Paths (*.path.gmx);;All Files (*.*)");
        break;
    case ResourceCategory::Scripts:
        title = tr("Add Existing Script");
        filter = tr("GML Scripts (*.gml *.txt);;All Files (*.*)");
        break;
    case ResourceCategory::Shaders:
        title = tr("Add Existing Shader");
        filter = tr("Shaders (*.shader *.glsl *.vsh *.fsh);;All Files (*.*)");
        break;
    case ResourceCategory::Fonts:
        title = tr("Add Existing Font");
        filter = tr("GameMaker Fonts (*.font.gmx);;All Files (*.*)");
        break;
    case ResourceCategory::Timelines:
        title = tr("Add Existing Time Line");
        filter = tr("GameMaker Time Lines (*.timeline.gmx);;All Files (*.*)");
        break;
    case ResourceCategory::Objects:
        title = tr("Add Existing Object");
        filter = tr("GameMaker Objects (*.object.gmx);;All Files (*.*)");
        break;
    case ResourceCategory::Rooms:
        title = tr("Add Existing Room");
        filter = tr("GameMaker Rooms (*.room.gmx);;All Files (*.*)");
        break;
    case ResourceCategory::IncludedFiles:
        title = tr("Add Existing Included File");
        filter = tr("All Files (*.*)");
        break;
    case ResourceCategory::Extensions:
        title = tr("Import extension");
        filter = tr("GameMaker:Studio Extension (*.gmez);;"
                    "Extension File (*.extension.gmx);;"
                    "GameMaker Legacy Extension (*.gex)");
        break;
    default:
        return;
    }
    const QStringList paths = QFileDialog::getOpenFileNames(this, title, QString(), filter);
    if (!paths.isEmpty()) {
        importExternalFiles(paths, cat, parentGroup, QString(), /*promptResourceType=*/false);
    }
}

void MainWindow::onCheckReferences(ResourceCategory /*cat*/, const QString& resourceName) {
    if (resourceName.isEmpty()) return;
    const QRegularExpression re(QStringLiteral("\\b%1\\b").arg(QRegularExpression::escape(resourceName)));
    m_compileForm->setUserVisible(true);
    m_compileForm->appendCompileLine(tr("Checking references to '%1'...").arg(resourceName));
    int hits = 0;

    for (int i = 0; i < m_project.scripts.slotCount(); ++i) {
        if (const auto* sc = m_project.scripts.atSlot(i)) {
            const QStringList lines = sc->code.split(QLatin1Char('\n'));
            for (int l = 0; l < lines.size(); ++l) {
                if (re.match(lines[l]).hasMatch()) {
                    m_compileForm->appendCompileLine(
                        QStringLiteral("  Script %1 (line %2): %3").arg(sc->name).arg(l + 1).arg(lines[l].trimmed()));
                    ++hits;
                }
            }
        }
    }
    for (int i = 0; i < m_project.objects.slotCount(); ++i) {
        if (const auto* obj = m_project.objects.atSlot(i)) {
            if (obj->spriteName == resourceName) {
                m_compileForm->appendCompileLine(QStringLiteral("  Object %1: Sprite").arg(obj->name));
                ++hits;
            }
            if (obj->maskName == resourceName) {
                m_compileForm->appendCompileLine(QStringLiteral("  Object %1: Mask").arg(obj->name));
                ++hits;
            }
            if (obj->parentName == resourceName) {
                m_compileForm->appendCompileLine(QStringLiteral("  Object %1: Parent").arg(obj->name));
                ++hits;
            }
            for (const auto& ev : obj->events) {
                if (ev.eventType == 4 && ev.eventObjName == resourceName) {
                    m_compileForm->appendCompileLine(QStringLiteral("  Object %1: Collision Event").arg(obj->name));
                    ++hits;
                }
                for (const auto& act : ev.actions) {
                    if (act.whoName == resourceName) {
                        m_compileForm->appendCompileLine(QStringLiteral("  Object %1: Event %2/%3 Action Apply-To")
                                                             .arg(obj->name).arg(ev.eventType).arg(ev.eventNumb));
                        ++hits;
                    }
                    for (const auto& arg : act.arguments) {
                        if (re.match(arg.value).hasMatch()) {
                            m_compileForm->appendCompileLine(QStringLiteral("  Object %1: Event %2/%3 Action")
                                                                 .arg(obj->name).arg(ev.eventType).arg(ev.eventNumb));
                            ++hits;
                            break;
                        }
                    }
                }
            }
        }
    }
    for (int i = 0; i < m_project.rooms.slotCount(); ++i) {
        if (const auto* rm = m_project.rooms.atSlot(i)) {
            int instCount = 0;
            for (const auto& inst : rm->instances) {
                if (inst.objName == resourceName) ++instCount;
                if (!inst.creationCode.isEmpty() && re.match(inst.creationCode).hasMatch()) {
                    m_compileForm->appendCompileLine(QStringLiteral("  Room %1: Instance %2 creation code")
                                                         .arg(rm->name, inst.name));
                    ++hits;
                }
            }
            if (instCount > 0) {
                m_compileForm->appendCompileLine(QStringLiteral("  Room %1: %2 instance(s)").arg(rm->name).arg(instCount));
                hits += instCount;
            }
            for (int b = 0; b < 8; ++b) {
                if (rm->backgrounds[b].bgName == resourceName) {
                    m_compileForm->appendCompileLine(QStringLiteral("  Room %1: Background %2").arg(rm->name).arg(b));
                    ++hits;
                }
            }
            int tileCount = 0;
            for (const auto& tl : rm->tiles) {
                if (tl.bgName == resourceName) ++tileCount;
            }
            if (tileCount > 0) {
                m_compileForm->appendCompileLine(QStringLiteral("  Room %1: %2 tile(s)").arg(rm->name).arg(tileCount));
                hits += tileCount;
            }
            if (!rm->creationCode.isEmpty() && re.match(rm->creationCode).hasMatch()) {
                m_compileForm->appendCompileLine(QStringLiteral("  Room %1: Creation code").arg(rm->name));
                ++hits;
            }
        }
    }
    m_compileForm->appendCompileLine(tr("Reference check complete: %1 match(es) found.").arg(hits));
}

void MainWindow::onOpenInExplorer(ResourceCategory cat, const QString& /*resourceName*/) {
    if (m_project.filePath.isEmpty()) {
        VclMessageBox::information(this, tr("Open in Explorer"),
                                   tr("Save the project first before opening its directory in Explorer."));
        return;
    }
    QDir root = QFileInfo(m_project.filePath).dir();
    QString subDir;
    switch (cat) {
    case ResourceCategory::Sprites:       subDir = QStringLiteral("sprites"); break;
    case ResourceCategory::Sounds:        subDir = QStringLiteral("sound"); break;
    case ResourceCategory::Backgrounds:   subDir = QStringLiteral("background"); break;
    case ResourceCategory::Paths:         subDir = QStringLiteral("paths"); break;
    case ResourceCategory::Scripts:       subDir = QStringLiteral("scripts"); break;
    case ResourceCategory::Shaders:       subDir = QStringLiteral("shaders"); break;
    case ResourceCategory::Fonts:         subDir = QStringLiteral("fonts"); break;
    case ResourceCategory::Timelines:     subDir = QStringLiteral("timelines"); break;
    case ResourceCategory::Objects:       subDir = QStringLiteral("objects"); break;
    case ResourceCategory::Rooms:         subDir = QStringLiteral("rooms"); break;
    case ResourceCategory::IncludedFiles: subDir = QStringLiteral("datafiles"); break;
    case ResourceCategory::Extensions:    subDir = QStringLiteral("extensions"); break;
    default: break;
    }
    QString targetDir = (!subDir.isEmpty() && root.exists(subDir)) ? root.filePath(subDir) : root.absolutePath();
    QDesktopServices::openUrl(QUrl::fromLocalFile(targetDir));
}

void MainWindow::onExternalFilesDropped(const QStringList& filePaths,
                                        ResourceCategory targetCategory,
                                        QTreeWidgetItem* targetGroup,
                                        const QString& targetExtensionName) {
    importExternalFiles(filePaths, targetCategory, targetGroup, targetExtensionName, /*promptResourceType=*/true);
}

void MainWindow::importExternalFiles(const QStringList& filePaths,
                                     ResourceCategory targetCategory,
                                     QTreeWidgetItem* targetGroup,
                                     const QString& targetExtensionName,
                                     bool promptResourceType) {
    // Exact 1:1 GMS 1.4 "What resource to create?" modal dialog (344x105 client, iconless titlebar)
    auto promptChoice = [this](const QList<QPair<QString, ResourceCategory>>& choices,
                               ResourceCategory defaultChoice) -> std::optional<ResourceCategory> {
        VclDialog dlg(this, VclTitleBar::CloseOnly, false);
        dlg.setWindowTitle(tr("What resource to create?"));
        if (dlg.titleBar()) {
            dlg.titleBar()->setShowIcon(false);
        }
        dlg.setClientFixedSize(344, 105);
        auto* body = dlg.contentWidget();

        auto* lbl = new QLabel(tr("Please indicate the type of resource you want to create."), body);
        lbl->setGeometry(8, 17, 328, 18);
        lbl->setAlignment(Qt::AlignCenter);

        std::optional<ResourceCategory> picked;
        const int count = choices.size();
        int defaultIdx = 0;
        for (int i = 0; i < count; ++i) {
            if (choices[i].second == defaultChoice) {
                defaultIdx = i;
                break;
            }
        }
        for (int i = 0; i < count; ++i) {
            int bx = 16;
            if (count == 2) {
                bx = (i == 0) ? 16 : 256;
            } else if (count == 3) {
                bx = (i == 0) ? 16 : ((i == 1) ? 136 : 256);
            } else if (count > 1) {
                bx = 16 + i * ((344 - 32 - 73) / (count - 1));
            }
            auto* btn = new QPushButton(choices[i].first, body);
            btn->setGeometry(bx, 74, 73, 23);
            if (i == defaultIdx) {
                btn->setDefault(true);
                btn->setFocus();
            }
            const ResourceCategory catVal = choices[i].second;
            connect(btn, &QPushButton::clicked, &dlg, [&dlg, &picked, catVal]() {
                picked = catVal;
                dlg.accept();
            });
        }
        if (dlg.exec() == QDialog::Accepted) {
            return picked;
        }
        return std::nullopt;
    };

    auto sanitizeIdent = [](const QString& raw, const QString& fallbackPrefix) {
        QString out;
        out.reserve(raw.size());
        for (const QChar ch : raw) {
            if (ch.isLetterOrNumber() || ch == QLatin1Char('_')) {
                out.append(ch);
            } else {
                out.append(QLatin1Char('_'));
            }
        }
        if (out.isEmpty() || out.front().isDigit()) {
            out.prepend(fallbackPrefix);
        }
        return out;
    };

    auto uniqueNameFromBase = [&](ResourceCategory cat, const QString& base) {
        if (!m_project.resourceNameExists(base)) return base;
        for (int n = 1; n < 10000; ++n) {
            const QString cand = QStringLiteral("%1_%2").arg(base).arg(n);
            if (!m_project.resourceNameExists(cand)) return cand;
        }
        return m_project.generateUniqueName(cat);
    };

    auto includedGroupSubdir = [](QTreeWidgetItem* grp) -> QString {
        QStringList parts;
        for (QTreeWidgetItem* cur = grp; cur; cur = cur->parent()) {
            const int kind = cur->data(0, Qt::UserRole + 1).toInt();
            if (kind == 2) { // NodeGroup
                parts.prepend(cur->text(0));
            } else {
                break;
            }
        }
        return parts.join(QLatin1Char('/'));
    };

    auto addIncludedFile = [&](const QString& filePath, QTreeWidgetItem* grp) -> bool {
        const QFileInfo fi(filePath);
        QFile f(filePath);
        if (!f.open(QIODevice::ReadOnly)) return false;
        const QString fileName = fi.fileName();
        QTreeWidgetItem* dest = (targetCategory == ResourceCategory::IncludedFiles) ? grp : nullptr;
        const QString subdir = includedGroupSubdir(dest);
        const QString relPath = subdir.isEmpty() ? fileName : (subdir + QLatin1Char('/') + fileName);

        IncludedFileResource inc;
        inc.name = fileName;
        inc.origName = fileName;
        inc.filePath = relPath;
        inc.data = f.readAll();
        inc.size = static_cast<quint32>(inc.data.size());
        inc.store = true;
        inc.exists = true;
        inc.configCopyToMask.insert(m_project.activeConfigName, -1);

        // Replace existing included file if the exact same relative path already exists
        int existingIdx = -1;
        for (int i = 0; i < m_project.includedFiles.size(); ++i) {
            QString cur = m_project.includedFiles[i].filePath;
            cur.replace(QLatin1Char('\\'), QLatin1Char('/'));
            if (cur.compare(relPath, Qt::CaseInsensitive) == 0) {
                existingIdx = i;
                break;
            }
        }
        if (existingIdx >= 0) {
            m_project.includedFiles[existingIdx] = std::move(inc);
        } else {
            m_project.includedFiles.append(std::move(inc));
            m_resourceTree->addResourceItem(ResourceCategory::IncludedFiles, fileName, dest);
        }
        m_project.dirtyState.includedFilesDirty = true;
        m_project.dirtyState.markCategoryTreeDirty(ResourceCategory::IncludedFiles);
        m_project.trees.insert(ResourceCategory::IncludedFiles,
                               m_resourceTree->exportCategoryTree(ResourceCategory::IncludedFiles));
        m_compileForm->appendCompileLine(tr("Added included file '%1'.").arg(relPath));
        return true;
    };

    std::optional<ResourceCategory> cachedImageChoice;
    std::optional<ResourceCategory> cachedAudioChoice;

    QList<QPair<ResourceCategory, QString>> importedResources;
    bool anyImported = false;
    ResourceCategory lastCat = targetCategory;
    QString lastResName;

    for (const QString& filePath : filePaths) {
        const QFileInfo fi(filePath);
        if (!fi.exists() || !fi.isFile()) {
            continue;
        }
        const QString lowerName = fi.fileName().toLower();
        const QString ext = fi.suffix().toLower();

        // 1. Dropped/added explicitly onto Included Files -> add any file directly as Included File
        if (targetCategory == ResourceCategory::IncludedFiles) {
            if (addIncludedFile(filePath, targetGroup)) {
                anyImported = true;
                lastCat = ResourceCategory::IncludedFiles;
                lastResName = fi.fileName();
                importedResources.append({ResourceCategory::IncludedFiles, fi.fileName()});
            }
            continue;
        }

        // 2. Dropped directly onto a GMS Extension -> add as ExtensionFile
        if (targetCategory == ResourceCategory::Extensions && !targetExtensionName.isEmpty()) {
            for (auto& e : m_project.gmsExtensions) {
                if (e.name == targetExtensionName) {
                    ExtensionFile ef;
                    ef.filename = fi.fileName();
                    ef.origName = filePath;
                    if (ext == QStringLiteral("gml")) ef.kind = 2;
                    else if (ext == QStringLiteral("js")) ef.kind = 5;
                    else if (ext == QStringLiteral("dll") || ext == QStringLiteral("so") || ext == QStringLiteral("dylib")) ef.kind = 1;
                    else ef.kind = 4;
                    e.files.append(std::move(ef));
                    e.rawXml.clear();
                    m_project.dirtyState.markResourceDirty(ResourceCategory::Extensions, e.name);
                    anyImported = true;
                    lastCat = ResourceCategory::Extensions;
                    lastResName = e.name;
                    m_compileForm->appendCompileLine(tr("Added '%1' to extension '%2'.").arg(fi.fileName(), e.name));
                    break;
                }
            }
            continue;
        }

        // 3. Project files (.project.gmx / .gm82 / .gm81 / .gmk) dropped onto the IDE -> open directly
        if (promptResourceType &&
            (lowerName.endsWith(QStringLiteral(".project.gmx")) ||
             ext == QStringLiteral("gm82") || ext == QStringLiteral("gm81") || ext == QStringLiteral("gmk"))) {
            openProjectFile(filePath);
            return;
        }

        // 3b. Native GMS 1.4 single-resource XML files (*.XXX.gmx)
        auto finishGmxImport = [&](ResourceCategory cat, const QString& createdName, const QString& typeLabel) {
            m_project.dirtyState.markResourceDirty(cat, createdName);
            QTreeWidgetItem* dest = (targetCategory == cat) ? targetGroup : nullptr;
            m_resourceTree->addResourceItem(cat, createdName, dest);
            m_project.trees.insert(cat, m_resourceTree->exportCategoryTree(cat));
            anyImported = true;
            lastCat = cat;
            lastResName = createdName;
            importedResources.append({cat, createdName});
            m_compileForm->appendCompileLine(tr("Imported %1 '%2' from %3.").arg(typeLabel, createdName, fi.fileName()));
        };
        auto reportGmxError = [&](const QString& err) {
            m_compileForm->appendCompileLine(tr("Failed to import %1: %2").arg(fi.fileName(), err));
            if (!promptResourceType) {
                VclMessageBox::warning(this, tr("Import Error"),
                                       tr("Could not import '%1':\n%2").arg(fi.fileName(), err));
            }
        };

        if (lowerName.endsWith(QStringLiteral(".sprite.gmx"))) {
            SpriteResource spr;
            QString err;
            if (GmxBackend::loadSpriteFile(filePath, spr, &err)) {
                spr.name = uniqueNameFromBase(ResourceCategory::Sprites,
                                              sanitizeIdent(spr.name, QStringLiteral("spr_")));
                const QString created = spr.name;
                m_project.sprites.append(std::move(spr));
                finishGmxImport(ResourceCategory::Sprites, created, tr("sprite"));
            } else {
                reportGmxError(err);
            }
            continue;
        }
        if (lowerName.endsWith(QStringLiteral(".sound.gmx"))) {
            SoundResource snd;
            QString err;
            if (GmxBackend::loadSoundFile(filePath, snd, &err)) {
                snd.name = uniqueNameFromBase(ResourceCategory::Sounds,
                                              sanitizeIdent(snd.name, QStringLiteral("snd_")));
                const QString created = snd.name;
                m_project.sounds.append(std::move(snd));
                finishGmxImport(ResourceCategory::Sounds, created, tr("sound"));
            } else {
                reportGmxError(err);
            }
            continue;
        }
        if (lowerName.endsWith(QStringLiteral(".background.gmx"))) {
            BackgroundResource bg;
            QString err;
            if (GmxBackend::loadBackgroundFile(filePath, bg, &err)) {
                bg.name = uniqueNameFromBase(ResourceCategory::Backgrounds,
                                             sanitizeIdent(bg.name, QStringLiteral("bg_")));
                const QString created = bg.name;
                m_project.backgrounds.append(std::move(bg));
                finishGmxImport(ResourceCategory::Backgrounds, created, tr("background"));
            } else {
                reportGmxError(err);
            }
            continue;
        }
        if (lowerName.endsWith(QStringLiteral(".path.gmx"))) {
            PathResource pt;
            QString err;
            if (GmxBackend::loadPathFile(filePath, pt, &err)) {
                pt.name = uniqueNameFromBase(ResourceCategory::Paths,
                                             sanitizeIdent(pt.name, QStringLiteral("path_")));
                const QString created = pt.name;
                m_project.paths.append(std::move(pt));
                finishGmxImport(ResourceCategory::Paths, created, tr("path"));
            } else {
                reportGmxError(err);
            }
            continue;
        }
        if (lowerName.endsWith(QStringLiteral(".font.gmx"))) {
            FontResource fn;
            QString err;
            if (GmxBackend::loadFontFile(filePath, fn, &err)) {
                fn.name = uniqueNameFromBase(ResourceCategory::Fonts,
                                             sanitizeIdent(fn.name, QStringLiteral("fnt_")));
                const QString created = fn.name;
                m_project.fonts.append(std::move(fn));
                finishGmxImport(ResourceCategory::Fonts, created, tr("font"));
            } else {
                reportGmxError(err);
            }
            continue;
        }
        if (lowerName.endsWith(QStringLiteral(".timeline.gmx"))) {
            TimelineResource tl;
            QString err;
            if (GmxBackend::loadTimelineFile(filePath, tl, &err)) {
                tl.name = uniqueNameFromBase(ResourceCategory::Timelines,
                                             sanitizeIdent(tl.name, QStringLiteral("tl_")));
                const QString created = tl.name;
                m_project.timelines.append(std::move(tl));
                finishGmxImport(ResourceCategory::Timelines, created, tr("time line"));
            } else {
                reportGmxError(err);
            }
            continue;
        }
        if (lowerName.endsWith(QStringLiteral(".object.gmx"))) {
            ObjectResource obj;
            QString err;
            if (GmxBackend::loadObjectFile(filePath, obj, &err)) {
                obj.name = uniqueNameFromBase(ResourceCategory::Objects,
                                              sanitizeIdent(obj.name, QStringLiteral("obj_")));
                const QString created = obj.name;
                m_project.objects.append(std::move(obj));
                finishGmxImport(ResourceCategory::Objects, created, tr("object"));
            } else {
                reportGmxError(err);
            }
            continue;
        }
        if (lowerName.endsWith(QStringLiteral(".room.gmx"))) {
            RoomResource rm;
            QString err;
            if (GmxBackend::loadRoomFile(filePath, rm, &err)) {
                rm.name = uniqueNameFromBase(ResourceCategory::Rooms,
                                             sanitizeIdent(rm.name, QStringLiteral("rm_")));
                const QString created = rm.name;
                m_project.rooms.append(std::move(rm));
                finishGmxImport(ResourceCategory::Rooms, created, tr("room"));
            } else {
                reportGmxError(err);
            }
            continue;
        }
        auto registerImportedExtension = [&](ExtensionResource&& ext, const QString& sourceName) -> bool {
            const QString origExtName = ext.name.trimmed().isEmpty() ? QStringLiteral("ext_imported") : ext.name.trimmed();
            int existingIdx = -1;
            for (int i = 0; i < m_project.gmsExtensions.size(); ++i) {
                if (m_project.gmsExtensions[i].name.compare(origExtName, Qt::CaseInsensitive) == 0) {
                    existingIdx = i;
                    break;
                }
            }

            if (existingIdx >= 0) {
                const auto reply = VclMessageBox::question(
                    this,
                    tr("Import extension"),
                    tr("Extension '%1' already exists in this project.\n"
                       "Do you want to replace it? (Choose No to import with a new name.)")
                        .arg(m_project.gmsExtensions[existingIdx].name),
                    QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel,
                    QMessageBox::Yes);
                if (reply == QMessageBox::Cancel) {
                    return false;
                }
                if (reply == QMessageBox::Yes) {
                    const QString keepName = m_project.gmsExtensions[existingIdx].name;
                    if (ext.name != keepName) {
                        ext.name = keepName;
                        ext.rawXml.clear();
                    }
                    m_project.gmsExtensions[existingIdx] = std::move(ext);
                    m_project.dirtyState.markResourceDirty(ResourceCategory::Extensions, keepName);
                    m_resourceTree->updateResourceItem(ResourceCategory::Extensions, keepName, keepName);
                    anyImported = true;
                    lastCat = ResourceCategory::Extensions;
                    lastResName = keepName;
                    importedResources.append({ResourceCategory::Extensions, keepName});
                    m_compileForm->appendCompileLine(tr("Replaced extension '%1' from %2.").arg(keepName, sourceName));
                    return true;
                }
                // User chose No -> generate a unique suffix
                auto extExists = [&](const QString& cand) {
                    for (const auto& existing : m_project.gmsExtensions) {
                        if (existing.name.compare(cand, Qt::CaseInsensitive) == 0) return true;
                    }
                    return false;
                };
                QString uniqueExt = origExtName;
                for (int n = 1; n < 10000; ++n) {
                    const QString cand = QStringLiteral("%1_%2").arg(origExtName).arg(n);
                    if (!extExists(cand)) {
                        uniqueExt = cand;
                        break;
                    }
                }
                ext.name = uniqueExt;
                ext.rawXml.clear();
            } else {
                ext.name = origExtName;
            }

            const QString created = ext.name;
            m_project.gmsExtensions.append(std::move(ext));
            finishGmxImport(ResourceCategory::Extensions, created, tr("extension"));
            return true;
        };

        auto makeExtensionStagingDir = [&](const QString& hint) -> QString {
            const QString baseTemp = m_settings.tempDirectory.isEmpty()
                                         ? QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                                         : m_settings.tempDirectory;
            const QString token = QUuid::createUuid().toString(QUuid::Id128).left(12);
            QString safeHint = hint;
            for (QChar& c : safeHint) {
                if (!c.isLetterOrNumber() && c != QLatin1Char('_') && c != QLatin1Char('-')) c = QLatin1Char('_');
            }
            const QString dir = QDir(baseTemp).filePath(QStringLiteral("gm_qt_ext_%1_%2").arg(safeHint.left(24), token));
            QDir().mkpath(dir);
            m_importedExtTempDirs.append(dir);
            return dir;
        };

        if (lowerName.endsWith(QStringLiteral(".extension.gmx"))) {
            if (!m_profile.hasEmbeddedExtensions) {
                reportGmxError(tr("Extensions are not supported in the current project dialect."));
                continue;
            }
            ExtensionResource ext;
            QString err;
            if (GmxBackend::loadExtensionFile(filePath, ext, &err)) {
                registerImportedExtension(std::move(ext), fi.fileName());
            } else {
                reportGmxError(err);
            }
            continue;
        }

        if (ext == QStringLiteral("gex")) {
            if (!m_profile.hasEmbeddedExtensions) {
                reportGmxError(tr("Importing .gex into the resource tree requires a GameMaker: Studio 1.4 project.\n"
                                  "For GM 8.x projects, use Resources -> Select Extension Packages -> Install."));
                continue;
            }
            const QString stageDir = makeExtensionStagingDir(fi.completeBaseName());
            ExtensionResource extRes;
            QString err;
            if (GmxBackend::importGexExtension(filePath, stageDir, m_project.activeConfigName, extRes, &err)) {
                registerImportedExtension(std::move(extRes), fi.fileName());
            } else {
                QDir(stageDir).removeRecursively();
                m_importedExtTempDirs.removeOne(stageDir);
                reportGmxError(err);
            }
            continue;
        }

        if (ext == QStringLiteral("gmez")) {
            if (!m_profile.hasEmbeddedExtensions) {
                reportGmxError(tr("GameMaker: Studio .gmez packages are only supported in GMS 1.4 projects."));
                continue;
            }
            const QString extractRoot = makeExtensionStagingDir(fi.completeBaseName());
            QString err;
            if (!ArchiveExtractor::extractToDirectory(filePath, extractRoot, &err)) {
                QDir(extractRoot).removeRecursively();
                m_importedExtTempDirs.removeOne(extractRoot);
                reportGmxError(err);
                continue;
            }

            // Locate all *.extension.gmx descriptors inside the extracted GMEZ archive
            QStringList extGmxFiles;
            {
                QDirIterator it(extractRoot, {QStringLiteral("*.extension.gmx")},
                                QDir::Files, QDirIterator::Subdirectories);
                while (it.hasNext()) {
                    extGmxFiles.append(it.next());
                }
                extGmxFiles.sort(Qt::CaseInsensitive);
            }

            bool gmezImportedAnything = false;
            for (const QString& extGmxPath : extGmxFiles) {
                ExtensionResource extRes;
                QString extErr;
                if (!GmxBackend::loadExtensionFile(extGmxPath, extRes, &extErr)) {
                    reportGmxError(extErr);
                    continue;
                }
                // Resolve payload directory robustly across official GMS 1.4 and community .gmez layouts
                if (extRes.payloadSourceDir.isEmpty() || !QDir(extRes.payloadSourceDir).exists()) {
                    const QFileInfo egFi(extGmxPath);
                    QString base = egFi.fileName();
                    if (base.endsWith(QStringLiteral(".extension.gmx"), Qt::CaseInsensitive)) {
                        base.chop(14);
                    }
                    const QStringList candidates = {
                        egFi.dir().filePath(base),
                        egFi.dir().filePath(extRes.name),
                        QDir(extractRoot).filePath(QStringLiteral("extensions/") + base),
                        QDir(extractRoot).filePath(QStringLiteral("extensions/") + extRes.name),
                        QDir(extractRoot).filePath(QStringLiteral("IncludedResources")),
                        egFi.absolutePath(),
                    };
                    for (const QString& cand : candidates) {
                        if (!cand.isEmpty() && QDir(cand).exists()) {
                            bool hasPayload = (cand != egFi.absolutePath());
                            if (!hasPayload) {
                                for (const auto& ef : extRes.files) {
                                    if (!ef.filename.isEmpty() && QFileInfo::exists(QDir(cand).filePath(ef.filename))) {
                                        hasPayload = true;
                                        break;
                                    }
                                }
                            }
                            if (hasPayload) {
                                extRes.payloadSourceDir = cand;
                                break;
                            }
                        }
                    }
                }
                if (registerImportedExtension(std::move(extRes), fi.fileName())) {
                    gmezImportedAnything = true;
                }
            }

            // Also import any bundled Assets/ resources packaged inside the .gmez (Sprites..Rooms, Datafiles)
            QStringList assetRoots;
            const QString assetsDir = QDir(extractRoot).filePath(QStringLiteral("Assets"));
            if (QDir(assetsDir).exists()) {
                assetRoots.append(assetsDir);
            } else {
                assetRoots.append(extractRoot);
            }

            auto collectAssetFiles = [&](const QStringList& subdirs, const QStringList& patterns) -> QStringList {
                QStringList found;
                for (const QString& root : assetRoots) {
                    for (const QString& sub : subdirs) {
                        const QString d = QDir(root).filePath(sub);
                        if (!QDir(d).exists()) continue;
                        QDirIterator it(d, patterns, QDir::Files, QDirIterator::Subdirectories);
                        while (it.hasNext()) found.append(it.next());
                    }
                }
                found.sort(Qt::CaseInsensitive);
                return found;
            };

            for (const QString& p : collectAssetFiles({QStringLiteral("Sprites"), QStringLiteral("sprites")},
                                                      {QStringLiteral("*.sprite.gmx")})) {
                SpriteResource spr;
                if (GmxBackend::loadSpriteFile(p, spr)) {
                    spr.name = uniqueNameFromBase(ResourceCategory::Sprites, sanitizeIdent(spr.name, QStringLiteral("spr_")));
                    const QString created = spr.name;
                    m_project.sprites.append(std::move(spr));
                    finishGmxImport(ResourceCategory::Sprites, created, tr("sprite"));
                    gmezImportedAnything = true;
                }
            }
            for (const QString& p : collectAssetFiles({QStringLiteral("Sounds"), QStringLiteral("sound"), QStringLiteral("sounds")},
                                                      {QStringLiteral("*.sound.gmx")})) {
                SoundResource snd;
                if (GmxBackend::loadSoundFile(p, snd)) {
                    snd.name = uniqueNameFromBase(ResourceCategory::Sounds, sanitizeIdent(snd.name, QStringLiteral("snd_")));
                    const QString created = snd.name;
                    m_project.sounds.append(std::move(snd));
                    finishGmxImport(ResourceCategory::Sounds, created, tr("sound"));
                    gmezImportedAnything = true;
                }
            }
            for (const QString& p : collectAssetFiles({QStringLiteral("Backgrounds"), QStringLiteral("background"), QStringLiteral("backgrounds")},
                                                      {QStringLiteral("*.background.gmx")})) {
                BackgroundResource bg;
                if (GmxBackend::loadBackgroundFile(p, bg)) {
                    bg.name = uniqueNameFromBase(ResourceCategory::Backgrounds, sanitizeIdent(bg.name, QStringLiteral("bg_")));
                    const QString created = bg.name;
                    m_project.backgrounds.append(std::move(bg));
                    finishGmxImport(ResourceCategory::Backgrounds, created, tr("background"));
                    gmezImportedAnything = true;
                }
            }
            for (const QString& p : collectAssetFiles({QStringLiteral("Paths"), QStringLiteral("paths")},
                                                      {QStringLiteral("*.path.gmx")})) {
                PathResource pt;
                if (GmxBackend::loadPathFile(p, pt)) {
                    pt.name = uniqueNameFromBase(ResourceCategory::Paths, sanitizeIdent(pt.name, QStringLiteral("pth_")));
                    const QString created = pt.name;
                    m_project.paths.append(std::move(pt));
                    finishGmxImport(ResourceCategory::Paths, created, tr("path"));
                    gmezImportedAnything = true;
                }
            }
            for (const QString& p : collectAssetFiles({QStringLiteral("Scripts"), QStringLiteral("scripts")},
                                                      {QStringLiteral("*.gml"), QStringLiteral("*.script.gmx")})) {
                QFile sf(p);
                if (!sf.open(QIODevice::ReadOnly)) continue;
                QString code = QString::fromUtf8(sf.readAll());
                QString base = QFileInfo(p).fileName();
                if (base.endsWith(QStringLiteral(".script.gmx"), Qt::CaseInsensitive)) base.chop(11);
                else if (base.endsWith(QStringLiteral(".gml"), Qt::CaseInsensitive)) base.chop(4);
                const QString nm = uniqueNameFromBase(ResourceCategory::Scripts, sanitizeIdent(base, QStringLiteral("scr_")));
                const QString created = m_project.createResource(ResourceCategory::Scripts, nm);
                if (auto* sc = m_project.scripts.findByName(created)) sc->code = code;
                finishGmxImport(ResourceCategory::Scripts, created, tr("script"));
                gmezImportedAnything = true;
            }
            for (const QString& p : collectAssetFiles({QStringLiteral("Shaders"), QStringLiteral("shaders")},
                                                      {QStringLiteral("*.shader"), QStringLiteral("*.shader.gmx")})) {
                QFile sf(p);
                if (!sf.open(QIODevice::ReadOnly)) continue;
                const QString content = QString::fromUtf8(sf.readAll());
                QString base = QFileInfo(p).fileName();
                if (base.endsWith(QStringLiteral(".shader.gmx"), Qt::CaseInsensitive)) base.chop(11);
                else if (base.endsWith(QStringLiteral(".shader"), Qt::CaseInsensitive)) base.chop(7);
                const QString nm = uniqueNameFromBase(ResourceCategory::Shaders, sanitizeIdent(base, QStringLiteral("shd_")));
                const QString created = m_project.createResource(ResourceCategory::Shaders, nm);
                if (auto* sh = m_project.shaders.findByName(created)) {
                    const QString marker = QStringLiteral("//######################_==_YOYO_SHADER_MARKER_==_######################@~");
                    const int idx = content.indexOf(marker);
                    if (idx >= 0) {
                        sh->vertexCode = content.left(idx);
                        sh->fragmentCode = content.mid(idx + marker.size());
                    } else {
                        sh->vertexCode = content;
                    }
                }
                finishGmxImport(ResourceCategory::Shaders, created, tr("shader"));
                gmezImportedAnything = true;
            }
            for (const QString& p : collectAssetFiles({QStringLiteral("Fonts"), QStringLiteral("fonts")},
                                                      {QStringLiteral("*.font.gmx")})) {
                FontResource fn;
                if (GmxBackend::loadFontFile(p, fn)) {
                    fn.name = uniqueNameFromBase(ResourceCategory::Fonts, sanitizeIdent(fn.name, QStringLiteral("fnt_")));
                    const QString created = fn.name;
                    m_project.fonts.append(std::move(fn));
                    finishGmxImport(ResourceCategory::Fonts, created, tr("font"));
                    gmezImportedAnything = true;
                }
            }
            for (const QString& p : collectAssetFiles({QStringLiteral("Timelines"), QStringLiteral("timelines")},
                                                      {QStringLiteral("*.timeline.gmx")})) {
                TimelineResource tl;
                if (GmxBackend::loadTimelineFile(p, tl)) {
                    tl.name = uniqueNameFromBase(ResourceCategory::Timelines, sanitizeIdent(tl.name, QStringLiteral("tl_")));
                    const QString created = tl.name;
                    m_project.timelines.append(std::move(tl));
                    finishGmxImport(ResourceCategory::Timelines, created, tr("time line"));
                    gmezImportedAnything = true;
                }
            }
            for (const QString& p : collectAssetFiles({QStringLiteral("Objects"), QStringLiteral("objects")},
                                                      {QStringLiteral("*.object.gmx")})) {
                ObjectResource obj;
                if (GmxBackend::loadObjectFile(p, obj)) {
                    obj.name = uniqueNameFromBase(ResourceCategory::Objects, sanitizeIdent(obj.name, QStringLiteral("obj_")));
                    const QString created = obj.name;
                    m_project.objects.append(std::move(obj));
                    finishGmxImport(ResourceCategory::Objects, created, tr("object"));
                    gmezImportedAnything = true;
                }
            }
            for (const QString& p : collectAssetFiles({QStringLiteral("Rooms"), QStringLiteral("rooms")},
                                                      {QStringLiteral("*.room.gmx")})) {
                RoomResource rm;
                if (GmxBackend::loadRoomFile(p, rm)) {
                    rm.name = uniqueNameFromBase(ResourceCategory::Rooms, sanitizeIdent(rm.name, QStringLiteral("rm_")));
                    const QString created = rm.name;
                    m_project.rooms.append(std::move(rm));
                    finishGmxImport(ResourceCategory::Rooms, created, tr("room"));
                    gmezImportedAnything = true;
                }
            }
            for (const QString& p : collectAssetFiles({QStringLiteral("datafiles"), QStringLiteral("Datafiles")},
                                                      {QStringLiteral("*")})) {
                if (addIncludedFile(p, nullptr)) {
                    anyImported = true;
                    lastCat = ResourceCategory::IncludedFiles;
                    lastResName = QFileInfo(p).fileName();
                    importedResources.append({ResourceCategory::IncludedFiles, lastResName});
                    gmezImportedAnything = true;
                }
            }

            if (!gmezImportedAnything) {
                QDir(extractRoot).removeRecursively();
                m_importedExtTempDirs.removeOne(extractRoot);
                if (extGmxFiles.isEmpty()) {
                    reportGmxError(tr("Unable to find an extension within the GMEZ file."));
                }
            }
            continue;
        }

        // 4. Image files -> prompt "Sprite / Background / Included File" on drag-drop (exact GMS 1.4 behavior)
        if (ext == QStringLiteral("png") || ext == QStringLiteral("bmp") ||
            ext == QStringLiteral("jpg") || ext == QStringLiteral("jpeg") ||
            ext == QStringLiteral("gif") || ext == QStringLiteral("ico") ||
            ext == QStringLiteral("tif") || ext == QStringLiteral("tiff")) {
            ResourceCategory chosen = (targetCategory == ResourceCategory::Backgrounds)
                                          ? ResourceCategory::Backgrounds
                                          : ResourceCategory::Sprites;
            if (promptResourceType) {
                if (!cachedImageChoice.has_value()) {
                    QList<QPair<QString, ResourceCategory>> opts = {
                        {tr("Sprite"), ResourceCategory::Sprites},
                        {tr("Background"), ResourceCategory::Backgrounds},
                    };
                    if (m_profile.hasIncludedFilesTree) {
                        opts.append({tr("Included File"), ResourceCategory::IncludedFiles});
                    }
                    cachedImageChoice = promptChoice(opts, chosen);
                    if (!cachedImageChoice.has_value()) {
                        return; // User closed / cancelled dialog
                    }
                }
                chosen = *cachedImageChoice;
            }

            if (chosen == ResourceCategory::IncludedFiles) {
                if (addIncludedFile(filePath, targetGroup)) {
                    anyImported = true;
                    lastCat = ResourceCategory::IncludedFiles;
                    lastResName = fi.fileName();
                    importedResources.append({ResourceCategory::IncludedFiles, fi.fileName()});
                }
                continue;
            }

            QVector<QImage> frames;
            QImageReader reader(filePath);
            if (reader.supportsAnimation() && reader.imageCount() > 1) {
                for (int i = 0; i < reader.imageCount(); ++i) {
                    QImage img = reader.read();
                    if (!img.isNull()) frames.append(img.convertToFormat(QImage::Format_ARGB32));
                }
            }
            if (frames.isEmpty()) {
                QImage single(filePath);
                if (!single.isNull()) frames.append(single.convertToFormat(QImage::Format_ARGB32));
            }
            if (frames.isEmpty()) continue;

            if (chosen == ResourceCategory::Backgrounds) {
                const QString name = uniqueNameFromBase(ResourceCategory::Backgrounds,
                                                        sanitizeIdent(fi.completeBaseName(), QStringLiteral("bg_")));
                const QString created = m_project.createResource(ResourceCategory::Backgrounds, name);
                if (auto* bg = m_project.backgrounds.findByName(created)) {
                    bg->image = frames.first();
                }
                QTreeWidgetItem* dest = (targetCategory == ResourceCategory::Backgrounds) ? targetGroup : nullptr;
                m_resourceTree->addResourceItem(ResourceCategory::Backgrounds, created, dest);
                m_project.trees.insert(ResourceCategory::Backgrounds,
                                       m_resourceTree->exportCategoryTree(ResourceCategory::Backgrounds));
                anyImported = true;
                lastCat = ResourceCategory::Backgrounds;
                lastResName = created;
                importedResources.append({ResourceCategory::Backgrounds, created});
                m_compileForm->appendCompileLine(tr("Imported background '%1' from %2.").arg(created, fi.fileName()));
            } else {
                const QString name = uniqueNameFromBase(ResourceCategory::Sprites,
                                                        sanitizeIdent(fi.completeBaseName(), QStringLiteral("spr_")));
                const QString created = m_project.createResource(ResourceCategory::Sprites, name);
                if (auto* sp = m_project.sprites.findByName(created)) {
                    sp->frames = frames;
                    sp->bboxRight = qMax(0, frames.first().width() - 1);
                    sp->bboxBottom = qMax(0, frames.first().height() - 1);
                }
                QTreeWidgetItem* dest = (targetCategory == ResourceCategory::Sprites) ? targetGroup : nullptr;
                m_resourceTree->addResourceItem(ResourceCategory::Sprites, created, dest);
                m_project.trees.insert(ResourceCategory::Sprites,
                                       m_resourceTree->exportCategoryTree(ResourceCategory::Sprites));
                anyImported = true;
                lastCat = ResourceCategory::Sprites;
                lastResName = created;
                importedResources.append({ResourceCategory::Sprites, created});
                m_compileForm->appendCompileLine(tr("Imported sprite '%1' (%2 frame(s)) from %3.")
                                                     .arg(created).arg(frames.size()).arg(fi.fileName()));
            }
            continue;
        }

        // 5. Audio files -> prompt "Sound / Included File" on drag-drop (exact GMS 1.4 behavior)
        if (ext == QStringLiteral("wav") || ext == QStringLiteral("ogg") ||
            ext == QStringLiteral("mp3") || ext == QStringLiteral("mid") || ext == QStringLiteral("midi")) {
            ResourceCategory chosen = ResourceCategory::Sounds;
            if (promptResourceType && m_profile.hasIncludedFilesTree) {
                if (!cachedAudioChoice.has_value()) {
                    cachedAudioChoice = promptChoice({
                        {tr("Sound"), ResourceCategory::Sounds},
                        {tr("Included File"), ResourceCategory::IncludedFiles},
                    }, ResourceCategory::Sounds);
                    if (!cachedAudioChoice.has_value()) {
                        return;
                    }
                }
                chosen = *cachedAudioChoice;
            }
            if (chosen == ResourceCategory::IncludedFiles) {
                if (addIncludedFile(filePath, targetGroup)) {
                    anyImported = true;
                    lastCat = ResourceCategory::IncludedFiles;
                    lastResName = fi.fileName();
                    importedResources.append({ResourceCategory::IncludedFiles, fi.fileName()});
                }
                continue;
            }

            QFile f(filePath);
            if (!f.open(QIODevice::ReadOnly)) continue;
            const QString name = uniqueNameFromBase(ResourceCategory::Sounds,
                                                    sanitizeIdent(fi.completeBaseName(), QStringLiteral("snd_")));
            const QString created = m_project.createResource(ResourceCategory::Sounds, name);
            if (auto* snd = m_project.sounds.findByName(created)) {
                snd->extension = QStringLiteral(".") + ext;
                snd->origName = fi.fileName();
                snd->data = f.readAll();
                snd->kind = (ext == QStringLiteral("mp3") || ext == QStringLiteral("ogg")) ? 1 : 0;
            }
            QTreeWidgetItem* dest = (targetCategory == ResourceCategory::Sounds) ? targetGroup : nullptr;
            m_resourceTree->addResourceItem(ResourceCategory::Sounds, created, dest);
            m_project.trees.insert(ResourceCategory::Sounds,
                                   m_resourceTree->exportCategoryTree(ResourceCategory::Sounds));
            anyImported = true;
            lastCat = ResourceCategory::Sounds;
            lastResName = created;
            importedResources.append({ResourceCategory::Sounds, created});
            m_compileForm->appendCompileLine(tr("Imported sound '%1' from %2.").arg(created, fi.fileName()));
            continue;
        }

        // 6. GML script files (and .txt explicitly dropped on Scripts) -> import directly as Script
        if (ext == QStringLiteral("gml") ||
            (ext == QStringLiteral("txt") && targetCategory == ResourceCategory::Scripts)) {
            QFile f(filePath);
            if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
            const QString name = uniqueNameFromBase(ResourceCategory::Scripts,
                                                    sanitizeIdent(fi.completeBaseName(), QStringLiteral("scr_")));
            const QString created = m_project.createResource(ResourceCategory::Scripts, name);
            if (auto* sc = m_project.scripts.findByName(created)) {
                sc->code = QString::fromUtf8(f.readAll());
            }
            QTreeWidgetItem* dest = (targetCategory == ResourceCategory::Scripts) ? targetGroup : nullptr;
            m_resourceTree->addResourceItem(ResourceCategory::Scripts, created, dest);
            m_project.trees.insert(ResourceCategory::Scripts,
                                   m_resourceTree->exportCategoryTree(ResourceCategory::Scripts));
            anyImported = true;
            lastCat = ResourceCategory::Scripts;
            lastResName = created;
            importedResources.append({ResourceCategory::Scripts, created});
            m_compileForm->appendCompileLine(tr("Imported script '%1' from %2.").arg(created, fi.fileName()));
            continue;
        }

        // 7. Shader files -> import directly as Shader (GMS 1.4 only)
        if (m_profile.hasShaders &&
            (ext == QStringLiteral("shader") || ext == QStringLiteral("glsl") ||
             ext == QStringLiteral("vsh") || ext == QStringLiteral("fsh"))) {
            QFile f(filePath);
            if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
            const QString content = QString::fromUtf8(f.readAll());
            const QString name = uniqueNameFromBase(ResourceCategory::Shaders,
                                                    sanitizeIdent(fi.completeBaseName(), QStringLiteral("shd_")));
            const QString created = m_project.createResource(ResourceCategory::Shaders, name);
            if (auto* sh = m_project.shaders.findByName(created)) {
                const QString marker = QStringLiteral("//######################_==_YOYO_SHADER_MARKER_==_######################@~");
                const int idx = content.indexOf(marker);
                if (idx >= 0) {
                    sh->vertexCode = content.left(idx);
                    sh->fragmentCode = content.mid(idx + marker.size());
                } else if (ext == QStringLiteral("fsh")) {
                    sh->fragmentCode = content;
                } else {
                    sh->vertexCode = content;
                }
            }
            QTreeWidgetItem* dest = (targetCategory == ResourceCategory::Shaders) ? targetGroup : nullptr;
            m_resourceTree->addResourceItem(ResourceCategory::Shaders, created, dest);
            m_project.trees.insert(ResourceCategory::Shaders,
                                   m_resourceTree->exportCategoryTree(ResourceCategory::Shaders));
            anyImported = true;
            lastCat = ResourceCategory::Shaders;
            lastResName = created;
            importedResources.append({ResourceCategory::Shaders, created});
            m_compileForm->appendCompileLine(tr("Imported shader '%1' from %2.").arg(created, fi.fileName()));
            continue;
        }

        // 8. Any other unrecognized file dropped onto GMS project -> add directly as Included File
        if (m_profile.hasIncludedFilesTree) {
            if (addIncludedFile(filePath, targetGroup)) {
                anyImported = true;
                lastCat = ResourceCategory::IncludedFiles;
                lastResName = fi.fileName();
                importedResources.append({ResourceCategory::IncludedFiles, fi.fileName()});
            }
        }
    }

    if (anyImported) {
        QSet<ResourceCategory> touchedCats;
        for (const auto& pair : importedResources) {
            if (m_resourceTree->findResourceItem(pair.first, pair.second)) {
                m_resourceTree->updateResourceItem(pair.first, pair.second, pair.second);
            } else {
                touchedCats.insert(pair.first);
            }
        }
        for (ResourceCategory tc : touchedCats) {
            m_resourceTree->rebuildCategory(tc);
        }
        if (!lastResName.isEmpty()) {
            m_resourceTree->selectResource(lastCat, lastResName);
        }
        if (m_workspace) {
            for (const auto& pair : importedResources) {
                m_workspace->notifyResourceUpdated(pair.first, pair.second);
            }
        }
        markProjectDirty();
        if (!importedResources.isEmpty() && importedResources.size() <= 10) {
            for (const auto& pair : importedResources) {
                if (pair.first != ResourceCategory::IncludedFiles) {
                    onOpenResource(pair.first, pair.second);
                }
            }
        }
    }
}

void MainWindow::onOpenResource(ResourceCategory cat, const QString& resourceName) {
    // --- Full Milestone 3 Specialized Resource Editors ---
    if (cat == ResourceCategory::Triggers) {
        onEditTriggers(resourceName);
        return;
    }
    if (cat == ResourceCategory::Macros) {
        if (resourceName.isEmpty() || resourceName == QStringLiteral("__ALL__") ||
            resourceName == tr("All configurations")) {
            onEditMacros();
        } else {
            GmsConfig* targetCfg = nullptr;
            for (auto& c : m_project.gmsConfigs) {
                if (c.name == resourceName) {
                    targetCfg = &c;
                    break;
                }
            }
            if (!targetCfg) {
                GmsConfig def;
                def.name = resourceName;
                m_project.gmsConfigs.append(def);
                targetCfg = &m_project.gmsConfigs.last();
            }
            MacrosEditorDialog dlg(targetCfg->configMacros, m_project.dialect, this, targetCfg->name);
            if (dlg.exec() == QDialog::Accepted) {
                targetCfg->configMacros = dlg.resultMacros();
                m_project.dirtyState.dirtyConfigs.insert(targetCfg->name);
                markProjectDirty();
            }
        }
        return;
    }
    if (cat == ResourceCategory::IncludedFiles) {
        for (int i = 0; i < m_project.includedFiles.size(); ++i) {
            if (m_project.includedFiles[i].name == resourceName) {
                IncludedFileEditorDialog dlg(m_project.includedFiles[i], m_project.dialect, m_project.activeConfigName, this);
                if (dlg.exec() == QDialog::Accepted) {
                    const QString oldName = m_project.includedFiles[i].name;
                    const QString oldRel = m_project.includedFiles[i].filePath.isEmpty() ? oldName : m_project.includedFiles[i].filePath;
                    m_project.includedFiles[i] = dlg.resultFile();
                    const QString newRel = m_project.includedFiles[i].filePath.isEmpty()
                                               ? m_project.includedFiles[i].name
                                               : m_project.includedFiles[i].filePath;
                    if (oldRel != newRel) {
                        m_project.dirtyState.markResourceDeleted(ResourceCategory::IncludedFiles, oldRel);
                    }
                    m_project.dirtyState.includedFilesDirty = true;
                    m_project.dirtyState.markCategoryTreeDirty(ResourceCategory::IncludedFiles);
                    if (oldName != m_project.includedFiles[i].name) {
                        m_project.trees[ResourceCategory::IncludedFiles].renameResource(oldName, m_project.includedFiles[i].name);
                        m_resourceTree->updateResourceItem(ResourceCategory::IncludedFiles, oldName, m_project.includedFiles[i].name);
                    }
                    markProjectDirty();
                }
                return;
            }
        }
        return;
    }

    const QString key = QStringLiteral("res:%1:%2").arg(static_cast<int>(cat)).arg(resourceName);
    if (m_workspace->focusEditor(key)) {
        return;
    }

    auto& skin = SkinManager::instance();

    if (cat == ResourceCategory::Scripts) {
        if (const auto* sc = m_project.scripts.findByName(resourceName)) {
            auto* ed = new ScriptEditorForm(key, *sc, &m_project, m_settings);
            connect(ed, &ScriptEditorForm::scriptCommitted, this,
                    [this](const QString& oldNameArg, const ScriptResource& updated) {
                        const QString oldName = oldNameArg;
                        const QString newName = updated.name;
                        const bool renamed = (oldName != newName);
                        if (renamed) {
                            m_project.renameResource(ResourceCategory::Scripts, oldName, newName);
                        }
                        if (auto* dst = m_project.scripts.findByName(newName)) {
                            *dst = updated;
                        }
                        m_project.dirtyState.markResourceDirty(ResourceCategory::Scripts, newName);
                        if (m_workspace) {
                            if (renamed) m_workspace->notifyResourceRenamed(ResourceCategory::Scripts, oldName, newName);
                            m_workspace->notifyResourceUpdated(ResourceCategory::Scripts, newName);
                        }
                        m_resourceTree->updateResourceItem(ResourceCategory::Scripts, oldName, newName);
                        if (renamed) m_resourceTree->selectResource(ResourceCategory::Scripts, newName);
                        markProjectDirty();
                    });
            connect(ed, &ScriptEditorForm::openResourceRequested, this,
                    [this](ResourceCategory targetCat, const QString& targetName, const QString& subScriptName) {
                        QTimer::singleShot(0, this, [this, targetCat, targetName, subScriptName]() {
                            openResourceFromCode(targetCat, targetName, subScriptName);
                        });
                    });
            m_workspace->openEditor(ed, skin.resourceTreeIcon(11));
            return;
        }
    }

    if (cat == ResourceCategory::Shaders) {
        if (const auto* sh = m_project.shaders.findByName(resourceName)) {
            auto* ed = new ShaderEditorForm(key, *sh, &m_project, m_settings);
            connect(ed, &ShaderEditorForm::shaderCommitted, this,
                    [this](const QString& oldNameArg, const ShaderResource& updated) {
                        const QString oldName = oldNameArg;
                        const QString newName = updated.name;
                        const bool renamed = (oldName != newName);
                        if (renamed) {
                            m_project.renameResource(ResourceCategory::Shaders, oldName, newName);
                        }
                        if (auto* dst = m_project.shaders.findByName(newName)) {
                            *dst = updated;
                        }
                        m_project.dirtyState.markResourceDirty(ResourceCategory::Shaders, newName);
                        if (m_workspace) {
                            if (renamed) m_workspace->notifyResourceRenamed(ResourceCategory::Shaders, oldName, newName);
                            m_workspace->notifyResourceUpdated(ResourceCategory::Shaders, newName);
                        }
                        m_resourceTree->updateResourceItem(ResourceCategory::Shaders, oldName, newName);
                        if (renamed) m_resourceTree->selectResource(ResourceCategory::Shaders, newName);
                        markProjectDirty();
                    });
            m_workspace->openEditor(ed, skin.resourceTreeIcon(11));
            return;
        }
    }

    if (cat == ResourceCategory::Objects) {
        if (const auto* obj = m_project.objects.findByName(resourceName)) {
            auto* ed = new ObjectEditorForm(key, *obj, &m_project, m_settings);
            connect(ed, &ObjectEditorForm::objectCommitted, this,
                    [this](const QString& oldNameArg, const ObjectResource& updated) {
                        const QString oldName = oldNameArg;
                        const QString newName = updated.name;
                        const bool renamed = (oldName != newName);
                        if (renamed) {
                            m_project.renameResource(ResourceCategory::Objects, oldName, newName);
                        }
                        if (auto* dst = m_project.objects.findByName(newName)) {
                            *dst = updated;
                        }
                        m_project.dirtyState.markResourceDirty(ResourceCategory::Objects, newName);
                        if (m_workspace) {
                            if (renamed) m_workspace->notifyResourceRenamed(ResourceCategory::Objects, oldName, newName);
                            m_workspace->notifyResourceUpdated(ResourceCategory::Objects, newName);
                        }
                        m_resourceTree->updateResourceItem(ResourceCategory::Objects, oldName, newName);
                        if (renamed) m_resourceTree->selectResource(ResourceCategory::Objects, newName);
                        markProjectDirty();
                    });
            connect(ed, &ObjectEditorForm::openResourceRequested, this, &MainWindow::onOpenResource);
            connect(ed, &ObjectEditorForm::openCodeEditorRequested, this, &MainWindow::openCodeEditorWindow);
            QPointer<ObjectEditorForm> edPtr(ed);
            connect(ed, &ObjectEditorForm::createSpriteForObjectRequested, this, [this, edPtr](const QString&) {
                const QString created = createResourceAndOpen(
                    ResourceCategory::Sprites, m_resourceTree->categoryRoot(ResourceCategory::Sprites));
                if (!created.isEmpty() && edPtr) {
                    edPtr->assignSpriteName(created);
                }
            });
            m_workspace->openEditor(ed, skin.resourceTreeIcon(5));
            return;
        }
    }

    if (cat == ResourceCategory::Sprites) {
        if (const auto* sp = m_project.sprites.findByName(resourceName)) {
            auto* ed = new SpriteEditorForm(key, *sp, &m_project, m_settings);
            connect(ed, &SpriteEditorForm::spriteCommitted, this,
                    [this](const QString& oldNameArg, const SpriteResource& updated) {
                        const QString oldName = oldNameArg;
                        const QString newName = updated.name;
                        const bool renamed = (oldName != newName);
                        if (renamed) {
                            m_project.renameResource(ResourceCategory::Sprites, oldName, newName);
                        }
                        if (auto* dst = m_project.sprites.findByName(newName)) {
                            *dst = updated;
                        }
                        m_project.dirtyState.markResourceDirty(ResourceCategory::Sprites, newName);
                        if (m_workspace) {
                            if (renamed) m_workspace->notifyResourceRenamed(ResourceCategory::Sprites, oldName, newName);
                            m_workspace->notifyResourceUpdated(ResourceCategory::Sprites, newName);
                        }
                        m_resourceTree->updateResourceItem(ResourceCategory::Sprites, oldName, newName);
                        if (renamed) m_resourceTree->selectResource(ResourceCategory::Sprites, newName);
                        markProjectDirty();
                    });
            m_workspace->openEditor(ed, skin.resourceTreeIcon(6));
            return;
        }
    }

    if (cat == ResourceCategory::Sounds) {
        if (const auto* snd = m_project.sounds.findByName(resourceName)) {
            auto* ed = new SoundEditorForm(key, *snd, &m_project, m_settings);
            connect(ed, &SoundEditorForm::soundCommitted, this,
                    [this](const QString& oldNameArg, const SoundResource& updated) {
                        const QString oldName = oldNameArg;
                        const QString newName = updated.name;
                        const bool renamed = (oldName != newName);
                        if (renamed) {
                            m_project.renameResource(ResourceCategory::Sounds, oldName, newName);
                        }
                        if (auto* dst = m_project.sounds.findByName(newName)) {
                            *dst = updated;
                        }
                        m_project.dirtyState.markResourceDirty(ResourceCategory::Sounds, newName);
                        if (m_workspace) {
                            if (renamed) m_workspace->notifyResourceRenamed(ResourceCategory::Sounds, oldName, newName);
                            m_workspace->notifyResourceUpdated(ResourceCategory::Sounds, newName);
                        }
                        m_resourceTree->updateResourceItem(ResourceCategory::Sounds, oldName, newName);
                        if (renamed) m_resourceTree->selectResource(ResourceCategory::Sounds, newName);
                        markProjectDirty();
                    });
            const int sndIcon = (snd->kind == 1) ? 15 : (snd->kind == 2 ? 10 : (snd->kind == 3 ? 17 : 14));
            m_workspace->openEditor(ed, skin.resourceTreeIcon(sndIcon));
            return;
        }
    }

    if (cat == ResourceCategory::Backgrounds) {
        if (const auto* bg = m_project.backgrounds.findByName(resourceName)) {
            auto* ed = new BackgroundEditorForm(key, *bg, &m_project, m_settings);
            connect(ed, &BackgroundEditorForm::backgroundCommitted, this,
                    [this](const QString& oldNameArg, const BackgroundResource& updated) {
                        const QString oldName = oldNameArg;
                        const QString newName = updated.name;
                        const bool renamed = (oldName != newName);
                        if (renamed) {
                            m_project.renameResource(ResourceCategory::Backgrounds, oldName, newName);
                        }
                        if (auto* dst = m_project.backgrounds.findByName(newName)) {
                            *dst = updated;
                        }
                        m_project.dirtyState.markResourceDirty(ResourceCategory::Backgrounds, newName);
                        if (m_workspace) {
                            if (renamed) m_workspace->notifyResourceRenamed(ResourceCategory::Backgrounds, oldName, newName);
                            m_workspace->notifyResourceUpdated(ResourceCategory::Backgrounds, newName);
                        }
                        m_resourceTree->updateResourceItem(ResourceCategory::Backgrounds, oldName, newName);
                        if (renamed) m_resourceTree->selectResource(ResourceCategory::Backgrounds, newName);
                        markProjectDirty();
                    });
            m_workspace->openEditor(ed, skin.resourceTreeIcon(16));
            return;
        }
    }

    if (cat == ResourceCategory::Paths) {
        if (const auto* pt = m_project.paths.findByName(resourceName)) {
            auto* ed = new PathEditorForm(key, *pt, &m_project, m_settings);
            connect(ed, &PathEditorForm::pathCommitted, this,
                    [this](const QString& oldNameArg, const PathResource& updated) {
                        const QString oldName = oldNameArg;
                        const QString newName = updated.name;
                        const bool renamed = (oldName != newName);
                        if (renamed) {
                            m_project.renameResource(ResourceCategory::Paths, oldName, newName);
                        }
                        if (auto* dst = m_project.paths.findByName(newName)) {
                            *dst = updated;
                        }
                        m_project.dirtyState.markResourceDirty(ResourceCategory::Paths, newName);
                        if (m_workspace) {
                            if (renamed) m_workspace->notifyResourceRenamed(ResourceCategory::Paths, oldName, newName);
                            m_workspace->notifyResourceUpdated(ResourceCategory::Paths, newName);
                        }
                        m_resourceTree->updateResourceItem(ResourceCategory::Paths, oldName, newName);
                        if (renamed) m_resourceTree->selectResource(ResourceCategory::Paths, newName);
                        markProjectDirty();
                    });
            m_workspace->openEditor(ed, skin.resourceTreeIcon(18));
            return;
        }
    }

    if (cat == ResourceCategory::Fonts) {
        if (const auto* fn = m_project.fonts.findByName(resourceName)) {
            auto* ed = new FontEditorForm(key, *fn, &m_project, m_settings);
            connect(ed, &FontEditorForm::fontCommitted, this,
                    [this](const QString& oldNameArg, const FontResource& updated) {
                        const QString oldName = oldNameArg;
                        const QString newName = updated.name;
                        const bool renamed = (oldName != newName);
                        if (renamed) {
                            m_project.renameResource(ResourceCategory::Fonts, oldName, newName);
                        }
                        if (auto* dst = m_project.fonts.findByName(newName)) {
                            *dst = updated;
                        }
                        m_project.dirtyState.markResourceDirty(ResourceCategory::Fonts, newName);
                        if (m_workspace) {
                            if (renamed) m_workspace->notifyResourceRenamed(ResourceCategory::Fonts, oldName, newName);
                            m_workspace->notifyResourceUpdated(ResourceCategory::Fonts, newName);
                        }
                        m_resourceTree->updateResourceItem(ResourceCategory::Fonts, oldName, newName);
                        if (renamed) m_resourceTree->selectResource(ResourceCategory::Fonts, newName);
                        markProjectDirty();
                    });
            m_workspace->openEditor(ed, skin.resourceTreeIcon(9));
            return;
        }
    }

    if (cat == ResourceCategory::Timelines) {
        if (const auto* tl = m_project.timelines.findByName(resourceName)) {
            auto* ed = new TimelineEditorForm(key, *tl, &m_project, m_settings);
            connect(ed, &TimelineEditorForm::timelineCommitted, this,
                    [this](const QString& oldNameArg, const TimelineResource& updated) {
                        const QString oldName = oldNameArg;
                        const QString newName = updated.name;
                        const bool renamed = (oldName != newName);
                        if (renamed) {
                            m_project.renameResource(ResourceCategory::Timelines, oldName, newName);
                        }
                        if (auto* dst = m_project.timelines.findByName(newName)) {
                            *dst = updated;
                        }
                        m_project.dirtyState.markResourceDirty(ResourceCategory::Timelines, newName);
                        if (m_workspace) {
                            if (renamed) m_workspace->notifyResourceRenamed(ResourceCategory::Timelines, oldName, newName);
                            m_workspace->notifyResourceUpdated(ResourceCategory::Timelines, newName);
                        }
                        m_resourceTree->updateResourceItem(ResourceCategory::Timelines, oldName, newName);
                        if (renamed) m_resourceTree->selectResource(ResourceCategory::Timelines, newName);
                        markProjectDirty();
                    });
            connect(ed, &TimelineEditorForm::openCodeEditorRequested, this, &MainWindow::openCodeEditorWindow);
            m_workspace->openEditor(ed, skin.resourceTreeIcon(19));
            return;
        }
    }

    if (cat == ResourceCategory::Rooms) {
        if (const auto* rm = m_project.rooms.findByName(resourceName)) {
            auto* ed = new RoomEditorForm(key, *rm, &m_project, m_settings);
            connect(ed, &RoomEditorForm::roomCommitted, this,
                    [this](const QString& oldNameArg, const RoomResource& updated) {
                        const QString oldName = oldNameArg;
                        const QString newName = updated.name;
                        const bool renamed = (oldName != newName);
                        if (renamed) {
                            m_project.renameResource(ResourceCategory::Rooms, oldName, newName);
                        }
                        if (auto* dst = m_project.rooms.findByName(newName)) {
                            *dst = updated;
                        }
                        m_project.dirtyState.markResourceDirty(ResourceCategory::Rooms, newName);
                        for (const auto& inst : updated.instances) {
                            if (inst.id > m_project.lastInstanceId) m_project.lastInstanceId = inst.id;
                        }
                        for (const auto& tile : updated.tiles) {
                            if (tile.id > m_project.lastTileId) m_project.lastTileId = tile.id;
                        }
                        if (m_workspace) {
                            if (renamed) m_workspace->notifyResourceRenamed(ResourceCategory::Rooms, oldName, newName);
                            m_workspace->notifyResourceUpdated(ResourceCategory::Rooms, newName);
                        }
                        m_resourceTree->updateResourceItem(ResourceCategory::Rooms, oldName, newName);
                        if (renamed) m_resourceTree->selectResource(ResourceCategory::Rooms, newName);
                        markProjectDirty();
                    });
            connect(ed, &RoomEditorForm::openResourceRequested, this, &MainWindow::onOpenResource);
            connect(ed, &RoomEditorForm::openCodeEditorRequested, this, &MainWindow::openCodeEditorWindow);
            m_workspace->openEditor(ed, skin.resourceTreeIcon(8));
            return;
        }
    }

    if (cat == ResourceCategory::Extensions) {
        for (int i = 0; i < m_project.gmsExtensions.size(); ++i) {
            if (m_project.gmsExtensions[i].name == resourceName) {
                auto* ed = new ExtensionEditorForm(key, m_project.gmsExtensions[i], &m_project);
                connect(ed, &ExtensionEditorForm::extensionCommitted, this,
                        [this](const QString& oldNameArg, const ExtensionResource& updated) {
                            const QString oldName = oldNameArg;
                            const QString newName = updated.name;
                            const bool renamed = (oldName != newName);
                            for (auto& dst : m_project.gmsExtensions) {
                                if (dst.name == oldName) {
                                    dst = updated;
                                    break;
                                }
                            }
                            if (renamed) {
                                m_project.trees[ResourceCategory::Extensions].renameResource(oldName, newName);
                                m_project.dirtyState.markResourceRenamed(ResourceCategory::Extensions, oldName, newName);
                            } else {
                                m_project.dirtyState.markResourceDirty(ResourceCategory::Extensions, newName);
                            }
                            if (m_workspace) {
                                if (renamed) m_workspace->notifyResourceRenamed(ResourceCategory::Extensions, oldName, newName);
                                m_workspace->notifyResourceUpdated(ResourceCategory::Extensions, newName);
                            }
                            m_resourceTree->updateResourceItem(ResourceCategory::Extensions, oldName, newName);
                            if (renamed) m_resourceTree->selectResource(ResourceCategory::Extensions, newName);
                            markProjectDirty();
                        });
                m_workspace->openEditor(ed, skin.resourceTreeIcon(20));
                return;
            }
        }
        return;
    }
}

void MainWindow::onOpenSpecialNode(ResourceCategory cat) {
    if (cat == ResourceCategory::GlobalSettings) {
        GlobalGameSettingsDialog dlg(m_project, this);
        if (dlg.exec() == QDialog::Accepted) {
            m_project.gameId = dlg.resultGameId();
            if (m_project.dialect == ProjectDialect::GMS14) {
                QSet<QString> oldNames;
                for (const auto& c : m_project.gmsConfigs) oldNames.insert(c.name);
                m_project.gmsConfigs = dlg.resultGmsConfigs();
                QSet<QString> newNames;
                for (const auto& c : m_project.gmsConfigs) newNames.insert(c.name);
                for (const QString& oldC : oldNames) {
                    if (!newNames.contains(oldC)) {
                        m_project.dirtyState.deletedConfigs.insert(oldC);
                    }
                }
                m_project.dirtyState.configsDirty = true;
                m_project.dirtyState.projectIndexDirty = true;
            } else {
                m_project.gm8Settings = dlg.resultGm8Settings();
                m_project.dirtyState.settingsDirty = true;
                m_project.dirtyState.projectIndexDirty = true;
            }
            markProjectDirty();
        }
        return;
    }

    if (cat == ResourceCategory::Extensions) {
        Gm8ExtensionPackagesDialog dlg(m_project.gm8ExtensionPackages, m_project.filePath, this);
        if (dlg.exec() == QDialog::Accepted) {
            m_project.gm8ExtensionPackages = dlg.resultActivePackages();
            m_project.dirtyState.settingsDirty = true;
            m_workspace->notifyResourceUpdated(ResourceCategory::Extensions, QString());
            markProjectDirty();
        }
        return;
    }

    const QString key = QStringLiteral("special:%1").arg(static_cast<int>(cat));
    if (m_workspace->focusEditor(key)) {
        return;
    }

    if (cat == ResourceCategory::GameInfo) {
        auto* ed = new GameInfoEditorForm(key, m_project.gameInfo, m_project.dialect);
        connect(ed, &GameInfoEditorForm::gameInfoCommitted, this, [this](const GameInfoResource& updated) {
            m_project.gameInfo = updated;
            m_project.dirtyState.gameInfoDirty = true;
            m_project.dirtyState.settingsDirty = true;
            markProjectDirty();
        });
        m_workspace->openEditor(ed, SkinManager::instance().resourceTreeIcon(12));
        return;
    }
}

void MainWindow::onEditTriggers(const QString& selectTrigger) {
    TriggerEditorDialog dlg(m_project, m_settings, selectTrigger, this);
    if (dlg.exec() == QDialog::Accepted) {
        m_project.triggers = dlg.resultTriggers();
        m_project.dirtyState.triggersDirty = true;
        m_project.dirtyState.markCategoryTreeDirty(ResourceCategory::Triggers);
        m_project.trees.remove(ResourceCategory::Triggers);
        m_project.synchronizeTreesAndOrders();
        m_resourceTree->rebuildCategory(ResourceCategory::Triggers);
        markProjectDirty();
    }
}

void MainWindow::onEditMacros() {
    const QString scope = (m_project.dialect == ProjectDialect::GMS14) ? tr("All Configurations") : QString();
    MacrosEditorDialog dlg(m_project.macros, m_project.dialect, this, scope);
    if (dlg.exec() == QDialog::Accepted) {
        m_project.macros = dlg.resultMacros();
        m_project.dirtyState.settingsDirty = true;
        m_project.dirtyState.markCategoryTreeDirty(ResourceCategory::Macros);
        m_project.trees.remove(ResourceCategory::Macros);
        m_project.synchronizeTreesAndOrders();
        m_resourceTree->rebuildCategory(ResourceCategory::Macros);
        markProjectDirty();
    }
}

void MainWindow::onManageIncludedFiles() {
    IncludedFilesManagerDialog dlg(m_project.includedFiles, m_project.dialect, m_project.activeConfigName, this);
    if (dlg.exec() == QDialog::Accepted) {
        QSet<QString> oldPaths;
        for (const auto& f : m_project.includedFiles) {
            oldPaths.insert(f.filePath.isEmpty() ? f.name : f.filePath);
        }
        m_project.includedFiles = dlg.resultFiles();
        QSet<QString> newPaths;
        for (const auto& f : m_project.includedFiles) {
            newPaths.insert(f.filePath.isEmpty() ? f.name : f.filePath);
        }
        for (const QString& oldP : oldPaths) {
            if (!newPaths.contains(oldP)) {
                m_project.dirtyState.markResourceDeleted(ResourceCategory::IncludedFiles, oldP);
            }
        }
        m_project.dirtyState.includedFilesDirty = true;
        m_project.dirtyState.markCategoryTreeDirty(ResourceCategory::IncludedFiles);
        m_project.trees.remove(ResourceCategory::IncludedFiles);
        m_project.synchronizeTreesAndOrders();
        m_resourceTree->rebuildCategory(ResourceCategory::IncludedFiles);
        markProjectDirty();
    }
}

void MainWindow::onManageConfigurations() {
    if (!m_profile.hasConfigsAndTargets) {
        return;
    }
    ConfigManagerDialog dlg(m_project.gmsConfigs, m_project.activeConfigName, this);
    if (dlg.exec() == QDialog::Accepted) {
        QSet<QString> oldNames;
        for (const auto& c : m_project.gmsConfigs) oldNames.insert(c.name);
        m_project.gmsConfigs = dlg.resultConfigs();
        QSet<QString> newNames;
        for (const auto& c : m_project.gmsConfigs) newNames.insert(c.name);
        for (const QString& oldC : oldNames) {
            if (!newNames.contains(oldC)) {
                m_project.dirtyState.deletedConfigs.insert(oldC);
            }
        }
        m_project.dirtyState.configsDirty = true;
        m_project.dirtyState.projectIndexDirty = true;
        m_project.activeConfigName = dlg.resultActiveConfigName();
        m_configCombo->blockSignals(true);
        m_configCombo->clear();
        for (const auto& cfg : m_project.gmsConfigs) {
            m_configCombo->addItem(cfg.name);
        }
        const int idx = m_configCombo->findText(m_project.activeConfigName);
        m_configCombo->setCurrentIndex(idx >= 0 ? idx : 0);
        m_configCombo->blockSignals(false);
        markProjectDirty();
    }
}

void MainWindow::onFindResource() {
    QString query;
    if (!FindResourceDialog::askResourceName(this, query) || query.isEmpty()) {
        return;
    }

    auto tryMatch = [&](Qt::CaseSensitivity cs,
                        ResourceCategory& outCat,
                        QString& outName,
                        QString& outSubScript) -> bool {
        auto eq = [cs](const QString& a, const QString& b) {
            return a.compare(b, cs) == 0;
        };
        auto checkTable = [&](ResourceCategory cat, const QStringList& names) -> bool {
            for (const QString& n : names) {
                if (eq(n, query)) {
                    outCat = cat;
                    outName = n;
                    outSubScript.clear();
                    return true;
                }
            }
            return false;
        };

        if (checkTable(ResourceCategory::Sprites, m_project.sprites.activeNames())) return true;
        if (checkTable(ResourceCategory::Sounds, m_project.sounds.activeNames())) return true;
        if (checkTable(ResourceCategory::Backgrounds, m_project.backgrounds.activeNames())) return true;
        if (checkTable(ResourceCategory::Paths, m_project.paths.activeNames())) return true;

        for (int i = 0; i < m_project.scripts.slotCount(); ++i) {
            const auto* sc = m_project.scripts.atSlot(i);
            if (!sc) continue;
            if (eq(sc->name, query)) {
                outCat = ResourceCategory::Scripts;
                outName = sc->name;
                outSubScript.clear();
                return true;
            }
            if (m_project.dialect == ProjectDialect::GMS14 && sc->code.contains(QStringLiteral("#define"))) {
                for (const auto& t : splitScriptDefineTabs(sc->name, sc->code)) {
                    if (eq(t.name, query)) {
                        outCat = ResourceCategory::Scripts;
                        outName = sc->name;
                        outSubScript = t.name;
                        return true;
                    }
                }
            }
        }

        if (checkTable(ResourceCategory::Shaders, m_project.shaders.activeNames())) return true;
        if (checkTable(ResourceCategory::Fonts, m_project.fonts.activeNames())) return true;
        if (checkTable(ResourceCategory::Timelines, m_project.timelines.activeNames())) return true;
        if (checkTable(ResourceCategory::Objects, m_project.objects.activeNames())) return true;
        if (checkTable(ResourceCategory::Rooms, m_project.rooms.activeNames())) return true;
        if (checkTable(ResourceCategory::Triggers, m_project.triggers.activeNames())) return true;

        for (const auto& ext : m_project.gmsExtensions) {
            if (eq(ext.name, query)) {
                outCat = ResourceCategory::Extensions;
                outName = ext.name;
                outSubScript.clear();
                return true;
            }
        }
        for (const auto& inc : m_project.includedFiles) {
            if (eq(inc.name, query)) {
                outCat = ResourceCategory::IncludedFiles;
                outName = inc.name;
                outSubScript.clear();
                return true;
            }
        }
        return false;
    };

    ResourceCategory foundCat = ResourceCategory::Sprites;
    QString foundName;
    QString foundSub;
    if (!tryMatch(Qt::CaseSensitive, foundCat, foundName, foundSub) &&
        !tryMatch(Qt::CaseInsensitive, foundCat, foundName, foundSub)) {
        VclMessageBox::information(this, tr("Finding a Resource"),
                                   tr("Cannot find resource %1").arg(query));
        return;
    }

    if (m_resourceTree && foundCat != ResourceCategory::Triggers) {
        m_resourceTree->selectResource(foundCat, foundName);
    }
    openResourceFromCode(foundCat, foundName, foundSub);
}

void MainWindow::onShowBuiltInVariables() {
    auto provider = [this]() -> QVector<SymbolInfoRow> {
        return buildBuiltInVariablesInfo(m_project.dialect);
    };
    const QString key = QStringLiteral("info:builtin_variables");
    if (!m_workspace) return;
    if (auto* existing = qobject_cast<SymbolInfoListWindow*>(m_workspace->findEditor(key))) {
        existing->setRows(provider());
        m_workspace->focusEditor(key);
        return;
    }
    auto* win = new SymbolInfoListWindow(
        key,
        tr("All Built-In Variables"),
        tr("Variables"),
        QString(),
        tr("<No built-in variables>"),
        QStringLiteral("builtin_variables.rtf"),
        provider(),
        provider);
    m_workspace->openEditor(win, SkinManager::instance().appIcon());
}

void MainWindow::onShowBuiltInFunctions() {
    auto provider = [this]() -> QVector<SymbolInfoRow> {
        return buildBuiltInFunctionsInfo(m_project.dialect);
    };
    const QString key = QStringLiteral("info:builtin_functions");
    if (!m_workspace) return;
    if (auto* existing = qobject_cast<SymbolInfoListWindow*>(m_workspace->findEditor(key))) {
        existing->setRows(provider());
        m_workspace->focusEditor(key);
        return;
    }
    auto* win = new SymbolInfoListWindow(
        key,
        tr("All Built-In Functions"),
        tr("Functions"),
        QString(),
        tr("<No built-in functions>"),
        QStringLiteral("builtin_functions.rtf"),
        provider(),
        provider);
    m_workspace->openEditor(win, SkinManager::instance().appIcon());
}

void MainWindow::onShowExtensionFunctions() {
    auto provider = [this]() -> QVector<SymbolInfoRow> {
        const auto snapshot = buildProjectSnapshotForCompile();
        return buildExtensionSymbolsInfo(snapshot ? *snapshot : m_project);
    };
    const QString key = QStringLiteral("info:extension_functions");
    if (!m_workspace) return;
    if (auto* existing = qobject_cast<SymbolInfoListWindow*>(m_workspace->findEditor(key))) {
        existing->setRows(provider());
        m_workspace->focusEditor(key);
        return;
    }
    auto* win = new SymbolInfoListWindow(
        key,
        tr("Functions and Constants from Extension Packages"),
        tr("Extension Functions"),
        QString(),
        tr("<No extension functions or constants>"),
        QStringLiteral("extension_functions.rtf"),
        provider(),
        provider);
    m_workspace->openEditor(win, SkinManager::instance().appIcon());
}

void MainWindow::onShowConstants() {
    auto provider = [this]() -> QVector<SymbolInfoRow> {
        const auto snapshot = buildProjectSnapshotForCompile();
        return buildConstantsInfo(snapshot ? *snapshot : m_project);
    };
    const QString key = QStringLiteral("info:constants");
    if (!m_workspace) return;
    if (auto* existing = qobject_cast<SymbolInfoListWindow*>(m_workspace->findEditor(key))) {
        existing->setRows(provider());
        m_workspace->focusEditor(key);
        return;
    }
    auto* win = new SymbolInfoListWindow(
        key,
        tr("All Constants"),
        tr("Macros and Constants Defined"),
        QString(),
        tr("<No constants defined>"),
        QStringLiteral("constants.rtf"),
        provider(),
        provider);
    m_workspace->openEditor(win, SkinManager::instance().appIcon());
}

void MainWindow::onShowResourceNames() {
    auto provider = [this]() -> QVector<SymbolInfoRow> {
        const auto snapshot = buildProjectSnapshotForCompile();
        return buildResourceNamesInfo(snapshot ? *snapshot : m_project);
    };
    const QString key = QStringLiteral("info:resource_names");
    if (!m_workspace) return;
    if (auto* existing = qobject_cast<SymbolInfoListWindow*>(m_workspace->findEditor(key))) {
        existing->setRows(provider());
        m_workspace->focusEditor(key);
        return;
    }
    auto* win = new SymbolInfoListWindow(
        key,
        tr("All Resource Names"),
        tr("Resource Names"),
        tr("Click on a line to open the resource"),
        tr("<No resources in project>"),
        QStringLiteral("resource_names_list.rtf"),
        provider(),
        provider);
    connect(win, &SymbolInfoListWindow::resourceActivated, this,
            [this](ResourceCategory cat, const QString& resName, const QString& subScriptName) {
                if (cat == ResourceCategory::Triggers) {
                    onOpenSpecialNode(ResourceCategory::Triggers);
                    return;
                }
                openResourceFromCode(cat, resName, subScriptName);
            });
    m_workspace->openEditor(win, SkinManager::instance().appIcon());
}

void MainWindow::onClearAllBookmarks() {
    if (!m_workspace) return;
    for (ResourceEditorWindow* ed : m_workspace->openEditors()) {
        if (!ed) continue;
        for (CodeEditorWidget* codeEd : ed->findChildren<CodeEditorWidget*>()) {
            if (codeEd) codeEd->clearAllBookmarks();
        }
    }
}

void MainWindow::onCheckResourceNames() {
    auto executeCheck = [this]() -> QVector<ResourceNameIssue> {
        const auto snapshot = buildProjectSnapshotForCompile();
        return runResourceNameCheck(snapshot ? *snapshot : m_project);
    };

    const QVector<ResourceNameIssue> issues = executeCheck();
    const QString key = QStringLiteral("check:resource_names");
    if (m_workspace) {
        if (auto* existing = qobject_cast<ResourceNameCheckWindow*>(m_workspace->findEditor(key))) {
            existing->setIssues(issues);
            m_workspace->focusEditor(key);
            return;
        }
        auto* win = new ResourceNameCheckWindow(key, issues, executeCheck);
        connect(win, &ResourceNameCheckWindow::issueActivated, this,
                [this](ResourceCategory cat, const QString& resName, const QString& subScriptName) {
                    if (cat == ResourceCategory::Triggers) {
                        onOpenSpecialNode(ResourceCategory::Triggers);
                        return;
                    }
                    onOpenResource(cat, resName);
                    if (cat == ResourceCategory::Scripts && !subScriptName.isEmpty() && m_workspace) {
                        const QString resKey = QStringLiteral("res:%1:%2")
                                                   .arg(static_cast<int>(ResourceCategory::Scripts))
                                                   .arg(resName);
                        if (auto* ed = qobject_cast<ScriptEditorForm*>(m_workspace->findEditor(resKey))) {
                            ed->jumpToSubScriptLine(subScriptName, 1, 1);
                        }
                    }
                });
        m_workspace->openEditor(win, SkinManager::instance().appIcon());
    }
}

void MainWindow::onCheckAllScripts() {
    auto executeCheck = [this]() -> QVector<ScriptErrorIssue> {
        const auto snapshot = buildProjectSnapshotForCompile();
        return runCheckAllScripts(snapshot ? *snapshot : m_project);
    };

    const QVector<ScriptErrorIssue> issues = executeCheck();
    const QString key = QStringLiteral("check:all_scripts");
    if (m_workspace) {
        if (auto* existing = qobject_cast<ScriptCheckWindow*>(m_workspace->findEditor(key))) {
            existing->setIssues(issues);
            m_workspace->focusEditor(key);
            return;
        }
        auto* win = new ScriptCheckWindow(key, issues, executeCheck);
        connect(win, &ScriptCheckWindow::issueActivated, this, [this](const ScriptErrorIssue& issue) {
            if (issue.isTrigger) {
                onOpenSpecialNode(ResourceCategory::Triggers);
                return;
            }
            openSearchMatch(issue.target);
        });
        m_workspace->openEditor(win, SkinManager::instance().appIcon());
    }
}

void MainWindow::openSearchMatch(const ScriptSearchMatch& match) {
    auto keyFor = [](ResourceCategory cat, const QString& name) {
        return QStringLiteral("res:%1:%2").arg(static_cast<int>(cat)).arg(name);
    };

    switch (match.targetKind) {
    case ScriptSearchMatch::TargetKind::Script: {
        onOpenResource(ResourceCategory::Scripts, match.resourceName);
        if (m_workspace) {
            if (auto* ed = qobject_cast<ScriptEditorForm*>(
                    m_workspace->findEditor(keyFor(ResourceCategory::Scripts, match.resourceName)))) {
                ed->jumpToSubScriptLine(match.subScriptName, match.line1Based, match.column1Based);
            }
        }
        break;
    }
    case ScriptSearchMatch::TargetKind::Shader: {
        onOpenResource(ResourceCategory::Shaders, match.resourceName);
        if (m_workspace) {
            if (auto* ed = qobject_cast<ShaderEditorForm*>(
                    m_workspace->findEditor(keyFor(ResourceCategory::Shaders, match.resourceName)))) {
                ed->jumpToShaderLine(match.isFragmentShader, match.line1Based, match.column1Based);
            }
        }
        break;
    }
    case ScriptSearchMatch::TargetKind::ObjectAction: {
        onOpenResource(ResourceCategory::Objects, match.resourceName);
        if (m_workspace) {
            if (auto* ed = qobject_cast<ObjectEditorForm*>(
                    m_workspace->findEditor(keyFor(ResourceCategory::Objects, match.resourceName)))) {
                ed->openEventCodeActionAt(match.eventType, match.eventNumb, match.eventObjName,
                                          match.triggerName, match.actionIndex,
                                          match.line1Based, match.column1Based);
            }
        }
        break;
    }
    case ScriptSearchMatch::TargetKind::RoomCreation: {
        onOpenResource(ResourceCategory::Rooms, match.resourceName);
        if (m_workspace) {
            if (auto* ed = qobject_cast<RoomEditorForm*>(
                    m_workspace->findEditor(keyFor(ResourceCategory::Rooms, match.resourceName)))) {
                ed->openRoomCreationCodeAt(match.line1Based, match.column1Based);
            }
        }
        break;
    }
    case ScriptSearchMatch::TargetKind::InstanceCreation: {
        onOpenResource(ResourceCategory::Rooms, match.resourceName);
        if (m_workspace) {
            if (auto* ed = qobject_cast<RoomEditorForm*>(
                    m_workspace->findEditor(keyFor(ResourceCategory::Rooms, match.resourceName)))) {
                ed->openInstanceCreationCodeAt(match.instanceId, match.line1Based, match.column1Based);
            }
        }
        break;
    }
    case ScriptSearchMatch::TargetKind::TimelineAction: {
        onOpenResource(ResourceCategory::Timelines, match.resourceName);
        if (m_workspace) {
            if (auto* ed = qobject_cast<TimelineEditorForm*>(
                    m_workspace->findEditor(keyFor(ResourceCategory::Timelines, match.resourceName)))) {
                ed->openMomentCodeActionAt(match.momentStep, match.actionIndex,
                                           match.line1Based, match.column1Based);
            }
        }
        break;
    }
    case ScriptSearchMatch::TargetKind::Macro: {
        onOpenResource(ResourceCategory::Macros, match.resourceName);
        break;
    }
    }
}

void MainWindow::onSearchInScripts() {
    SearchInScriptsDialog dlg(m_lastSearchOptions, this);
    if (dlg.exec() != QDialog::Accepted) {
        return;
    }
    m_lastSearchOptions = dlg.resultOptions();
    if (m_lastSearchOptions.query.isEmpty()) {
        return;
    }

    auto executeSearch = [this](const ScriptSearchOptions& opts) -> QVector<ScriptSearchMatch> {
        const auto snapshot = buildProjectSnapshotForCompile();
        return runScriptSearch(snapshot ? *snapshot : m_project, opts);
    };

    const QVector<ScriptSearchMatch> matches = executeSearch(m_lastSearchOptions);
    const QString key = QStringLiteral("search:scripts:%1").arg(m_lastSearchOptions.query);
    if (m_workspace) {
        if (auto* existing = qobject_cast<SearchResultsWindow*>(m_workspace->findEditor(key))) {
            existing->setResults(m_lastSearchOptions, matches);
            m_workspace->focusEditor(key);
            return;
        }
        auto* win = new SearchResultsWindow(key, m_lastSearchOptions, matches, executeSearch);
        connect(win, &SearchResultsWindow::matchActivated, this, &MainWindow::openSearchMatch);
        m_workspace->openEditor(win, SkinManager::instance().appIcon());
    }
}

void MainWindow::onShowAllObjectInfo() {
    QString info;
    for (int i = 0; i < m_project.objects.slotCount(); ++i) {
        if (const auto* obj = m_project.objects.atSlot(i)) {
            info += tr("Information about object: %1\n").arg(obj->name);
            info += tr("  Sprite: %1  Solid: %2  Visible: %3  Depth: %4  Persistent: %5\n")
                        .arg(obj->spriteName.isEmpty() ? tr("<no sprite>") : obj->spriteName,
                             obj->solid ? tr("true") : tr("false"),
                             obj->visible ? tr("true") : tr("false"))
                        .arg(obj->depth)
                        .arg(obj->persistent ? tr("true") : tr("false"));
            for (const auto& ev : obj->events) {
                info += QStringLiteral("  ") + eventDisplayName(ev) + QStringLiteral(":\n");
                for (const auto& a : ev.actions) {
                    info += QStringLiteral("    ") + formatActionDescription(a, m_project.dialect) + QLatin1Char('\n');
                }
            }
            info += QLatin1Char('\n');
        }
    }
    if (info.isEmpty()) info = tr("No objects in project.");

    VclDialog dlg(this, VclTitleBar::CloseOnly, true);
    dlg.setWindowTitle(tr("Object Information"));
    dlg.resize(560, 440);
    auto* lay = new QVBoxLayout(dlg.contentWidget());
    lay->setContentsMargins(6, 6, 6, 6);
    auto* txt = new QPlainTextEdit(dlg.contentWidget());
    txt->setReadOnly(true);
    txt->setFont(QFont(m_settings.codeFontFamily, m_settings.codeFontSize));
    txt->setPlainText(info);
    lay->addWidget(txt, 1);
    dlg.exec();
}

void MainWindow::onPreferences(int initialTab) {
    PreferencesDialog dlg(m_settings, this);
    if (initialTab >= 0) {
        dlg.selectTab(initialTab);
    }
    if (dlg.exec() != QDialog::Accepted) {
        return;
    }

    const QString prevSkin = m_settings.skinName;
    m_settings = dlg.resultSettings();
    m_settings.save();

    if (m_settings.skinName != prevSkin) {
        SkinManager::instance().applySkin(m_settings.skinName, qApp);
    }
    if (m_settings.languageCode != LocalizationManager::instance().currentLanguage()) {
        LocalizationManager::instance().applyLanguage(m_settings.languageCode);
    }

    applySettings(m_settings);

    if (dlg.restartRecommended()) {
        VclMessageBox::information(
            this,
            tr("Preferences"),
            tr("Some changed settings (Pop Out Windows or Language) will fully apply on restart."));
    }
}

void MainWindow::onAbout() {
    VclMessageBox::about(
        this,
        tr("About GameMaker-Qt"),
        tr("<b>GameMaker-Qt</b><br>"
           "Cross-platform Qt6 IDE supporting GameMaker 8.0 (.gmk), "
           "8.1 (.gm81), 8.2 (.gm82), and GameMaker: Studio 1.4 (.project.gmx).<br><br>"
           "Active Skin: %1<br>"
           "Active Dialect: %2")
            .arg(SkinManager::instance().currentSkinName(),
                 DialectFeatureProfile::displayName(m_profile.dialect)));
}

void MainWindow::onRebuildWindowMenu() {
    if (m_destroying || !m_windowMenu || !m_workspace) {
        return;
    }
    const QList<QAction*> acts = m_windowMenu->actions();
    for (int i = 8; i < acts.size(); ++i) {
        m_windowMenu->removeAction(acts[i]);
    }

    const auto editors = m_workspace->openEditors();
    for (ResourceEditorWindow* ed : editors) {
        QAction* act = m_windowMenu->addAction(ed->windowIcon(), ed->windowTitle());
        const QString key = ed->resourceKey();
        connect(act, &QAction::triggered, this, [this, key]() {
            m_workspace->focusEditor(key);
        });
    }
}

void MainWindow::onSkinChanged() {
    m_workspace->setBackground(QBrush(SkinManager::instance().colors().mdiBackground));
    if (m_borderCtrl) {
        m_borderCtrl->applyCurrentSkin();
    }
    m_compileForm->applyCurrentSkin();
    m_workspace->refreshSkinForSubWindows();
    if (m_debuggerWindow) {
        m_debuggerWindow->refreshTheme();
    }
    refreshAllIcons();
}

void MainWindow::paintEvent(QPaintEvent* event) {
    QMainWindow::paintEvent(event);
    if (m_borderCtrl) {
        QPainter p(this);
        m_borderCtrl->paintBorders(p);
    }
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (!confirmDiscardUnsavedChanges()) {
        event->ignore();
        return;
    }

    if (m_debuggerWindow) {
        m_debuggerWindow->detachSession();
        m_debuggerWindow->close();
    }
    if (m_toolchain && m_toolchain->isBusy()) {
        m_toolchain->stop();
    }
    if (m_settings.cleanTempOnShutdown) {
        cleanupIdeTempDirectories();
    }

    QSettings st(QStringLiteral("GameMakerQt"), QStringLiteral("GameMakerIDE"));
    st.setValue(QStringLiteral("MainWindow/Geometry"), saveGeometry());
    st.setValue(QStringLiteral("MainWindow/Splitter"), m_splitter->saveState());

    QMainWindow::closeEvent(event);
}

} // namespace gmide

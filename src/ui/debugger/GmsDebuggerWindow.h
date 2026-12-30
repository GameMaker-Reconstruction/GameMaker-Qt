#pragma once

#include "core/AppSettings.h"
#include "debugger/GmsDebugClient.h"
#include "debugger/GmsDebugTypes.h"

#include <QHash>
#include <QMainWindow>
#include <QSet>
#include <QString>
#include <QVector>

class QAction;
class QComboBox;
class QDockWidget;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QToolBar;
class QTreeWidget;
class QTreeWidgetItem;

namespace gmide {

class CodeEditorTabBar;
class CodeEditorWidget;
class GmsVarTreeWidget;

// Built-in Qt6 recreation of the GameMaker: Studio 1.4 Debugger (GMDebug.exe).
// Speaks the native GMS 1.4 TCP debug protocol against Runner.exe -debug with:
//   - Resource/code tree (Scripts, Time Lines, Objects -> Events, Creation Code)
//   - Multi-tab GML source viewer with breakpoints & live execution-line highlighting
//   - Globals, Locals, Current Instance, Selected Instance, All Instances, Call Stack,
//     Output (show_debug_message), Render States, and Profiler panels
//   - Lazy expansion of Arrays, Instances, and Data Structures (ds_list/map/stack/queue/priority/grid)
class GmsDebuggerWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit GmsDebuggerWindow(const AppSettings& settings, QWidget* parent = nullptr);
    ~GmsDebuggerWindow() override;

    // Attach to a running Runner.exe -debug session
    void startSession(const QString& host,
                      int port,
                      const QString& yydebugPath,
                      const QString& projectTitle = QString());
    void detachSession();
    void updateSettings(const AppSettings& settings);
    void refreshTheme();

    // Clears all stored breakpoints and notifies Runner if connected
    void clearAllBreakpoints();
    // Programmatically set/toggle a breakpoint by script name and 1-based line
    void toggleBreakpointByScriptName(const QString& scriptName, int line1Based);

signals:
    void stopTargetRequested();

protected:
    void closeEvent(QCloseEvent* event) override;
    void showEvent(QShowEvent* event) override;

private slots:
    void onClientStateChanged(gmide::GmsDebugState state, const QString& statusText);
    void onLayoutReady(const gmide::GmsDebugLayout& layout);
    void onStatsUpdated(int fps, uint32_t memUsedBytes, uint64_t memFreeBytes);
    void onDebugOutput(const QString& text);
    void onStateUpdated(const gmide::GmsDebugSnapshot& snapshot);
    void onInstanceFetched(uint32_t instanceId, const gmide::GmsDebugInstance& instance);
    void onInstanceByAddrFetched(uint64_t instancePtr, const gmide::GmsDebugInstance& instance);
    void onArrayFetched(const gmide::GmsDebugArrayData& data);
    void onDsFetched(const gmide::GmsDebugDsData& data);
    void onSelectedInstanceChanged(int instanceId);
    void onProfilerUpdated(const gmide::GmsProfilerSnapshot& snapshot);
    void onConnectionError(const QString& message);

    void onResourceItemActivated(QTreeWidgetItem* item, int column);
    void onCallStackSelectionChanged();
    void onAllInstancesItemActivated(QTreeWidgetItem* item, int column);
    void onSourceTabCloseRequested(int index);
    void onSourceTabContextMenu(const QPoint& pos);
    void onToggleBreakpointCurrentLine();
    void onToggleRealtimeUpdate(bool checked);
    void onToggleProfilerRecord();
    void onProfilerFilterChanged();

private:
    void buildMenus();
    void buildToolbar();
    void buildDocksAndCenter();
    void buildStatusBar();
    void applyDefaultDockLayout();
    void configureDockTabBars();
    void updateActionStates();

    void populateResourceTree();
    CodeEditorWidget* openScriptTab(int scriptIndex, bool focusTab = true);
    void syncEditorHighlights();
    void toggleBreakpointOnScriptLine(int scriptIndex, int line1Based);
    void rebuildProfilerTree();

    AppSettings m_settings;
    GmsDebugClient* m_client = nullptr;
    GmsDebugLayout m_layout;
    GmsDebugSnapshot m_lastSnapshot;
    GmsProfilerSnapshot m_lastProfiler;
    GmsDebugState m_state = GmsDebugState::Disconnected;

    QString m_lastHost = QStringLiteral("127.0.0.1");
    int m_lastPort = 6509;
    QString m_lastYydebugPath;
    QString m_projectTitle;

    // Script internal name -> set of 1-based line numbers with breakpoints
    QHash<QString, QSet<int>> m_breakpointsByScriptName;
    // Script index -> open CodeEditorWidget tab
    QHash<int, CodeEditorWidget*> m_openEditors;
    // Instance ID -> object name lookup cache
    QHash<uint32_t, QString> m_instanceObjectNames;
    // Active execution & inspected call-stack frame
    int m_execScriptIndex = -1;
    int m_execLine1Based = -1;
    int m_stackScriptIndex = -1;
    int m_stackLine1Based = -1;
    int m_selectedInstanceId = -1;

    // Actions
    QAction* m_actReconnect = nullptr;
    QAction* m_actDisconnect = nullptr;
    QAction* m_actContinue = nullptr;
    QAction* m_actPause = nullptr;
    QAction* m_actRestart = nullptr;
    QAction* m_actStepIn = nullptr;
    QAction* m_actStepOver = nullptr;
    QAction* m_actStepOut = nullptr;
    QAction* m_actToggleBp = nullptr;
    QAction* m_actClearBps = nullptr;
    QAction* m_actRealtime = nullptr;
    QAction* m_actPickInstance = nullptr;
    QAction* m_actStopRunner = nullptr;

    QToolBar* m_toolBar = nullptr;
    CodeEditorTabBar* m_sourceTabBar = nullptr;
    QStackedWidget* m_sourceStack = nullptr;

    // Dock widgets
    QDockWidget* m_dockResources = nullptr;
    QDockWidget* m_dockGlobals = nullptr;
    QDockWidget* m_dockLocals = nullptr;
    QDockWidget* m_dockInstance = nullptr;
    QDockWidget* m_dockSelectedInst = nullptr;
    QDockWidget* m_dockAllInstances = nullptr;
    QDockWidget* m_dockCallStack = nullptr;
    QDockWidget* m_dockOutput = nullptr;
    QDockWidget* m_dockRenderStates = nullptr;
    QDockWidget* m_dockProfiler = nullptr;

    // Panel contents
    QTreeWidget* m_resourceTree = nullptr;
    GmsVarTreeWidget* m_globalsView = nullptr;
    GmsVarTreeWidget* m_localsView = nullptr;
    GmsVarTreeWidget* m_instanceView = nullptr;
    GmsVarTreeWidget* m_selectedInstView = nullptr;
    QTreeWidget* m_allInstancesTree = nullptr;
    QListWidget* m_callStackList = nullptr;
    QPlainTextEdit* m_outputEdit = nullptr;
    QTreeWidget* m_renderStatesTree = nullptr;

    // Profiler controls
    QPushButton* m_profRecordBtn = nullptr;
    QPushButton* m_profAvgBtn = nullptr;
    QPushButton* m_profFastBtn = nullptr;
    QPushButton* m_profClearBtn = nullptr;
    QComboBox* m_profFilterCombo = nullptr;
    QLabel* m_profSummaryLabel = nullptr;
    QTreeWidget* m_profTree = nullptr;
    bool m_profRecording = false;
    bool m_profShowAverage = false;
    bool m_profMaxSpeed = false;

    // Status bar widgets
    QLabel* m_statusStateLabel = nullptr;
    QLabel* m_statusFpsLabel = nullptr;
    QLabel* m_statusMemLabel = nullptr;
};

} // namespace gmide

#pragma once

#include "core/AppSettings.h"
#include "core/ProjectModel.h"
#include "skin/VclWindowFrame.h"
#include "ui/editors/CodeActionEditorForm.h"
#include "ui/editors/ResourceEditorWindow.h"

#include <memory>

#include <QColor>
#include <QPoint>
#include <QRect>
#include <QSet>
#include <QVector>

class QAction;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QMenu;
class QPushButton;
class QScrollArea;
class QScrollBar;
class QSpinBox;
class QStackedWidget;
class QStatusBar;
class QToolBar;
class QToolButton;
class QVBoxLayout;

namespace gmide {

// ============================================================================
// Exact 1:1 TInstancePropertiesForm (235x230 client)
// ============================================================================
class InstancePropertiesDialog : public VclDialog {
    Q_OBJECT
public:
    InstancePropertiesDialog(const QString& title,
                             double scaleX,
                             double scaleY,
                             double rotation,
                             quint32 colourArgb,
                             bool allowRotation,
                             QWidget* parent = nullptr);

    double scaleX() const { return m_scaleX; }
    double scaleY() const { return m_scaleY; }
    double rotation() const { return m_rotation; }
    quint32 colourArgb() const { return m_colourArgb; }

private:
    double m_scaleX = 1.0;
    double m_scaleY = 1.0;
    double m_rotation = 0.0;
    quint32 m_colourArgb = 0xFFFFFFFFu;
};

// ============================================================================
// Exact 1:1 TInstanceOrder (384x391 client)
// ============================================================================
class InstanceOrderDialog : public VclDialog {
    Q_OBJECT
public:
    InstanceOrderDialog(const QVector<RoomInstance>& instances,
                        const Project* project,
                        const AppSettings& settings,
                        QWidget* parent = nullptr);

    const QVector<RoomInstance>& resultInstances() const { return m_instances; }
    QString requestedOpenObject() const { return m_openObjectRequested; }

private:
    void rebuildList(int selectRow = -1);
    void moveSelectedBy(int delta);
    void findInstance(bool forward);

    QVector<RoomInstance> m_instances;
    const Project* m_project = nullptr;
    AppSettings m_settings;
    QString m_openObjectRequested;

    QListWidget* m_list = nullptr;
    QLineEdit* m_searchEdit = nullptr;
};

// ============================================================================
// Exact 1:1 TRoomControlsForm (472x239 client)
// ============================================================================
class RoomControlsDialog : public VclDialog {
    Q_OBJECT
public:
    explicit RoomControlsDialog(QWidget* parent = nullptr);
};

// ============================================================================
// Exact 1:1 TRoomForm (GMS 1.4 972x561 / GM 8.1 972x534)
// Complete interactive Room Editor with Objects, Settings, Tiles, Backgrounds,
// Views, Physics tabs, live Minimap, Zoom/Pan, Multi-Select, Undo/Redo.
// ============================================================================
class RoomEditorForm : public ResourceEditorWindow {
    Q_OBJECT
public:
    RoomEditorForm(const QString& resourceKey,
                   const RoomResource& initialRoom,
                   const Project* project,
                   const AppSettings& settings,
                   QWidget* parent = nullptr);

    const RoomResource& workingRoom() const { return m_room; }
    int liveOverlayPriority() const override { return -5; }
    void applyLiveEditsTo(Project& snapshot) const override;
    QString resolvedLiveName(const Project& snapshot) const;

    void onProjectResourceRenamed(ResourceCategory cat, const QString& oldName, const QString& newName) override;
    bool onProjectResourceDeleted(ResourceCategory cat, const QString& name) override;
    void onProjectResourceUpdated(ResourceCategory cat, const QString& name) override;
    void openRoomCreationCodeAt(int line1Based, int column1Based);
    void openInstanceCreationCodeAt(quint32 instanceId, int line1Based, int column1Based);

signals:
    void roomCommitted(const QString& oldName, const RoomResource& updatedRoom);
    void openResourceRequested(ResourceCategory cat, const QString& name);
    void openCodeEditorRequested(const CodeEditorLaunchRequest& request);

protected:
    bool validateAndCommit() override;

private:
    class RoomCanvas;
    class MinimapWidget;
    class TileSelectorCanvas;
    class ObjectPreviewWidget;
    class MultiLineTabBar;

    struct UndoState {
        QVector<RoomInstance> instances;
        QVector<RoomTile> tiles;
    };

    void buildToolbar();
    void buildLeftPanel(QWidget* host);
    void buildObjectsTab(QWidget* page);
    void buildSettingsTab(QWidget* page);
    void buildTilesTab(QWidget* page);
    void buildBackgroundsTab(QWidget* page);
    void buildViewsTab(QWidget* page);
    void buildPhysicsTab(QWidget* page);
    void buildRightPanel(QWidget* host);

    void loadUiFromModel();
    void refreshObjectTabInspector();
    void refreshTileLayersCombo();
    void refreshBackgroundsTab();
    void refreshViewsTab();
    void refreshPhysicsTab();
    void refreshCanvasAndMinimap();
    void updateStatusBar(int roomX, int roomY, const QString& hoverDesc, const QString& idDesc);

    void pushUndoSnapshot();
    void performUndo();
    void setZoom(double z);
    void setZoomAround(double z, const QPointF& viewportAnchor, const QPointF& roomAnchor);
    void centerRoomInViewport();
    void syncCanvasScrollBars();
    QSize canvasViewportSize() const;
    quint32 allocateInstanceId();
    quint32 allocateTileId();
    QString generateInstanceName() const;
    QString generateTileName() const;

    void onChooseActiveObject();
    void onChooseActiveTileset();
    void onChooseBackgroundResource();
    void onChooseViewFollowObject();
    void onEditRoomCreationCode(int jumpLine1Based = 0, int jumpColumn1Based = 1);
    void onOpenInstanceOrder();
    void onClearRoom();
    void onShiftRoom();
    void onLockAll(bool lock);
    void onSortInstances(bool byX);

    void showInstanceContextMenu(const QPoint& globalPos, const QPoint& roomPos, int hitIdx);
    void showTileContextMenu(const QPoint& globalPos, const QPoint& roomPos, int hitIdx);
    void editInstanceCreationCode(int instIdx, int jumpLine1Based = 0, int jumpColumn1Based = 1);
    void editInstanceProperties(int instIdx);
    void editTileProperties(int tileIdx);
    void copySelectedInstances();
    void pasteClipboardInstances(const QPoint& nearRoomPos);
    void deleteSelectedEntities();

    const Project* m_project = nullptr;
    AppSettings m_settings;
    DialectFeatureProfile m_profile;
    QString m_originalName;
    std::shared_ptr<QString> m_trackedName;
    RoomResource m_room;

    // Active editing state
    QString m_activeObjName;   // empty = <select and move>
    QString m_activeTileset;   // empty = <select and move>
    QRect m_selectedTileRect{0, 0, 16, 16};
    int m_activeTileDepth = 1000000;
    QVector<int> m_tileLayers;
    bool m_hideOtherTileLayers = false;
    int m_selectedBgIndex = 0;
    int m_selectedViewIndex = 0;

    // View visibility flags (matching TRoomForm ShowMenu)
    bool m_showGrid = true;
    bool m_showObjects = true;
    bool m_showTiles = true;
    bool m_showBackgrounds = true;
    bool m_showForegrounds = true;
    bool m_showViews = false;
    bool m_showInvisible = true;
    bool m_showCreationTooltip = true;
    bool m_showNoSprite = true;
    bool m_highlightCreationCode = false;
    double m_zoom = 1.0;

    // Selection & clipboard
    QSet<int> m_selectedInstances;
    int m_primaryInstance = -1;
    int m_selectedTile = -1;
    QVector<RoomInstance> m_clipboardInstances;
    QVector<UndoState> m_undoStack;
    quint32 m_nextInstId = 100001;
    quint32 m_nextTileId = 10000001;
    bool m_updatingUi = false;

    // Toolbar widgets
    QToolBar* m_toolBar = nullptr;
    QAction* m_actUndo = nullptr;
    QAction* m_actGrid = nullptr;
    QAction* m_actIsometric = nullptr;
    QLineEdit* m_hSnapEdit = nullptr;
    QLineEdit* m_vSnapEdit = nullptr;
    QMenu* m_showMenu = nullptr;
    QAction* m_actShowObjects = nullptr;
    QAction* m_actShowTiles = nullptr;
    QAction* m_actShowBackgrounds = nullptr;
    QAction* m_actShowForegrounds = nullptr;
    QAction* m_actShowViews = nullptr;
    QAction* m_actShowInvisible = nullptr;
    QAction* m_actShowCreationTip = nullptr;
    QAction* m_actHighlightCreationCode = nullptr;
    QAction* m_actShowNoSprite = nullptr;
    QAction* m_actShowIsoGrid = nullptr;

    // Left panel tabs (dynamic Win32 TCS_MULTILINE VCLSkin TabBar inside ScrollBox3)
    MultiLineTabBar* m_tabBar = nullptr;
    QStackedWidget* m_tabStack = nullptr;
    void setActiveTab(int index);
    int activeTabIndex() const;
    MinimapWidget* m_minimap = nullptr;

    // Objects tab
    ObjectPreviewWidget* m_objPreview = nullptr;
    QLineEdit* m_objXEdit = nullptr;
    QLineEdit* m_objYEdit = nullptr;
    QLineEdit* m_objScaleXEdit = nullptr;
    QLineEdit* m_objScaleYEdit = nullptr;
    QLineEdit* m_objRotEdit = nullptr;
    QLineEdit* m_objAlphaEdit = nullptr;
    QPushButton* m_objFlipXBtn = nullptr;
    QPushButton* m_objFlipYBtn = nullptr;
    QPushButton* m_objColourBtn = nullptr;
    QLabel* m_objNamePanel = nullptr;
    QCheckBox* m_deleteUnderlyingObjCheck = nullptr;

    // Settings tab
    QLineEdit* m_nameEdit = nullptr;
    QLineEdit* m_captionEdit = nullptr;
    QLineEdit* m_widthEdit = nullptr;
    QLineEdit* m_heightEdit = nullptr;
    QLineEdit* m_speedEdit = nullptr;
    QCheckBox* m_persistentCheck = nullptr;
    QCheckBox* m_clearDisplayBufferCheck = nullptr;

    // Tiles tab
    TileSelectorCanvas* m_tileSelector = nullptr;
    QScrollArea* m_tileSelectorScroll = nullptr;
    QLabel* m_tilesetNamePanel = nullptr;
    QCheckBox* m_deleteUnderlyingTileCheck = nullptr;
    QComboBox* m_layerCombo = nullptr;
    QCheckBox* m_hideOtherLayersCheck = nullptr;
    QLineEdit* m_tileXEdit = nullptr;
    QLineEdit* m_tileYEdit = nullptr;

    // Backgrounds tab
    QCheckBox* m_drawBgColorCheck = nullptr;
    QPushButton* m_bgColorBtn = nullptr;
    QListWidget* m_bgList = nullptr;
    QCheckBox* m_bgVisibleCheck = nullptr;
    QCheckBox* m_bgForegroundCheck = nullptr;
    QLabel* m_bgNamePanel = nullptr;
    QCheckBox* m_bgTileHCheck = nullptr;
    QCheckBox* m_bgTileVCheck = nullptr;
    QCheckBox* m_bgStretchCheck = nullptr;
    QLineEdit* m_bgXEdit = nullptr;
    QLineEdit* m_bgYEdit = nullptr;
    QLineEdit* m_bgHSpeedEdit = nullptr;
    QLineEdit* m_bgVSpeedEdit = nullptr;

    // Views tab
    QCheckBox* m_enableViewsCheck = nullptr;
    QCheckBox* m_clearViewBgCheck = nullptr;
    QListWidget* m_viewList = nullptr;
    QCheckBox* m_viewVisibleCheck = nullptr;
    QLineEdit* m_viewXEdit = nullptr;
    QLineEdit* m_viewYEdit = nullptr;
    QLineEdit* m_viewWEdit = nullptr;
    QLineEdit* m_viewHEdit = nullptr;
    QLineEdit* m_portXEdit = nullptr;
    QLineEdit* m_portYEdit = nullptr;
    QLineEdit* m_portWEdit = nullptr;
    QLineEdit* m_portHEdit = nullptr;
    QLabel* m_viewFollowObjPanel = nullptr;
    QLineEdit* m_viewHBorderEdit = nullptr;
    QLineEdit* m_viewVBorderEdit = nullptr;
    QLineEdit* m_viewHSpeedEdit = nullptr;
    QLineEdit* m_viewVSpeedEdit = nullptr;

    // Physics tab
    QCheckBox* m_physWorldCheck = nullptr;
    QWidget* m_physPropsGroup = nullptr;
    QLineEdit* m_physGravXEdit = nullptr;
    QLineEdit* m_physGravYEdit = nullptr;
    QLineEdit* m_physPixToMEdit = nullptr;

    // Right panel free-pan/cursor-zoom canvas + optional scrollbars & 5-panel status bar
    RoomCanvas* m_canvas = nullptr;
    QScrollBar* m_hScroll = nullptr;
    QScrollBar* m_vScroll = nullptr;
    QPointF m_pan{0.0, 0.0};
    bool m_panInitialized = false;
    bool m_syncingScrollBars = false;
    QStatusBar* m_statusBar = nullptr;
    QLabel* m_statX = nullptr;
    QLabel* m_statY = nullptr;
    QLabel* m_statObj = nullptr;
    QLabel* m_statId = nullptr;
    QLabel* m_statStatus = nullptr;
};

} // namespace gmide

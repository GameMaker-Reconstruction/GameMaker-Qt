#pragma once

#include "core/ActionLibrary.h"
#include "core/AppSettings.h"
#include "core/ProjectModel.h"

#include <QIcon>
#include <QListWidget>
#include <QWidget>
#include <functional>

class QMenu;
class QStackedWidget;

namespace gmide {

// Shared GameMaker event & DnD action presentation helpers
QString eventDisplayName(const ObjectEvent& ev);
QIcon eventDisplayIcon(const ObjectEvent& ev);
QString keyCodeDisplayName(int vkCode);

// 16x16 sprite/resource thumbnail helpers shared across picker menus and event lists
QPixmap objectSpriteThumbnail16(const Project* project, const QString& objectName);
QIcon resourcePickerIcon(const Project* project, ResourceCategory category, const QString& name);

QString formatActionDescription(const ActionData& action, ProjectDialect dialect);
QPixmap actionDisplayPixmap(int libId, int actionId, ProjectDialect dialect);
QIcon actionDisplayIcon(const ActionData& action, ProjectDialect dialect);
ActionData createDefaultAction(ProjectDialect dialect, int libId, int actionId);

// Populates a hierarchical folder QMenu for choosing a project resource (matching GM/GMS resource dropdowns 1:1)
void populateResourcePickerMenu(QMenu* menu,
                                const Project* project,
                                ResourceCategory category,
                                bool includeNone,
                                const QString& noneLabel,
                                const std::function<void(const QString&)>& onSelected);

// Owner-draw indented DnD Action List supporting internal reorder + drag-drop from ActionPaletteWidget
class ActionListWidget : public QListWidget {
    Q_OBJECT
public:
    explicit ActionListWidget(QWidget* parent = nullptr);

    void setDialect(ProjectDialect dialect);
    void setActions(const QVector<ActionData>& actions);
    const QVector<ActionData>& actions() const { return m_actions; }
    void refreshDisplay();

    void insertActionAt(int index, const ActionData& action);
    void updateActionAt(int index, const ActionData& action);
    void removeActionAt(int index);
    void clearAllActions();

signals:
    void actionsChanged();
    void editActionRequested(int index);
    void paletteActionDropped(int libId, int actionId, int insertRow);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private slots:
    void onContextMenu(const QPoint& pos);

private:
    ProjectDialect m_dialect = ProjectDialect::GMS14;
    QVector<ActionData> m_actions;
    static QVector<ActionData> s_clipboard;
};

// 1:1 recreation of GMS / GM8 far-right multi-column vertical-tab DnD Action Library palette
// (move / main1 / main2 / control / score / extra / draw) with 3-column 24x24 icon grids.
class ActionPaletteWidget : public QWidget {
    Q_OBJECT
public:
    explicit ActionPaletteWidget(QWidget* parent = nullptr);

    void loadForDialect(ProjectDialect dialect);
    void refreshSkinIcons();

signals:
    void actionClicked(int libId, int actionId);

private:
    class MultiColEastTabBar;

    QStackedWidget* m_stack = nullptr;
    MultiColEastTabBar* m_tabBar = nullptr;
    ProjectDialect m_dialect = ProjectDialect::GMS14;
    QVector<std::function<void()>> m_tileRefreshers;
};

} // namespace gmide

#pragma once

#include "core/ProjectDialect.h"
#include "core/ProjectModel.h"

#include <QHash>
#include <QList>
#include <QWidget>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace gmide {

// 1:1 recreation of GMS TMainForm -> Panel1:
//   - ResourceTree (with big/small icon mode, live thumbnails, folder expand/collapse icons,
//     intra-category drag-and-drop reparenting, inline rename, context menu)
//   - SearchForResourcesPanel (Search box, Whole Word Only, Filter Tree, Previous, Next)
//   - LogoPanel (YoYo Games footer logo, toggleable)
class ResourceTreeWidget : public QWidget {
    Q_OBJECT
public:
    explicit ResourceTreeWidget(QWidget* parent = nullptr);

    void applyDialectProfile(const DialectFeatureProfile& profile);
    void bindProject(const Project* project, bool preserveExpandedState = false);
    void setBigIcons(bool big);
    void setDisableThumbnails(bool disable);
    void setSearchPanelVisible(bool visible);
    void setLogoVisible(bool visible);
    void refreshSkinIcons();

    void expandAllNodes();
    void collapseAllNodes();
    void focusSearchBox();

    QTreeWidget* treeWidget() const { return m_tree; }
    QTreeWidgetItem* categoryRoot(ResourceCategory cat) const;

    // Selection helpers
    bool hasSelection() const;
    ResourceCategory selectedCategory() const;
    QString selectedResourceName() const;
    bool isSelectedResource() const;
    bool isSelectedGroup() const;
    bool isSelectedSpecialLeaf() const;
    QTreeWidgetItem* selectedItem() const;
    QTreeWidgetItem* targetGroupForSelection(ResourceCategory fallbackCategory) const;

    // Tree mutation helpers (sync with Project model)
    QTreeWidgetItem* findResourceItem(ResourceCategory cat, const QString& name) const;
    QTreeWidgetItem* addResourceItem(ResourceCategory cat, const QString& name, QTreeWidgetItem* parentGroup = nullptr);
    QTreeWidgetItem* addGroupItem(QTreeWidgetItem* parentGroup, const QString& groupName);
    void updateResourceItem(ResourceCategory cat, const QString& oldName, const QString& newName);
    void rebuildCategory(ResourceCategory cat);
    void refreshLoadedObjectIcons();
    void revertItemText(QTreeWidgetItem* item, const QString& originalName);
    void sortGroupChildren(QTreeWidgetItem* groupItem);
    void beginInlineRename(QTreeWidgetItem* item);
    void selectResource(ResourceCategory cat, const QString& name);

    // Export current visual tree hierarchy back into ProjectModel format
    ResourceTreeNode exportCategoryTree(ResourceCategory cat) const;

signals:
    void createResourceRequested(ResourceCategory category, QTreeWidgetItem* parentGroup);
    void addExistingResourceRequested(ResourceCategory category, QTreeWidgetItem* parentGroup);
    void openResourceRequested(ResourceCategory category, const QString& resourceName);
    void openSpecialNodeRequested(ResourceCategory category);
    void duplicateRequested(ResourceCategory category, const QString& resourceName, QTreeWidgetItem* parentGroup);
    void createGroupRequested(ResourceCategory category, QTreeWidgetItem* parentGroup);
    void deleteRequested(QTreeWidgetItem* item);
    void resourceRenameAttempted(ResourceCategory category, const QString& oldName, const QString& newName, QTreeWidgetItem* item);
    void groupRenamed(ResourceCategory category);
    void sortGroupRequested(QTreeWidgetItem* groupItem);
    void treeStructureChanged(ResourceCategory category);
    void checkReferencesRequested(ResourceCategory category, const QString& resourceName);
    void openInExplorerRequested(ResourceCategory category, const QString& resourceName);
    void externalFilesDropped(const QStringList& filePaths, ResourceCategory targetCategory,
                              QTreeWidgetItem* targetGroup, const QString& targetExtensionName);

    // GMS Extension expandable sub-node actions
    void openExtensionFileRequested(const QString& extName, int fileIndex);
    void openExtensionFunctionRequested(const QString& extName, int fileIndex, int funcIndex);
    void openExtensionConstantRequested(const QString& extName, int fileIndex, int constIndex);
    void addExtensionFileRequested(const QString& extName);
    void addExtensionPlaceholderRequested(const QString& extName, int kind); // 4=Generic, 2=GML, 5=JS
    void openExtensionDirRequested(const QString& extName);
    void addExtensionFunctionRequested(const QString& extName, int fileIndex);
    void addExtensionConstantRequested(const QString& extName, int fileIndex);
    void deleteExtensionFileRequested(const QString& extName, int fileIndex);
    void deleteExtensionFunctionRequested(const QString& extName, int fileIndex, int funcIndex);
    void deleteExtensionConstantRequested(const QString& extName, int fileIndex, int constIndex);

private slots:
    void onItemExpanded(QTreeWidgetItem* item);
    void onItemCollapsed(QTreeWidgetItem* item);
    void onItemActivated(QTreeWidgetItem* item, int column);
    void onItemChanged(QTreeWidgetItem* item, int column);
    void onCustomContextMenu(const QPoint& pos);
    void onSearchTextChanged();
    void onSearchNext();
    void onSearchPrevious();

private:
    void rebuildRootCategories();
    void populateCategoryBranch(ResourceCategory cat, QTreeWidgetItem* parentItem, const QVector<ResourceTreeNode>& nodes);
    void populateExtensionChildren(QTreeWidgetItem* extItem, const QString& extName);
    void ensureChildrenIconsLoaded(QTreeWidgetItem* parentItem);
    void clearThumbnailCache();
    QIcon iconForResource(ResourceCategory cat, const QString& name) const;
    int defaultIconIdForCategory(ResourceCategory cat) const;
    QIcon makeThumbnailIcon(const QImage& src) const;
    void collectSearchMatches(QTreeWidgetItem* item, const QString& query, bool wholeWord);
    bool applyFilterVisibility(QTreeWidgetItem* item, const QString& query, bool wholeWord);
    bool itemMatchesQuery(const QString& text, const QString& query, bool wholeWord) const;

    DialectFeatureProfile m_profile;
    const Project* m_project = nullptr;
    bool m_bigIcons = false;
    bool m_disableThumbnails = false;
    bool m_suppressItemChanged = false;

    QTreeWidget* m_tree = nullptr;
    QWidget* m_searchPanel = nullptr;
    QLineEdit* m_searchEdit = nullptr;
    QCheckBox* m_wholeWordCheck = nullptr;
    QCheckBox* m_filterTreeCheck = nullptr;
    QPushButton* m_prevBtn = nullptr;
    QPushButton* m_nextBtn = nullptr;

    QWidget* m_logoPanel = nullptr;
    QLabel* m_logoLabel = nullptr;

    QHash<int, QTreeWidgetItem*> m_roots;
    mutable QHash<QString, QIcon> m_spriteThumbCache;
    mutable QHash<QString, QIcon> m_bgThumbCache;
    QList<QTreeWidgetItem*> m_searchMatches;
    int m_currentMatchIndex = -1;
};

} // namespace gmide

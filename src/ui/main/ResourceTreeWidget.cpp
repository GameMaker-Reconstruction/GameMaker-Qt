#include "ui/main/ResourceTreeWidget.h"
#include "skin/SkinManager.h"

#include <QCheckBox>
#include <QCursor>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSet>
#include <QStyleOptionViewItem>
#include <QStyledItemDelegate>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

namespace gmide {

namespace {

constexpr int kRoleNodeKind = Qt::UserRole + 1;
constexpr int kRoleCategory = Qt::UserRole + 2;
constexpr int kRoleIconId = Qt::UserRole + 3;
constexpr int kRoleStoredName = Qt::UserRole + 4;
constexpr int kRoleExtName = Qt::UserRole + 5;
constexpr int kRoleExtFileIndex = Qt::UserRole + 6;
constexpr int kRoleExtMemberIndex = Qt::UserRole + 7;
constexpr int kRoleIconLoaded = Qt::UserRole + 8;

enum NodeKind {
    NodeCategoryRoot = 1,
    NodeGroup = 2,
    NodeResource = 3,
    NodeSpecialLeaf = 4,
    NodeExtensionFile = 5,
    NodeExtensionFunction = 6,
    NodeExtensionConstant = 7
};

int extensionFileIconId(const ExtensionFile& ef) {
    if (ef.kind == 1) return 22; // DLL
    if (ef.kind == 2) return 23; // GML
    if (ef.kind == 3) return 26; // ActionLib
    if (ef.kind == 5) return 25; // JS
    const QString lower = ef.filename.toLower();
    if (lower.endsWith(QStringLiteral(".dll")) || lower.endsWith(QStringLiteral(".so")) ||
        lower.endsWith(QStringLiteral(".dylib"))) {
        return 22;
    }
    if (lower.endsWith(QStringLiteral(".gml"))) return 23;
    if (lower.endsWith(QStringLiteral(".js"))) return 25;
    if (lower.endsWith(QStringLiteral(".lib"))) return 26;
    return 24; // Generic / other
}

QString categorySingularLabel(ResourceCategory cat) {
    switch (cat) {
    case ResourceCategory::Sprites:       return QObject::tr("Sprite");
    case ResourceCategory::Sounds:        return QObject::tr("Sound");
    case ResourceCategory::Backgrounds:   return QObject::tr("Background");
    case ResourceCategory::Paths:         return QObject::tr("Path");
    case ResourceCategory::Scripts:       return QObject::tr("Script");
    case ResourceCategory::Shaders:       return QObject::tr("Shader");
    case ResourceCategory::Fonts:         return QObject::tr("Font");
    case ResourceCategory::Timelines:     return QObject::tr("Time Line");
    case ResourceCategory::Objects:       return QObject::tr("Object");
    case ResourceCategory::Rooms:         return QObject::tr("Room");
    case ResourceCategory::Triggers:      return QObject::tr("Trigger");
    case ResourceCategory::IncludedFiles: return QObject::tr("Included File");
    case ResourceCategory::Extensions:    return QObject::tr("Extension");
    default:                              return QObject::tr("Resource");
    }
}

bool categorySupportsGroups(ResourceCategory cat) {
    return cat != ResourceCategory::Triggers &&
           cat != ResourceCategory::Extensions &&
           cat != ResourceCategory::Macros;
}

bool categorySupportsAddExisting(ResourceCategory cat) {
    return cat == ResourceCategory::Sprites ||
           cat == ResourceCategory::Sounds ||
           cat == ResourceCategory::Backgrounds ||
           cat == ResourceCategory::Paths ||
           cat == ResourceCategory::Scripts ||
           cat == ResourceCategory::Shaders ||
           cat == ResourceCategory::Fonts ||
           cat == ResourceCategory::Timelines ||
           cat == ResourceCategory::Objects ||
           cat == ResourceCategory::Rooms ||
           cat == ResourceCategory::IncludedFiles ||
           cat == ResourceCategory::Extensions;
}

bool isDescendantOf(QTreeWidgetItem* candidate, QTreeWidgetItem* ancestor) {
    for (QTreeWidgetItem* p = candidate; p; p = p->parent()) {
        if (p == ancestor) return true;
    }
    return false;
}

// Replicates Win32/Delphi TTreeView selection + HotTrack behavior:
//   - Highlights ONLY the tight text label bounding box in #0078D4 blue
//   - Underlines hovered non-root items (resources, subgroups, Game Info, Global Settings)
//     in exact Win32 COLOR_HOTLIGHT rgb(0, 102, 204)
class ResourceTreeItemDelegate : public QStyledItemDelegate {
public:
    explicit ResourceTreeItemDelegate(const QPersistentModelIndex* hoveredIdx, QObject* parent = nullptr)
        : QStyledItemDelegate(parent), m_hoveredIdx(hoveredIdx) {}

    void paint(QPainter* painter,
               const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);

        painter->save();

        const QRect fullRect = opt.rect;
        const int iconSize = opt.decorationSize.isValid() ? opt.decorationSize.width() : 16;
        const int iconY = fullRect.y() + (fullRect.height() - iconSize) / 2;
        const QRect iconRect(fullRect.x() + 2, iconY, iconSize, iconSize);

        if (!opt.icon.isNull()) {
            opt.icon.paint(painter, iconRect, Qt::AlignCenter);
        }

        const int kind = index.data(kRoleNodeKind).toInt();
        const bool hovered = (m_hoveredIdx && *m_hoveredIdx == index);
        const bool hotTrack = hovered && (kind != NodeCategoryRoot);

        QFont drawFont = SkinManager::uiFont(kind == NodeCategoryRoot);
        if (hotTrack) {
            drawFont.setUnderline(true);
        }
        painter->setFont(drawFont);

        const int textLeft = iconRect.right() + 5;
        const QFontMetrics fm(drawFont);
        const int textW = fm.horizontalAdvance(opt.text);
        const int boxW = qMin(textW + 6, qMax(0, fullRect.right() - textLeft));
        const QRect labelRect(textLeft, fullRect.y() + 1, boxW, fullRect.height() - 2);

        const bool selected = (opt.state & QStyle::State_Selected);
        if (selected) {
            const bool active = (opt.state & QStyle::State_Active);
            const QColor selBg = active ? QColor(0, 120, 212) : QColor(85, 85, 85);
            painter->fillRect(labelRect, selBg);
            painter->setPen(QColor(255, 255, 255));
        } else if (hotTrack) {
            painter->setPen(QColor(0, 102, 204)); // Exact Win32 COLOR_HOTLIGHT (#0066CC)
        } else {
            painter->setPen(SkinManager::instance().colors().textPrimary);
        }

        const QRect textDrawRect(labelRect.x() + 3, fullRect.y(), qMax(0, labelRect.width() - 4), fullRect.height());
        painter->drawText(textDrawRect, Qt::AlignVCenter | Qt::AlignLeft, opt.text);

        painter->restore();
    }

private:
    const QPersistentModelIndex* m_hoveredIdx = nullptr;
};

// Restricts drag-and-drop strictly within the dragged item's own resource category,
// and implements authentic Win32/Delphi TTreeView HotTrack hand cursor + hover tracking.
class GmResourceTreeView : public QTreeWidget {
public:
    explicit GmResourceTreeView(QWidget* parent = nullptr) : QTreeWidget(parent) {
        setMouseTracking(true);
        viewport()->setMouseTracking(true);
    }

    const QPersistentModelIndex* hoveredIndexPtr() const { return &m_hoveredIndex; }
    std::function<void(ResourceCategory)> onCategoryDropped;
    std::function<void(const QStringList&, QTreeWidgetItem*)> onExternalUrlsDropped;
    std::function<bool(QKeyEvent*)> onShortcutKey;

protected:
    void drawBranches(QPainter* painter, const QRect& rect, const QModelIndex& index) const override {
        if (SkinManager::instance().isDarkSkin() || !index.isValid() || !model()) {
            QTreeWidget::drawBranches(painter, rect, index);
            return;
        }

        const int indent = indentation();
        if (indent <= 0 || rect.width() <= 0) {
            return;
        }

        auto hasNextVisibleSibling = [this](const QModelIndex& idx) -> bool {
            const QModelIndex p = idx.parent();
            const int rows = model()->rowCount(p);
            for (int r = idx.row() + 1; r < rows; ++r) {
                if (!isRowHidden(r, p)) return true;
            }
            return false;
        };
        auto hasPrevVisibleSibling = [this](const QModelIndex& idx) -> bool {
            const QModelIndex p = idx.parent();
            for (int r = idx.row() - 1; r >= 0; --r) {
                if (!isRowHidden(r, p)) return true;
            }
            return false;
        };
        auto hasVisibleChildren = [this](const QModelIndex& idx) -> bool {
            const int rows = model()->rowCount(idx);
            for (int r = 0; r < rows; ++r) {
                if (!isRowHidden(r, idx)) return true;
            }
            return false;
        };

        // Build ancestor chain: chain[0] = index (rightmost branch cell), chain.last() = top-level root
        QVector<QModelIndex> chain;
        for (QModelIndex cur = index; cur.isValid(); cur = cur.parent()) {
            chain.append(cur);
        }

        const QColor dotColor(109, 109, 109); // Authentic Win32 COLOR_GRAYTEXT dotted branch color
        const int vOff = verticalOffset();
        int midY = rect.top() + rect.height() / 2;
        // Keep vertical dot parity aligned with midY so every horizontal branch intersects
        // an existing vertical dot (never lands between two dots to form a 3px solid bar).
        const int gridParity = (rect.height() % 2 == 0) ? ((midY + vOff) & 1) : 1;
        if (((midY + vOff) & 1) != gridParity) {
            midY = (midY > rect.top()) ? (midY - 1) : (midY + 1);
        }

        auto drawDottedVLine = [&](int x, int y0, int y1) {
            if (y1 < y0) return;
            // Align parity with viewport scroll offset so vertical dots stay seamless across rows
            int y = y0;
            if (((y + vOff) & 1) != gridParity) {
                ++y;
            }
            for (; y <= y1; y += 2) {
                painter->fillRect(x, y, 1, 1, dotColor);
            }
        };
        auto drawDottedHLine = [&](int x0, int x1, int y) {
            if (x1 < x0) return;
            for (int x = x0; x <= x1; x += 2) {
                painter->fillRect(x, y, 1, 1, dotColor);
            }
        };

        painter->save();

        // 1. Ancestor continuation trunks (left of item's own branch column)
        int colRight = rect.right();
        for (int level = 1; level < chain.size(); ++level) {
            colRight -= indent;
            const int colLeft = colRight - indent + 1;
            if (colRight < rect.left()) break;
            if (hasNextVisibleSibling(chain[level])) {
                const int midX = colLeft + indent / 2;
                drawDottedVLine(midX, rect.top(), rect.bottom());
            }
        }

        // 2. Item's own branch column (rightmost cell)
        const int itemColRight = rect.right();
        const int itemColLeft = itemColRight - indent + 1;
        const int itemMidX = itemColLeft + indent / 2;
        const bool isRootFirst = !index.parent().isValid() && !hasPrevVisibleSibling(index);
        const bool hasNext = hasNextVisibleSibling(index);
        const bool hasKids = hasVisibleChildren(index);

        const int vTop = isRootFirst ? midY : rect.top();
        const int vBottom = hasNext ? rect.bottom() : midY;
        drawDottedVLine(itemMidX, vTop, vBottom);
        drawDottedHLine(itemMidX, itemColRight, midY);

        // 3. Draw native chevron expander centered over a clean white clearing box
        if (hasKids) {
            const QColor bg = palette().color(QPalette::Base);
            painter->fillRect(QRect(itemMidX - 5, midY - 5, 11, 11), bg);

            QStyleOptionViewItem opt;
            initViewItemOption(&opt);
            opt.rect = QRect(itemColLeft, rect.top(), indent, rect.height());
            opt.state = QStyle::State_Enabled | QStyle::State_Children;
            if (isExpanded(index)) {
                opt.state |= QStyle::State_Open;
            }
            const QPoint localCursor = viewport()->mapFromGlobal(QCursor::pos());
            if (opt.rect.contains(localCursor)) {
                opt.state |= QStyle::State_MouseOver;
            }
            style()->drawPrimitive(QStyle::PE_IndicatorBranch, &opt, painter, this);
        }

        painter->restore();
    }

    void keyPressEvent(QKeyEvent* event) override {
        if (onShortcutKey && onShortcutKey(event)) {
            return;
        }
        QTreeWidget::keyPressEvent(event);
    }
    void mouseMoveEvent(QMouseEvent* event) override {
        QModelIndex hitIdx;
        const QModelIndex candidate = indexAt(event->pos());
        if (candidate.isValid()) {
            const QRect vr = visualRect(candidate);
            if (vr.contains(event->pos())) {
                const int kind = candidate.data(kRoleNodeKind).toInt();
                const QFont itemFont = SkinManager::uiFont(kind == NodeCategoryRoot);
                const int iconW = iconSize().isValid() ? iconSize().width() : 16;
                const int textW = QFontMetrics(itemFont).horizontalAdvance(candidate.data(Qt::DisplayRole).toString());
                const QRect contentRect(vr.x(), vr.y(), qMin(vr.width(), 2 + iconW + 5 + textW + 6), vr.height());
                if (contentRect.contains(event->pos())) {
                    hitIdx = candidate;
                }
            }
        }
        if (hitIdx != m_hoveredIndex) {
            m_hoveredIndex = QPersistentModelIndex(hitIdx);
            viewport()->setCursor(hitIdx.isValid() ? Qt::PointingHandCursor : Qt::ArrowCursor);
            viewport()->update();
        }
        QTreeWidget::mouseMoveEvent(event);
    }

    bool viewportEvent(QEvent* event) override {
        if (event->type() == QEvent::Leave && m_hoveredIndex.isValid()) {
            m_hoveredIndex = QPersistentModelIndex();
            viewport()->unsetCursor();
            viewport()->update();
        }
        return QTreeWidget::viewportEvent(event);
    }

    void leaveEvent(QEvent* event) override {
        if (m_hoveredIndex.isValid()) {
            m_hoveredIndex = QPersistentModelIndex();
            viewport()->unsetCursor();
            viewport()->update();
        }
        QTreeWidget::leaveEvent(event);
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) {
            if (QTreeWidgetItem* item = itemAt(event->pos())) {
                const int kind = item->data(0, kRoleNodeKind).toInt();
                // For expandable Extension / ExtensionFile items, double-clicking opens Properties
                // without randomly collapsing/expanding the branch (use [+] / [-] to expand).
                if (kind == NodeResource || kind == NodeExtensionFile) {
                    emit itemDoubleClicked(item, 0);
                    event->accept();
                    return;
                }
            }
        }
        QTreeWidget::mouseDoubleClickEvent(event);
    }

    void dragEnterEvent(QDragEnterEvent* event) override {
        if (event->mimeData() && event->mimeData()->hasUrls()) {
            bool anyLocal = false;
            for (const QUrl& u : event->mimeData()->urls()) {
                if (u.isLocalFile()) {
                    anyLocal = true;
                    break;
                }
            }
            if (anyLocal) {
                event->setDropAction(Qt::CopyAction);
                event->accept();
                return;
            }
        }
        QTreeWidget::dragEnterEvent(event);
    }

    void dragMoveEvent(QDragMoveEvent* event) override {
        // External OS file drop from Explorer / Finder / File Manager
        if (event->mimeData() && event->mimeData()->hasUrls()) {
            QTreeWidgetItem* hit = itemAt(event->position().toPoint());
            if (hit) {
                setCurrentItem(hit);
            }
            event->setDropAction(Qt::CopyAction);
            event->accept();
            return;
        }

        QTreeWidgetItem* dragged = currentItem();
        if (!dragged) {
            event->ignore();
            return;
        }
        const int dragKind = dragged->data(0, kRoleNodeKind).toInt();
        const int dragCat = dragged->data(0, kRoleCategory).toInt();
        if ((dragKind != NodeResource && dragKind != NodeGroup) ||
            dragCat == static_cast<int>(ResourceCategory::Macros)) {
            event->ignore();
            return;
        }
        QTreeWidgetItem* target = itemAt(event->position().toPoint());
        if (!target || target->data(0, kRoleCategory).toInt() != dragCat) {
            event->ignore();
            return;
        }
        const int targetKind = target->data(0, kRoleNodeKind).toInt();
        if (targetKind == NodeSpecialLeaf ||
            targetKind == NodeExtensionFile ||
            targetKind == NodeExtensionFunction ||
            targetKind == NodeExtensionConstant) {
            event->ignore();
            return;
        }
        if (dragKind == NodeGroup && isDescendantOf(target, dragged)) {
            event->ignore();
            return;
        }

        // Let QTreeWidget compute dropIndicatorPosition first, then validate strictly
        QTreeWidget::dragMoveEvent(event);
        const DropIndicatorPosition pos = dropIndicatorPosition();
        if (targetKind == NodeCategoryRoot && pos != QAbstractItemView::OnItem) {
            event->ignore();
            return;
        }
        if (target == dragged) {
            event->ignore();
            return;
        }
        event->setDropAction(Qt::MoveAction);
    }

    void dropEvent(QDropEvent* event) override {
        // External OS file drop
        if (event->mimeData() && event->mimeData()->hasUrls()) {
            QStringList paths;
            for (const QUrl& u : event->mimeData()->urls()) {
                if (u.isLocalFile()) {
                    paths.append(u.toLocalFile());
                }
            }
            if (!paths.isEmpty() && onExternalUrlsDropped) {
                QTreeWidgetItem* target = itemAt(event->position().toPoint());
                onExternalUrlsDropped(paths, target);
                event->setDropAction(Qt::CopyAction);
                event->accept();
                return;
            }
            event->ignore();
            return;
        }

        QTreeWidgetItem* dragged = currentItem();
        if (!dragged) {
            event->ignore();
            return;
        }
        const int dragKind = dragged->data(0, kRoleNodeKind).toInt();
        const int dragCat = dragged->data(0, kRoleCategory).toInt();
        if ((dragKind != NodeResource && dragKind != NodeGroup) ||
            dragCat == static_cast<int>(ResourceCategory::Macros)) {
            event->ignore();
            return;
        }
        QTreeWidgetItem* target = itemAt(event->position().toPoint());
        if (!target || target == dragged || target->data(0, kRoleCategory).toInt() != dragCat) {
            event->ignore();
            return;
        }
        const int targetKind = target->data(0, kRoleNodeKind).toInt();
        if (targetKind == NodeSpecialLeaf ||
            targetKind == NodeExtensionFile ||
            targetKind == NodeExtensionFunction ||
            targetKind == NodeExtensionConstant) {
            event->ignore();
            return;
        }
        if (dragKind == NodeGroup && isDescendantOf(target, dragged)) {
            event->ignore();
            return;
        }

        const DropIndicatorPosition pos = dropIndicatorPosition();
        if (targetKind == NodeCategoryRoot && pos != QAbstractItemView::OnItem) {
            event->ignore();
            return;
        }

        // Authentic GMS/Win32 TTreeView manual drop:
        //   - Dropping onto a folder (CategoryRoot / Group) appends inside that folder & expands it
        //   - Dropping onto a sibling resource (OnItem / AboveItem / BelowItem) reorders inside target->parent()
        //   - Never allows an item to escape to top-level or nest inside a resource leaf
        QTreeWidgetItem* oldParent = dragged->parent();
        if (!oldParent) {
            event->ignore();
            return;
        }
        const int oldIdx = oldParent->indexOfChild(dragged);
        if (oldIdx < 0) {
            event->ignore();
            return;
        }

        QTreeWidgetItem* destParent = nullptr;
        int destIdx = -1;

        if ((targetKind == NodeCategoryRoot || targetKind == NodeGroup) &&
            pos == QAbstractItemView::OnItem) {
            destParent = target;
            destIdx = destParent->childCount();
        } else {
            destParent = target->parent();
            if (!destParent) {
                event->ignore();
                return;
            }
            const int targetIdx = destParent->indexOfChild(target);
            destIdx = (pos == QAbstractItemView::BelowItem) ? (targetIdx + 1) : targetIdx;
        }

        if (destParent == oldParent && (destIdx == oldIdx || destIdx == oldIdx + 1)) {
            event->setDropAction(Qt::IgnoreAction);
            event->accept();
            return;
        }

        QTreeWidgetItem* moved = oldParent->takeChild(oldIdx);
        if (destParent == oldParent && oldIdx < destIdx) {
            --destIdx;
        }
        destIdx = qBound(0, destIdx, destParent->childCount());
        destParent->insertChild(destIdx, moved);
        destParent->setExpanded(true);
        setCurrentItem(moved);
        // Set IgnoreAction after manual reparent so QAbstractItemView::startDrag
        // does not run clearOrRemove() and delete the item we already moved.
        event->setDropAction(Qt::IgnoreAction);
        event->accept();

        if (onCategoryDropped) {
            onCategoryDropped(static_cast<ResourceCategory>(dragCat));
        }
    }

private:
    QPersistentModelIndex m_hoveredIndex;
};

} // namespace

ResourceTreeWidget::ResourceTreeWidget(QWidget* parent) : QWidget(parent) {
    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    // Main Resource Tree (exact GMS TTreeView layout)
    auto* tree = new GmResourceTreeView(this);
    tree->onCategoryDropped = [this](ResourceCategory cat) {
        refreshSkinIcons();
        emit treeStructureChanged(cat);
    };
    tree->onExternalUrlsDropped = [this](const QStringList& paths, QTreeWidgetItem* target) {
        ResourceCategory targetCat = ResourceCategory::Sprites;
        QTreeWidgetItem* targetGroup = nullptr;
        QString targetExtName;
        if (target) {
            targetCat = static_cast<ResourceCategory>(target->data(0, kRoleCategory).toInt());
            const int tk = target->data(0, kRoleNodeKind).toInt();
            if (targetCat == ResourceCategory::Extensions) {
                if (tk == NodeResource) {
                    targetExtName = target->text(0);
                } else if (tk == NodeExtensionFile || tk == NodeExtensionFunction || tk == NodeExtensionConstant) {
                    targetExtName = target->data(0, kRoleExtName).toString();
                }
            }
            if (tk == NodeCategoryRoot || tk == NodeGroup) {
                targetGroup = target;
            } else if (tk == NodeResource) {
                targetGroup = target->parent();
            }
        }
        emit externalFilesDropped(paths, targetCat, targetGroup, targetExtName);
    };
    tree->onShortcutKey = [this](QKeyEvent* ev) -> bool {
        QTreeWidgetItem* cur = m_tree->currentItem();
        if (!cur) return false;
        const int kind = cur->data(0, kRoleNodeKind).toInt();
        const auto cat = static_cast<ResourceCategory>(cur->data(0, kRoleCategory).toInt());
        const auto mods = ev->modifiers();

        // F2 -> Rename
        if (ev->key() == Qt::Key_F2 && mods == Qt::NoModifier) {
            if ((kind == NodeResource && cat != ResourceCategory::Macros) || kind == NodeGroup) {
                beginInlineRename(cur);
                return true;
            }
        }
        // Alt+Enter / Alt+Return -> Properties
        if ((ev->key() == Qt::Key_Return || ev->key() == Qt::Key_Enter) && (mods & Qt::AltModifier)) {
            onItemActivated(cur, 0);
            return true;
        }
        // Shift+Del or Del -> Delete
        if (ev->key() == Qt::Key_Delete && (mods == Qt::NoModifier || mods == Qt::ShiftModifier)) {
            if (kind == NodeExtensionFile) {
                emit deleteExtensionFileRequested(cur->data(0, kRoleExtName).toString(),
                                                  cur->data(0, kRoleExtFileIndex).toInt());
                return true;
            }
            if (kind == NodeExtensionFunction) {
                emit deleteExtensionFunctionRequested(cur->data(0, kRoleExtName).toString(),
                                                      cur->data(0, kRoleExtFileIndex).toInt(),
                                                      cur->data(0, kRoleExtMemberIndex).toInt());
                return true;
            }
            if (kind == NodeExtensionConstant) {
                emit deleteExtensionConstantRequested(cur->data(0, kRoleExtName).toString(),
                                                      cur->data(0, kRoleExtFileIndex).toInt(),
                                                      cur->data(0, kRoleExtMemberIndex).toInt());
                return true;
            }
            if ((kind == NodeResource && cat != ResourceCategory::Macros) || kind == NodeGroup) {
                emit deleteRequested(cur);
                return true;
            }
        }
        // Alt+Insert -> Duplicate
        if (ev->key() == Qt::Key_Insert && (mods & Qt::AltModifier)) {
            if (kind == NodeResource && cat != ResourceCategory::Macros && cat != ResourceCategory::IncludedFiles) {
                emit duplicateRequested(cat, cur->text(0), cur->parent());
                return true;
            }
        }
        // Shift+Insert -> Create Group
        if (ev->key() == Qt::Key_Insert && (mods & Qt::ShiftModifier)) {
            if (categorySupportsGroups(cat) &&
                (kind == NodeCategoryRoot || kind == NodeGroup || kind == NodeResource)) {
                QTreeWidgetItem* grpTarget = (kind == NodeResource) ? cur->parent() : cur;
                emit createGroupRequested(cat, grpTarget);
                return true;
            }
        }
        return false;
    };
    m_tree = tree;
    m_tree->setObjectName(QStringLiteral("ResourceTree"));
    m_tree->setHeaderHidden(true);
    m_tree->setIndentation(16);
    m_tree->setRootIsDecorated(true);
    m_tree->setAnimated(false);
    m_tree->setAutoExpandDelay(500); // Exact GMS hover-expand delay while dragging over folders
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->setAcceptDrops(true);
    m_tree->setDropIndicatorShown(true);
    m_tree->setDragDropMode(QAbstractItemView::DragDrop);
    m_tree->setDefaultDropAction(Qt::MoveAction);
    m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers); // Triggered explicitly via F2 or Rename menu
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tree->setIconSize(QSize(16, 16));
    m_tree->setItemDelegate(new ResourceTreeItemDelegate(tree->hoveredIndexPtr(), m_tree));
    rootLayout->addWidget(m_tree, 1);

    // Search For Resources panel (exact 64px height matching TMainForm.json)
    m_searchPanel = new QWidget(this);
    m_searchPanel->setObjectName(QStringLiteral("SearchForResourcesPanel"));
    auto* searchLayout = new QVBoxLayout(m_searchPanel);
    searchLayout->setContentsMargins(2, 2, 2, 2);
    searchLayout->setSpacing(2);

    m_searchEdit = new QLineEdit(m_searchPanel);
    m_searchEdit->setPlaceholderText(tr("Search For Resources..."));
    m_searchEdit->setFixedHeight(21);
    searchLayout->addWidget(m_searchEdit);

    auto* checkRow = new QHBoxLayout();
    checkRow->setContentsMargins(1, 0, 1, 0);
    checkRow->setSpacing(4);
    m_wholeWordCheck = new QCheckBox(tr("Whole Word Only"), m_searchPanel);
    m_wholeWordCheck->setToolTip(tr("Search For Resources matching Whole Word Only"));
    m_filterTreeCheck = new QCheckBox(tr("Filter Tree"), m_searchPanel);
    m_filterTreeCheck->setToolTip(tr("Filter Resource Tree to matching entries"));
    checkRow->addWidget(m_wholeWordCheck);
    checkRow->addStretch(1);
    checkRow->addWidget(m_filterTreeCheck);
    searchLayout->addLayout(checkRow);

    auto* btnRow = new QHBoxLayout();
    btnRow->setContentsMargins(0, 0, 0, 0);
    btnRow->setSpacing(2);
    m_prevBtn = new QPushButton(tr("Previous"), m_searchPanel);
    m_prevBtn->setToolTip(tr("Previous Resource"));
    m_prevBtn->setFixedHeight(21);
    m_nextBtn = new QPushButton(tr("Next"), m_searchPanel);
    m_nextBtn->setToolTip(tr("Next Resource"));
    m_nextBtn->setFixedHeight(21);
    btnRow->addWidget(m_prevBtn, 1);
    btnRow->addWidget(m_nextBtn, 1);
    searchLayout->addLayout(btnRow);

    rootLayout->addWidget(m_searchPanel, 0);

    // YoYo Games logo footer (exact 39px bottom bar matching GMS TMainForm LogoImage)
    m_logoPanel = new QWidget(this);
    m_logoPanel->setObjectName(QStringLiteral("LogoPanel"));
    m_logoPanel->setFixedHeight(41);
    auto* logoLayout = new QHBoxLayout(m_logoPanel);
    logoLayout->setContentsMargins(0, 1, 0, 1);
    m_logoLabel = new QLabel(m_logoPanel);
    m_logoLabel->setAlignment(Qt::AlignCenter);
    logoLayout->addWidget(m_logoLabel);
    rootLayout->addWidget(m_logoPanel, 0);

    connect(m_tree, &QTreeWidget::itemExpanded, this, &ResourceTreeWidget::onItemExpanded);
    connect(m_tree, &QTreeWidget::itemCollapsed, this, &ResourceTreeWidget::onItemCollapsed);
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, &ResourceTreeWidget::onItemActivated);
    connect(m_tree, &QTreeWidget::itemChanged, this, &ResourceTreeWidget::onItemChanged);
    connect(m_tree, &QTreeWidget::customContextMenuRequested, this, &ResourceTreeWidget::onCustomContextMenu);

    connect(m_searchEdit, &QLineEdit::textChanged, this, &ResourceTreeWidget::onSearchTextChanged);
    connect(m_searchEdit, &QLineEdit::returnPressed, this, &ResourceTreeWidget::onSearchNext);
    connect(m_wholeWordCheck, &QCheckBox::toggled, this, &ResourceTreeWidget::onSearchTextChanged);
    connect(m_filterTreeCheck, &QCheckBox::toggled, this, &ResourceTreeWidget::onSearchTextChanged);
    connect(m_prevBtn, &QPushButton::clicked, this, &ResourceTreeWidget::onSearchPrevious);
    connect(m_nextBtn, &QPushButton::clicked, this, &ResourceTreeWidget::onSearchNext);

    rebuildRootCategories();
    refreshSkinIcons();
}

void ResourceTreeWidget::applyDialectProfile(const DialectFeatureProfile& profile) {
    m_profile = profile;
    bindProject(m_project, true);
}

void ResourceTreeWidget::bindProject(const Project* project, bool preserveExpandedState) {
    QSet<QString> expandedPaths;
    int savedScroll = 0;
    if (preserveExpandedState && m_tree) {
        if (auto* sb = m_tree->verticalScrollBar()) {
            savedScroll = sb->value();
        }
        std::function<void(QTreeWidgetItem*, const QString&)> captureExpanded =
            [&](QTreeWidgetItem* item, const QString& prefix) {
                if (!item) return;
                const int kind = item->data(0, kRoleNodeKind).toInt();
                if (kind != NodeCategoryRoot && kind != NodeGroup &&
                    kind != NodeResource && kind != NodeExtensionFile) {
                    return;
                }
                const QString path = (kind == NodeCategoryRoot)
                                         ? QString::number(item->data(0, kRoleCategory).toInt())
                                         : (prefix + QLatin1Char('/') + item->text(0));
                if (item->isExpanded()) {
                    expandedPaths.insert(path);
                }
                for (int i = 0; i < item->childCount(); ++i) {
                    captureExpanded(item->child(i), path);
                }
            };
        for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
            captureExpanded(m_tree->topLevelItem(i), QString());
        }
    }

    m_project = project;
    clearThumbnailCache();
    m_suppressItemChanged = true;
    m_tree->setUpdatesEnabled(false);
    rebuildRootCategories();

    if (m_project) {
        const QList<ResourceCategory> folderCats = {
            ResourceCategory::Sprites,
            ResourceCategory::Sounds,
            ResourceCategory::Backgrounds,
            ResourceCategory::Paths,
            ResourceCategory::Scripts,
            ResourceCategory::Shaders,
            ResourceCategory::Fonts,
            ResourceCategory::Timelines,
            ResourceCategory::Objects,
            ResourceCategory::Rooms,
            ResourceCategory::Triggers,
            ResourceCategory::IncludedFiles,
            ResourceCategory::Extensions,
            ResourceCategory::Macros,
        };
        for (ResourceCategory cat : folderCats) {
            QTreeWidgetItem* root = categoryRoot(cat);
            if (!root || root->data(0, kRoleNodeKind).toInt() != NodeCategoryRoot) {
                continue;
            }
            if (cat == ResourceCategory::Macros) {
                // Exact GMS 1.4 Macros tree: "All configurations" + active configuration name ("Default", etc.)
                auto addMacroScope = [&](const QString& label, const QString& scopeKey) {
                    auto* item = new QTreeWidgetItem(root);
                    item->setText(0, label);
                    item->setData(0, kRoleNodeKind, NodeResource);
                    item->setData(0, kRoleCategory, static_cast<int>(ResourceCategory::Macros));
                    item->setData(0, kRoleIconId, 29);
                    item->setData(0, kRoleStoredName, scopeKey);
                    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
                };
                addMacroScope(tr("All configurations"), QStringLiteral("__ALL__"));
                const QString activeCfg = m_project->activeConfigName.isEmpty()
                                              ? QStringLiteral("Default")
                                              : m_project->activeConfigName;
                addMacroScope(activeCfg, activeCfg);
                continue;
            }
            if (const auto* tree = m_project->findCategoryTree(cat)) {
                populateCategoryBranch(cat, root, tree->children);
            }
        }
    }

    if (preserveExpandedState && m_tree) {
        std::function<void(QTreeWidgetItem*, const QString&)> restoreExpanded =
            [&](QTreeWidgetItem* item, const QString& prefix) {
                if (!item) return;
                const int kind = item->data(0, kRoleNodeKind).toInt();
                if (kind != NodeCategoryRoot && kind != NodeGroup &&
                    kind != NodeResource && kind != NodeExtensionFile) {
                    return;
                }
                const QString path = (kind == NodeCategoryRoot)
                                         ? QString::number(item->data(0, kRoleCategory).toInt())
                                         : (prefix + QLatin1Char('/') + item->text(0));
                item->setExpanded(expandedPaths.contains(path));
                for (int i = 0; i < item->childCount(); ++i) {
                    restoreExpanded(item->child(i), path);
                }
            };
        for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
            restoreExpanded(m_tree->topLevelItem(i), QString());
        }
    }

    m_suppressItemChanged = false;
    refreshSkinIcons();
    m_tree->setUpdatesEnabled(true);
    if (preserveExpandedState && m_tree) {
        if (auto* sb = m_tree->verticalScrollBar()) {
            sb->setValue(savedScroll);
        }
    }
    if (!m_searchEdit->text().trimmed().isEmpty()) {
        onSearchTextChanged();
    }
}

void ResourceTreeWidget::clearThumbnailCache() {
    m_spriteThumbCache.clear();
    m_bgThumbCache.clear();
}

void ResourceTreeWidget::setBigIcons(bool big) {
    if (m_bigIcons == big) {
        return;
    }
    m_bigIcons = big;
    clearThumbnailCache();
    m_tree->setIconSize(big ? QSize(24, 24) : QSize(16, 16));
    refreshSkinIcons();
}

void ResourceTreeWidget::setDisableThumbnails(bool disable) {
    if (m_disableThumbnails == disable) {
        return;
    }
    m_disableThumbnails = disable;
    clearThumbnailCache();
    refreshSkinIcons();
}

void ResourceTreeWidget::setSearchPanelVisible(bool visible) {
    m_searchPanel->setVisible(visible);
}

void ResourceTreeWidget::setLogoVisible(bool visible) {
    m_logoPanel->setVisible(visible);
}

int ResourceTreeWidget::defaultIconIdForCategory(ResourceCategory cat) const {
    // Exact verified TImagesForm_ResourceImages indices
    switch (cat) {
    case ResourceCategory::Sprites:        return 6;
    case ResourceCategory::Sounds:         return 14;
    case ResourceCategory::Backgrounds:    return 16;
    case ResourceCategory::Paths:          return 18;
    case ResourceCategory::Scripts:        return 11;
    case ResourceCategory::Shaders:        return 11;
    case ResourceCategory::Fonts:          return 9;
    case ResourceCategory::Timelines:      return 19;
    case ResourceCategory::Objects:        return 5;
    case ResourceCategory::Rooms:          return 8;
    case ResourceCategory::Triggers:       return 21;
    case ResourceCategory::IncludedFiles:  return 21;
    case ResourceCategory::Extensions:     return 20;
    case ResourceCategory::Macros:         return 29;
    case ResourceCategory::GameInfo:       return 12;
    case ResourceCategory::GlobalSettings: return 13;
    }
    return 4;
}

QIcon ResourceTreeWidget::makeThumbnailIcon(const QImage& src) const {
    if (src.isNull() || src.width() <= 0 || src.height() <= 0) {
        return {};
    }
    const int dim = m_bigIcons ? 24 : 16;
    QImage canvas(dim, dim, QImage::Format_ARGB32);
    canvas.fill(Qt::transparent);

    const QImage scaled = src.scaled(dim, dim, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPainter p(&canvas);
    const int dx = (dim - scaled.width()) / 2;
    const int dy = (dim - scaled.height()) / 2;
    p.drawImage(dx, dy, scaled);
    p.end();
    return QIcon(QPixmap::fromImage(canvas));
}

QIcon ResourceTreeWidget::iconForResource(ResourceCategory cat, const QString& name) const {
    auto& skin = SkinManager::instance();
    if (m_project && !m_disableThumbnails) {
        auto makeTransparentIcon = [this]() {
            const int dim = m_bigIcons ? 24 : 16;
            QPixmap blank(dim, dim);
            blank.fill(Qt::transparent);
            return QIcon(blank);
        };
        if (cat == ResourceCategory::Sprites) {
            const auto it = m_spriteThumbCache.constFind(name);
            if (it != m_spriteThumbCache.constEnd()) {
                return it.value();
            }
            QIcon icon;
            if (const auto* s = m_project->sprites.findByName(name); s && !s->frames.isEmpty()) {
                icon = makeThumbnailIcon(s->frames.first());
            }
            if (icon.isNull()) {
                icon = makeTransparentIcon();
            }
            m_spriteThumbCache.insert(name, icon);
            return icon;
        }
        if (cat == ResourceCategory::Backgrounds) {
            const auto it = m_bgThumbCache.constFind(name);
            if (it != m_bgThumbCache.constEnd()) {
                return it.value();
            }
            QIcon icon;
            if (const auto* b = m_project->backgrounds.findByName(name); b && !b->image.isNull()) {
                icon = makeThumbnailIcon(b->image);
            }
            if (icon.isNull()) {
                icon = makeTransparentIcon();
            }
            m_bgThumbCache.insert(name, icon);
            return icon;
        }
        if (cat == ResourceCategory::Objects) {
            if (const auto* o = m_project->objects.findByName(name); o && !o->spriteName.isEmpty()) {
                // Directly share the cached Sprite thumbnail (zero redundant QImage::scaled!)
                return iconForResource(ResourceCategory::Sprites, o->spriteName);
            }
            return makeTransparentIcon();
        }
    }

    if (m_project && cat == ResourceCategory::Sounds) {
        if (const auto* snd = m_project->sounds.findByName(name)) {
            if (snd->kind == 1) return skin.resourceTreeIcon(15, m_bigIcons); // Background music note
            if (snd->kind == 2) return skin.resourceTreeIcon(10, m_bigIcons); // 3D sound
            if (snd->kind == 3) return skin.resourceTreeIcon(17, m_bigIcons); // Multimedia player
            return skin.resourceTreeIcon(14, m_bigIcons);                     // Normal sound
        }
    }

    return skin.resourceTreeIcon(defaultIconIdForCategory(cat), m_bigIcons);
}

void ResourceTreeWidget::populateCategoryBranch(ResourceCategory cat,
                                                QTreeWidgetItem* parentItem,
                                                const QVector<ResourceTreeNode>& nodes) {
    for (const ResourceTreeNode& n : nodes) {
        if (n.isGroup) {
            auto* grp = new QTreeWidgetItem(parentItem);
            grp->setText(0, n.name);
            grp->setData(0, kRoleNodeKind, NodeGroup);
            grp->setData(0, kRoleCategory, static_cast<int>(cat));
            grp->setData(0, kRoleIconId, 1);
            grp->setData(0, kRoleStoredName, n.name);
            grp->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable |
                          Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled);
            populateCategoryBranch(cat, grp, n.children);
            grp->setExpanded(n.expanded);
        } else {
            auto* leaf = new QTreeWidgetItem(parentItem);
            leaf->setText(0, n.name);
            leaf->setData(0, kRoleNodeKind, NodeResource);
            leaf->setData(0, kRoleCategory, static_cast<int>(cat));
            leaf->setData(0, kRoleIconId, defaultIconIdForCategory(cat));
            leaf->setData(0, kRoleStoredName, n.name);
            leaf->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable |
                           Qt::ItemIsDragEnabled);

            // Populate expandable GMS Extension children: files -> functions & macros/constants
            if (cat == ResourceCategory::Extensions) {
                populateExtensionChildren(leaf, n.name);
            }
        }
    }
}

void ResourceTreeWidget::populateExtensionChildren(QTreeWidgetItem* extItem, const QString& extName) {
    if (!extItem || !m_project) {
        return;
    }
    while (extItem->childCount() > 0) {
        delete extItem->takeChild(0);
    }
    for (const ExtensionResource& ext : m_project->gmsExtensions) {
        if (ext.name != extName) continue;
        for (int fi = 0; fi < ext.files.size(); ++fi) {
            const ExtensionFile& ef = ext.files[fi];
            auto* fileItem = new QTreeWidgetItem(extItem);
            fileItem->setText(0, ef.filename);
            fileItem->setData(0, kRoleNodeKind, NodeExtensionFile);
            fileItem->setData(0, kRoleCategory, static_cast<int>(ResourceCategory::Extensions));
            fileItem->setData(0, kRoleIconId, extensionFileIconId(ef));
            fileItem->setData(0, kRoleExtName, ext.name);
            fileItem->setData(0, kRoleExtFileIndex, fi);
            fileItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);

            for (int fn = 0; fn < ef.functions.size(); ++fn) {
                auto* fnItem = new QTreeWidgetItem(fileItem);
                fnItem->setText(0, ef.functions[fn].name);
                fnItem->setData(0, kRoleNodeKind, NodeExtensionFunction);
                fnItem->setData(0, kRoleCategory, static_cast<int>(ResourceCategory::Extensions));
                fnItem->setData(0, kRoleIconId, 28);
                fnItem->setData(0, kRoleExtName, ext.name);
                fnItem->setData(0, kRoleExtFileIndex, fi);
                fnItem->setData(0, kRoleExtMemberIndex, fn);
                fnItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            }
            for (int ci = 0; ci < ef.constants.size(); ++ci) {
                auto* cItem = new QTreeWidgetItem(fileItem);
                cItem->setText(0, ef.constants[ci].name);
                cItem->setData(0, kRoleNodeKind, NodeExtensionConstant);
                cItem->setData(0, kRoleCategory, static_cast<int>(ResourceCategory::Extensions));
                cItem->setData(0, kRoleIconId, 29);
                cItem->setData(0, kRoleExtName, ext.name);
                cItem->setData(0, kRoleExtFileIndex, fi);
                cItem->setData(0, kRoleExtMemberIndex, ci);
                cItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            }
        }
        break;
    }
}

void ResourceTreeWidget::rebuildRootCategories() {
    m_tree->clear();
    m_roots.clear();

    auto addFolderRoot = [&](ResourceCategory cat, const QString& label) {
        auto* item = new QTreeWidgetItem(m_tree);
        item->setText(0, label);
        item->setData(0, kRoleNodeKind, NodeCategoryRoot);
        item->setData(0, kRoleCategory, static_cast<int>(cat));
        item->setData(0, kRoleIconId, 1); // Folder closed
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDropEnabled);
        item->setFont(0, SkinManager::uiFont(true));
        m_roots.insert(static_cast<int>(cat), item);
    };

    auto addSpecialLeaf = [&](ResourceCategory cat, const QString& label, int iconId) {
        auto* item = new QTreeWidgetItem(m_tree);
        item->setText(0, label);
        item->setData(0, kRoleNodeKind, NodeSpecialLeaf);
        item->setData(0, kRoleCategory, static_cast<int>(cat));
        item->setData(0, kRoleIconId, iconId);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        m_roots.insert(static_cast<int>(cat), item);
    };

    // Exact GMS 1.4 / GM 8.x root tree order
    addFolderRoot(ResourceCategory::Sprites, tr("Sprites"));
    addFolderRoot(ResourceCategory::Sounds, tr("Sounds"));
    addFolderRoot(ResourceCategory::Backgrounds, tr("Backgrounds"));
    addFolderRoot(ResourceCategory::Paths, tr("Paths"));
    addFolderRoot(ResourceCategory::Scripts, tr("Scripts"));
    if (m_profile.hasShaders) {
        addFolderRoot(ResourceCategory::Shaders, tr("Shaders"));
    }
    addFolderRoot(ResourceCategory::Fonts, tr("Fonts"));
    addFolderRoot(ResourceCategory::Timelines, tr("Time Lines"));
    addFolderRoot(ResourceCategory::Objects, tr("Objects"));
    addFolderRoot(ResourceCategory::Rooms, tr("Rooms"));

    if (m_profile.hasTriggers) {
        addFolderRoot(ResourceCategory::Triggers, tr("Triggers"));
    }
    if (m_profile.hasIncludedFilesTree) {
        addFolderRoot(ResourceCategory::IncludedFiles, tr("Included Files"));
    }
    if (m_profile.hasEmbeddedExtensions) {
        addFolderRoot(ResourceCategory::Extensions, tr("Extensions"));
    }
    if (m_profile.hasMacros) {
        addFolderRoot(ResourceCategory::Macros, tr("Macros"));
    }

    addSpecialLeaf(ResourceCategory::GameInfo, tr("Game Information"), 12);
    addSpecialLeaf(ResourceCategory::GlobalSettings, tr("Global Game Settings"), 13);

    if (!m_profile.hasEmbeddedExtensions) {
        addSpecialLeaf(ResourceCategory::Extensions, tr("Extension Packages"), 20);
    }
}

void ResourceTreeWidget::ensureChildrenIconsLoaded(QTreeWidgetItem* parentItem) {
    if (!parentItem) {
        return;
    }
    auto& skin = SkinManager::instance();
    const bool prevSuppress = m_suppressItemChanged;
    m_suppressItemChanged = true;

    for (int i = 0; i < parentItem->childCount(); ++i) {
        QTreeWidgetItem* ch = parentItem->child(i);
        if (!ch->data(0, kRoleIconLoaded).toBool()) {
            const int kind = ch->data(0, kRoleNodeKind).toInt();
            const auto cat = static_cast<ResourceCategory>(ch->data(0, kRoleCategory).toInt());
            if (kind == NodeCategoryRoot || kind == NodeGroup) {
                const int folderId = ch->isExpanded() ? 2 : 1;
                ch->setIcon(0, skin.resourceTreeIcon(folderId, m_bigIcons));
            } else if (kind == NodeResource) {
                ch->setIcon(0, iconForResource(cat, ch->text(0)));
            } else {
                const int iconId = ch->data(0, kRoleIconId).toInt();
                if (iconId > 0) {
                    ch->setIcon(0, skin.resourceTreeIcon(iconId, m_bigIcons));
                }
            }
            ch->setData(0, kRoleIconLoaded, true);
        }
        if (ch->isExpanded()) {
            ensureChildrenIconsLoaded(ch);
        }
    }

    m_suppressItemChanged = prevSuppress;
}

void ResourceTreeWidget::refreshSkinIcons() {
    auto& skin = SkinManager::instance();
    m_suppressItemChanged = true;

    // Reset lazy icon flags across collapsed subtrees so skin / icon-size changes apply cleanly on expand
    std::function<void(QTreeWidgetItem*)> markUnloaded = [&](QTreeWidgetItem* item) {
        if (!item) return;
        item->setData(0, kRoleIconLoaded, false);
        for (int i = 0; i < item->childCount(); ++i) {
            markUnloaded(item->child(i));
        }
    };
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        markUnloaded(m_tree->topLevelItem(i));
    }

    // Eagerly populate icons ONLY for top-level items and currently expanded subtrees
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem* top = m_tree->topLevelItem(i);
        const int kind = top->data(0, kRoleNodeKind).toInt();
        if (kind == NodeCategoryRoot || kind == NodeGroup) {
            const int folderId = top->isExpanded() ? 2 : 1;
            top->setIcon(0, skin.resourceTreeIcon(folderId, m_bigIcons));
        } else {
            const int iconId = top->data(0, kRoleIconId).toInt();
            if (iconId > 0) {
                top->setIcon(0, skin.resourceTreeIcon(iconId, m_bigIcons));
            }
        }
        top->setData(0, kRoleIconLoaded, true);
        if (top->isExpanded()) {
            ensureChildrenIconsLoaded(top);
        }
    }

    m_suppressItemChanged = false;

    const QPixmap logo = skin.yoyoLogo();
    if (!logo.isNull()) {
        m_logoLabel->setPixmap(logo.scaledToHeight(38, Qt::SmoothTransformation));
    }
}

QTreeWidgetItem* ResourceTreeWidget::categoryRoot(ResourceCategory cat) const {
    return m_roots.value(static_cast<int>(cat), nullptr);
}

bool ResourceTreeWidget::hasSelection() const {
    return m_tree->currentItem() != nullptr;
}

ResourceCategory ResourceTreeWidget::selectedCategory() const {
    QTreeWidgetItem* item = m_tree->currentItem();
    if (!item) {
        return ResourceCategory::Sprites;
    }
    return static_cast<ResourceCategory>(item->data(0, kRoleCategory).toInt());
}

QString ResourceTreeWidget::selectedResourceName() const {
    QTreeWidgetItem* item = m_tree->currentItem();
    if (!item || item->data(0, kRoleNodeKind).toInt() != NodeResource) {
        return {};
    }
    return item->text(0);
}

bool ResourceTreeWidget::isSelectedResource() const {
    QTreeWidgetItem* item = m_tree->currentItem();
    return item && item->data(0, kRoleNodeKind).toInt() == NodeResource;
}

bool ResourceTreeWidget::isSelectedGroup() const {
    QTreeWidgetItem* item = m_tree->currentItem();
    return item && item->data(0, kRoleNodeKind).toInt() == NodeGroup;
}

bool ResourceTreeWidget::isSelectedSpecialLeaf() const {
    QTreeWidgetItem* item = m_tree->currentItem();
    return item && item->data(0, kRoleNodeKind).toInt() == NodeSpecialLeaf;
}

QTreeWidgetItem* ResourceTreeWidget::selectedItem() const {
    return m_tree->currentItem();
}

QTreeWidgetItem* ResourceTreeWidget::targetGroupForSelection(ResourceCategory fallbackCategory) const {
    QTreeWidgetItem* cur = m_tree->currentItem();
    if (cur && static_cast<ResourceCategory>(cur->data(0, kRoleCategory).toInt()) == fallbackCategory) {
        const int kind = cur->data(0, kRoleNodeKind).toInt();
        if (kind == NodeCategoryRoot || kind == NodeGroup) {
            return cur;
        }
        if (kind == NodeResource && cur->parent()) {
            return cur->parent();
        }
    }
    return categoryRoot(fallbackCategory);
}

QTreeWidgetItem* ResourceTreeWidget::findResourceItem(ResourceCategory cat, const QString& name) const {
    QTreeWidgetItem* root = categoryRoot(cat);
    if (!root || name.isEmpty()) {
        return nullptr;
    }
    std::function<QTreeWidgetItem*(QTreeWidgetItem*)> findRec = [&](QTreeWidgetItem* node) -> QTreeWidgetItem* {
        if (node->data(0, kRoleNodeKind).toInt() == NodeResource && node->text(0) == name) {
            return node;
        }
        for (int i = 0; i < node->childCount(); ++i) {
            if (auto* found = findRec(node->child(i))) {
                return found;
            }
        }
        return nullptr;
    };
    return findRec(root);
}

QTreeWidgetItem* ResourceTreeWidget::addResourceItem(ResourceCategory cat, const QString& name, QTreeWidgetItem* parentGroup) {
    QTreeWidgetItem* target = parentGroup;
    if (!target || static_cast<ResourceCategory>(target->data(0, kRoleCategory).toInt()) != cat) {
        target = categoryRoot(cat);
    }
    if (!target) {
        return nullptr;
    }
    m_suppressItemChanged = true;
    auto* leaf = new QTreeWidgetItem(target);
    leaf->setText(0, name);
    leaf->setData(0, kRoleNodeKind, NodeResource);
    leaf->setData(0, kRoleCategory, static_cast<int>(cat));
    leaf->setData(0, kRoleIconId, defaultIconIdForCategory(cat));
    leaf->setData(0, kRoleStoredName, name);
    leaf->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable | Qt::ItemIsDragEnabled);
    leaf->setIcon(0, iconForResource(cat, name));
    leaf->setData(0, kRoleIconLoaded, true);
    target->setExpanded(true);
    m_suppressItemChanged = false;
    m_tree->setCurrentItem(leaf);
    m_tree->scrollToItem(leaf);
    return leaf;
}

QTreeWidgetItem* ResourceTreeWidget::addGroupItem(QTreeWidgetItem* parentGroup, const QString& groupName) {
    if (!parentGroup) {
        return nullptr;
    }
    const auto cat = static_cast<ResourceCategory>(parentGroup->data(0, kRoleCategory).toInt());
    m_suppressItemChanged = true;
    auto* grp = new QTreeWidgetItem(parentGroup);
    grp->setText(0, groupName);
    grp->setData(0, kRoleNodeKind, NodeGroup);
    grp->setData(0, kRoleCategory, static_cast<int>(cat));
    grp->setData(0, kRoleIconId, 1);
    grp->setData(0, kRoleStoredName, groupName);
    grp->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable |
                  Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled);
    grp->setIcon(0, SkinManager::instance().resourceTreeIcon(1, m_bigIcons));
    grp->setData(0, kRoleIconLoaded, true);
    parentGroup->setExpanded(true);
    m_suppressItemChanged = false;
    m_tree->setCurrentItem(grp);
    return grp;
}

void ResourceTreeWidget::updateResourceItem(ResourceCategory cat, const QString& oldName, const QString& newName) {
    if (cat == ResourceCategory::Sprites) {
        m_spriteThumbCache.remove(oldName);
        m_spriteThumbCache.remove(newName);
    } else if (cat == ResourceCategory::Backgrounds) {
        m_bgThumbCache.remove(oldName);
        m_bgThumbCache.remove(newName);
    }

    QTreeWidgetItem* item = findResourceItem(cat, oldName);
    if (!item && oldName != newName) {
        item = findResourceItem(cat, newName);
    }
    if (item) {
        m_suppressItemChanged = true;
        if (oldName != newName) {
            item->setText(0, newName);
            item->setData(0, kRoleStoredName, newName);
        }
        if (item->data(0, kRoleIconLoaded).toBool() || !item->parent() || item->parent()->isExpanded()) {
            item->setIcon(0, iconForResource(cat, newName));
            item->setData(0, kRoleIconLoaded, true);
        }
        if (cat == ResourceCategory::Extensions) {
            const bool wasExpanded = item->isExpanded();
            populateExtensionChildren(item, newName);
            if (wasExpanded) {
                item->setExpanded(true);
                ensureChildrenIconsLoaded(item);
            }
        }
        m_suppressItemChanged = false;
    }

    // If a Sprite changed or was renamed, update any already-visible Object items referencing it
    if (cat == ResourceCategory::Sprites) {
        QTreeWidgetItem* objRoot = categoryRoot(ResourceCategory::Objects);
        if (objRoot && m_project) {
            m_suppressItemChanged = true;
            std::function<void(QTreeWidgetItem*)> refreshObjs = [&](QTreeWidgetItem* node) {
                if (!node) return;
                if (node->data(0, kRoleNodeKind).toInt() == NodeResource &&
                    node->data(0, kRoleIconLoaded).toBool()) {
                    const QString objName = node->text(0);
                    if (const auto* o = m_project->objects.findByName(objName)) {
                        if (o->spriteName == newName || o->spriteName == oldName) {
                            node->setIcon(0, iconForResource(ResourceCategory::Objects, objName));
                        }
                    }
                }
                for (int i = 0; i < node->childCount(); ++i) {
                    refreshObjs(node->child(i));
                }
            };
            refreshObjs(objRoot);
            m_suppressItemChanged = false;
        }
    }
}

void ResourceTreeWidget::rebuildCategory(ResourceCategory cat) {
    QTreeWidgetItem* root = categoryRoot(cat);
    if (!root || root->data(0, kRoleNodeKind).toInt() != NodeCategoryRoot || !m_project) {
        return;
    }
    if (cat == ResourceCategory::Sprites) m_spriteThumbCache.clear();
    if (cat == ResourceCategory::Backgrounds) m_bgThumbCache.clear();

    QSet<QString> expandedPaths;
    std::function<void(QTreeWidgetItem*, const QString&)> collectExp =
        [&](QTreeWidgetItem* item, const QString& prefix) {
            if (!item) return;
            const QString path = prefix.isEmpty() ? item->text(0) : (prefix + QLatin1Char('/') + item->text(0));
            if (item->isExpanded()) expandedPaths.insert(path);
            for (int i = 0; i < item->childCount(); ++i) collectExp(item->child(i), path);
        };
    collectExp(root, QString());

    m_suppressItemChanged = true;
    m_tree->setUpdatesEnabled(false);
    while (root->childCount() > 0) {
        delete root->takeChild(0);
    }

    if (cat == ResourceCategory::Macros) {
        auto addMacroScope = [&](const QString& label, const QString& scopeKey) {
            auto* item = new QTreeWidgetItem(root);
            item->setText(0, label);
            item->setData(0, kRoleNodeKind, NodeResource);
            item->setData(0, kRoleCategory, static_cast<int>(ResourceCategory::Macros));
            item->setData(0, kRoleIconId, 29);
            item->setData(0, kRoleStoredName, scopeKey);
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        };
        addMacroScope(tr("All configurations"), QStringLiteral("__ALL__"));
        const QString activeCfg = m_project->activeConfigName.isEmpty()
                                      ? QStringLiteral("Default")
                                      : m_project->activeConfigName;
        addMacroScope(activeCfg, activeCfg);
    } else if (const auto* tree = m_project->findCategoryTree(cat)) {
        populateCategoryBranch(cat, root, tree->children);
    }

    std::function<void(QTreeWidgetItem*, const QString&)> restoreExp =
        [&](QTreeWidgetItem* item, const QString& prefix) {
            if (!item) return;
            const QString path = prefix.isEmpty() ? item->text(0) : (prefix + QLatin1Char('/') + item->text(0));
            item->setExpanded(expandedPaths.contains(path));
            for (int i = 0; i < item->childCount(); ++i) restoreExp(item->child(i), path);
        };
    restoreExp(root, QString());
    if (root->isExpanded()) {
        ensureChildrenIconsLoaded(root);
    }

    m_suppressItemChanged = false;
    m_tree->setUpdatesEnabled(true);
}

void ResourceTreeWidget::refreshLoadedObjectIcons() {
    m_spriteThumbCache.clear();
    QTreeWidgetItem* objRoot = categoryRoot(ResourceCategory::Objects);
    if (!objRoot || !m_project) {
        return;
    }
    m_suppressItemChanged = true;
    std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* node) {
        if (!node) return;
        if (node->data(0, kRoleNodeKind).toInt() == NodeResource &&
            node->data(0, kRoleIconLoaded).toBool()) {
            node->setIcon(0, iconForResource(ResourceCategory::Objects, node->text(0)));
        }
        for (int i = 0; i < node->childCount(); ++i) walk(node->child(i));
    };
    walk(objRoot);
    m_suppressItemChanged = false;
}

void ResourceTreeWidget::revertItemText(QTreeWidgetItem* item, const QString& originalName) {
    if (!item) return;
    m_suppressItemChanged = true;
    item->setText(0, originalName);
    item->setData(0, kRoleStoredName, originalName);
    m_suppressItemChanged = false;
}

void ResourceTreeWidget::sortGroupChildren(QTreeWidgetItem* groupItem) {
    if (!groupItem) {
        return;
    }
    const int kind = groupItem->data(0, kRoleNodeKind).toInt();
    if (kind != NodeCategoryRoot && kind != NodeGroup) {
        return;
    }
    QList<QTreeWidgetItem*> taken;
    while (groupItem->childCount() > 0) {
        taken.append(groupItem->takeChild(0));
    }
    std::sort(taken.begin(), taken.end(), [](QTreeWidgetItem* a, QTreeWidgetItem* b) {
        const bool aGrp = (a->data(0, kRoleNodeKind).toInt() == NodeGroup);
        const bool bGrp = (b->data(0, kRoleNodeKind).toInt() == NodeGroup);
        if (aGrp != bGrp) {
            return aGrp; // Folders first, matching GM/GMS
        }
        return a->text(0).compare(b->text(0), Qt::CaseInsensitive) < 0;
    });
    for (QTreeWidgetItem* ch : taken) {
        groupItem->addChild(ch);
    }
    emit treeStructureChanged(static_cast<ResourceCategory>(groupItem->data(0, kRoleCategory).toInt()));
}

void ResourceTreeWidget::beginInlineRename(QTreeWidgetItem* item) {
    if (!item) {
        return;
    }
    const int kind = item->data(0, kRoleNodeKind).toInt();
    if (kind != NodeResource && kind != NodeGroup) {
        return;
    }
    m_tree->setCurrentItem(item);
    m_tree->editItem(item, 0);
}

void ResourceTreeWidget::selectResource(ResourceCategory cat, const QString& name) {
    if (QTreeWidgetItem* item = findResourceItem(cat, name)) {
        for (QTreeWidgetItem* p = item->parent(); p; p = p->parent()) {
            p->setExpanded(true);
        }
        m_tree->setCurrentItem(item);
        m_tree->scrollToItem(item);
    }
}

ResourceTreeNode ResourceTreeWidget::exportCategoryTree(ResourceCategory cat) const {
    ResourceTreeNode out;
    out.isGroup = true;
    QTreeWidgetItem* root = categoryRoot(cat);
    if (!root) {
        return out;
    }
    out.name = root->text(0);
    out.expanded = root->isExpanded();

    std::function<void(QTreeWidgetItem*, ResourceTreeNode&)> exportRec = [&](QTreeWidgetItem* item, ResourceTreeNode& dst) {
        for (int i = 0; i < item->childCount(); ++i) {
            QTreeWidgetItem* ch = item->child(i);
            const int kind = ch->data(0, kRoleNodeKind).toInt();
            if (kind != NodeGroup && kind != NodeResource) {
                continue;
            }
            ResourceTreeNode node;
            node.name = ch->text(0);
            node.isGroup = (kind == NodeGroup);
            node.expanded = ch->isExpanded();
            if (node.isGroup) {
                exportRec(ch, node);
            }
            dst.children.append(std::move(node));
        }
    };
    exportRec(root, out);
    return out;
}

void ResourceTreeWidget::expandAllNodes() {
    m_tree->expandAll();
    refreshSkinIcons();
}

void ResourceTreeWidget::collapseAllNodes() {
    m_tree->collapseAll();
    refreshSkinIcons();
}

void ResourceTreeWidget::focusSearchBox() {
    if (!m_searchPanel->isVisible()) {
        m_searchPanel->setVisible(true);
    }
    m_searchEdit->setFocus();
    m_searchEdit->selectAll();
}

void ResourceTreeWidget::onItemExpanded(QTreeWidgetItem* item) {
    const int kind = item->data(0, kRoleNodeKind).toInt();
    if (kind == NodeCategoryRoot || kind == NodeGroup) {
        m_suppressItemChanged = true;
        item->setIcon(0, SkinManager::instance().resourceTreeIcon(2, m_bigIcons));
        item->setData(0, kRoleIconLoaded, true);
        m_suppressItemChanged = false;
    }
    ensureChildrenIconsLoaded(item);
}

void ResourceTreeWidget::onItemCollapsed(QTreeWidgetItem* item) {
    const int kind = item->data(0, kRoleNodeKind).toInt();
    if (kind == NodeCategoryRoot || kind == NodeGroup) {
        m_suppressItemChanged = true;
        item->setIcon(0, SkinManager::instance().resourceTreeIcon(1, m_bigIcons));
        m_suppressItemChanged = false;
    }
}

void ResourceTreeWidget::onItemActivated(QTreeWidgetItem* item, int /*column*/) {
    if (!item) {
        return;
    }
    const int kind = item->data(0, kRoleNodeKind).toInt();
    const auto cat = static_cast<ResourceCategory>(item->data(0, kRoleCategory).toInt());
    if (kind == NodeSpecialLeaf) {
        emit openSpecialNodeRequested(cat);
    } else if (kind == NodeResource) {
        const QString key = (cat == ResourceCategory::Macros)
                                ? item->data(0, kRoleStoredName).toString()
                                : item->text(0);
        emit openResourceRequested(cat, key);
    } else if (kind == NodeExtensionFile) {
        emit openExtensionFileRequested(item->data(0, kRoleExtName).toString(),
                                        item->data(0, kRoleExtFileIndex).toInt());
    } else if (kind == NodeExtensionFunction) {
        emit openExtensionFunctionRequested(item->data(0, kRoleExtName).toString(),
                                            item->data(0, kRoleExtFileIndex).toInt(),
                                            item->data(0, kRoleExtMemberIndex).toInt());
    } else if (kind == NodeExtensionConstant) {
        emit openExtensionConstantRequested(item->data(0, kRoleExtName).toString(),
                                            item->data(0, kRoleExtFileIndex).toInt(),
                                            item->data(0, kRoleExtMemberIndex).toInt());
    }
}

void ResourceTreeWidget::onItemChanged(QTreeWidgetItem* item, int column) {
    if (m_suppressItemChanged || !item || column != 0) {
        return;
    }
    const int kind = item->data(0, kRoleNodeKind).toInt();
    const auto cat = static_cast<ResourceCategory>(item->data(0, kRoleCategory).toInt());
    const QString oldName = item->data(0, kRoleStoredName).toString();
    const QString newName = item->text(0).trimmed();
    if (newName == oldName) {
        return;
    }

    if (kind == NodeGroup) {
        m_suppressItemChanged = true;
        if (newName.isEmpty()) {
            item->setText(0, oldName);
        } else {
            item->setText(0, newName);
            item->setData(0, kRoleStoredName, newName);
            emit groupRenamed(cat);
        }
        m_suppressItemChanged = false;
    } else if (kind == NodeResource) {
        emit resourceRenameAttempted(cat, oldName, newName, item);
    }
}

void ResourceTreeWidget::onCustomContextMenu(const QPoint& pos) {
    QTreeWidgetItem* item = m_tree->itemAt(pos);
    if (!item) {
        return;
    }
    m_tree->setCurrentItem(item);

    const int kind = item->data(0, kRoleNodeKind).toInt();
    const auto cat = static_cast<ResourceCategory>(item->data(0, kRoleCategory).toInt());
    auto& skin = SkinManager::instance();
    const bool isGms = (m_profile.dialect == ProjectDialect::GMS14);
    const QString typeName = categorySingularLabel(cat);

    // Exact 1:1 GMS 1.4 / GM 8.1 TMainForm.json -> ResourceMenu
    QMenu menu(this);
    if (kind == NodeExtensionFile) {
        const QString extName = item->data(0, kRoleExtName).toString();
        const int fileIdx = item->data(0, kRoleExtFileIndex).toInt();
        connect(menu.addAction(skin.resourceTreeIcon(28), tr("Add &Function")), &QAction::triggered, this,
                [this, extName, fileIdx]() { emit addExtensionFunctionRequested(extName, fileIdx); });
        connect(menu.addAction(skin.resourceTreeIcon(29), tr("Add &Macro")), &QAction::triggered, this,
                [this, extName, fileIdx]() { emit addExtensionConstantRequested(extName, fileIdx); });
        menu.addSeparator();
        connect(menu.addAction(tr("Open Extension Directory")), &QAction::triggered, this,
                [this, extName]() { emit openExtensionDirRequested(extName); });
        menu.addSeparator();
        QAction* delAct = menu.addAction(skin.toolbarIcon(65), tr("&Delete"));
        delAct->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_Delete));
        connect(delAct, &QAction::triggered, this,
                [this, extName, fileIdx]() { emit deleteExtensionFileRequested(extName, fileIdx); });
        menu.addSeparator();
        QAction* propsAct = menu.addAction(skin.toolbarIcon(56), tr("&Properties..."));
        propsAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Return));
        connect(propsAct, &QAction::triggered, this,
                [this, extName, fileIdx]() { emit openExtensionFileRequested(extName, fileIdx); });
    } else if (kind == NodeExtensionFunction) {
        const QString extName = item->data(0, kRoleExtName).toString();
        const int fileIdx = item->data(0, kRoleExtFileIndex).toInt();
        const int fnIdx = item->data(0, kRoleExtMemberIndex).toInt();
        QAction* delAct = menu.addAction(skin.toolbarIcon(65), tr("&Delete"));
        delAct->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_Delete));
        connect(delAct, &QAction::triggered, this,
                [this, extName, fileIdx, fnIdx]() { emit deleteExtensionFunctionRequested(extName, fileIdx, fnIdx); });
        menu.addSeparator();
        QAction* propsAct = menu.addAction(skin.toolbarIcon(56), tr("&Properties..."));
        propsAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Return));
        connect(propsAct, &QAction::triggered, this,
                [this, extName, fileIdx, fnIdx]() { emit openExtensionFunctionRequested(extName, fileIdx, fnIdx); });
    } else if (kind == NodeExtensionConstant) {
        const QString extName = item->data(0, kRoleExtName).toString();
        const int fileIdx = item->data(0, kRoleExtFileIndex).toInt();
        const int cIdx = item->data(0, kRoleExtMemberIndex).toInt();
        QAction* delAct = menu.addAction(skin.toolbarIcon(65), tr("&Delete"));
        delAct->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_Delete));
        connect(delAct, &QAction::triggered, this,
                [this, extName, fileIdx, cIdx]() { emit deleteExtensionConstantRequested(extName, fileIdx, cIdx); });
        menu.addSeparator();
        QAction* propsAct = menu.addAction(skin.toolbarIcon(56), tr("&Properties..."));
        propsAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Return));
        connect(propsAct, &QAction::triggered, this,
                [this, extName, fileIdx, cIdx]() { emit openExtensionConstantRequested(extName, fileIdx, cIdx); });
    } else if (kind == NodeSpecialLeaf) {
        QAction* openAct = menu.addAction(skin.toolbarIcon(56), tr("&Properties..."));
        openAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Return));
        connect(openAct, &QAction::triggered, this, [this, cat]() {
            emit openSpecialNodeRequested(cat);
        });
    } else if (cat == ResourceCategory::Macros) {
        if (kind == NodeResource) {
            const QString scopeKey = item->data(0, kRoleStoredName).toString();
            QAction* editAct = menu.addAction(skin.toolbarIcon(56), tr("&Properties..."));
            editAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Return));
            connect(editAct, &QAction::triggered, this,
                    [this, scopeKey]() { emit openResourceRequested(ResourceCategory::Macros, scopeKey); });
        } else {
            connect(menu.addAction(skin.resourceTreeIcon(29), tr("Edit &All configurations...")), &QAction::triggered, this,
                    [this]() { emit openResourceRequested(ResourceCategory::Macros, QStringLiteral("__ALL__")); });
            const QString activeCfg = (m_project && !m_project->activeConfigName.isEmpty())
                                          ? m_project->activeConfigName
                                          : QStringLiteral("Default");
            connect(menu.addAction(skin.resourceTreeIcon(29), tr("Edit '%1'...").arg(activeCfg)), &QAction::triggered, this,
                    [this, activeCfg]() { emit openResourceRequested(ResourceCategory::Macros, activeCfg); });
        }
    } else {
        QTreeWidgetItem* groupTarget = (kind == NodeResource) ? item->parent() : item;

        // Extension-specific top actions (matching TMainForm.json ResourceMenu)
        if (kind == NodeResource && cat == ResourceCategory::Extensions) {
            const QString extName = item->text(0);
            connect(menu.addAction(skin.resourceTreeIcon(22), tr("Add &File...")), &QAction::triggered, this,
                    [this, extName]() { emit addExtensionFileRequested(extName); });
            QMenu* phMenu = menu.addMenu(tr("Add Placeholder"));
            connect(phMenu->addAction(skin.resourceTreeIcon(24), tr("Add Generic")), &QAction::triggered, this,
                    [this, extName]() { emit addExtensionPlaceholderRequested(extName, 4); });
            connect(phMenu->addAction(skin.resourceTreeIcon(23), tr("Add GML File")), &QAction::triggered, this,
                    [this, extName]() { emit addExtensionPlaceholderRequested(extName, 2); });
            connect(phMenu->addAction(skin.resourceTreeIcon(25), tr("Add JS File")), &QAction::triggered, this,
                    [this, extName]() { emit addExtensionPlaceholderRequested(extName, 5); });
            connect(menu.addAction(tr("Open Extension Directory")), &QAction::triggered, this,
                    [this, extName]() { emit openExtensionDirRequested(extName); });
            menu.addSeparator();
        }

        // Create <Type> & Add Existing <Type>
        QAction* createAct = menu.addAction(skin.toolbarIcon(63), tr("&Create %1").arg(typeName));
        connect(createAct, &QAction::triggered, this, [this, cat, groupTarget]() {
            emit createResourceRequested(cat, groupTarget);
        });

        if (isGms && categorySupportsAddExisting(cat)) {
            const QString addLabel = (cat == ResourceCategory::Extensions)
                                         ? tr("&Import extension")
                                         : tr("Add Existing %1...").arg(typeName);
            QAction* addExAct = menu.addAction(addLabel);
            connect(addExAct, &QAction::triggered, this, [this, cat, groupTarget]() {
                emit addExistingResourceRequested(cat, groupTarget);
            });
        }

        if (kind == NodeResource && cat != ResourceCategory::IncludedFiles) {
            QAction* dupAct = menu.addAction(skin.toolbarIcon(6), tr("D&uplicate"));
            dupAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Insert));
            const QString resName = item->text(0);
            connect(dupAct, &QAction::triggered, this, [this, cat, resName, groupTarget]() {
                emit duplicateRequested(cat, resName, groupTarget);
            });
        }

        if (categorySupportsGroups(cat)) {
            menu.addSeparator();
            QAction* groupAct = menu.addAction(skin.toolbarIcon(64), tr("Create &Group"));
            groupAct->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_Insert));
            connect(groupAct, &QAction::triggered, this, [this, cat, groupTarget]() {
                emit createGroupRequested(cat, groupTarget);
            });
        }

        if (kind == NodeCategoryRoot || kind == NodeGroup) {
            menu.addSeparator();
            QAction* sortAct = menu.addAction(tr("Sort by Name"));
            connect(sortAct, &QAction::triggered, this, [this, item]() {
                emit sortGroupRequested(item);
            });
        }

        if (kind == NodeResource || kind == NodeGroup) {
            menu.addSeparator();
            QAction* delAct = menu.addAction(skin.toolbarIcon(65), tr("&Delete"));
            delAct->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_Delete));
            connect(delAct, &QAction::triggered, this, [this, item]() {
                emit deleteRequested(item);
            });

            menu.addSeparator();
            QAction* renAct = menu.addAction(skin.toolbarIcon(66), tr("&Rename"));
            renAct->setShortcut(QKeySequence(Qt::Key_F2));
            connect(renAct, &QAction::triggered, this, [this, item]() {
                beginInlineRename(item);
            });
        }

        if (kind == NodeResource) {
            menu.addSeparator();
            if (isGms && cat != ResourceCategory::IncludedFiles && cat != ResourceCategory::Extensions) {
                const QString resName = item->text(0);
                connect(menu.addAction(tr("Check &References")), &QAction::triggered, this,
                        [this, cat, resName]() { emit checkReferencesRequested(cat, resName); });
            }
            QAction* propsAct = menu.addAction(skin.toolbarIcon(56), tr("&Properties..."));
            propsAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Return));
            connect(propsAct, &QAction::triggered, this, [this, cat, item]() {
                emit openResourceRequested(cat, item->text(0));
            });
            if (isGms && cat != ResourceCategory::Extensions) {
                const QString resName = item->text(0);
                connect(menu.addAction(tr("Open in Explorer")), &QAction::triggered, this,
                        [this, cat, resName]() { emit openInExplorerRequested(cat, resName); });
            }
        } else if (kind == NodeCategoryRoot && isGms) {
            menu.addSeparator();
            connect(menu.addAction(tr("Open in Explorer")), &QAction::triggered, this,
                    [this, cat]() { emit openInExplorerRequested(cat, QString()); });
        }
    }

    menu.exec(m_tree->viewport()->mapToGlobal(pos));
}

bool ResourceTreeWidget::itemMatchesQuery(const QString& text, const QString& query, bool wholeWord) const {
    if (query.isEmpty()) {
        return true;
    }
    if (!wholeWord) {
        return text.contains(query, Qt::CaseInsensitive);
    }
    const QRegularExpression re(QStringLiteral("\\b%1\\b").arg(QRegularExpression::escape(query)),
                                QRegularExpression::CaseInsensitiveOption);
    return re.match(text).hasMatch();
}

void ResourceTreeWidget::collectSearchMatches(QTreeWidgetItem* item, const QString& query, bool wholeWord) {
    if (!item) {
        return;
    }
    if (itemMatchesQuery(item->text(0), query, wholeWord)) {
        m_searchMatches.append(item);
    }
    for (int i = 0; i < item->childCount(); ++i) {
        collectSearchMatches(item->child(i), query, wholeWord);
    }
}

bool ResourceTreeWidget::applyFilterVisibility(QTreeWidgetItem* item, const QString& query, bool wholeWord) {
    if (!item) {
        return false;
    }
    bool childMatched = false;
    for (int i = 0; i < item->childCount(); ++i) {
        if (applyFilterVisibility(item->child(i), query, wholeWord)) {
            childMatched = true;
        }
    }
    const bool selfMatched = itemMatchesQuery(item->text(0), query, wholeWord);
    const bool visible = query.isEmpty() || selfMatched || childMatched;
    item->setHidden(!visible);
    if (childMatched && !query.isEmpty()) {
        item->setExpanded(true);
    }
    return visible;
}

void ResourceTreeWidget::onSearchTextChanged() {
    const QString q = m_searchEdit->text().trimmed();
    const bool wholeWord = m_wholeWordCheck->isChecked();
    const bool filter = m_filterTreeCheck->isChecked();

    m_searchMatches.clear();
    m_currentMatchIndex = -1;

    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem* root = m_tree->topLevelItem(i);
        if (filter) {
            applyFilterVisibility(root, q, wholeWord);
        } else {
            applyFilterVisibility(root, QString(), false);
        }
        if (!q.isEmpty()) {
            collectSearchMatches(root, q, wholeWord);
        }
    }

    if (!m_searchMatches.isEmpty()) {
        m_currentMatchIndex = 0;
        QTreeWidgetItem* first = m_searchMatches.first();
        m_tree->setCurrentItem(first);
        m_tree->scrollToItem(first);
    }
}

void ResourceTreeWidget::onSearchNext() {
    if (m_searchMatches.isEmpty()) {
        return;
    }
    m_currentMatchIndex = (m_currentMatchIndex + 1) % m_searchMatches.size();
    QTreeWidgetItem* item = m_searchMatches.at(m_currentMatchIndex);
    m_tree->setCurrentItem(item);
    m_tree->scrollToItem(item);
}

void ResourceTreeWidget::onSearchPrevious() {
    if (m_searchMatches.isEmpty()) {
        return;
    }
    m_currentMatchIndex = (m_currentMatchIndex - 1 + m_searchMatches.size()) % m_searchMatches.size();
    QTreeWidgetItem* item = m_searchMatches.at(m_currentMatchIndex);
    m_tree->setCurrentItem(item);
    m_tree->scrollToItem(item);
}

} // namespace gmide

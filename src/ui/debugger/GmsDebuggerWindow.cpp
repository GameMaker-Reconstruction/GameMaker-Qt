#include "ui/debugger/GmsDebuggerWindow.h"

#include "skin/ColPalette.h"
#include "skin/SkinManager.h"
#include "ui/code/CodeEditorWidget.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDockWidget>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShowEvent>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>

namespace gmide {

namespace {

// Synthesize crisp HiDPI vector icons matching GMDebug's classic toolbar icons
QIcon makeDebuggerIcon(const char* kind) {
    QPixmap pm(16, 16);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QString k = QString::fromLatin1(kind);
    if (k == QStringLiteral("continue")) {
        p.setBrush(QColor(34, 177, 56));
        p.setPen(QPen(QColor(14, 96, 26), 1.0));
        QPolygonF tri;
        tri << QPointF(3.5, 2.0) << QPointF(13.5, 8.0) << QPointF(3.5, 14.0);
        p.drawPolygon(tri);
    } else if (k == QStringLiteral("pause")) {
        p.setBrush(QColor(34, 177, 56));
        p.setPen(QPen(QColor(14, 96, 26), 1.0));
        p.drawRect(QRectF(3.0, 2.5, 3.8, 11.0));
        p.drawRect(QRectF(9.2, 2.5, 3.8, 11.0));
    } else if (k == QStringLiteral("restart")) {
        p.setPen(QPen(QColor(34, 177, 56), 2.1, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawArc(QRectF(2.5, 2.5, 11.0, 11.0), 40 * 16, 290 * 16);
        p.setBrush(QColor(34, 177, 56));
        p.setPen(Qt::NoPen);
        QPolygonF head;
        head << QPointF(13.8, 3.0) << QPointF(14.0, 7.6) << QPointF(9.8, 5.8);
        p.drawPolygon(head);
    } else if (k == QStringLiteral("step_in")) {
        p.setPen(QPen(QColor(136, 136, 136), 1.4));
        p.drawLine(QPointF(2.5, 13.0), QPointF(13.5, 13.0));
        p.setPen(QPen(QColor(218, 144, 24), 2.0, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(8.0, 2.0), QPointF(8.0, 9.2));
        p.setBrush(QColor(218, 144, 24));
        p.setPen(Qt::NoPen);
        QPolygonF head;
        head << QPointF(4.6, 7.6) << QPointF(11.4, 7.6) << QPointF(8.0, 11.8);
        p.drawPolygon(head);
    } else if (k == QStringLiteral("step_over")) {
        p.setPen(QPen(QColor(136, 136, 136), 1.4));
        p.drawLine(QPointF(2.5, 13.0), QPointF(13.5, 13.0));
        p.setPen(QPen(QColor(218, 144, 24), 2.0, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawArc(QRectF(2.5, 3.0, 10.5, 9.5), 10 * 16, 160 * 16);
        p.setBrush(QColor(218, 144, 24));
        p.setPen(Qt::NoPen);
        QPolygonF head;
        head << QPointF(13.6, 9.8) << QPointF(9.6, 8.8) << QPointF(12.2, 5.5);
        p.drawPolygon(head);
    } else if (k == QStringLiteral("step_out")) {
        p.setPen(QPen(QColor(136, 136, 136), 1.4));
        p.drawLine(QPointF(2.5, 13.0), QPointF(13.5, 13.0));
        p.setPen(QPen(QColor(218, 144, 24), 2.0, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(8.0, 10.5), QPointF(8.0, 4.0));
        p.setBrush(QColor(218, 144, 24));
        p.setPen(Qt::NoPen);
        QPolygonF head;
        head << QPointF(4.6, 5.8) << QPointF(11.4, 5.8) << QPointF(8.0, 1.8);
        p.drawPolygon(head);
    } else if (k == QStringLiteral("realtime_on")) {
        p.setPen(QPen(QColor(46, 168, 72), 1.6));
        p.setBrush(QColor(46, 168, 72, 48));
        p.drawEllipse(QRectF(2.0, 2.0, 12.0, 12.0));
        p.drawLine(QPointF(8.0, 8.0), QPointF(8.0, 4.2));
        p.drawLine(QPointF(8.0, 8.0), QPointF(11.2, 8.0));
    } else if (k == QStringLiteral("realtime_off")) {
        p.setPen(QPen(QColor(130, 130, 130), 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QRectF(2.0, 2.0, 12.0, 12.0));
        p.drawLine(QPointF(8.0, 8.0), QPointF(8.0, 4.5));
        p.drawLine(QPointF(8.0, 8.0), QPointF(10.8, 9.6));
    } else if (k == QStringLiteral("pick")) {
        p.setPen(QPen(QColor(72, 156, 224), 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QRectF(3.0, 3.0, 10.0, 10.0));
        p.drawLine(QPointF(8.0, 1.0), QPointF(8.0, 4.5));
        p.drawLine(QPointF(8.0, 11.5), QPointF(8.0, 15.0));
        p.drawLine(QPointF(1.0, 8.0), QPointF(4.5, 8.0));
        p.drawLine(QPointF(11.5, 8.0), QPointF(15.0, 8.0));
    } else if (k == QStringLiteral("stop")) {
        p.setBrush(QColor(210, 54, 54));
        p.setPen(QPen(QColor(120, 24, 24), 1.0));
        p.drawRect(QRectF(3.0, 3.0, 10.0, 10.0));
    } else if (k == QStringLiteral("folder")) {
        p.setBrush(QColor(232, 192, 88));
        p.setPen(QPen(QColor(156, 118, 32), 1.0));
        QPainterPath path;
        path.moveTo(1.5, 4.0);
        path.lineTo(6.2, 4.0);
        path.lineTo(7.5, 5.5);
        path.lineTo(14.5, 5.5);
        path.lineTo(14.5, 13.0);
        path.lineTo(1.5, 13.0);
        path.closeSubpath();
        p.drawPath(path);
    }
    return QIcon(pm);
}

enum VarNodeRole {
    RolePathKey = Qt::UserRole + 1,
    RoleExpandKind,     // 0=none, 1=array, 2=array_row, 3=instance_id, 4=instance_ptr, 5=ds, 6=ds_page, 7=ds_grid_col, 8=builtin_group
    RoleUint64Val,      // arrayPtr or instancePtr
    RoleIntVal1,        // instanceId / dsId / rowIdx
    RoleIntVal2,        // dsType / pageStart / gridCol
    RoleViewAs,         // GmsVarViewAs
    RoleRawType,        // GmsRValue::rawType
    RoleCanPokeDs,      // bool
    RolePokeDsType,     // GmsDsType
    RolePokeDsId,       // int
    RolePokeIdx1,       // int
    RolePokeIdx2        // int
};

enum ExpandKind {
    ExpandNone = 0,
    ExpandArray = 1,
    ExpandArrayRow = 2,
    ExpandInstanceId = 3,
    ExpandInstancePtr = 4,
    ExpandDs = 5,
    ExpandDsPage = 6,
    ExpandDsGridCol = 7,
    ExpandBuiltInGroup = 8
};

GmsDsType viewAsToDsType(GmsVarViewAs v) {
    switch (v) {
    case GmsVarViewAs::DsList: return GmsDsType::List;
    case GmsVarViewAs::DsMap: return GmsDsType::Map;
    case GmsVarViewAs::DsStack: return GmsDsType::Stack;
    case GmsVarViewAs::DsQueue: return GmsDsType::Queue;
    case GmsVarViewAs::DsPriority: return GmsDsType::Priority;
    case GmsVarViewAs::DsGrid: return GmsDsType::Grid;
    default: return GmsDsType::None;
    }
}

QString dsTypeName(GmsDsType t) {
    switch (t) {
    case GmsDsType::List: return QStringLiteral("ds_list");
    case GmsDsType::Map: return QStringLiteral("ds_map");
    case GmsDsType::Stack: return QStringLiteral("ds_stack");
    case GmsDsType::Queue: return QStringLiteral("ds_queue");
    case GmsDsType::Priority: return QStringLiteral("ds_priority");
    case GmsDsType::Grid: return QStringLiteral("ds_grid");
    default: return QStringLiteral("ds");
    }
}

} // namespace

// ============================================================================
// GmsVarTreeWidget: Reusable Name | Value inspector with lazy expansion & View As
// ============================================================================
class GmsVarTreeWidget : public QTreeWidget {
    Q_OBJECT
public:
    explicit GmsVarTreeWidget(GmsDebugClient* client,
                              const QHash<uint32_t, QString>* instObjNames,
                              QWidget* parent = nullptr)
        : QTreeWidget(parent), m_client(client), m_instObjNames(instObjNames) {
        setColumnCount(2);
        setHeaderLabels({tr("Name"), tr("Value")});
        setAlternatingRowColors(true);
        setUniformRowHeights(true);
        setRootIsDecorated(true);
        setContextMenuPolicy(Qt::CustomContextMenu);
        header()->setStretchLastSection(true);
        header()->resizeSection(0, 150);

        connect(this, &QTreeWidget::itemExpanded, this, &GmsVarTreeWidget::onItemExpanded);
        connect(this, &QTreeWidget::customContextMenuRequested, this, &GmsVarTreeWidget::onContextMenu);
        connect(this, &QTreeWidget::itemDoubleClicked, this, &GmsVarTreeWidget::onItemDoubleClicked);
    }

    void setVariables(const QVector<GmsDebugVar>& vars) {
        clear();
        m_pendingArrays.clear();
        m_pendingInstIds.clear();
        m_pendingInstPtrs.clear();
        m_pendingDs.clear();
        for (const auto& v : vars) {
            auto* item = createVarItem(v.name, v.value, v.name);
            addTopLevelItem(item);
        }
    }

    void setInstance(const GmsDebugInstance& inst) {
        clear();
        m_pendingArrays.clear();
        m_pendingInstIds.clear();
        m_pendingInstPtrs.clear();
        m_pendingDs.clear();
        if (!inst.valid) {
            auto* item = new QTreeWidgetItem(this);
            item->setText(0, tr("<none>"));
            item->setText(1, QString());
            return;
        }
        auto* builtInRoot = new QTreeWidgetItem(this);
        builtInRoot->setText(0, QStringLiteral("Built-In Vars"));
        builtInRoot->setText(1, inst.objectName.isEmpty()
                                    ? QStringLiteral("id=%1").arg(inst.id)
                                    : QStringLiteral("%1 (id=%2)").arg(inst.objectName).arg(inst.id));
        builtInRoot->setData(0, RoleExpandKind, ExpandBuiltInGroup);
        for (const auto& bv : inst.builtInVars) {
            builtInRoot->addChild(createVarItem(bv.name, bv.value, QStringLiteral("Built-In.") + bv.name));
        }
        for (const auto& cv : inst.customVars) {
            addTopLevelItem(createVarItem(cv.name, cv.value, cv.name));
        }
    }

    void handleInstanceFetched(uint32_t instId, const GmsDebugInstance& inst) {
        const auto waiting = m_pendingInstIds.values(instId);
        if (waiting.isEmpty()) return;
        m_pendingInstIds.remove(instId);
        for (QTreeWidgetItem* parent : waiting) {
            populateInstanceChildren(parent, inst);
        }
    }

    void handleInstanceByAddrFetched(uint64_t ptr, const GmsDebugInstance& inst) {
        const auto waiting = m_pendingInstPtrs.values(ptr);
        if (waiting.isEmpty()) return;
        m_pendingInstPtrs.remove(ptr);
        for (QTreeWidgetItem* parent : waiting) {
            populateInstanceChildren(parent, inst);
        }
    }

    void handleArrayFetched(const GmsDebugArrayData& data) {
        const auto waiting = m_pendingArrays.values(data.arrayPtr);
        if (waiting.isEmpty()) return;
        m_pendingArrays.remove(data.arrayPtr);

        for (QTreeWidgetItem* item : waiting) {
            const int kind = item->data(0, RoleExpandKind).toInt();
            const QString basePath = item->data(0, RolePathKey).toString();
            removeAllChildren(item);

            if (kind == ExpandArray) {
                if (data.totalRows <= 0) {
                    auto* empty = new QTreeWidgetItem(item);
                    empty->setText(0, tr("<empty array>"));
                } else if (data.totalRows == 1 && !data.rows.isEmpty()) {
                    // 1D array: display elements directly
                    const auto& row = data.rows.first().second;
                    item->setText(1, QStringLiteral("[array (length=%1)]").arg(row.size()));
                    for (int c = 0; c < row.size(); ++c) {
                        const QString elemName = QStringLiteral("[%1]").arg(c);
                        item->addChild(createVarItem(elemName, row[c], basePath + elemName));
                    }
                } else {
                    // 2D array: create row nodes, pre-populating any fetched rows
                    item->setText(1, QStringLiteral("[2D array (%1 rows)]").arg(data.totalRows));
                    QHash<int, QVector<GmsRValue>> fetchedMap;
                    for (const auto& pair : data.rows) {
                        fetchedMap.insert(pair.first, pair.second);
                    }
                    for (int r = 0; r < data.totalRows; ++r) {
                        const QString rName = QStringLiteral("[%1]").arg(r);
                        auto* rowItem = new QTreeWidgetItem(item);
                        rowItem->setText(0, rName);
                        rowItem->setData(0, RolePathKey, basePath + rName);
                        rowItem->setData(0, RoleExpandKind, ExpandArrayRow);
                        rowItem->setData(0, RoleUint64Val, static_cast<qulonglong>(data.arrayPtr));
                        rowItem->setData(0, RoleIntVal1, r);
                        if (fetchedMap.contains(r)) {
                            const auto& vals = fetchedMap[r];
                            rowItem->setText(1, QStringLiteral("[row %1 (length=%2)]").arg(r).arg(vals.size()));
                            for (int c = 0; c < vals.size(); ++c) {
                                const QString cName = QStringLiteral("[%1]").arg(c);
                                rowItem->addChild(createVarItem(cName, vals[c], basePath + rName + cName));
                            }
                        } else {
                            rowItem->setText(1, QStringLiteral("(row %1)").arg(r));
                            addPlaceholder(rowItem);
                        }
                    }
                }
            } else if (kind == ExpandArrayRow) {
                const int wantedRow = item->data(0, RoleIntVal1).toInt();
                bool found = false;
                for (const auto& pair : data.rows) {
                    if (pair.first == wantedRow) {
                        found = true;
                        item->setText(1, QStringLiteral("[row %1 (length=%2)]").arg(wantedRow).arg(pair.second.size()));
                        for (int c = 0; c < pair.second.size(); ++c) {
                            const QString cName = QStringLiteral("[%1]").arg(c);
                            item->addChild(createVarItem(cName, pair.second[c], basePath + cName));
                        }
                        break;
                    }
                }
                if (!found) {
                    auto* empty = new QTreeWidgetItem(item);
                    empty->setText(0, tr("<unavailable>"));
                }
            }
        }
    }

    void handleDsFetched(const GmsDebugDsData& data) {
        const quint64 key = makeDsKey(data.dsType, data.dsId);
        const auto waiting = m_pendingDs.values(key);
        if (waiting.isEmpty()) return;
        m_pendingDs.remove(key);

        for (QTreeWidgetItem* item : waiting) {
            const int kind = item->data(0, RoleExpandKind).toInt();
            const QString basePath = item->data(0, RolePathKey).toString();
            removeAllChildren(item);

            if (!data.valid) {
                item->setText(1, QStringLiteral("[%1 %2: <invalid>]").arg(dsTypeName(data.dsType)).arg(data.dsId));
                auto* inv = new QTreeWidgetItem(item);
                inv->setText(0, tr("<invalid or destroyed>"));
                continue;
            }

            if (data.dsType == GmsDsType::Grid) {
                if (kind == ExpandDs) {
                    item->setText(1, QStringLiteral("[ds_grid (%1 x %2)]").arg(data.totalSize).arg(data.gridHeight));
                    if (data.totalSize == 0 || data.gridHeight == 0) {
                        auto* empty = new QTreeWidgetItem(item);
                        empty->setText(0, tr("<empty grid>"));
                    } else {
                        QHash<int, QVector<GmsRValue>> colMap;
                        for (const auto& pair : data.gridCols) colMap.insert(pair.first, pair.second);
                        for (uint32_t col = 0; col < data.totalSize; ++col) {
                            auto* colItem = new QTreeWidgetItem(item);
                            colItem->setText(0, QStringLiteral("[%1]").arg(col));
                            colItem->setText(1, QStringLiteral("(col %1, height=%2)").arg(col).arg(data.gridHeight));
                            colItem->setData(0, RolePathKey, basePath + QStringLiteral("[%1]").arg(col));
                            colItem->setData(0, RoleExpandKind, ExpandDsGridCol);
                            colItem->setData(0, RoleIntVal1, data.dsId);
                            colItem->setData(0, RoleIntVal2, static_cast<int>(col));
                            if (colMap.contains(static_cast<int>(col))) {
                                const auto& rows = colMap[static_cast<int>(col)];
                                for (int r = 0; r < rows.size(); ++r) {
                                    auto* cell = createVarItem(QStringLiteral("[%1]").arg(r), rows[r],
                                                               basePath + QStringLiteral("[%1,%2]").arg(col).arg(r));
                                    setPokeMeta(cell, GmsDsType::Grid, data.dsId, static_cast<int>(col), r);
                                    colItem->addChild(cell);
                                }
                            } else {
                                addPlaceholder(colItem);
                            }
                        }
                    }
                } else if (kind == ExpandDsGridCol) {
                    const int col = item->data(0, RoleIntVal2).toInt();
                    for (const auto& pair : data.gridCols) {
                        if (pair.first == col) {
                            for (int r = 0; r < pair.second.size(); ++r) {
                                auto* cell = createVarItem(QStringLiteral("[%1]").arg(r), pair.second[r],
                                                           basePath + QStringLiteral("[%1]").arg(r));
                                setPokeMeta(cell, GmsDsType::Grid, data.dsId, col, r);
                                item->addChild(cell);
                            }
                            break;
                        }
                    }
                }
                continue;
            }

            // List / Map / Stack / Queue / Priority
            if (kind == ExpandDs) {
                item->setText(1, QStringLiteral("[%1 (size=%2)]").arg(dsTypeName(data.dsType)).arg(data.totalSize));
                if (data.totalSize == 0) {
                    auto* empty = new QTreeWidgetItem(item);
                    empty->setText(0, tr("<empty>"));
                    continue;
                }
                if (data.totalSize > 50) {
                    const int pages = static_cast<int>((data.totalSize - 1) / 50 + 1);
                    for (int p = 0; p < pages; ++p) {
                        const int s = p * 50;
                        const int e = qMin(s + 49, static_cast<int>(data.totalSize) - 1);
                        auto* pageItem = new QTreeWidgetItem(item);
                        pageItem->setText(0, QStringLiteral("[%1-%2]").arg(s).arg(e));
                        pageItem->setData(0, RolePathKey, basePath + QStringLiteral(".p%1").arg(p));
                        pageItem->setData(0, RoleExpandKind, ExpandDsPage);
                        pageItem->setData(0, RoleIntVal1, data.dsId);
                        pageItem->setData(0, RoleIntVal2, (static_cast<int>(data.dsType) << 24) | s);
                        if (s == data.startIndex) {
                            populateDsEntries(pageItem, data, basePath);
                        } else {
                            addPlaceholder(pageItem);
                        }
                    }
                    continue;
                }
            }
            populateDsEntries(item, data, basePath);
        }
    }

private slots:
    void onItemExpanded(QTreeWidgetItem* item) {
        if (!item || !m_client) return;
        if (item->childCount() != 1 || item->child(0)->text(0) != tr("...")) {
            return;
        }
        const int kind = item->data(0, RoleExpandKind).toInt();
        switch (kind) {
        case ExpandArray: {
            const uint64_t ptr = item->data(0, RoleUint64Val).toULongLong();
            m_pendingArrays.insert(ptr, item);
            m_client->requestArray(ptr, -1);
            break;
        }
        case ExpandArrayRow: {
            const uint64_t ptr = item->data(0, RoleUint64Val).toULongLong();
            const int row = item->data(0, RoleIntVal1).toInt();
            m_pendingArrays.insert(ptr, item);
            m_client->requestArray(ptr, (row / 10) * 10);
            break;
        }
        case ExpandInstanceId: {
            const uint32_t instId = item->data(0, RoleIntVal1).toUInt();
            m_pendingInstIds.insert(instId, item);
            m_client->requestInstanceById(instId);
            break;
        }
        case ExpandInstancePtr: {
            const uint64_t ptr = item->data(0, RoleUint64Val).toULongLong();
            m_pendingInstPtrs.insert(ptr, item);
            m_client->requestInstanceByAddr(ptr);
            break;
        }
        case ExpandDs: {
            const int dsId = item->data(0, RoleIntVal1).toInt();
            const auto dsType = static_cast<GmsDsType>(item->data(0, RoleIntVal2).toInt());
            m_pendingDs.insert(makeDsKey(dsType, dsId), item);
            m_client->requestDs(dsType, dsId, 0);
            break;
        }
        case ExpandDsPage: {
            const int dsId = item->data(0, RoleIntVal1).toInt();
            const int packed = item->data(0, RoleIntVal2).toInt();
            const auto dsType = static_cast<GmsDsType>((packed >> 24) & 0xFF);
            const int startIdx = packed & 0xFFFFFF;
            m_pendingDs.insert(makeDsKey(dsType, dsId), item);
            m_client->requestDs(dsType, dsId, startIdx);
            break;
        }
        case ExpandDsGridCol: {
            const int dsId = item->data(0, RoleIntVal1).toInt();
            const int col = item->data(0, RoleIntVal2).toInt();
            m_pendingDs.insert(makeDsKey(GmsDsType::Grid, dsId), item);
            m_client->requestDs(GmsDsType::Grid, dsId, (col / 50) * 50);
            break;
        }
        default:
            break;
        }
    }

    void onContextMenu(const QPoint& pos) {
        QTreeWidgetItem* item = itemAt(pos);
        if (!item) return;

        QMenu menu(this);
        menu.addAction(tr("Copy Name"), this, [item]() {
            QApplication::clipboard()->setText(item->text(0));
        });
        menu.addAction(tr("Copy Value"), this, [item]() {
            QApplication::clipboard()->setText(item->text(1));
        });

        const uint32_t rawType = item->data(0, RoleRawType).toUInt();
        const uint32_t baseType = rawType & GmsRValue::kTypeMask;
        if (baseType == GmsRValue::kTypeReal || baseType == GmsRValue::kTypeInt32 || baseType == GmsRValue::kTypeInt64) {
            menu.addSeparator();
            QMenu* viewMenu = menu.addMenu(tr("View As"));
            const auto curView = static_cast<GmsVarViewAs>(item->data(0, RoleViewAs).toInt());
            auto addOpt = [&](const QString& label, GmsVarViewAs mode) {
                QAction* a = viewMenu->addAction(label);
                a->setCheckable(true);
                a->setChecked(curView == mode);
                connect(a, &QAction::triggered, this, [this, item, mode]() {
                    const QString pathKey = item->data(0, RolePathKey).toString();
                    if (!pathKey.isEmpty()) {
                        if (mode == GmsVarViewAs::Auto) m_viewOverrides.remove(pathKey);
                        else m_viewOverrides[pathKey] = mode;
                    }
                    applyViewModeToItem(item, mode);
                });
            };
            addOpt(tr("Real"), GmsVarViewAs::Real);
            addOpt(tr("Instance"), GmsVarViewAs::Instance);
            viewMenu->addSeparator();
            addOpt(QStringLiteral("ds_list"), GmsVarViewAs::DsList);
            addOpt(QStringLiteral("ds_map"), GmsVarViewAs::DsMap);
            addOpt(QStringLiteral("ds_stack"), GmsVarViewAs::DsStack);
            addOpt(QStringLiteral("ds_queue"), GmsVarViewAs::DsQueue);
            addOpt(QStringLiteral("ds_priority"), GmsVarViewAs::DsPriority);
            addOpt(QStringLiteral("ds_grid"), GmsVarViewAs::DsGrid);
        }

        if (item->data(0, RoleCanPokeDs).toBool()) {
            menu.addSeparator();
            menu.addAction(tr("Edit Value..."), this, [this, item]() {
                editDsItemValue(item);
            });
        }

        menu.exec(viewport()->mapToGlobal(pos));
    }

    void onItemDoubleClicked(QTreeWidgetItem* item, int column) {
        if (!item || column != 1) return;
        if (item->data(0, RoleCanPokeDs).toBool()) {
            editDsItemValue(item);
        }
    }

private:
    static quint64 makeDsKey(GmsDsType type, int id) {
        return (static_cast<quint64>(static_cast<uint32_t>(type)) << 32) | static_cast<uint32_t>(id);
    }

    static void addPlaceholder(QTreeWidgetItem* parent) {
        auto* ph = new QTreeWidgetItem(parent);
        ph->setText(0, tr("..."));
        ph->setText(1, tr("<loading>"));
    }

    static void removeAllChildren(QTreeWidgetItem* parent) {
        while (parent->childCount() > 0) {
            delete parent->takeChild(0);
        }
    }

    static void setPokeMeta(QTreeWidgetItem* item, GmsDsType type, int dsId, int idx1, int idx2) {
        item->setData(0, RoleCanPokeDs, true);
        item->setData(0, RolePokeDsType, static_cast<int>(type));
        item->setData(0, RolePokeDsId, dsId);
        item->setData(0, RolePokeIdx1, idx1);
        item->setData(0, RolePokeIdx2, idx2);
    }

    QTreeWidgetItem* createVarItem(const QString& name, const GmsRValue& val, const QString& pathKey) {
        auto* item = new QTreeWidgetItem();
        item->setText(0, name);
        item->setData(0, RolePathKey, pathKey);
        item->setData(0, RoleRawType, val.rawType);
        item->setData(0, RoleUint64Val, static_cast<qulonglong>(val.u64Val));
        int intVal = 0;
        if (val.asInt(intVal)) {
            item->setData(0, RoleIntVal1, intVal);
        }
        const GmsVarViewAs requested = m_viewOverrides.value(pathKey, GmsVarViewAs::Auto);
        const GmsVarViewAs eff = val.effectiveView(requested);
        item->setData(0, RoleViewAs, static_cast<int>(eff));
        item->setText(1, val.formatValue(eff, m_instObjNames));

        const uint32_t bt = val.baseType();
        if (bt == GmsRValue::kTypeArray && val.u64Val != 0) {
            item->setData(0, RoleExpandKind, ExpandArray);
            addPlaceholder(item);
        } else if (bt == GmsRValue::kTypeObject && val.u64Val != 0) {
            item->setData(0, RoleExpandKind, ExpandInstancePtr);
            addPlaceholder(item);
        } else if (val.isExpandable(eff)) {
            if (eff == GmsVarViewAs::Instance) {
                item->setData(0, RoleExpandKind, ExpandInstanceId);
                addPlaceholder(item);
            } else {
                const GmsDsType dsT = viewAsToDsType(eff);
                if (dsT != GmsDsType::None) {
                    item->setData(0, RoleExpandKind, ExpandDs);
                    item->setData(0, RoleIntVal2, static_cast<int>(dsT));
                    addPlaceholder(item);
                }
            }
        } else {
            item->setData(0, RoleExpandKind, ExpandNone);
        }
        return item;
    }

    void applyViewModeToItem(QTreeWidgetItem* item, GmsVarViewAs mode) {
        removeAllChildren(item);
        item->setExpanded(false);
        item->setData(0, RoleViewAs, static_cast<int>(mode));

        const int intVal = item->data(0, RoleIntVal1).toInt();
        GmsRValue tmp;
        tmp.rawType = item->data(0, RoleRawType).toUInt();
        tmp.realVal = static_cast<double>(intVal);
        tmp.i32Val = intVal;
        tmp.u64Val = static_cast<uint64_t>(intVal);
        item->setText(1, tmp.formatValue(mode, m_instObjNames));

        if (mode == GmsVarViewAs::Instance && intVal >= 0) {
            item->setData(0, RoleExpandKind, ExpandInstanceId);
            addPlaceholder(item);
            item->setExpanded(true);
        } else if (viewAsToDsType(mode) != GmsDsType::None && intVal >= 0) {
            item->setData(0, RoleExpandKind, ExpandDs);
            item->setData(0, RoleIntVal2, static_cast<int>(viewAsToDsType(mode)));
            addPlaceholder(item);
            item->setExpanded(true);
        } else {
            item->setData(0, RoleExpandKind, ExpandNone);
        }
    }

    void populateInstanceChildren(QTreeWidgetItem* parent, const GmsDebugInstance& inst) {
        const QString basePath = parent->data(0, RolePathKey).toString();
        removeAllChildren(parent);
        if (!inst.valid) {
            auto* none = new QTreeWidgetItem(parent);
            none->setText(0, tr("<invalid instance>"));
            return;
        }
        if (!inst.builtInVars.isEmpty()) {
            auto* bi = new QTreeWidgetItem(parent);
            bi->setText(0, QStringLiteral("Built-In Vars"));
            bi->setText(1, inst.objectName.isEmpty()
                               ? QStringLiteral("id=%1").arg(inst.id)
                               : QStringLiteral("%1 (id=%2)").arg(inst.objectName).arg(inst.id));
            bi->setData(0, RoleExpandKind, ExpandBuiltInGroup);
            for (const auto& bv : inst.builtInVars) {
                bi->addChild(createVarItem(bv.name, bv.value, basePath + QStringLiteral(".BuiltIn.") + bv.name));
            }
        }
        for (const auto& cv : inst.customVars) {
            parent->addChild(createVarItem(cv.name, cv.value, basePath + QLatin1Char('.') + cv.name));
        }
    }

    void populateDsEntries(QTreeWidgetItem* parent, const GmsDebugDsData& data, const QString& basePath) {
        if (data.dsType == GmsDsType::Map) {
            for (int i = 0; i < data.mapEntries.size(); ++i) {
                const QString kStr = data.mapEntries[i].first.formatValue();
                auto* entry = createVarItem(kStr, data.mapEntries[i].second, basePath + QLatin1Char('[') + kStr + QLatin1Char(']'));
                parent->addChild(entry);
            }
        } else if (data.dsType == GmsDsType::Priority) {
            for (int i = 0; i < data.items.size(); ++i) {
                const int idx = data.startIndex + i;
                const double prio = (i < data.priorities.size()) ? data.priorities[i] : 0.0;
                auto* entry = createVarItem(QStringLiteral("[%1] (priority=%2)").arg(idx).arg(prio),
                                            data.items[i], basePath + QStringLiteral("[%1]").arg(idx));
                parent->addChild(entry);
            }
        } else {
            for (int i = 0; i < data.items.size(); ++i) {
                const int idx = data.startIndex + i;
                auto* entry = createVarItem(QStringLiteral("[%1]").arg(idx), data.items[i],
                                            basePath + QStringLiteral("[%1]").arg(idx));
                if (data.dsType == GmsDsType::List) {
                    setPokeMeta(entry, GmsDsType::List, data.dsId, idx, 0);
                }
                parent->addChild(entry);
            }
        }
    }

    void editDsItemValue(QTreeWidgetItem* item) {
        if (!m_client || !item) return;
        QString current = item->text(1);
        if (current.startsWith(QLatin1Char('"')) && current.endsWith(QLatin1Char('"')) && current.size() >= 2) {
            current = current.mid(1, current.size() - 2);
        }
        bool ok = false;
        const QString text = QInputDialog::getText(this, tr("Edit Value"),
                                                   tr("New value for %1:").arg(item->text(0)),
                                                   QLineEdit::Normal, current, &ok);
        if (!ok) return;
        GmsRValue rv;
        bool isNum = false;
        const double num = text.toDouble(&isNum);
        if (isNum) {
            rv.rawType = GmsRValue::kTypeReal;
            rv.realVal = num;
        } else {
            rv.rawType = GmsRValue::kTypeString;
            rv.strVal = text;
        }
        m_client->pokeDsValue(
            static_cast<GmsDsType>(item->data(0, RolePokeDsType).toInt()),
            item->data(0, RolePokeDsId).toInt(),
            item->data(0, RolePokeIdx1).toInt(),
            item->data(0, RolePokeIdx2).toInt(),
            rv);
    }

    GmsDebugClient* m_client = nullptr;
    const QHash<uint32_t, QString>* m_instObjNames = nullptr;
    QHash<QString, GmsVarViewAs> m_viewOverrides;
    QMultiHash<uint64_t, QTreeWidgetItem*> m_pendingArrays;
    QMultiHash<uint32_t, QTreeWidgetItem*> m_pendingInstIds;
    QMultiHash<uint64_t, QTreeWidgetItem*> m_pendingInstPtrs;
    QMultiHash<quint64, QTreeWidgetItem*> m_pendingDs;
};

// ============================================================================
// GmsDebuggerWindow
// ============================================================================
GmsDebuggerWindow::GmsDebuggerWindow(const AppSettings& settings, QWidget* parent)
    : QMainWindow(parent), m_settings(settings) {
    setWindowTitle(tr("GameMaker: Studio Debugger"));
    resize(1180, 740);
    setDockOptions(QMainWindow::AllowNestedDocks | QMainWindow::AllowTabbedDocks | QMainWindow::AnimatedDocks);

    m_client = new GmsDebugClient(this);
    connect(m_client, &GmsDebugClient::stateChanged, this, &GmsDebuggerWindow::onClientStateChanged);
    connect(m_client, &GmsDebugClient::layoutReady, this, &GmsDebuggerWindow::onLayoutReady);
    connect(m_client, &GmsDebugClient::statsUpdated, this, &GmsDebuggerWindow::onStatsUpdated);
    connect(m_client, &GmsDebugClient::debugOutputReceived, this, &GmsDebuggerWindow::onDebugOutput);
    connect(m_client, &GmsDebugClient::stateUpdated, this, &GmsDebuggerWindow::onStateUpdated);
    connect(m_client, &GmsDebugClient::instanceFetched, this, &GmsDebuggerWindow::onInstanceFetched);
    connect(m_client, &GmsDebugClient::instanceByAddrFetched, this, &GmsDebuggerWindow::onInstanceByAddrFetched);
    connect(m_client, &GmsDebugClient::arrayFetched, this, &GmsDebuggerWindow::onArrayFetched);
    connect(m_client, &GmsDebugClient::dsFetched, this, &GmsDebuggerWindow::onDsFetched);
    connect(m_client, &GmsDebugClient::selectedInstanceChanged, this, &GmsDebuggerWindow::onSelectedInstanceChanged);
    connect(m_client, &GmsDebugClient::profilerUpdated, this, &GmsDebuggerWindow::onProfilerUpdated);
    connect(m_client, &GmsDebugClient::connectionError, this, &GmsDebuggerWindow::onConnectionError);

    buildDocksAndCenter();
    buildToolbar();
    buildMenus();
    buildStatusBar();
    applyDefaultDockLayout();
    updateActionStates();
    refreshTheme();
}

GmsDebuggerWindow::~GmsDebuggerWindow() = default;

void GmsDebuggerWindow::buildToolbar() {
    m_toolBar = addToolBar(tr("Debug Controls"));
    m_toolBar->setObjectName(QStringLiteral("DebuggerMainToolBar"));
    m_toolBar->setMovable(false);
    m_toolBar->setIconSize(QSize(16, 16));

    m_actContinue = m_toolBar->addAction(makeDebuggerIcon("continue"), tr("Continue (F5)"),
                                         this, [this]() { m_client->resumeTarget(); });
    m_actContinue->setShortcut(QKeySequence(Qt::Key_F5));

    m_actPause = m_toolBar->addAction(makeDebuggerIcon("pause"), tr("Pause (Esc)"),
                                      this, [this]() { m_client->pauseTarget(); });
    m_actPause->setShortcut(QKeySequence(Qt::Key_Escape));

    m_actRestart = m_toolBar->addAction(makeDebuggerIcon("restart"), tr("Restart Game"),
                                        this, [this]() { m_client->restartTarget(); });

    m_toolBar->addSeparator();

    m_actStepIn = m_toolBar->addAction(makeDebuggerIcon("step_in"), tr("Step In (F11)"),
                                       this, [this]() { m_client->stepTarget(GmsStepMode::StepIn); });
    m_actStepIn->setShortcut(QKeySequence(Qt::Key_F11));

    m_actStepOver = m_toolBar->addAction(makeDebuggerIcon("step_over"), tr("Step Over (F10)"),
                                         this, [this]() { m_client->stepTarget(GmsStepMode::StepOver); });
    m_actStepOver->setShortcut(QKeySequence(Qt::Key_F10));

    m_actStepOut = m_toolBar->addAction(makeDebuggerIcon("step_out"), tr("Step Out (Shift+F11)"),
                                        this, [this]() { m_client->stepTarget(GmsStepMode::StepOut); });
    m_actStepOut->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F11));

    m_toolBar->addSeparator();

    m_actRealtime = m_toolBar->addAction(makeDebuggerIcon("realtime_off"), tr("Real-Time Updates"));
    m_actRealtime->setCheckable(true);
    m_actRealtime->setToolTip(tr("Turn on realtime updates for Globals and All Instances while running"));
    connect(m_actRealtime, &QAction::toggled, this, &GmsDebuggerWindow::onToggleRealtimeUpdate);

    m_actPickInstance = m_toolBar->addAction(makeDebuggerIcon("pick"), tr("Pick Instance Under Cursor"),
                                             this, [this]() { m_client->requestSelectedInstanceUnderCursor(); });

    m_toolBar->addSeparator();

    m_actStopRunner = m_toolBar->addAction(makeDebuggerIcon("stop"), tr("Stop Game"),
                                           this, [this]() { emit stopTargetRequested(); });
}

void GmsDebuggerWindow::buildMenus() {
    QMenu* fileMenu = menuBar()->addMenu(tr("&File"));
    m_actReconnect = fileMenu->addAction(tr("&Reconnect"), this, [this]() {
        if (!m_lastHost.isEmpty()) {
            startSession(m_lastHost, m_lastPort, m_lastYydebugPath, m_projectTitle);
        }
    });
    m_actDisconnect = fileMenu->addAction(tr("&Disconnect"), this, [this]() {
        m_client->disconnectFromTarget();
    });
    fileMenu->addSeparator();
    fileMenu->addAction(tr("&Close Debugger"), QKeySequence::Close, this, &QWidget::close);

    QMenu* winMenu = menuBar()->addMenu(tr("&Window"));
    winMenu->addAction(m_dockResources->toggleViewAction());
    winMenu->addAction(m_dockGlobals->toggleViewAction());
    winMenu->addAction(m_dockLocals->toggleViewAction());
    winMenu->addAction(m_dockInstance->toggleViewAction());
    winMenu->addAction(m_dockSelectedInst->toggleViewAction());
    winMenu->addAction(m_dockAllInstances->toggleViewAction());
    winMenu->addAction(m_dockCallStack->toggleViewAction());
    winMenu->addAction(m_dockOutput->toggleViewAction());
    winMenu->addAction(m_dockRenderStates->toggleViewAction());
    winMenu->addAction(m_dockProfiler->toggleViewAction());
    winMenu->addSeparator();
    winMenu->addAction(tr("Reset Default &Layout"), this, &GmsDebuggerWindow::applyDefaultDockLayout);

    QMenu* dbgMenu = menuBar()->addMenu(tr("&Debug"));
    dbgMenu->addAction(m_actContinue);
    dbgMenu->addAction(m_actPause);
    dbgMenu->addAction(m_actRestart);
    dbgMenu->addSeparator();
    dbgMenu->addAction(m_actStepIn);
    dbgMenu->addAction(m_actStepOver);
    dbgMenu->addAction(m_actStepOut);
    dbgMenu->addSeparator();
    m_actToggleBp = dbgMenu->addAction(tr("Toggle &Breakpoint"), QKeySequence(Qt::Key_F9),
                                       this, &GmsDebuggerWindow::onToggleBreakpointCurrentLine);
    m_actClearBps = dbgMenu->addAction(tr("&Clear All Breakpoints"), this, &GmsDebuggerWindow::clearAllBreakpoints);
    dbgMenu->addSeparator();
    dbgMenu->addAction(m_actRealtime);
    dbgMenu->addAction(m_actPickInstance);
    dbgMenu->addSeparator();
    dbgMenu->addAction(m_actStopRunner);
}

void GmsDebuggerWindow::buildDocksAndCenter() {
    // Center: Source viewer using authentic GMS CodeEditorTabBar + QStackedWidget
    auto* sourceContainer = new QWidget(this);
    auto* srcLay = new QVBoxLayout(sourceContainer);
    srcLay->setContentsMargins(0, 0, 0, 0);
    srcLay->setSpacing(0);

    m_sourceTabBar = new CodeEditorTabBar(sourceContainer);
    m_sourceTabBar->setClosableTabs(true);
    m_sourceTabBar->setShowAddTab(false);
    m_sourceTabBar->setContextMenuPolicy(Qt::CustomContextMenu);

    m_sourceStack = new QStackedWidget(sourceContainer);

    connect(m_sourceTabBar, &CodeEditorTabBar::currentChanged, this, [this](int idx) {
        if (idx >= 0 && idx < m_sourceStack->count()) {
            m_sourceStack->setCurrentIndex(idx);
        }
    });
    connect(m_sourceTabBar, &CodeEditorTabBar::tabCloseRequested, this, &GmsDebuggerWindow::onSourceTabCloseRequested);
    connect(m_sourceTabBar, &QWidget::customContextMenuRequested, this, &GmsDebuggerWindow::onSourceTabContextMenu);

    srcLay->addWidget(m_sourceTabBar);
    srcLay->addWidget(m_sourceStack, 1);
    setCentralWidget(sourceContainer);

    auto makeDock = [this](const QString& title, const QString& objName, QWidget* body) {
        auto* dock = new QDockWidget(title, this);
        dock->setObjectName(objName);
        dock->setWidget(body);
        dock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable |
                          QDockWidget::DockWidgetFloatable);
        return dock;
    };

    // 1. Resources tree (left)
    m_resourceTree = new QTreeWidget(this);
    m_resourceTree->setHeaderHidden(true);
    m_resourceTree->setUniformRowHeights(true);
    connect(m_resourceTree, &QTreeWidget::itemDoubleClicked, this, &GmsDebuggerWindow::onResourceItemActivated);
    connect(m_resourceTree, &QTreeWidget::itemActivated, this, &GmsDebuggerWindow::onResourceItemActivated);
    m_dockResources = makeDock(tr("Resources"), QStringLiteral("DbgDockResources"), m_resourceTree);

    // 2. Globals (right top)
    m_globalsView = new GmsVarTreeWidget(m_client, &m_instanceObjectNames, this);
    m_dockGlobals = makeDock(tr("Globals"), QStringLiteral("DbgDockGlobals"), m_globalsView);

    // 3. Locals (right bottom)
    m_localsView = new GmsVarTreeWidget(m_client, &m_instanceObjectNames, this);
    m_dockLocals = makeDock(tr("Locals"), QStringLiteral("DbgDockLocals"), m_localsView);

    // 4. Current Instance (self)
    m_instanceView = new GmsVarTreeWidget(m_client, &m_instanceObjectNames, this);
    m_dockInstance = makeDock(tr("Instance"), QStringLiteral("DbgDockInstance"), m_instanceView);

    // 5. Selected Instance
    m_selectedInstView = new GmsVarTreeWidget(m_client, &m_instanceObjectNames, this);
    m_dockSelectedInst = makeDock(tr("Selected"), QStringLiteral("DbgDockSelectedInstance"), m_selectedInstView);

    // 6. All Instances
    m_allInstancesTree = new QTreeWidget(this);
    m_allInstancesTree->setColumnCount(2);
    m_allInstancesTree->setHeaderLabels({tr("ID"), tr("Object")});
    m_allInstancesTree->setAlternatingRowColors(true);
    m_allInstancesTree->setRootIsDecorated(false);
    m_allInstancesTree->setUniformRowHeights(true);
    m_allInstancesTree->header()->resizeSection(0, 90);
    connect(m_allInstancesTree, &QTreeWidget::itemClicked, this, &GmsDebuggerWindow::onAllInstancesItemActivated);
    connect(m_allInstancesTree, &QTreeWidget::itemActivated, this, &GmsDebuggerWindow::onAllInstancesItemActivated);
    m_dockAllInstances = makeDock(tr("Instances"), QStringLiteral("DbgDockAllInstances"), m_allInstancesTree);

    // 7. Call Stack
    m_callStackList = new QListWidget(this);
    m_callStackList->setAlternatingRowColors(true);
    connect(m_callStackList, &QListWidget::itemSelectionChanged,
            this, &GmsDebuggerWindow::onCallStackSelectionChanged);
    m_dockCallStack = makeDock(tr("Call Stack"), QStringLiteral("DbgDockCallStack"), m_callStackList);

    // 8. Output (show_debug_message)
    m_outputEdit = new QPlainTextEdit(this);
    m_outputEdit->setReadOnly(true);
    m_outputEdit->setMaximumBlockCount(10000);
    m_outputEdit->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_outputEdit, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QMenu* menu = m_outputEdit->createStandardContextMenu();
        menu->addSeparator();
        menu->addAction(tr("Clear Output"), m_outputEdit, &QPlainTextEdit::clear);
        menu->exec(m_outputEdit->mapToGlobal(pos));
        menu->deleteLater();
    });
    m_dockOutput = makeDock(tr("Output"), QStringLiteral("DbgDockOutput"), m_outputEdit);

    // 9. Render States
    m_renderStatesTree = new QTreeWidget(this);
    m_renderStatesTree->setColumnCount(2);
    m_renderStatesTree->setHeaderLabels({tr("Render State"), tr("Value")});
    m_renderStatesTree->setAlternatingRowColors(true);
    m_renderStatesTree->setRootIsDecorated(false);
    m_renderStatesTree->setUniformRowHeights(true);
    m_renderStatesTree->header()->resizeSection(0, 180);
    m_dockRenderStates = makeDock(tr("Render"), QStringLiteral("DbgDockRenderStates"), m_renderStatesTree);

    // 10. Profiler
    auto* profPane = new QWidget(this);
    auto* profV = new QVBoxLayout(profPane);
    profV->setContentsMargins(4, 4, 4, 4);
    profV->setSpacing(4);
    auto* profBar = new QHBoxLayout();
    profBar->setSpacing(6);

    m_profRecordBtn = new QPushButton(tr("Record"), profPane);
    m_profRecordBtn->setCheckable(true);
    connect(m_profRecordBtn, &QPushButton::clicked, this, &GmsDebuggerWindow::onToggleProfilerRecord);

    m_profAvgBtn = new QPushButton(tr("Average"), profPane);
    m_profAvgBtn->setCheckable(true);
    connect(m_profAvgBtn, &QPushButton::toggled, this, [this](bool on) {
        m_profShowAverage = on;
        rebuildProfilerTree();
    });

    m_profFastBtn = new QPushButton(tr("Max Speed"), profPane);
    m_profFastBtn->setCheckable(true);
    connect(m_profFastBtn, &QPushButton::toggled, this, [this](bool on) {
        m_profMaxSpeed = on;
        m_client->setProfilerRecording(m_profRecording, m_profMaxSpeed);
    });

    m_profClearBtn = new QPushButton(tr("Clear"), profPane);
    connect(m_profClearBtn, &QPushButton::clicked, this, [this]() {
        m_client->clearProfilerData();
    });

    m_profFilterCombo = new QComboBox(profPane);
    m_profFilterCombo->addItems({tr("GML"), tr("Engine"), tr("Combined")});
    connect(m_profFilterCombo, &QComboBox::currentIndexChanged, this, &GmsDebuggerWindow::onProfilerFilterChanged);

    m_profSummaryLabel = new QLabel(tr("Steps: 0  Total ms: 0"), profPane);

    profBar->addWidget(m_profRecordBtn);
    profBar->addWidget(m_profAvgBtn);
    profBar->addWidget(m_profFastBtn);
    profBar->addWidget(m_profClearBtn);
    profBar->addWidget(m_profFilterCombo);
    profBar->addWidget(m_profSummaryLabel, 1);
    profV->addLayout(profBar);

    m_profTree = new QTreeWidget(profPane);
    m_profTree->setColumnCount(4);
    m_profTree->setHeaderLabels({tr("Name"), tr("Time (us)"), tr("Calls"), tr("Step %")});
    m_profTree->setAlternatingRowColors(true);
    m_profTree->setUniformRowHeights(true);
    m_profTree->setSortingEnabled(true);
    m_profTree->sortByColumn(1, Qt::DescendingOrder);
    m_profTree->header()->resizeSection(0, 240);
    m_profTree->header()->resizeSection(1, 90);
    m_profTree->header()->resizeSection(2, 70);
    connect(m_profTree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int) {
        if (!item) return;
        const int scIdx = item->data(0, Qt::UserRole).toInt();
        if (scIdx >= 0 && scIdx < m_layout.scripts.size()) {
            openScriptTab(scIdx, true);
        }
    });
    profV->addWidget(m_profTree, 1);
    m_dockProfiler = makeDock(tr("Profiler"), QStringLiteral("DbgDockProfiler"), profPane);
}

void GmsDebuggerWindow::buildStatusBar() {
    m_statusStateLabel = new QLabel(tr("Disconnected"), this);
    m_statusStateLabel->setMinimumWidth(160);
    m_statusStateLabel->setContentsMargins(6, 1, 6, 1);

    m_statusFpsLabel = new QLabel(tr("Fps: 0"), this);
    m_statusFpsLabel->setMinimumWidth(110);

    m_statusMemLabel = new QLabel(tr("Memory Used: 0 K"), this);
    m_statusMemLabel->setMinimumWidth(220);

    statusBar()->addWidget(m_statusStateLabel);
    statusBar()->addWidget(m_statusFpsLabel);
    statusBar()->addWidget(m_statusMemLabel, 1);
}

void GmsDebuggerWindow::applyDefaultDockLayout() {
    // Remove and re-add in exact GMDebug visual arrangement:
    // Left: Resources | Center: Source | Right Top: Globals | Right Bottom: Locals/Instance/AllInstances | Bottom: Output/CallStack/Profiler
    addDockWidget(Qt::LeftDockWidgetArea, m_dockResources);
    addDockWidget(Qt::RightDockWidgetArea, m_dockGlobals);
    addDockWidget(Qt::RightDockWidgetArea, m_dockLocals);
    splitDockWidget(m_dockGlobals, m_dockLocals, Qt::Vertical);

    tabifyDockWidget(m_dockLocals, m_dockInstance);
    tabifyDockWidget(m_dockInstance, m_dockSelectedInst);
    tabifyDockWidget(m_dockSelectedInst, m_dockAllInstances);
    tabifyDockWidget(m_dockAllInstances, m_dockRenderStates);
    m_dockLocals->raise();

    addDockWidget(Qt::BottomDockWidgetArea, m_dockOutput);
    tabifyDockWidget(m_dockOutput, m_dockCallStack);
    tabifyDockWidget(m_dockCallStack, m_dockProfiler);
    m_dockCallStack->raise();

    for (QDockWidget* d : {m_dockResources, m_dockGlobals, m_dockLocals, m_dockInstance,
                           m_dockSelectedInst, m_dockAllInstances, m_dockCallStack,
                           m_dockOutput, m_dockRenderStates, m_dockProfiler}) {
        d->setFloating(false);
        d->show();
    }

    resizeDocks({m_dockResources, m_dockGlobals}, {210, 410}, Qt::Horizontal);
    resizeDocks({m_dockGlobals, m_dockLocals}, {245, 315}, Qt::Vertical);
    resizeDocks({m_dockOutput}, {165}, Qt::Vertical);
    configureDockTabBars();
}

void GmsDebuggerWindow::configureDockTabBars() {
    for (QTabBar* tb : findChildren<QTabBar*>()) {
        tb->setElideMode(Qt::ElideNone);
        tb->setExpanding(false);
        tb->setUsesScrollButtons(true);
    }
}

void GmsDebuggerWindow::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);
    configureDockTabBars();
}

void GmsDebuggerWindow::startSession(const QString& host,
                                     int port,
                                     const QString& yydebugPath,
                                     const QString& projectTitle) {
    m_lastHost = host.isEmpty() ? QStringLiteral("127.0.0.1") : host;
    m_lastPort = port;
    m_lastYydebugPath = yydebugPath;
    m_projectTitle = projectTitle;

    m_execScriptIndex = -1;
    m_execLine1Based = -1;
    m_stackScriptIndex = -1;
    m_stackLine1Based = -1;
    m_selectedInstanceId = -1;
    m_instanceObjectNames.clear();
    m_outputEdit->clear();
    m_callStackList->clear();
    m_globalsView->clear();
    m_localsView->clear();
    m_instanceView->clear();
    m_selectedInstView->clear();
    m_allInstancesTree->clear();
    m_renderStatesTree->clear();
    m_profTree->clear();
    m_profRecording = false;
    if (m_profRecordBtn) m_profRecordBtn->setChecked(false);

    // Collect currently set breakpoints (scriptName, line0Based) so they are re-applied before Runner resumes
    QVector<QPair<QString, int>> initialBps;
    for (auto it = m_breakpointsByScriptName.constBegin(); it != m_breakpointsByScriptName.constEnd(); ++it) {
        for (int line1 : it.value()) {
            initialBps.push_back({it.key(), line1 - 1});
        }
    }

    show();
    raise();
    activateWindow();

    m_client->connectToTarget(m_lastHost, m_lastPort, m_lastYydebugPath, initialBps);
}

void GmsDebuggerWindow::detachSession() {
    if (m_client) {
        m_client->disconnectFromTarget();
    }
}

void GmsDebuggerWindow::updateSettings(const AppSettings& settings) {
    m_settings = settings;
    refreshTheme();
}

void GmsDebuggerWindow::refreshTheme() {
    const ColPalette pal = SkinManager::instance().codePalette();
    for (CodeEditorWidget* ed : m_openEditors) {
        if (ed) {
            ed->applyPaletteAndFont(pal, m_settings);
        }
    }
    if (m_sourceTabBar) {
        m_sourceTabBar->update();
    }
    if (m_outputEdit) {
        QFont mono(m_settings.codeFontFamily.isEmpty() ? QStringLiteral("Consolas") : m_settings.codeFontFamily,
                   qMax(8, m_settings.codeFontSize - 1));
        m_outputEdit->setFont(mono);
    }
}

void GmsDebuggerWindow::clearAllBreakpoints() {
    QVector<QPair<uint64_t, bool>> removals;
    for (const auto& sc : m_layout.scripts) {
        const auto it = m_breakpointsByScriptName.constFind(sc.name);
        if (it == m_breakpointsByScriptName.constEnd()) continue;
        for (int line1 : it.value()) {
            const uint32_t vmOff = sc.vmAddressForLine(line1 - 1);
            if (vmOff != UINT32_MAX && sc.baseAddress != 0) {
                removals.push_back({sc.baseAddress + vmOff, false});
            }
        }
    }
    m_breakpointsByScriptName.clear();
    for (CodeEditorWidget* ed : m_openEditors) {
        if (ed) ed->setBreakpoints({});
    }
    if (!removals.isEmpty()) {
        m_client->sendBreakpoints(removals);
    }
}

void GmsDebuggerWindow::toggleBreakpointByScriptName(const QString& scriptName, int line1Based) {
    for (int i = 0; i < m_layout.scripts.size(); ++i) {
        if (m_layout.scripts[i].name == scriptName || m_layout.scripts[i].displayName == scriptName) {
            toggleBreakpointOnScriptLine(i, line1Based);
            return;
        }
    }
    // Not connected yet: stage in map so it is installed right on startSession()
    auto& bpSet = m_breakpointsByScriptName[scriptName];
    if (bpSet.contains(line1Based)) bpSet.remove(line1Based);
    else bpSet.insert(line1Based);
}

void GmsDebuggerWindow::closeEvent(QCloseEvent* event) {
    if (m_client && m_state != GmsDebugState::Disconnected) {
        m_client->disconnectFromTarget();
    }
    QMainWindow::closeEvent(event);
}

void GmsDebuggerWindow::updateActionStates() {
    const bool connected = (m_state == GmsDebugState::Running || m_state == GmsDebugState::Paused);
    const bool running = (m_state == GmsDebugState::Running);
    const bool paused = (m_state == GmsDebugState::Paused);

    m_actReconnect->setEnabled(m_state == GmsDebugState::Disconnected);
    m_actDisconnect->setEnabled(connected);
    m_actContinue->setEnabled(paused);
    m_actPause->setEnabled(running);
    m_actRestart->setEnabled(connected);
    m_actStepIn->setEnabled(paused);
    m_actStepOver->setEnabled(paused);
    m_actStepOut->setEnabled(paused);
    m_actRealtime->setEnabled(connected);
    m_actPickInstance->setEnabled(connected);
    m_profRecordBtn->setEnabled(connected);
    m_profFastBtn->setEnabled(connected);
}

void GmsDebuggerWindow::onClientStateChanged(GmsDebugState state, const QString& statusText) {
    m_state = state;
    updateActionStates();

    const QString titlePrefix = m_projectTitle.isEmpty()
                                    ? tr("GameMaker: Studio Debugger")
                                    : tr("GameMaker: Studio Debugger - %1").arg(m_projectTitle);

    m_statusStateLabel->setText(statusText);
    if (state == GmsDebugState::Disconnected && statusText.contains(QStringLiteral("lost"), Qt::CaseInsensitive)) {
        m_statusStateLabel->setStyleSheet(QStringLiteral("background-color: #ff2020; color: #ffffff; font-weight: bold;"));
        setWindowTitle(titlePrefix + tr(" [Disconnected]"));
    } else if (state == GmsDebugState::Paused) {
        m_statusStateLabel->setStyleSheet(QStringLiteral("background-color: #d89b18; color: #111111; font-weight: bold;"));
        setWindowTitle(titlePrefix + tr(" [Paused]"));
    } else if (state == GmsDebugState::Running) {
        m_statusStateLabel->setStyleSheet(QString());
        setWindowTitle(titlePrefix + tr(" [Running]"));
        m_execScriptIndex = -1;
        m_execLine1Based = -1;
        m_stackScriptIndex = -1;
        m_stackLine1Based = -1;
        m_callStackList->clear();
        syncEditorHighlights();
    } else {
        m_statusStateLabel->setStyleSheet(QString());
        setWindowTitle(titlePrefix);
    }
}

void GmsDebuggerWindow::onLayoutReady(const GmsDebugLayout& layout) {
    m_layout = layout;
    // Close stale tabs from previous session if script list changed
    m_sourceTabBar->clearTabs();
    while (m_sourceStack->count() > 0) {
        QWidget* w = m_sourceStack->widget(0);
        m_sourceStack->removeWidget(w);
        delete w;
    }
    m_openEditors.clear();
    populateResourceTree();
    // Auto-open the first script/event tab so the Source pane is immediately useful (matching GMDebug Class104)
    if (!m_layout.scripts.isEmpty()) {
        openScriptTab(0, true);
    }
    configureDockTabBars();
}

void GmsDebuggerWindow::populateResourceTree() {
    m_resourceTree->clear();
    const auto& skin = SkinManager::instance();
    const QIcon folderIcon = skin.resourceTreeIcon(1);
    const QIcon scriptIcon = skin.resourceTreeIcon(11);
    const QIcon objectIcon = skin.resourceTreeIcon(5);
    const QIcon timelineIcon = skin.resourceTreeIcon(19);
    const QIcon roomIcon = skin.resourceTreeIcon(8);

    auto* scriptsRoot = new QTreeWidgetItem(m_resourceTree, {tr("Scripts")});
    scriptsRoot->setIcon(0, folderIcon);
    scriptsRoot->setData(0, Qt::UserRole, -1);

    auto* timelinesRoot = new QTreeWidgetItem(m_resourceTree, {tr("Time Lines")});
    timelinesRoot->setIcon(0, folderIcon);
    timelinesRoot->setData(0, Qt::UserRole, -1);

    auto* objectsRoot = new QTreeWidgetItem(m_resourceTree, {tr("Objects")});
    objectsRoot->setIcon(0, folderIcon);
    objectsRoot->setData(0, Qt::UserRole, -1);

    auto* ccRoot = new QTreeWidgetItem(m_resourceTree, {tr("Creation Code")});
    ccRoot->setIcon(0, folderIcon);
    ccRoot->setData(0, Qt::UserRole, -1);

    // 1. Scripts
    for (const auto& sc : m_layout.scripts) {
        if (sc.kind == GmsCodeKind::Script) {
            auto* item = new QTreeWidgetItem(scriptsRoot, {sc.displayName});
            item->setIcon(0, scriptIcon);
            item->setData(0, Qt::UserRole, sc.index);
        }
    }

    // 2. Time Lines
    for (const auto& tl : m_layout.timelines) {
        auto* tlItem = new QTreeWidgetItem(timelinesRoot, {tl.name});
        tlItem->setIcon(0, timelineIcon);
        tlItem->setData(0, Qt::UserRole, -1);
        for (int scIdx : tl.scriptIndices) {
            if (scIdx >= 0 && scIdx < m_layout.scripts.size()) {
                auto* stepItem = new QTreeWidgetItem(tlItem, {m_layout.scripts[scIdx].displayName});
                stepItem->setData(0, Qt::UserRole, scIdx);
            }
        }
    }

    // 3. Objects -> Events
    for (const auto& obj : m_layout.objects) {
        if (obj.name.isEmpty()) continue;
        auto* objItem = new QTreeWidgetItem(objectsRoot, {obj.name});
        objItem->setIcon(0, objectIcon);
        objItem->setData(0, Qt::UserRole, -1);
        for (const auto& ev : obj.events) {
            auto* evItem = new QTreeWidgetItem(objItem, {ev.displayName});
            evItem->setData(0, Qt::UserRole, ev.scriptIndex);
        }
    }

    // 4. Room & Instance Creation Code
    for (const auto& rcc : m_layout.roomCreationCodes) {
        auto* rItem = new QTreeWidgetItem(ccRoot, {rcc.roomName});
        rItem->setIcon(0, roomIcon);
        rItem->setData(0, Qt::UserRole, -1);
        for (int scIdx : rcc.scriptIndices) {
            if (scIdx >= 0 && scIdx < m_layout.scripts.size()) {
                auto* cItem = new QTreeWidgetItem(rItem, {m_layout.scripts[scIdx].displayName});
                cItem->setData(0, Qt::UserRole, scIdx);
            }
        }
    }

    scriptsRoot->setExpanded(true);
    objectsRoot->setExpanded(true);
}

CodeEditorWidget* GmsDebuggerWindow::openScriptTab(int scriptIndex, bool focusTab) {
    if (scriptIndex < 0 || scriptIndex >= m_layout.scripts.size()) {
        return nullptr;
    }
    if (auto* existing = m_openEditors.value(scriptIndex, nullptr)) {
        if (focusTab) {
            const int tabIdx = m_sourceStack->indexOf(existing);
            if (tabIdx >= 0) {
                m_sourceTabBar->setCurrentIndex(tabIdx);
                m_sourceStack->setCurrentIndex(tabIdx);
            }
        }
        return existing;
    }

    const auto& sc = m_layout.scripts[scriptIndex];
    auto* ed = new CodeEditorWidget(m_sourceStack);
    ed->configure(m_settings, ProjectDialect::GMS14, CodeLanguage::Gml, nullptr);
    ed->setSyntaxCheckEnabled(false);
    ed->setAutoCompletionEnabled(false);
    ed->setReadOnly(true);
    ed->setExternalBreakpointHandler(true);
    ed->setPlainText(stripSingleTrailingNewline(sc.sourceText));
    ed->setBreakpoints(m_breakpointsByScriptName.value(sc.name));
    ed->setProperty("scriptIndex", scriptIndex);

    connect(ed, &CodeEditorWidget::breakpointToggled, this, [this, scriptIndex](int line1Based) {
        toggleBreakpointOnScriptLine(scriptIndex, line1Based);
    });

    const QString tabTitle = sc.displayName.isEmpty() ? sc.name : sc.displayName;
    const int idx = m_sourceStack->addWidget(ed);
    m_sourceTabBar->addTab(tabTitle);
    m_openEditors.insert(scriptIndex, ed);

    if (focusTab) {
        m_sourceTabBar->setCurrentIndex(idx);
        m_sourceStack->setCurrentIndex(idx);
    }
    syncEditorHighlights();
    return ed;
}

void GmsDebuggerWindow::syncEditorHighlights() {
    for (auto it = m_openEditors.constBegin(); it != m_openEditors.constEnd(); ++it) {
        const int scIdx = it.key();
        CodeEditorWidget* ed = it.value();
        if (!ed) continue;
        ed->setDebugExecutionLine(scIdx == m_execScriptIndex ? m_execLine1Based : -1);
        ed->setDebugStackFrameLine(scIdx == m_stackScriptIndex ? m_stackLine1Based : -1);
    }
}

void GmsDebuggerWindow::toggleBreakpointOnScriptLine(int scriptIndex, int line1Based) {
    if (scriptIndex < 0 || scriptIndex >= m_layout.scripts.size()) return;
    const auto& sc = m_layout.scripts[scriptIndex];
    if (sc.baseAddress == 0 || sc.vmBytecode.isEmpty()) {
        statusBar()->showMessage(tr("This script has no executable VM bytecode."), 2500);
        return;
    }

    int targetLine0 = line1Based - 1;
    uint32_t vmOff = sc.vmAddressForLine(targetLine0);
    if (vmOff == UINT32_MAX) {
        // Snap forward to next executable line within a couple lines if user clicked blank/comment line
        for (int probe = targetLine0 + 1; probe < qMin(targetLine0 + 4, sc.lines.size()); ++probe) {
            if (sc.lines[probe].vmAddress != UINT32_MAX) {
                targetLine0 = probe;
                vmOff = sc.lines[probe].vmAddress;
                break;
            }
        }
    }
    if (vmOff == UINT32_MAX) {
        statusBar()->showMessage(tr("Line %1 has no executable bytecode for a breakpoint.").arg(line1Based), 2500);
        return;
    }

    const int finalLine1 = targetLine0 + 1;
    auto& bpSet = m_breakpointsByScriptName[sc.name];
    const bool enable = !bpSet.contains(finalLine1);
    if (enable) bpSet.insert(finalLine1);
    else bpSet.remove(finalLine1);

    if (auto* ed = m_openEditors.value(scriptIndex, nullptr)) {
        ed->setBreakpoints(bpSet);
    }
    m_client->sendBreakpoints({{sc.baseAddress + vmOff, enable}});
}

void GmsDebuggerWindow::onStatsUpdated(int fps, uint32_t memUsedBytes, uint64_t memFreeBytes) {
    m_statusFpsLabel->setText(tr("Fps: %1").arg(fps));
    QString memStr = tr("Memory Used: %1 K").arg(QString::number(static_cast<double>(memUsedBytes) / 1024.0, 'f', 2));
    if (memFreeBytes != 0) {
        memStr += tr("    Free: %1 MB").arg(QString::number(static_cast<double>(memFreeBytes) / 1048576.0, 'f', 2));
    }
    m_statusMemLabel->setText(memStr);
}

void GmsDebuggerWindow::onDebugOutput(const QString& text) {
    if (text.isEmpty()) return;
    m_outputEdit->moveCursor(QTextCursor::End);
    m_outputEdit->insertPlainText(text);
    m_outputEdit->moveCursor(QTextCursor::End);
}

void GmsDebuggerWindow::onStateUpdated(const GmsDebugSnapshot& snapshot) {
    m_lastSnapshot = snapshot;

    // Refresh instance ID -> object name lookup cache & All Instances tree
    m_instanceObjectNames.clear();
    m_allInstancesTree->clear();
    for (const auto& pair : snapshot.allInstances) {
        const QString objName = m_layout.objectNameForId(static_cast<int>(pair.second));
        m_instanceObjectNames.insert(pair.first, objName);
        auto* item = new QTreeWidgetItem(m_allInstancesTree);
        item->setText(0, QString::number(pair.first));
        item->setText(1, objName.isEmpty() ? QStringLiteral("object#%1").arg(pair.second) : objName);
        item->setData(0, Qt::UserRole, pair.first);
    }

    // Globals
    m_globalsView->setVariables(snapshot.globals);

    if (!snapshot.isPaused) {
        return;
    }

    // Locals & Current Self Instance
    m_localsView->setVariables(snapshot.locals);
    if (snapshot.hasSelfInstance) {
        m_instanceView->setInstance(snapshot.selfInstance);
    } else {
        m_instanceView->clear();
    }

    // Refresh Selected Instance if one was previously picked
    if (m_selectedInstanceId >= 0) {
        m_client->requestInstanceById(static_cast<uint32_t>(m_selectedInstanceId));
    }

    // Call Stack
    m_callStackList->blockSignals(true);
    m_callStackList->clear();
    for (int i = 0; i < snapshot.callStack.size(); ++i) {
        auto* item = new QListWidgetItem(snapshot.callStack[i].formattedLabel(), m_callStackList);
        item->setData(Qt::UserRole, i);
    }
    if (!snapshot.callStack.isEmpty()) {
        m_callStackList->setCurrentRow(0);
    }
    m_callStackList->blockSignals(false);

    // Render States
    m_renderStatesTree->clear();
    for (const auto& rs : snapshot.renderStates) {
        auto* item = new QTreeWidgetItem(m_renderStatesTree, {rs.name, rs.value});
        (void)item;
    }

    // Jump source editor to current execution line
    m_execScriptIndex = snapshot.currentScriptIndex;
    m_execLine1Based = (snapshot.currentLine0Based >= 0) ? (snapshot.currentLine0Based + 1) : -1;
    m_stackScriptIndex = -1;
    m_stackLine1Based = -1;

    if (m_execScriptIndex >= 0) {
        if (CodeEditorWidget* ed = openScriptTab(m_execScriptIndex, true)) {
            if (m_execLine1Based > 0) {
                ed->jumpToLineColumn(m_execLine1Based, 1);
            }
        }
    }
    syncEditorHighlights();

    if (!snapshot.runtimeError.isEmpty()) {
        raise();
        activateWindow();
        QMessageBox::critical(this, tr("Runner Runtime Error"), snapshot.runtimeError);
    }
}

void GmsDebuggerWindow::onInstanceFetched(uint32_t instanceId, const GmsDebugInstance& instance) {
    m_globalsView->handleInstanceFetched(instanceId, instance);
    m_localsView->handleInstanceFetched(instanceId, instance);
    m_instanceView->handleInstanceFetched(instanceId, instance);
    m_selectedInstView->handleInstanceFetched(instanceId, instance);

    if (static_cast<int>(instanceId) == m_selectedInstanceId) {
        m_selectedInstView->setInstance(instance);
    }
}

void GmsDebuggerWindow::onInstanceByAddrFetched(uint64_t instancePtr, const GmsDebugInstance& instance) {
    m_globalsView->handleInstanceByAddrFetched(instancePtr, instance);
    m_localsView->handleInstanceByAddrFetched(instancePtr, instance);
    m_instanceView->handleInstanceByAddrFetched(instancePtr, instance);
    m_selectedInstView->handleInstanceByAddrFetched(instancePtr, instance);
}

void GmsDebuggerWindow::onArrayFetched(const GmsDebugArrayData& data) {
    m_globalsView->handleArrayFetched(data);
    m_localsView->handleArrayFetched(data);
    m_instanceView->handleArrayFetched(data);
    m_selectedInstView->handleArrayFetched(data);
}

void GmsDebuggerWindow::onDsFetched(const GmsDebugDsData& data) {
    m_globalsView->handleDsFetched(data);
    m_localsView->handleDsFetched(data);
    m_instanceView->handleDsFetched(data);
    m_selectedInstView->handleDsFetched(data);
}

void GmsDebuggerWindow::onSelectedInstanceChanged(int instanceId) {
    m_selectedInstanceId = instanceId;
    if (instanceId >= 0) {
        m_dockSelectedInst->show();
        m_dockSelectedInst->raise();
    } else {
        m_selectedInstView->clear();
        statusBar()->showMessage(tr("No instance found under cursor."), 2500);
    }
}

void GmsDebuggerWindow::onProfilerUpdated(const GmsProfilerSnapshot& snapshot) {
    m_lastProfiler = snapshot;
    rebuildProfilerTree();
}

void GmsDebuggerWindow::onConnectionError(const QString& message) {
    statusBar()->showMessage(message, 5000);
}

void GmsDebuggerWindow::onResourceItemActivated(QTreeWidgetItem* item, int /*column*/) {
    if (!item) return;
    const int scIdx = item->data(0, Qt::UserRole).toInt();
    if (scIdx >= 0) {
        openScriptTab(scIdx, true);
    }
}

void GmsDebuggerWindow::onCallStackSelectionChanged() {
    QListWidgetItem* cur = m_callStackList->currentItem();
    if (!cur) return;
    const int frameIdx = cur->data(Qt::UserRole).toInt();
    if (frameIdx < 0 || frameIdx >= m_lastSnapshot.callStack.size()) return;

    const auto& frame = m_lastSnapshot.callStack[frameIdx];
    m_localsView->setVariables(frame.locals);
    if (frame.scriptIndex >= 0) {
        if (frameIdx == 0) {
            m_stackScriptIndex = -1;
            m_stackLine1Based = -1;
        } else {
            m_stackScriptIndex = frame.scriptIndex;
            m_stackLine1Based = frame.line0Based + 1;
        }
        if (CodeEditorWidget* ed = openScriptTab(frame.scriptIndex, true)) {
            ed->jumpToLineColumn(frame.line0Based + 1, 1);
        }
        syncEditorHighlights();
    }
}

void GmsDebuggerWindow::onAllInstancesItemActivated(QTreeWidgetItem* item, int /*column*/) {
    if (!item) return;
    const uint32_t instId = item->data(0, Qt::UserRole).toUInt();
    m_selectedInstanceId = static_cast<int>(instId);
    m_dockSelectedInst->show();
    m_dockSelectedInst->raise();
    m_client->requestInstanceById(instId);
}

void GmsDebuggerWindow::onSourceTabCloseRequested(int index) {
    if (index < 0 || index >= m_sourceStack->count()) return;
    QWidget* w = m_sourceStack->widget(index);
    if (!w) return;
    const int scIdx = w->property("scriptIndex").toInt();
    m_openEditors.remove(scIdx);
    m_sourceStack->removeWidget(w);
    m_sourceTabBar->removeTab(index);
    delete w;
    if (m_sourceTabBar->currentIndex() >= 0 && m_sourceTabBar->currentIndex() < m_sourceStack->count()) {
        m_sourceStack->setCurrentIndex(m_sourceTabBar->currentIndex());
    }
}

void GmsDebuggerWindow::onSourceTabContextMenu(const QPoint& pos) {
    const int tabIdx = m_sourceTabBar->currentIndex();
    if (tabIdx < 0) return;

    QMenu menu(this);
    menu.addAction(tr("Close Tab"), this, [this, tabIdx]() { onSourceTabCloseRequested(tabIdx); });
    menu.addAction(tr("Close All Other Tabs"), this, [this, tabIdx]() {
        QWidget* keep = m_sourceStack->widget(tabIdx);
        for (int i = m_sourceStack->count() - 1; i >= 0; --i) {
            if (m_sourceStack->widget(i) != keep) {
                onSourceTabCloseRequested(i);
            }
        }
    });
    menu.exec(m_sourceTabBar->mapToGlobal(pos));
}

void GmsDebuggerWindow::onToggleBreakpointCurrentLine() {
    auto* ed = qobject_cast<CodeEditorWidget*>(m_sourceStack->currentWidget());
    if (!ed) return;
    const int scIdx = ed->property("scriptIndex").toInt();
    const int line1 = ed->textCursor().blockNumber() + 1;
    toggleBreakpointOnScriptLine(scIdx, line1);
}

void GmsDebuggerWindow::onToggleRealtimeUpdate(bool checked) {
    m_actRealtime->setIcon(makeDebuggerIcon(checked ? "realtime_on" : "realtime_off"));
    m_actRealtime->setToolTip(checked
                                  ? tr("Turn off realtime updates")
                                  : tr("Turn on realtime updates for Globals and All Instances while running"));
    m_client->setRealtimeUpdate(checked);
}

void GmsDebuggerWindow::onToggleProfilerRecord() {
    m_profRecording = m_profRecordBtn->isChecked();
    m_profRecordBtn->setText(m_profRecording ? tr("Stop") : tr("Record"));
    m_client->setProfilerRecording(m_profRecording, m_profMaxSpeed);
}

void GmsDebuggerWindow::onProfilerFilterChanged() {
    rebuildProfilerTree();
}

void GmsDebuggerWindow::rebuildProfilerTree() {
    const int filterMode = m_profFilterCombo ? m_profFilterCombo->currentIndex() : 0; // 0=GML, 1=Engine, 2=Combined
    const float totalMs = (filterMode == 0) ? m_lastProfiler.stepTimeTotalMs : m_lastProfiler.frameTimeTotalMs;
    const uint32_t frames = m_lastProfiler.frameCount;

    if (m_profSummaryLabel) {
        const QString countLbl = (filterMode == 0) ? tr("Steps: %1").arg(frames) : tr("Frames: %1").arg(frames);
        const QString timeLbl = m_profShowAverage
                                    ? tr("Avg ms: %1").arg(frames > 0 ? QString::number(totalMs / frames, 'f', 2) : QStringLiteral("0"))
                                    : tr("Total ms: %1").arg(static_cast<int>(totalMs));
        m_profSummaryLabel->setText(countLbl + QStringLiteral("   ") + timeLbl);
    }

    m_profTree->setSortingEnabled(false);
    m_profTree->clear();

    const double denomUs = static_cast<double>(totalMs) * 1000.0;

    std::function<void(const GmsProfilerNode&, QTreeWidgetItem*)> addNode =
        [&](const GmsProfilerNode& node, QTreeWidgetItem* parentItem) {
            const bool include = (filterMode == 2) ||
                                 (filterMode == 0 && !node.isEngine) ||
                                 (filterMode == 1 && node.isEngine);
            QTreeWidgetItem* nextParent = parentItem;
            if (include) {
                auto* item = parentItem ? new QTreeWidgetItem(parentItem) : new QTreeWidgetItem(m_profTree);
                item->setText(0, node.name);
                const double timeVal = (m_profShowAverage && frames > 0)
                                           ? (static_cast<double>(node.timeUs) / frames)
                                           : static_cast<double>(node.timeUs);
                const double callsVal = (m_profShowAverage && frames > 0)
                                            ? (static_cast<double>(node.calls) / frames)
                                            : static_cast<double>(node.calls);
                const double pct = (denomUs > 0.0) ? (static_cast<double>(node.timeUs) * 100.0 / denomUs) : 0.0;
                item->setData(1, Qt::DisplayRole, m_profShowAverage ? std::round(timeVal * 10.0) / 10.0 : static_cast<qulonglong>(node.timeUs));
                item->setData(2, Qt::DisplayRole, m_profShowAverage ? std::round(callsVal * 100.0) / 100.0 : static_cast<uint>(node.calls));
                item->setText(3, QStringLiteral("%1%").arg(pct, 0, 'f', 2));
                item->setData(0, Qt::UserRole, (!node.isEngine && node.id >= 100000u) ? static_cast<int>(node.id - 100000u) : -1);
                nextParent = item;
            }
            for (const auto& child : node.children) {
                addNode(child, nextParent);
            }
        };

    for (const auto& root : m_lastProfiler.roots) {
        addNode(root, nullptr);
    }
    m_profTree->setSortingEnabled(true);
    m_profTree->expandAll();
}

} // namespace gmide

#include "GmsDebuggerWindow.moc"

#include "ui/editors/PathEditorForm.h"
#include "skin/VclWindowFrame.h"
#include "skin/SkinManager.h"
#include "ui/dialogs/KeyBindingsRuntime.h"
#include "ui/editors/DnDActionWidgets.h"
#include "ui/editors/ImageProcessing.h"

#include <QAction>
#include <QCheckBox>
#include <QDoubleValidator>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QStatusBar>
#include <QToolBar>
#include <QVBoxLayout>
#include <QtMath>
#include <cmath>

namespace gmide {

namespace {

class PathDivider : public QWidget {
public:
    explicit PathDivider(QWidget* parent = nullptr) : QWidget(parent) { setFixedWidth(3); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), SkinManager::instance().isDarkSkin() ? QColor(33, 33, 33) : QColor(200, 200, 200));
    }
};

// Exact GameMaker quadratic B-spline subdivision for smooth paths (kind == 1)
QVector<QPointF> evaluatePathPolyline(const PathResource& path) {
    const int n = path.points.size();
    QVector<QPointF> pts;
    if (n == 0) return pts;
    pts.reserve(n + 1);
    for (const auto& pt : path.points) {
        pts.append(QPointF(pt.x, pt.y));
    }
    if (n == 1) return pts;

    if (path.kind == 0 || n == 2) {
        if (path.closed && n >= 2) pts.append(pts.first());
        return pts;
    }

    const int steps = qBound(1, path.precision, 8);
    QVector<QPointF> out;
    const int segCount = path.closed ? n : (n - 2);
    if (!path.closed) {
        out.append(pts.first());
    }
    for (int i = 0; i < segCount; ++i) {
        const QPointF p0 = pts[i];
        const QPointF p1 = pts[(i + 1) % n];
        const QPointF p2 = pts[(i + 2) % n];
        const QPointF a = (i == 0 && !path.closed) ? p0 : (p0 + p1) * 0.5;
        const QPointF b = p1;
        const QPointF c = (i == segCount - 1 && !path.closed) ? p2 : (p1 + p2) * 0.5;
        for (int s = 0; s <= steps; ++s) {
            const double t = double(s) / double(steps);
            const double u = 1.0 - t;
            const QPointF q = u * u * a + 2.0 * u * t * b + t * t * c;
            if (out.isEmpty() || out.last() != q) out.append(q);
        }
    }
    if (path.closed && !out.isEmpty()) {
        out.append(out.first());
    }
    return out;
}

double computePolylineLength(const QVector<QPointF>& poly) {
    double total = 0.0;
    for (int i = 1; i < poly.size(); ++i) {
        total += std::hypot(poly[i].x() - poly[i - 1].x(), poly[i].y() - poly[i - 1].y());
    }
    return total;
}

QColor bgrToQColor(quint32 bgr) {
    return QColor(int(bgr & 0xFFu), int((bgr >> 8) & 0xFFu), int((bgr >> 16) & 0xFFu));
}

} // namespace

// ============================================================================
// Interactive Path Canvas with Room Underlay, Snap Grid & Point Dragging
// ============================================================================
class PathEditorForm::PathCanvas : public QWidget {
public:
    PathCanvas(PathResource* path, const Project* project, bool* showGrid, QWidget* parent = nullptr)
        : QWidget(parent), m_path(path), m_project(project), m_showGrid(showGrid) {
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
    }

    void setSelectedIndex(int idx) { m_selected = idx; update(); }
    int selectedIndex() const { return m_selected; }
    void setRoomOverlay(const RoomResource* room) { m_room = room; update(); }
    void panBy(int dx, int dy) { m_viewX += dx; m_viewY += dy; update(); }
    void setViewOffset(int vx, int vy) { m_viewX = vx; m_viewY = vy; update(); }
    QPoint viewOffset() const { return QPoint(m_viewX, m_viewY); }

    std::function<void()> onBeforeMutate;
    std::function<void(int)> onPointsChanged;
    std::function<void(int)> onSelectionChanged;
    std::function<void(const QPointF&)> onMouseMoved;

protected:
    QPointF screenToWorld(const QPoint& pt) const {
        return QPointF(pt.x() + m_viewX, pt.y() + m_viewY);
    }

    QPointF snapWorld(const QPointF& w, bool ignoreSnap) const {
        if (ignoreSnap || !m_path) return QPointF(qRound(w.x()), qRound(w.y()));
        const int hs = qMax(1, m_path->hSnap);
        const int vs = qMax(1, m_path->vSnap);
        return QPointF(qRound(w.x() / hs) * hs, qRound(w.y() / vs) * vs);
    }

    int hitTestPoint(const QPoint& screenPos) const {
        if (!m_path) return -1;
        for (int i = m_path->points.size() - 1; i >= 0; --i) {
            const double sx = m_path->points[i].x - m_viewX;
            const double sy = m_path->points[i].y - m_viewY;
            if (std::hypot(screenPos.x() - sx, screenPos.y() - sy) <= 7.0) {
                return i;
            }
        }
        return -1;
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const bool dark = SkinManager::instance().isDarkSkin();
        p.fillRect(rect(), dark ? QColor(36, 36, 36) : QColor(192, 192, 192));

        // Optional Room Background Overlay
        if (m_room) {
            const QRect roomRect(-m_viewX, -m_viewY, m_room->width, m_room->height);
            if (m_room->showBgColor) {
                p.fillRect(roomRect, bgrToQColor(m_room->bgColor));
            }
            if (m_project) {
                for (int i = 0; i < 8; ++i) {
                    const auto& bg = m_room->backgrounds[i];
                    if (!bg.visible || bg.foreground || bg.bgName.isEmpty()) continue;
                    if (const auto* bgRes = m_project->backgrounds.findByName(bg.bgName)) {
                        if (!bgRes->image.isNull()) {
                            p.drawImage(bg.x - m_viewX, bg.y - m_viewY, bgRes->image);
                        }
                    }
                }
                for (const auto& inst : m_room->instances) {
                    const auto* obj = m_project->objects.findByName(inst.objName);
                    if (obj && !obj->spriteName.isEmpty()) {
                        if (const auto* spr = m_project->sprites.findByName(obj->spriteName)) {
                            if (!spr->frames.isEmpty()) {
                                p.drawImage(inst.x - spr->originX - m_viewX,
                                            inst.y - spr->originY - m_viewY,
                                            spr->frames.first());
                            }
                        }
                    }
                }
            }
            p.setPen(QPen(QColor(255, 255, 255, 160), 1, Qt::DashLine));
            p.drawRect(roomRect);
        }

        // Snap Grid
        if (m_showGrid && *m_showGrid && m_path) {
            const int hs = qMax(4, m_path->hSnap);
            const int vs = qMax(4, m_path->vSnap);
            p.setRenderHint(QPainter::Antialiasing, false);
            p.setPen(dark ? QColor(58, 58, 58) : QColor(160, 160, 160));
            const int startX = -(m_viewX % hs);
            const int startY = -(m_viewY % vs);
            for (int x = startX; x < width(); x += hs) {
                if (x >= 0) p.drawLine(x, 0, x, height());
            }
            for (int y = startY; y < height(); y += vs) {
                if (y >= 0) p.drawLine(0, y, width(), y);
            }
            // Origin axes (0, 0)
            p.setPen(dark ? QColor(90, 90, 90) : QColor(110, 110, 110));
            if (-m_viewX >= 0 && -m_viewX < width()) p.drawLine(-m_viewX, 0, -m_viewX, height());
            if (-m_viewY >= 0 && -m_viewY < height()) p.drawLine(0, -m_viewY, width(), -m_viewY);
            p.setRenderHint(QPainter::Antialiasing, true);
        }

        if (!m_path || m_path->points.isEmpty()) return;

        // Evaluated curve/polyline
        const QVector<QPointF> poly = evaluatePathPolyline(*m_path);
        if (poly.size() >= 2) {
            QPolygonF screenPoly;
            screenPoly.reserve(poly.size());
            for (const QPointF& wp : poly) {
                screenPoly.append(QPointF(wp.x() - m_viewX, wp.y() - m_viewY));
            }
            p.setPen(QPen(Qt::black, 3));
            p.drawPolyline(screenPoly);
            p.setPen(QPen(QColor(255, 255, 128), 1.5));
            p.drawPolyline(screenPoly);

            // Direction arrow near start segment
            const QPointF a = screenPoly[0];
            const QPointF b = screenPoly[1];
            const double ang = std::atan2(b.y() - a.y(), b.x() - a.x());
            const QPointF mid = (a + b) * 0.5;
            QPolygonF arrow;
            arrow << mid
                  << QPointF(mid.x() - 8.0 * std::cos(ang - 0.45), mid.y() - 8.0 * std::sin(ang - 0.45))
                  << QPointF(mid.x() - 8.0 * std::cos(ang + 0.45), mid.y() - 8.0 * std::sin(ang + 0.45));
            p.setPen(Qt::black);
            p.setBrush(QColor(110, 220, 70));
            p.drawPolygon(arrow);
        }

        // Control vertices (point 0 = green square, selected = red circle, others = blue circles)
        for (int i = 0; i < m_path->points.size(); ++i) {
            const QPointF sp(m_path->points[i].x - m_viewX, m_path->points[i].y - m_viewY);
            const bool isSel = (i == m_selected);
            p.setPen(QPen(Qt::black, 1));
            if (i == 0) {
                p.setBrush(isSel ? QColor(255, 60, 60) : QColor(60, 210, 60));
                p.drawRect(QRectF(sp.x() - 5, sp.y() - 5, 10, 10));
            } else {
                p.setBrush(isSel ? QColor(255, 60, 60) : QColor(80, 150, 255));
                p.drawEllipse(sp, isSel ? 5.0 : 4.0, isSel ? 5.0 : 4.0);
            }
        }
    }

    void mousePressEvent(QMouseEvent* e) override {
        if (!m_path) return;
        if (e->button() == Qt::MiddleButton) {
            m_panning = true;
            m_panStart = e->pos();
            m_panOrig = QPoint(m_viewX, m_viewY);
            setCursor(Qt::ClosedHandCursor);
            return;
        }
        if (e->button() == Qt::RightButton) {
            const int hit = hitTestPoint(e->pos());
            if (hit >= 0) {
                if (onBeforeMutate) onBeforeMutate();
                m_path->points.removeAt(hit);
                const int nextSel = qMin(hit, m_path->points.size() - 1);
                m_selected = nextSel;
                if (onPointsChanged) onPointsChanged(nextSel);
                update();
            }
            return;
        }
        if (e->button() == Qt::LeftButton) {
            const int hit = hitTestPoint(e->pos());
            if (hit >= 0) {
                m_selected = hit;
                m_draggingPoint = true;
                m_pushedDragUndo = false;
                if (onSelectionChanged) onSelectionChanged(hit);
                update();
            } else {
                const bool ignoreSnap = (e->modifiers() & Qt::AltModifier);
                const QPointF wp = snapWorld(screenToWorld(e->pos()), ignoreSnap);
                if (onBeforeMutate) onBeforeMutate();
                PathPoint pt;
                pt.x = wp.x();
                pt.y = wp.y();
                pt.speed = 100.0;
                int insIdx = m_path->points.size();
                if ((e->modifiers() & Qt::ShiftModifier) && m_selected >= 0 && m_selected < m_path->points.size()) {
                    insIdx = m_selected + 1;
                    m_path->points.insert(insIdx, pt);
                } else {
                    m_path->points.append(pt);
                }
                m_selected = insIdx;
                m_draggingPoint = true;
                m_pushedDragUndo = true;
                if (onPointsChanged) onPointsChanged(insIdx);
                update();
            }
        }
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        if (m_panning) {
            const QPoint delta = e->pos() - m_panStart;
            m_viewX = m_panOrig.x() - delta.x();
            m_viewY = m_panOrig.y() - delta.y();
            update();
            if (onMouseMoved) onMouseMoved(screenToWorld(e->pos()));
            return;
        }
        const QPointF w = screenToWorld(e->pos());
        if (m_draggingPoint && m_path && m_selected >= 0 && m_selected < m_path->points.size()) {
            if (!m_pushedDragUndo) {
                if (onBeforeMutate) onBeforeMutate();
                m_pushedDragUndo = true;
            }
            const bool ignoreSnap = (e->modifiers() & Qt::AltModifier);
            const QPointF snapped = snapWorld(w, ignoreSnap);
            m_path->points[m_selected].x = snapped.x();
            m_path->points[m_selected].y = snapped.y();
            if (onPointsChanged) onPointsChanged(m_selected);
            update();
        }
        if (onMouseMoved) onMouseMoved(w);
    }

    void mouseReleaseEvent(QMouseEvent* e) override {
        if (e->button() == Qt::MiddleButton && m_panning) {
            m_panning = false;
            unsetCursor();
        }
        if (e->button() == Qt::LeftButton) {
            m_draggingPoint = false;
        }
    }

private:
    PathResource* m_path = nullptr;
    const Project* m_project = nullptr;
    const RoomResource* m_room = nullptr;
    bool* m_showGrid = nullptr;
    int m_selected = -1;
    int m_viewX = 0;
    int m_viewY = 0;
    bool m_draggingPoint = false;
    bool m_pushedDragUndo = false;
    bool m_panning = false;
    QPoint m_panStart;
    QPoint m_panOrig;
};

// ============================================================================
// PathEditorForm Implementation (exact TPathForm.json 787x430)
// ============================================================================
PathEditorForm::PathEditorForm(const QString& resourceKey,
                               const PathResource& path,
                               const Project* project,
                               const AppSettings& settings,
                               QWidget* parent)
    : ResourceEditorWindow(resourceKey, parent),
      m_originalName(path.name),
      m_working(path),
      m_project(project),
      m_settings(settings) {
    setWindowTitle(tr("Path Properties: %1").arg(path.name));
    resize(787, 430);
    setMinimumSize(600, 420);

    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    const QString flatEdit = dark
        ? QStringLiteral("QLineEdit { background-color: #212121; color: #FFFFFF; border: 1px solid #303030; padding: 0px 3px; }")
        : QStringLiteral("QLineEdit { padding: 0px 2px; }");

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    // --- Exact ToolBar1 (Height=28) with exact DFM ImageIndex icons ---
    auto* tb = new QToolBar(this);
    tb->setIconSize(QSize(16, 16));
    tb->setFixedHeight(28);
    tb->setMovable(false);

    tb->addAction(skin.toolbarIcon(18), tr("OK"), this, &ResourceEditorWindow::acceptAndClose);
    tb->addSeparator();
    m_actUndo = tb->addAction(skin.toolbarIcon(4), tr("Undo"), this, &PathEditorForm::undo);
    m_actUndo->setEnabled(false);
    tb->addSeparator();
    tb->addAction(skin.toolbarIcon(47), tr("Clear"), this, &PathEditorForm::onClearPath);
    tb->addAction(skin.toolbarIcon(76), tr("Reverse"), this, &PathEditorForm::onReversePath);
    tb->addAction(skin.toolbarIcon(86), tr("Shift"), this, &PathEditorForm::onShiftPath);
    tb->addAction(skin.toolbarIcon(83), tr("Mirror"), this, &PathEditorForm::onMirrorPath);
    tb->addAction(skin.toolbarIcon(82), tr("Flip"), this, &PathEditorForm::onFlipPath);
    tb->addAction(skin.toolbarIcon(84), tr("Rotate"), this, &PathEditorForm::onRotatePath);
    tb->addAction(skin.toolbarIcon(87), tr("Scale"), this, &PathEditorForm::onScalePath);
    tb->addSeparator();
    tb->addAction(skin.toolbarIcon(20), tr("View Left"),   this, [this]() { m_canvas->panBy(-64, 0); updateStatus(); });
    tb->addAction(skin.toolbarIcon(21), tr("View Right"),  this, [this]() { m_canvas->panBy(64, 0);  updateStatus(); });
    tb->addAction(skin.toolbarIcon(22), tr("View Top"),    this, [this]() { m_canvas->panBy(0, -64); updateStatus(); });
    tb->addAction(skin.toolbarIcon(19), tr("View Bottom"), this, [this]() { m_canvas->panBy(0, 64);  updateStatus(); });
    tb->addAction(skin.toolbarIcon(93), tr("Center"),      this, &PathEditorForm::onCenterView);
    tb->addSeparator();

    auto* sxLbl = new QLabel(tr("  Snap X: "), tb);
    tb->addWidget(sxLbl);
    m_hSnapEdit = new QLineEdit(QString::number(m_working.hSnap), tb);
    m_hSnapEdit->setFixedSize(32, 20);
    m_hSnapEdit->setValidator(new QIntValidator(1, 999, m_hSnapEdit));
    m_hSnapEdit->setStyleSheet(flatEdit);
    tb->addWidget(m_hSnapEdit);

    auto* syLbl = new QLabel(tr("  Snap Y: "), tb);
    tb->addWidget(syLbl);
    m_vSnapEdit = new QLineEdit(QString::number(m_working.vSnap), tb);
    m_vSnapEdit->setFixedSize(32, 20);
    m_vSnapEdit->setValidator(new QIntValidator(1, 999, m_vSnapEdit));
    m_vSnapEdit->setStyleSheet(flatEdit);
    tb->addWidget(m_vSnapEdit);
    tb->addSeparator();

    auto* gridAct = tb->addAction(skin.toolbarIcon(25), tr("Toggle Grid"));
    gridAct->setCheckable(true);
    gridAct->setChecked(true);
    connect(gridAct, &QAction::toggled, this, [this](bool on) { m_showGrid = on; m_canvas->update(); });
    tb->addSeparator();

    m_roomBgBtn = new QPushButton(tr("< Select Room Background >"), tb);
    m_roomBgBtn->setFixedSize(156, 22);
    tb->addWidget(m_roomBgBtn);
    connect(m_roomBgBtn, &QPushButton::clicked, this, [this]() {
        QMenu menu(this);
        populateResourcePickerMenu(&menu, m_project, ResourceCategory::Rooms, true, tr("<no room>"),
            [this](const QString& rn) { selectRoomBackground(rn); });
        menu.exec(m_roomBgBtn->mapToGlobal(QPoint(0, m_roomBgBtn->height())));
    });

    outer->addWidget(tb, 0);

    // --- Body Row: Left Panel1 (174px) | 3px Divider | Right Panel2 (Canvas + StatusBar) ---
    auto* body = new QWidget(this);
    auto* bodyLay = new QHBoxLayout(body);
    bodyLay->setContentsMargins(0, 0, 0, 0);
    bodyLay->setSpacing(0);

    auto* panel1 = new QWidget(body);
    panel1->setFixedWidth(174);
    panel1->setMinimumHeight(402);

    auto* nameLbl = new QLabel(tr("&Name:"), panel1);
    nameLbl->setGeometry(8, 10, 36, 15);
    m_nameEdit = new QLineEdit(m_working.name, panel1);
    m_nameEdit->setGeometry(48, 8, 121, 19);
    m_nameEdit->setStyleSheet(flatEdit);
    nameLbl->setBuddy(m_nameEdit);

    m_pointList = new QListWidget(panel1);
    m_pointList->setGeometry(10, 41, 159, 169);

    auto* xLbl = new QLabel(tr("&X:"), panel1);   xLbl->setGeometry(8, 218, 20, 15);
    auto* yLbl = new QLabel(tr("&Y:"), panel1);   yLbl->setGeometry(8, 249, 20, 15);
    auto* spLbl = new QLabel(tr("s&p:"), panel1); spLbl->setGeometry(8, 281, 20, 15);

    auto mkNumEdit = [&](int y) {
        auto* e = new QLineEdit(QStringLiteral("0"), panel1);
        e->setGeometry(31, y, 49, 19);
        e->setValidator(new QDoubleValidator(-1000000.0, 1000000.0, 2, e));
        e->setStyleSheet(flatEdit);
        return e;
    };
    m_xEdit  = mkNumEdit(216);
    m_yEdit  = mkNumEdit(247);
    m_spEdit = mkNumEdit(280);
    m_spEdit->setText(QStringLiteral("100"));
    xLbl->setBuddy(m_xEdit);
    yLbl->setBuddy(m_yEdit);
    spLbl->setBuddy(m_spEdit);

    auto* addBtn = new QPushButton(tr("&Add"), panel1);
    addBtn->setGeometry(104, 216, 65, 25);
    auto* insBtn = new QPushButton(tr("&Insert"), panel1);
    insBtn->setGeometry(104, 248, 65, 25);
    auto* delBtn = new QPushButton(tr("&Delete"), panel1);
    delBtn->setGeometry(104, 280, 65, 25);

    auto* kindGrp = new QGroupBox(tr(" Connection Kind "), panel1);
    kindGrp->setGeometry(8, 312, 99, 57);
    m_straightRad = new QRadioButton(tr("&Straight lines"), kindGrp);
    m_straightRad->setGeometry(8, 16, 86, 17);
    m_smoothRad = new QRadioButton(tr("S&mooth curve"), kindGrp);
    m_smoothRad->setGeometry(8, 35, 86, 17);
    m_straightRad->setChecked(m_working.kind == 0);
    m_smoothRad->setChecked(m_working.kind != 0);

    m_closedCheck = new QCheckBox(tr("Closed"), panel1);
    m_closedCheck->setChecked(m_working.closed);
    m_closedCheck->setGeometry(112, 328, 58, 17);

    auto* precLbl = new QLabel(tr("P&recision:"), panel1);
    precLbl->setGeometry(8, 378, 52, 15);
    m_precEdit = new QLineEdit(QString::number(m_working.precision), panel1);
    m_precEdit->setGeometry(64, 376, 41, 19);
    m_precEdit->setValidator(new QIntValidator(1, 8, m_precEdit));
    m_precEdit->setStyleSheet(flatEdit);
    precLbl->setBuddy(m_precEdit);

    bodyLay->addWidget(panel1, 0);
    bodyLay->addWidget(new PathDivider(body), 0);

    // Right Panel2: Canvas + StatusBar1
    auto* rightPanel = new QWidget(body);
    auto* rLay = new QVBoxLayout(rightPanel);
    rLay->setContentsMargins(0, 0, 0, 0);
    rLay->setSpacing(0);

    m_canvas = new PathCanvas(&m_working, m_project, &m_showGrid, rightPanel);
    m_canvas->onBeforeMutate = [this]() { pushUndo(); };
    m_canvas->onPointsChanged = [this](int sel) {
        setDirty(true);
        refreshPointList(sel);
    };
    m_canvas->onSelectionChanged = [this](int sel) {
        m_syncing = true;
        m_pointList->setCurrentRow(sel);
        m_syncing = false;
        syncPointEditsFromSelection();
    };
    m_canvas->onMouseMoved = [this](const QPointF& w) { updateStatus(w); };
    rLay->addWidget(m_canvas, 1);

    m_statusBar = new QStatusBar(rightPanel);
    m_statusBar->setFixedHeight(20);
    m_sbPos = new QLabel(m_statusBar);
    m_sbPos->setMinimumWidth(140);
    m_sbInfo = new QLabel(m_statusBar);
    m_statusBar->addWidget(m_sbPos);
    m_statusBar->addWidget(m_sbInfo, 1);
    rLay->addWidget(m_statusBar, 0);

    bodyLay->addWidget(rightPanel, 1);
    outer->addWidget(body, 1);

    // Wire signals
    connect(m_nameEdit, &QLineEdit::textEdited, this, [this]() { setDirty(true); });
    connect(m_hSnapEdit, &QLineEdit::textEdited, this, [this](const QString& s) {
        m_working.hSnap = qBound(1, s.toInt(), 999); setDirty(true); m_canvas->update();
    });
    connect(m_vSnapEdit, &QLineEdit::textEdited, this, [this](const QString& s) {
        m_working.vSnap = qBound(1, s.toInt(), 999); setDirty(true); m_canvas->update();
    });

    connect(m_pointList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (m_syncing) return;
        m_canvas->setSelectedIndex(row);
        syncPointEditsFromSelection();
    });

    auto applyCoordEdit = [this]() {
        if (m_syncing) return;
        const int r = m_pointList->currentRow();
        if (r < 0 || r >= m_working.points.size()) return;
        m_working.points[r].x = m_xEdit->text().toDouble();
        m_working.points[r].y = m_yEdit->text().toDouble();
        m_working.points[r].speed = qMax(0.0, m_spEdit->text().toDouble());
        setDirty(true);
        refreshPointList(r);
    };
    connect(m_xEdit,  &QLineEdit::editingFinished, this, applyCoordEdit);
    connect(m_yEdit,  &QLineEdit::editingFinished, this, applyCoordEdit);
    connect(m_spEdit, &QLineEdit::editingFinished, this, applyCoordEdit);

    connect(addBtn, &QPushButton::clicked, this, &PathEditorForm::onAddPoint);
    connect(insBtn, &QPushButton::clicked, this, &PathEditorForm::onInsertPoint);
    connect(delBtn, &QPushButton::clicked, this, &PathEditorForm::onDeletePoint);

    connect(m_straightRad, &QRadioButton::toggled, this, [this](bool on) {
        if (on) { m_working.kind = 0; setDirty(true); m_canvas->update(); updateStatus(); }
    });
    connect(m_smoothRad, &QRadioButton::toggled, this, [this](bool on) {
        if (on) { m_working.kind = 1; setDirty(true); m_canvas->update(); updateStatus(); }
    });
    connect(m_closedCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_working.closed = on; setDirty(true); m_canvas->update(); updateStatus();
    });
    connect(m_precEdit, &QLineEdit::textEdited, this, [this](const QString& s) {
        m_working.precision = qBound(1, s.toInt(), 8); setDirty(true); m_canvas->update(); updateStatus();
    });

    if (!m_working.backRoomName.isEmpty()) {
        selectRoomBackground(m_working.backRoomName);
    }
    refreshPointList(m_working.points.isEmpty() ? -1 : 0);
    KeyBindingsRuntime::instance().autoBindFormAnchors(QStringLiteral("PathForm"), this);
}

QSize PathEditorForm::sizeHint() const {
    return QSize(787, 430);
}

void PathEditorForm::pushUndo() {
    m_undoStack.append(m_working.points);
    if (m_undoStack.size() > 32) m_undoStack.removeFirst();
    m_actUndo->setEnabled(true);
}

void PathEditorForm::undo() {
    if (m_undoStack.isEmpty()) return;
    m_working.points = m_undoStack.takeLast();
    m_actUndo->setEnabled(!m_undoStack.isEmpty());
    setDirty(true);
    refreshPointList(m_working.points.isEmpty() ? -1 : 0);
}

void PathEditorForm::refreshPointList(int selectRow) {
    m_syncing = true;
    m_pointList->clear();
    for (const auto& pt : m_working.points) {
        m_pointList->addItem(QStringLiteral("(%1,%2) sp: %3")
                                 .arg(qRound(pt.x)).arg(qRound(pt.y)).arg(qRound(pt.speed)));
    }
    if (selectRow >= 0 && selectRow < m_pointList->count()) {
        m_pointList->setCurrentRow(selectRow);
        m_canvas->setSelectedIndex(selectRow);
    } else if (m_pointList->count() > 0) {
        m_pointList->setCurrentRow(0);
        m_canvas->setSelectedIndex(0);
    } else {
        m_canvas->setSelectedIndex(-1);
    }
    m_syncing = false;
    syncPointEditsFromSelection();
    m_canvas->update();
    updateStatus();
}

void PathEditorForm::syncPointEditsFromSelection() {
    m_syncing = true;
    const int r = m_pointList->currentRow();
    if (r >= 0 && r < m_working.points.size()) {
        m_xEdit->setText(QString::number(qRound(m_working.points[r].x)));
        m_yEdit->setText(QString::number(qRound(m_working.points[r].y)));
        m_spEdit->setText(QString::number(qRound(m_working.points[r].speed)));
    }
    m_syncing = false;
}

void PathEditorForm::updateStatus(const QPointF& mouseWorld) {
    if (mouseWorld.x() > -1e8) {
        m_sbPos->setText(tr(" X: %1   Y: %2").arg(qRound(mouseWorld.x())).arg(qRound(mouseWorld.y())));
    }
    const double len = computePolylineLength(evaluatePathPolyline(m_working));
    m_sbInfo->setText(tr(" Points: %1   Length: %2 px").arg(m_working.points.size()).arg(len, 0, 'f', 1));
}

void PathEditorForm::selectRoomBackground(const QString& roomName) {
    m_working.backRoomName = roomName;
    if (roomName.isEmpty() || !m_project) {
        m_working.backRoomIndex = -1;
        m_roomBgBtn->setText(tr("< Select Room Background >"));
        m_canvas->setRoomOverlay(nullptr);
    } else {
        m_working.backRoomIndex = m_project->rooms.indexOfName(roomName);
        m_roomBgBtn->setText(roomName);
        m_canvas->setRoomOverlay(m_project->rooms.findByName(roomName));
    }
    setDirty(true);
}

void PathEditorForm::onAddPoint() {
    pushUndo();
    PathPoint pt{m_xEdit->text().toDouble(), m_yEdit->text().toDouble(), qMax(0.0, m_spEdit->text().toDouble())};
    m_working.points.append(pt);
    setDirty(true);
    refreshPointList(m_working.points.size() - 1);
}

void PathEditorForm::onInsertPoint() {
    pushUndo();
    PathPoint pt{m_xEdit->text().toDouble(), m_yEdit->text().toDouble(), qMax(0.0, m_spEdit->text().toDouble())};
    const int pos = qMax(0, m_pointList->currentRow());
    m_working.points.insert(pos, pt);
    setDirty(true);
    refreshPointList(pos);
}

void PathEditorForm::onDeletePoint() {
    const int r = m_pointList->currentRow();
    if (r < 0 || r >= m_working.points.size()) return;
    pushUndo();
    m_working.points.removeAt(r);
    setDirty(true);
    refreshPointList(qMin(r, m_working.points.size() - 1));
}

void PathEditorForm::onClearPath() {
    if (m_working.points.isEmpty()) return;
    pushUndo();
    m_working.points.clear();
    setDirty(true);
    refreshPointList(-1);
}

void PathEditorForm::onReversePath() {
    if (m_working.points.size() < 2) return;
    pushUndo();
    std::reverse(m_working.points.begin(), m_working.points.end());
    setDirty(true);
    refreshPointList(0);
}

void PathEditorForm::onShiftPath() {
    if (m_working.points.isEmpty()) return;
    int dx = 0, dy = 0;
    if (ProvideValuesDialog::askTwo(this, tr("Shift the Path"),
            {tr("Horizontal shift:"), 0, -10000, 10000},
            {tr("Vertical shift:"), 0, -10000, 10000}, &dx, &dy)) {
        pushUndo();
        for (auto& pt : m_working.points) {
            pt.x += dx;
            pt.y += dy;
        }
        setDirty(true);
        refreshPointList(m_pointList->currentRow());
    }
}

void PathEditorForm::onMirrorPath() {
    if (m_working.points.isEmpty()) return;
    pushUndo();
    double minX = m_working.points.first().x, maxX = minX;
    for (const auto& pt : m_working.points) { minX = qMin(minX, pt.x); maxX = qMax(maxX, pt.x); }
    const double cx = (minX + maxX) * 0.5;
    for (auto& pt : m_working.points) pt.x = 2.0 * cx - pt.x;
    setDirty(true);
    refreshPointList(m_pointList->currentRow());
}

void PathEditorForm::onFlipPath() {
    if (m_working.points.isEmpty()) return;
    pushUndo();
    double minY = m_working.points.first().y, maxY = minY;
    for (const auto& pt : m_working.points) { minY = qMin(minY, pt.y); maxY = qMax(maxY, pt.y); }
    const double cy = (minY + maxY) * 0.5;
    for (auto& pt : m_working.points) pt.y = 2.0 * cy - pt.y;
    setDirty(true);
    refreshPointList(m_pointList->currentRow());
}

void PathEditorForm::onRotatePath() {
    if (m_working.points.isEmpty()) return;
    int deg = 90;
    if (!ProvideValuesDialog::askOne(this, tr("Rotate the Path"), tr("Angle (degrees):"), 90, -360, 360, &deg)) return;
    pushUndo();
    double cx = 0, cy = 0;
    for (const auto& pt : m_working.points) { cx += pt.x; cy += pt.y; }
    cx /= m_working.points.size();
    cy /= m_working.points.size();
    const double rad = qDegreesToRadians(-double(deg));
    const double cs = std::cos(rad), sn = std::sin(rad);
    for (auto& pt : m_working.points) {
        const double dx = pt.x - cx, dy = pt.y - cy;
        pt.x = cx + dx * cs - dy * sn;
        pt.y = cy + dx * sn + dy * cs;
    }
    setDirty(true);
    refreshPointList(m_pointList->currentRow());
}

void PathEditorForm::onScalePath() {
    if (m_working.points.isEmpty()) return;
    int sx = 100, sy = 100;
    if (ProvideValuesDialog::askTwo(this, tr("Scale the Path"),
            {tr("Horizontal scale (%):"), 100, 1, 1000},
            {tr("Vertical scale (%):"), 100, 1, 1000}, &sx, &sy)) {
        pushUndo();
        double cx = 0, cy = 0;
        for (const auto& pt : m_working.points) { cx += pt.x; cy += pt.y; }
        cx /= m_working.points.size();
        cy /= m_working.points.size();
        const double fx = sx / 100.0, fy = sy / 100.0;
        for (auto& pt : m_working.points) {
            pt.x = cx + (pt.x - cx) * fx;
            pt.y = cy + (pt.y - cy) * fy;
        }
        setDirty(true);
        refreshPointList(m_pointList->currentRow());
    }
}

void PathEditorForm::onCenterView() {
    if (m_working.points.isEmpty()) {
        m_canvas->setViewOffset(0, 0);
        return;
    }
    double minX = m_working.points.first().x, maxX = minX;
    double minY = m_working.points.first().y, maxY = minY;
    for (const auto& pt : m_working.points) {
        minX = qMin(minX, pt.x); maxX = qMax(maxX, pt.x);
        minY = qMin(minY, pt.y); maxY = qMax(maxY, pt.y);
    }
    const double cx = (minX + maxX) * 0.5;
    const double cy = (minY + maxY) * 0.5;
    m_canvas->setViewOffset(qRound(cx - m_canvas->width() * 0.5), qRound(cy - m_canvas->height() * 0.5));
}

bool PathEditorForm::validateAndCommit() {
    const QString newName = m_nameEdit->text().trimmed();
    if (newName.isEmpty()) {
        VclMessageBox::warning(this, tr("Path Properties"), tr("Path name cannot be empty."));
        return false;
    }
    if (newName != m_originalName && m_project && m_project->resourceNameExists(newName)) {
        VclMessageBox::warning(this, tr("Path Properties"),
                             tr("A resource named '%1' already exists.").arg(newName));
        return false;
    }
    m_working.name = newName;
    const QString prevName = m_originalName;
    emit pathCommitted(prevName, m_working);
    m_originalName = newName;
    return true;
}

void PathEditorForm::applyLiveEditsTo(Project& snapshot) const {
    QString targetName = m_originalName;
    const QString cand = m_nameEdit->text().trimmed();
    if (!cand.isEmpty() && cand != m_originalName && !snapshot.resourceNameExists(cand)) {
        if (snapshot.renameResource(ResourceCategory::Paths, m_originalName, cand)) {
            targetName = cand;
        }
    }
    if (auto* dst = snapshot.paths.findByName(targetName)) {
        PathResource live = m_working;
        live.name = targetName;
        *dst = std::move(live);
    }
}

void PathEditorForm::onProjectResourceRenamed(ResourceCategory cat,
                                              const QString& oldName,
                                              const QString& newName) {
    if (cat == ResourceCategory::Paths && oldName == m_originalName) {
        const bool matchesOrig = (m_nameEdit->text().trimmed() == m_originalName);
        m_originalName = newName;
        m_working.name = newName;
        if (matchesOrig) {
            const bool wasDirty = isDirty();
            m_nameEdit->blockSignals(true);
            m_nameEdit->setText(newName);
            m_nameEdit->blockSignals(false);
            setDirty(wasDirty);
        }
        setWindowTitle(tr("Path Properties: %1").arg(newName));
        setResourceKey(QStringLiteral("res:%1:%2").arg(static_cast<int>(ResourceCategory::Paths)).arg(newName));
        return;
    }
    if (cat == ResourceCategory::Rooms && m_working.backRoomName == oldName) {
        m_working.backRoomName = newName;
        selectRoomBackground(newName);
    }
}

bool PathEditorForm::onProjectResourceDeleted(ResourceCategory cat, const QString& name) {
    if (cat == ResourceCategory::Paths && name == m_originalName) {
        return true;
    }
    if (cat == ResourceCategory::Rooms && m_working.backRoomName == name) {
        m_working.backRoomName.clear();
        m_working.backRoomIndex = -1;
        selectRoomBackground(QString());
    }
    return false;
}

void PathEditorForm::onProjectResourceUpdated(ResourceCategory cat, const QString& name) {
    if (cat == ResourceCategory::Rooms && m_working.backRoomName == name) {
        selectRoomBackground(name);
    }
}

} // namespace gmide

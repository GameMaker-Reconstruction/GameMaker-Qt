#include "ui/editors/ObjectPhysicsShapeDialog.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"

#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>

namespace gmide {

class ObjectPhysicsShapeDialog::ShapeCanvas : public QWidget {
public:
    ShapeCanvas(const SpriteResource* sprite, int* shape, QVector<QPointF>* points,
                int* frameIdx, QSpinBox* hSnap, QSpinBox* vSnap,
                std::function<void()> onChanged, QWidget* parent = nullptr)
        : QWidget(parent), m_sprite(sprite), m_shape(shape), m_points(points),
          m_frameIdx(frameIdx), m_hSnap(hSnap), m_vSnap(vSnap), m_onChanged(std::move(onChanged)) {
        setMinimumSize(360, 340);
        setMouseTracking(true);
    }

    void setShowGrid(bool g) { m_showGrid = g; update(); }
    void panBy(int dx, int dy) { m_panOffset += QPoint(dx, dy); update(); }
    void centerView() { m_panOffset = QPoint(0, 0); update(); }

protected:
    QPointF spriteOriginOnWidget() const {
        const int sw = (m_sprite && m_sprite->width() > 0) ? m_sprite->width() : 32;
        const int sh = (m_sprite && m_sprite->height() > 0) ? m_sprite->height() : 32;
        return QPointF(width() * 0.5 - sw * m_zoom * 0.5 + m_panOffset.x(),
                       height() * 0.5 - sh * m_zoom * 0.5 + m_panOffset.y());
    }

    QPointF toWidget(const QPointF& sp) const {
        const QPointF org = spriteOriginOnWidget();
        return QPointF(org.x() + sp.x() * m_zoom, org.y() + sp.y() * m_zoom);
    }

    QPointF toSprite(const QPointF& wp) const {
        const QPointF org = spriteOriginOnWidget();
        double sx = (wp.x() - org.x()) / m_zoom;
        double sy = (wp.y() - org.y()) / m_zoom;
        const int hs = qMax(1, m_hSnap->value());
        const int vs = qMax(1, m_vSnap->value());
        sx = std::round(sx / hs) * hs;
        sy = std::round(sy / vs) * vs;
        return QPointF(sx, sy);
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), QColor(64, 64, 64));

        const int sw = (m_sprite && m_sprite->width() > 0) ? m_sprite->width() : 32;
        const int sh = (m_sprite && m_sprite->height() > 0) ? m_sprite->height() : 32;
        const QPointF org = spriteOriginOnWidget();
        const QRectF sprRect(org.x(), org.y(), sw * m_zoom, sh * m_zoom);

        // Checkerboard background under sprite bounds
        p.fillRect(sprRect, QColor(128, 128, 128));
        if (m_sprite && !m_sprite->frames.isEmpty()) {
            const int fi = qBound(0, *m_frameIdx, m_sprite->frames.size() - 1);
            p.drawImage(sprRect, m_sprite->frames[fi]);
        }

        // Grid
        if (m_showGrid) {
            p.setPen(QColor(255, 255, 255, 45));
            const int hs = qMax(1, m_hSnap->value());
            const int vs = qMax(1, m_vSnap->value());
            const double stepX = hs * m_zoom;
            const double stepY = vs * m_zoom;
            if (stepX >= 4.0) {
                for (double x = org.x(); x <= sprRect.right() + 0.5; x += stepX) {
                    p.drawLine(QPointF(x, sprRect.top()), QPointF(x, sprRect.bottom()));
                }
            }
            if (stepY >= 4.0) {
                for (double y = org.y(); y <= sprRect.bottom() + 0.5; y += stepY) {
                    p.drawLine(QPointF(sprRect.left(), y), QPointF(sprRect.right(), y));
                }
            }
        }

        p.setPen(QColor(220, 220, 220));
        p.drawRect(sprRect);

        // Draw physics shape overlay
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(QColor(90, 230, 70), 2));
        p.setBrush(QColor(90, 230, 70, 70));

        if (*m_shape == 0 && m_points->size() >= 2) {
            // Circle: point 0 = center, point 1 = (radius, radius) or edge point
            const QPointF c = toWidget((*m_points)[0]);
            const double rad = qMax(2.0, (*m_points)[1].x()) * m_zoom;
            p.drawEllipse(c, rad, rad);
        } else if (*m_shape == 1 && m_points->size() >= 2) {
            const QPointF a = toWidget((*m_points)[0]);
            const QPointF b = toWidget((*m_points)[1]);
            p.drawRect(QRectF(a, b).normalized());
        } else if (*m_shape == 2 && m_points->size() >= 2) {
            QPolygonF poly;
            for (const QPointF& pt : *m_points) poly.append(toWidget(pt));
            p.drawPolygon(poly);
        }

        // Control handles
        p.setBrush(QColor(255, 220, 40));
        p.setPen(QColor(20, 20, 20));
        for (int i = 0; i < m_points->size(); ++i) {
            if (*m_shape == 0 && i == 1) {
                const QPointF edge = toWidget(QPointF((*m_points)[0].x() + (*m_points)[1].x(), (*m_points)[0].y()));
                p.drawEllipse(edge, 4.5, 4.5);
            } else {
                p.drawEllipse(toWidget((*m_points)[i]), 4.5, 4.5);
            }
        }
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) return;
        const QPointF pos = event->position();
        m_dragIndex = -1;
        for (int i = 0; i < m_points->size(); ++i) {
            QPointF hpos = (*m_shape == 0 && i == 1)
                               ? toWidget(QPointF((*m_points)[0].x() + (*m_points)[1].x(), (*m_points)[0].y()))
                               : toWidget((*m_points)[i]);
            if (QLineF(pos, hpos).length() <= 8.0) {
                m_dragIndex = i;
                return;
            }
        }
        // In convex polygon mode, clicking adds a vertex (up to Box2D's 8 vertices)
        if (*m_shape == 2 && m_points->size() < 8) {
            m_points->append(toSprite(pos));
            m_dragIndex = m_points->size() - 1;
            if (m_onChanged) m_onChanged();
            update();
        }
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (m_dragIndex < 0 || m_dragIndex >= m_points->size()) return;
        const QPointF sp = toSprite(event->position());
        if (*m_shape == 0 && m_dragIndex == 1) {
            const double rad = qMax(1.0, std::hypot(sp.x() - (*m_points)[0].x(), sp.y() - (*m_points)[0].y()));
            (*m_points)[1] = QPointF(std::round(rad), std::round(rad));
        } else {
            (*m_points)[m_dragIndex] = sp;
        }
        if (m_onChanged) m_onChanged();
        update();
    }

    void mouseReleaseEvent(QMouseEvent*) override { m_dragIndex = -1; }

private:
    const SpriteResource* m_sprite = nullptr;
    int* m_shape = nullptr;
    QVector<QPointF>* m_points = nullptr;
    int* m_frameIdx = nullptr;
    QSpinBox* m_hSnap = nullptr;
    QSpinBox* m_vSnap = nullptr;
    std::function<void()> m_onChanged;

    bool m_showGrid = true;
    double m_zoom = 6.0;
    QPoint m_panOffset;
    int m_dragIndex = -1;
};

ObjectPhysicsShapeDialog::ObjectPhysicsShapeDialog(const SpriteResource* sprite,
                                                   int initialShape,
                                                   const QVector<QPointF>& initialPoints,
                                                   QWidget* parent)
    : QDialog(parent), m_sprite(sprite), m_shape(initialShape), m_points(initialPoints) {
    setWindowTitle(tr("Physics Shape"));
    setWindowIcon(SkinManager::instance().appIcon());
    resize(596, 445); // Exact TObjectPhysicsShape.json 584x421 + chrome

    const double sw = (sprite && sprite->width() > 0) ? sprite->width() : 32.0;
    const double sh = (sprite && sprite->height() > 0) ? sprite->height() : 32.0;
    if (m_points.isEmpty()) {
        if (m_shape == 0) {
            m_points = {QPointF(sw * 0.5, sh * 0.5), QPointF(qMin(sw, sh) * 0.5, qMin(sw, sh) * 0.5)};
        } else if (m_shape == 1) {
            m_points = {QPointF(0, 0), QPointF(sw, sh)};
        } else {
            m_points = {QPointF(0, 0), QPointF(sw, 0), QPointF(sw, sh), QPointF(0, sh)};
        }
    }

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_titleBar = new VclTitleBar(this, VclTitleBar::CloseOnly, false, this);
    outer->addWidget(m_titleBar, 0);

    auto* mainRow = new QWidget(this);
    auto* mainLay = new QHBoxLayout(mainRow);
    mainLay->setContentsMargins(6, 6, 6, 6);
    mainLay->setSpacing(6);

    auto& skin = SkinManager::instance();

    // --- Left Panel (exact 1:1 TObjectPhysicsShape.json Panel1 197x421 pixel coordinates) ---
    auto* leftPanel = new QWidget(mainRow);
    leftPanel->setFixedSize(197, 421);

    auto* sprGrp = new QGroupBox(tr("Sprite"), leftPanel);
    sprGrp->setGeometry(6, 8, 185, 92);

    auto* sNameLbl = new QLabel(tr("Sprite Name:"), sprGrp);
    sNameLbl->setGeometry(7, 19, 66, 15);
    auto* sNameEdit = new QLineEdit(sprite ? sprite->name : tr("<none>"), sprGrp);
    sNameEdit->setReadOnly(true);
    sNameEdit->setGeometry(75, 17, 104, 19);

    const int nFrames = sprite ? sprite->frames.size() : 0;
    auto* numLbl = new QLabel(tr("Number of subimages: %1").arg(nFrames), sprGrp);
    numLbl->setGeometry(7, 43, 170, 15);

    auto* showLbl = new QLabel(tr("Show:"), sprGrp);
    showLbl->setGeometry(7, 66, 34, 15);
    auto* prevBtn = new QToolButton(sprGrp);
    prevBtn->setIcon(skin.toolbarIcon(20));
    prevBtn->setGeometry(42, 62, 23, 22);
    m_frameLabel = new QLabel(QString::number(m_frameIndex), sprGrp);
    m_frameLabel->setAlignment(Qt::AlignCenter);
    m_frameLabel->setGeometry(65, 65, 22, 17);
    auto* nextBtn = new QToolButton(sprGrp);
    nextBtn->setIcon(skin.toolbarIcon(21));
    nextBtn->setGeometry(87, 62, 23, 22);

    auto* shapeGrp = new QGroupBox(tr("Collision Shape"), leftPanel);
    shapeGrp->setGeometry(6, 103, 185, 70);
    m_radCircle = new QRadioButton(tr("Circle"), shapeGrp);
    m_radBox = new QRadioButton(tr("Box"), shapeGrp);
    m_radConvex = new QRadioButton(tr("Convex Shape"), shapeGrp);
    m_radCircle->setGeometry(8, 14, 120, 17);
    m_radBox->setGeometry(8, 31, 120, 17);
    m_radConvex->setGeometry(8, 48, 120, 17);
    m_radCircle->setChecked(m_shape == 0);
    m_radBox->setChecked(m_shape == 1);
    m_radConvex->setChecked(m_shape == 2);

    auto* ptLbl = new QLabel(tr("Point List:"), leftPanel);
    ptLbl->setGeometry(13, 176, 80, 14);
    m_pointList = new QListWidget(leftPanel);
    m_pointList->setGeometry(13, 192, 177, 106);

    auto* delBtn = new QPushButton(tr("Delete"), leftPanel);
    delBtn->setGeometry(115, 304, 75, 25);
    connect(delBtn, &QPushButton::clicked, this, &ObjectPhysicsShapeDialog::onDeletePoint);

    auto* hSnapLbl = new QLabel(tr("Horizontal Snap:"), leftPanel);
    hSnapLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    hSnapLbl->setGeometry(38, 335, 97, 17);
    m_hSnapSpin = new QSpinBox(leftPanel);
    m_hSnapSpin->setRange(1, 64);
    m_hSnapSpin->setValue(1);
    m_hSnapSpin->setGeometry(141, 334, 49, 20);

    auto* vSnapLbl = new QLabel(tr("Vertical Snap:"), leftPanel);
    vSnapLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    vSnapLbl->setGeometry(38, 363, 97, 17);
    m_vSnapSpin = new QSpinBox(leftPanel);
    m_vSnapSpin->setRange(1, 64);
    m_vSnapSpin->setValue(1);
    m_vSnapSpin->setGeometry(141, 362, 49, 20);

    auto* okBtn = new QPushButton(skin.toolbarIcon(18), tr("OK"), leftPanel);
    okBtn->setGeometry(8, 389, 75, 25);
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);

    mainLay->setContentsMargins(0, 0, 2, 0);
    mainLay->setSpacing(2);
    mainLay->addWidget(leftPanel, 0, Qt::AlignTop);

    // --- Right Panel: Toolbar + Interactive Shape Canvas ---
    auto* rightPanel = new QWidget(mainRow);
    auto* rLay = new QVBoxLayout(rightPanel);
    rLay->setContentsMargins(0, 0, 0, 0);
    rLay->setSpacing(2);

    auto* tb = new QToolBar(rightPanel);
    tb->setMovable(false);
    tb->setIconSize(QSize(16, 16));
    tb->setFixedHeight(27);

    m_canvas = new ShapeCanvas(sprite, &m_shape, &m_points, &m_frameIndex, m_hSnapSpin, m_vSnapSpin,
                               [this]() { refreshPointList(); }, rightPanel);

    connect(tb->addAction(skin.toolbarIcon(20), tr("Left")), &QAction::triggered, m_canvas, [this]() { m_canvas->panBy(-16, 0); });
    connect(tb->addAction(skin.toolbarIcon(21), tr("Right")), &QAction::triggered, m_canvas, [this]() { m_canvas->panBy(16, 0); });
    connect(tb->addAction(skin.toolbarIcon(22), tr("Up")), &QAction::triggered, m_canvas, [this]() { m_canvas->panBy(0, -16); });
    connect(tb->addAction(skin.toolbarIcon(19), tr("Down")), &QAction::triggered, m_canvas, [this]() { m_canvas->panBy(0, 16); });
    connect(tb->addAction(skin.toolbarIcon(93), tr("Center")), &QAction::triggered, m_canvas, [this]() { m_canvas->centerView(); });
    tb->addSeparator();
    QAction* actGrid = tb->addAction(skin.toolbarIcon(25), tr("Show Grid"));
    actGrid->setCheckable(true);
    actGrid->setChecked(true);
    connect(actGrid, &QAction::toggled, m_canvas, [this](bool on) { m_canvas->setShowGrid(on); });

    rLay->addWidget(tb, 0);
    rLay->addWidget(m_canvas, 1);
    mainLay->addWidget(rightPanel, 1);

    outer->addWidget(mainRow, 1);

    connect(prevBtn, &QToolButton::clicked, this, [this, nFrames]() {
        if (nFrames > 0) {
            m_frameIndex = (m_frameIndex - 1 + nFrames) % nFrames;
            m_frameLabel->setText(QString::number(m_frameIndex));
            m_canvas->update();
        }
    });
    connect(nextBtn, &QToolButton::clicked, this, [this, nFrames]() {
        if (nFrames > 0) {
            m_frameIndex = (m_frameIndex + 1) % nFrames;
            m_frameLabel->setText(QString::number(m_frameIndex));
            m_canvas->update();
        }
    });
    connect(m_radCircle, &QRadioButton::toggled, this, &ObjectPhysicsShapeDialog::onShapeRadioChanged);
    connect(m_radBox, &QRadioButton::toggled, this, &ObjectPhysicsShapeDialog::onShapeRadioChanged);
    connect(m_radConvex, &QRadioButton::toggled, this, &ObjectPhysicsShapeDialog::onShapeRadioChanged);
    connect(m_hSnapSpin, QOverload<int>::of(&QSpinBox::valueChanged), m_canvas, [this]() { m_canvas->update(); });
    connect(m_vSnapSpin, QOverload<int>::of(&QSpinBox::valueChanged), m_canvas, [this]() { m_canvas->update(); });

    refreshPointList();

    m_borderCtrl = new VclWindowBorderController(this, m_titleBar, true, this);
    m_borderCtrl->applyCurrentSkin();
}

void ObjectPhysicsShapeDialog::onShapeRadioChanged() {
    const int newShape = m_radCircle->isChecked() ? 0 : (m_radBox->isChecked() ? 1 : 2);
    if (newShape == m_shape) return;
    m_shape = newShape;
    const double sw = (m_sprite && m_sprite->width() > 0) ? m_sprite->width() : 32.0;
    const double sh = (m_sprite && m_sprite->height() > 0) ? m_sprite->height() : 32.0;
    if (m_shape == 0) {
        m_points = {QPointF(sw * 0.5, sh * 0.5), QPointF(qMin(sw, sh) * 0.5, qMin(sw, sh) * 0.5)};
    } else if (m_shape == 1) {
        m_points = {QPointF(0, 0), QPointF(sw, sh)};
    } else if (m_points.size() < 3) {
        m_points = {QPointF(0, 0), QPointF(sw, 0), QPointF(sw, sh), QPointF(0, sh)};
    }
    refreshPointList();
    m_canvas->update();
}

void ObjectPhysicsShapeDialog::onDeletePoint() {
    if (m_shape != 2 || m_points.size() <= 3) return;
    int r = m_pointList->currentRow();
    if (r < 0) r = m_points.size() - 1;
    m_points.removeAt(r);
    refreshPointList();
    m_canvas->update();
}

void ObjectPhysicsShapeDialog::refreshPointList() {
    m_pointList->clear();
    for (int i = 0; i < m_points.size(); ++i) {
        m_pointList->addItem(QStringLiteral("%1, %2").arg(m_points[i].x()).arg(m_points[i].y()));
    }
}

void ObjectPhysicsShapeDialog::paintEvent(QPaintEvent* event) {
    QDialog::paintEvent(event);
    if (m_borderCtrl) {
        QPainter p(this);
        m_borderCtrl->paintBorders(p);
    }
}

} // namespace gmide

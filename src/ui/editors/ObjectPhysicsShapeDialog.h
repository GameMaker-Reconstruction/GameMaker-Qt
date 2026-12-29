#pragma once

#include "core/ProjectModel.h"

#include <QDialog>
#include <QPointF>
#include <QVector>

class QAction;
class QLabel;
class QLineEdit;
class QListWidget;
class QRadioButton;
class QSpinBox;

namespace gmide {

class VclTitleBar;
class VclWindowBorderController;

// 1:1 recreation of GMS 1.4 TObjectPhysicsShape ("Physics Shape", 584x421).
class ObjectPhysicsShapeDialog : public QDialog {
    Q_OBJECT
public:
    ObjectPhysicsShapeDialog(const SpriteResource* sprite,
                             int initialShape,
                             const QVector<QPointF>& initialPoints,
                             QWidget* parent = nullptr);

    int resultShape() const { return m_shape; }
    QVector<QPointF> resultPoints() const { return m_points; }

protected:
    void paintEvent(QPaintEvent* event) override;

private slots:
    void onShapeRadioChanged();
    void onDeletePoint();
    void refreshPointList();

private:
    class ShapeCanvas;

    const SpriteResource* m_sprite = nullptr;
    int m_shape = 0; // 0=Circle, 1=Box, 2=Convex
    QVector<QPointF> m_points;
    int m_frameIndex = 0;

    VclTitleBar* m_titleBar = nullptr;
    VclWindowBorderController* m_borderCtrl = nullptr;

    QRadioButton* m_radCircle = nullptr;
    QRadioButton* m_radBox = nullptr;
    QRadioButton* m_radConvex = nullptr;
    QLabel* m_frameLabel = nullptr;
    QListWidget* m_pointList = nullptr;
    QSpinBox* m_hSnapSpin = nullptr;
    QSpinBox* m_vSnapSpin = nullptr;
    ShapeCanvas* m_canvas = nullptr;
};

} // namespace gmide

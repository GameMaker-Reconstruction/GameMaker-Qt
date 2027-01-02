#include "ui/editors/ImageEditorForm.h"
#include "core/KeyBindingsManager.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"
#include "ui/dialogs/KeyBindingsRuntime.h"

#include <QAction>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QFileDialog>
#include <QFontDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QQueue>
#include <QRadioButton>
#include <QRandomGenerator>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QStatusBar>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QtMath>
#include <cmath>
#include <numbers>

namespace gmide {

namespace {

constexpr int kBrushDiameters[6] = {1, 3, 5, 9, 15, 23};

// Exact 48-color (6 cols x 8 rows) GMS 1.4 Image Editor ColorImage1 palette
QVector<QColor> defaultGmPalette() {
    QVector<QColor> pal;
    pal.reserve(48);
    // 6 column hues: Red (0), Yellow (60), Green (120), Cyan (180), Blue (240), Magenta (300)
    static constexpr double kHues[6] = {0.0 / 360.0, 60.0 / 360.0, 120.0 / 360.0,
                                        180.0 / 360.0, 240.0 / 360.0, 300.0 / 360.0};
    // Row 0: pure saturated primaries
    for (int c = 0; c < 6; ++c) pal.append(QColor::fromHslF(kHues[c], 1.0, 0.50));
    // Rows 1..5: 5 lightness ramps from deep shadow to light pastel
    static constexpr double kLightness[5] = {0.16, 0.30, 0.44, 0.62, 0.80};
    for (int r = 0; r < 5; ++r) {
        for (int c = 0; c < 6; ++c) {
            pal.append(QColor::fromHslF(kHues[c], 1.0, kLightness[r]));
        }
    }
    // Row 6: 6-step grayscale ramp (black -> white)
    static constexpr int kGrays[6] = {0, 51, 102, 153, 204, 255};
    for (int c = 0; c < 6; ++c) pal.append(QColor(kGrays[c], kGrays[c], kGrays[c]));
    // Row 7: 6 quick-pick primaries (red, yellow, cyan, magenta, white, black)
    pal.append(QColor(255, 0, 0));
    pal.append(QColor(255, 255, 0));
    pal.append(QColor(0, 255, 255));
    pal.append(QColor(255, 0, 255));
    pal.append(QColor(255, 255, 255));
    pal.append(QColor(0, 0, 0));
    return pal;
}

QString toolCursorName(ImageEditorForm::Tool tool, Qt::KeyboardModifiers mods) {
    const bool addMod = (mods & Qt::ShiftModifier) != 0;
    const bool subMod = (mods & Qt::ControlModifier) != 0;
    switch (tool) {
    case ImageEditorForm::ToolPaint:       return QStringLiteral("PAINT_CURSOR");
    case ImageEditorForm::ToolSpray:       return QStringLiteral("SPRAY_CURSOR");
    case ImageEditorForm::ToolErase:       return QStringLiteral("ERASE_CURSOR");
    case ImageEditorForm::ToolGetColor:    return QStringLiteral("PICK_CURSOR");
    case ImageEditorForm::ToolLine:        return QStringLiteral("LINE_CURSOR");
    case ImageEditorForm::ToolPolygon:     return QStringLiteral("POLYGON_CURSOR");
    case ImageEditorForm::ToolRectangle:   return QStringLiteral("RECT_CURSOR");
    case ImageEditorForm::ToolEllipse:     return QStringLiteral("CIRC_CURSOR");
    case ImageEditorForm::ToolRoundRect:   return QStringLiteral("RRECT_CURSOR");
    case ImageEditorForm::ToolSelectRect:
        return addMod ? QStringLiteral("SRECT_CURSOR_P")
             : subMod ? QStringLiteral("SRECT_CURSOR_M")
                      : QStringLiteral("SRECT_CURSOR");
    case ImageEditorForm::ToolFill:        return QStringLiteral("FILL_CURSOR");
    case ImageEditorForm::ToolColorChange: return QStringLiteral("CHANGE_CURSOR");
    case ImageEditorForm::ToolText:        return QStringLiteral("TEXT_CURSOR");
    case ImageEditorForm::ToolSelectWand:
        return addMod ? QStringLiteral("SWAND_CURSOR_P")
             : subMod ? QStringLiteral("SWAND_CURSOR_M")
                      : QStringLiteral("SWAND_CURSOR");
    case ImageEditorForm::ToolSelectSpray:
        return addMod ? QStringLiteral("SSPRAY_CURSOR_P")
             : subMod ? QStringLiteral("SSPRAY_CURSOR_M")
                      : QStringLiteral("SSPRAY_CURSOR");
    }
    return QStringLiteral("PAINT_CURSOR");
}

QString toolStatusHint(ImageEditorForm::Tool tool) {
    switch (tool) {
    case ImageEditorForm::ToolPaint:       return ImageEditorForm::tr("Paint with the mouse, <Shift> for hor/vert");
    case ImageEditorForm::ToolSpray:       return ImageEditorForm::tr("Spray with the mouse");
    case ImageEditorForm::ToolErase:       return ImageEditorForm::tr("Erase with the mouse, <Shift> for hor/vert");
    case ImageEditorForm::ToolGetColor:    return ImageEditorForm::tr("Click on the image to pick a color");
    case ImageEditorForm::ToolLine:        return ImageEditorForm::tr("Drag to draw a line, <Shift> for hor/vert/diag");
    case ImageEditorForm::ToolPolygon:     return ImageEditorForm::tr("Left-click to add vertices, right-click to finish");
    case ImageEditorForm::ToolRectangle:   return ImageEditorForm::tr("Drag to draw a rectangle, <Shift> for square");
    case ImageEditorForm::ToolEllipse:     return ImageEditorForm::tr("Drag to draw an ellipse, <Shift> for circle");
    case ImageEditorForm::ToolRoundRect:   return ImageEditorForm::tr("Drag to draw a rounded rectangle, <Shift> for square");
    case ImageEditorForm::ToolSelectRect:  return ImageEditorForm::tr("Drag to select a rectangular region");
    case ImageEditorForm::ToolFill:        return ImageEditorForm::tr("Click on the image to flood-fill an area");
    case ImageEditorForm::ToolColorChange: return ImageEditorForm::tr("Click on a color to replace it with the drawing color");
    case ImageEditorForm::ToolText:        return ImageEditorForm::tr("Click on the image to place text");
    case ImageEditorForm::ToolSelectWand:  return ImageEditorForm::tr("Click on the image to select a matching color region");
    case ImageEditorForm::ToolSelectSpray: return ImageEditorForm::tr("Drag to select pixels with the spray brush");
    }
    return {};
}

// Helper to draw authentic Win32/Delphi bvLowered 2px sunken bezel
void drawSunkenBevel(QPainter& p, const QRect& r) {
    p.setPen(QColor(128, 128, 128));
    p.drawLine(r.left(), r.top(), r.right() - 1, r.top());
    p.drawLine(r.left(), r.top(), r.left(), r.bottom() - 1);
    p.setPen(QColor(255, 255, 255));
    p.drawLine(r.left(), r.bottom(), r.right(), r.bottom());
    p.drawLine(r.right(), r.top(), r.right(), r.bottom());
}

void styleLightSpinBox(QSpinBox* sp) {
    sp->setProperty("gmLightSpin", true);
    QPalette p = sp->palette();
    p.setColor(QPalette::Base, Qt::white);
    p.setColor(QPalette::Text, Qt::black);
    p.setColor(QPalette::WindowText, Qt::black);
    sp->setPalette(p);
    if (QLineEdit* le = sp->findChild<QLineEdit*>()) {
        le->setStyleSheet(QStringLiteral("QLineEdit { background: transparent; color: #000000; border: none; padding: 0px 2px; }"));
    }
}

// Blend or replace a single pixel with exact alpha semantics
inline QRgb blendPixel(QRgb dst, const QColor& src, int alphaOverride, bool replaceMode) {
    const int sa = qBound(0, alphaOverride, 255);
    if (replaceMode) {
        return qRgba(src.red(), src.green(), src.blue(), sa);
    }
    if (sa == 0) return dst;
    if (sa == 255) return qRgba(src.red(), src.green(), src.blue(), 255);
    const int da = qAlpha(dst);
    const double sA = sa / 255.0;
    const double dA = da / 255.0;
    const double outA = sA + dA * (1.0 - sA);
    if (outA <= 0.0001) return 0;
    const int r = qBound(0, qRound((src.red() * sA + qRed(dst) * dA * (1.0 - sA)) / outA), 255);
    const int g = qBound(0, qRound((src.green() * sA + qGreen(dst) * dA * (1.0 - sA)) / outA), 255);
    const int b = qBound(0, qRound((src.blue() * sA + qBlue(dst) * dA * (1.0 - sA)) / outA), 255);
    return qRgba(r, g, b, qBound(0, qRound(outA * 255.0), 255));
}

void stampDisc(QImage& img, int cx, int cy, int diameter, const QColor& col, int alpha, bool replaceMode, bool erase, const QImage* selMask) {
    const int w = img.width(), h = img.height();
    if (diameter <= 1) {
        if (cx < 0 || cy < 0 || cx >= w || cy >= h) return;
        if (selMask && qAlpha(selMask->pixel(cx, cy)) == 0) return;
        img.setPixel(cx, cy, erase ? 0u : blendPixel(img.pixel(cx, cy), col, alpha, replaceMode));
        return;
    }
    const double r = diameter * 0.5;
    const int ir = int(std::ceil(r));
    for (int dy = -ir; dy <= ir; ++dy) {
        const int py = cy + dy;
        if (py < 0 || py >= h) continue;
        for (int dx = -ir; dx <= ir; ++dx) {
            const int px = cx + dx;
            if (px < 0 || px >= w) continue;
            if (dx * dx + dy * dy <= r * r) {
                if (selMask && qAlpha(selMask->pixel(px, py)) == 0) continue;
                img.setPixel(px, py, erase ? 0u : blendPixel(img.pixel(px, py), col, alpha, replaceMode));
            }
        }
    }
}

void drawBresenhamStroke(QImage& img, QPoint p0, QPoint p1, int diameter, const QColor& col, int alpha, bool replaceMode, bool erase, const QImage* selMask) {
    int x0 = p0.x(), y0 = p0.y(), x1 = p1.x(), y1 = p1.y();
    int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    while (true) {
        stampDisc(img, x0, y0, diameter, col, alpha, replaceMode, erase, selMask);
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void drawArrowHead(QPainter& p, QPointF from, QPointF tip, double width) {
    const double ang = std::atan2(tip.y() - from.y(), tip.x() - from.x());
    const double len = qMax(6.0, width * 3.0 + 4.0);
    const double spread = 0.45;
    QPolygonF poly;
    poly << tip
         << QPointF(tip.x() - len * std::cos(ang - spread), tip.y() - len * std::sin(ang - spread))
         << QPointF(tip.x() - len * std::cos(ang + spread), tip.y() - len * std::sin(ang + spread));
    p.drawPolygon(poly);
}

bool pixelsMatch(QRgb a, QRgb b, int tolerance, bool colorOnly) {
    const int tol = qBound(0, tolerance, 64) * 4; // Match GM 0..64 scale -> 0..255
    if (std::abs(qRed(a) - qRed(b)) > tol) return false;
    if (std::abs(qGreen(a) - qGreen(b)) > tol) return false;
    if (std::abs(qBlue(a) - qBlue(b)) > tol) return false;
    if (!colorOnly && std::abs(qAlpha(a) - qAlpha(b)) > tol) return false;
    return true;
}

} // namespace

// ============================================================================
// Helper Sub-Widgets for RightPanel & LeftPanel
// ============================================================================
class ImageEditorForm::ColorSwatchWidget : public QWidget {
public:
    explicit ColorSwatchWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setCursor(Qt::PointingHandCursor);
    }
    void setColor(const QColor& c) { m_color = c; update(); }
    QColor color() const { return m_color; }
    std::function<void()> onClicked;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        paintTransparencyBackground(p, rect().adjusted(1, 1, -1, -1));
        p.fillRect(rect().adjusted(1, 1, -1, -1), m_color);
        p.setPen(QColor(172, 168, 153));
        p.drawRect(rect().adjusted(0, 0, -1, -1));
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton && onClicked) onClicked();
    }

private:
    QColor m_color = Qt::black;
};

class ImageEditorForm::PaletteGridWidget : public QWidget {
public:
    explicit PaletteGridWidget(QVector<QColor>* pal, QWidget* parent = nullptr)
        : QWidget(parent), m_pal(pal) {}
    std::function<void(const QColor&, bool isRight)> onColorPicked;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), Qt::black);
        if (!m_pal || m_pal->isEmpty()) return;
        constexpr int cols = 6;
        const int rows = (m_pal->size() + cols - 1) / cols;
        const QRect inner = rect().adjusted(2, 2, -2, -2);
        const double cw = double(inner.width()) / cols;
        const double ch = double(inner.height()) / qMax(1, rows);
        for (int i = 0; i < m_pal->size(); ++i) {
            const int r = i / cols, c = i % cols;
            const int x0 = inner.x() + qRound(c * cw);
            const int y0 = inner.y() + qRound(r * ch);
            const int x1 = inner.x() + qRound((c + 1) * cw);
            const int y1 = inner.y() + qRound((r + 1) * ch);
            const QRect cell(x0, y0, qMax(1, x1 - x0), qMax(1, y1 - y0));
            p.fillRect(cell, (*m_pal)[i]);
            p.setPen(Qt::black);
            p.drawRect(cell.adjusted(0, 0, -1, -1));
        }
        drawSunkenBevel(p, rect());
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (!m_pal || m_pal->isEmpty()) return;
        constexpr int cols = 6;
        const int rows = (m_pal->size() + cols - 1) / cols;
        const QRect inner = rect().adjusted(2, 2, -2, -2);
        const int c = qBound(0, (e->pos().x() - inner.x()) * cols / qMax(1, inner.width()), cols - 1);
        const int r = qBound(0, (e->pos().y() - inner.y()) * rows / qMax(1, inner.height()), rows - 1);
        const int idx = r * cols + c;
        if (idx >= 0 && idx < m_pal->size() && onColorPicked) {
            onColorPicked((*m_pal)[idx], e->button() == Qt::RightButton);
        }
    }

private:
    QVector<QColor>* m_pal = nullptr;
};

class ImageEditorForm::SpectrumWidget : public QWidget {
public:
    explicit SpectrumWidget(QWidget* parent = nullptr) : QWidget(parent) {
        // Exact GMS 1.4 ColorImage2: Vertical Hue (0..360 Red->Y->G->C->B->M->Red),
        // Horizontal Lightness (0.0 Black on left -> 0.5 Pure Hue center -> 1.0 White on right)
        m_img = QImage(65, 90, QImage::Format_RGB32);
        for (int y = 0; y < m_img.height(); ++y) {
            const double hue = double(y) / double(qMax(1, m_img.height() - 1));
            for (int x = 0; x < m_img.width(); ++x) {
                const double lightness = double(x) / double(qMax(1, m_img.width() - 1));
                const QColor c = QColor::fromHslF(qMin(0.9999, hue), 1.0, lightness);
                m_img.setPixel(x, y, c.rgb());
            }
        }
    }
    std::function<void(const QColor&, bool isRight)> onColorPicked;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.drawImage(rect().adjusted(2, 2, -2, -2), m_img);
        drawSunkenBevel(p, rect());
    }
    void mousePressEvent(QMouseEvent* e) override { pickAt(e->pos(), e->button() == Qt::RightButton); }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (e->buttons() & Qt::LeftButton) pickAt(e->pos(), false);
        else if (e->buttons() & Qt::RightButton) pickAt(e->pos(), true);
    }

private:
    void pickAt(const QPoint& pt, bool right) {
        const QRect inner = rect().adjusted(2, 2, -2, -2);
        const int x = qBound(0, (pt.x() - inner.x()) * m_img.width() / qMax(1, inner.width()), m_img.width() - 1);
        const int y = qBound(0, (pt.y() - inner.y()) * m_img.height() / qMax(1, inner.height()), m_img.height() - 1);
        if (onColorPicked) onColorPicked(QColor::fromRgb(m_img.pixel(x, y)), right);
    }
    QImage m_img;
};

class ImageEditorForm::ValueSliderBar : public QWidget {
public:
    ValueSliderBar(int maxVal, QWidget* parent = nullptr)
        : QWidget(parent), m_max(qMax(1, maxVal)), m_val(maxVal) {}
    void setValue(int v) { m_val = qBound(0, v, m_max); update(); }
    std::function<void(int)> onChanged;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        // Authentic GMS 1.4 sunken navy-blue AlphaBar / OnionBar / HardnessPanel / TolerancePanel
        p.fillRect(rect(), SkinManager::instance().isDarkSkin() ? QColor(58, 58, 58) : QColor(240, 240, 240));
        const int fillW = qRound(double(m_val) / double(m_max) * (width() - 2));
        if (fillW > 0) {
            p.fillRect(1, 1, fillW, height() - 2, QColor(0, 0, 128));
        }
        drawSunkenBevel(p, rect());
    }
    void mousePressEvent(QMouseEvent* e) override { updateFromX(e->pos().x()); }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (e->buttons() & Qt::LeftButton) updateFromX(e->pos().x());
    }

private:
    void updateFromX(int x) {
        const int v = qBound(0, qRound(double(x - 1) / double(qMax(1, width() - 2)) * m_max), m_max);
        if (v != m_val) {
            m_val = v;
            update();
            if (onChanged) onChanged(m_val);
        }
    }
    int m_max = 255;
    int m_val = 255;
};

class ImageEditorForm::PreviewThumbWidget : public QWidget {
public:
    explicit PreviewThumbWidget(QWidget* parent = nullptr) : QWidget(parent) {}
    void setImage(const QImage& img) { m_img = img; update(); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        // Exact GMS 1.4 PreviewPanel: same face color as window, flush top-left (0,0) with checkerboard under sprite
        p.fillRect(rect(), SkinManager::instance().colors().windowFace);
        if (m_img.isNull()) return;
        const QSize avail = size();
        QSize dstSize = m_img.size();
        if (dstSize.width() > avail.width() || dstSize.height() > avail.height()) {
            dstSize.scale(avail, Qt::KeepAspectRatio);
        }
        const QRect dst(0, 0, dstSize.width(), dstSize.height());
        paintTransparencyBackground(p, dst);
        p.drawImage(dst, m_img);
    }

private:
    QImage m_img;
};

// ============================================================================
// High-Precision Interactive PixelCanvas (Zoom, Grid, Onion Skin, All 15 Tools)
// ============================================================================
class ImageEditorForm::PixelCanvas : public QWidget {
public:
    explicit PixelCanvas(ImageEditorForm* owner, QWidget* parent = nullptr)
        : QWidget(parent), m_owner(owner) {
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        syncCanvasSize();
    }

    void syncCanvasSize() {
        const QImage& img = m_owner->activeImage();
        const int z = m_owner->m_zoom;
        setFixedSize(qMax(1, img.width()) * z + 8, qMax(1, img.height()) * z + 8);
        update();
    }

    void updateHoverCursor(const QPoint& px, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        if (!m_floatingImg.isNull() && QRect(m_floatingPos, m_floatingImg.size()).contains(px)) {
            setCursor(SkinManager::instance().customCursor(QStringLiteral("MOVE_CURSOR")));
            return;
        }
        if (m_owner->activeImage().rect().contains(px)) {
            setCursor(SkinManager::instance().customCursor(toolCursorName(m_owner->m_tool, mods)));
        } else {
            unsetCursor();
        }
    }

    void refreshCursor() {
        if (underMouse()) {
            const QPoint localPos = mapFromGlobal(QCursor::pos());
            updateHoverCursor(widgetToPixel(localPos), QApplication::keyboardModifiers());
        }
    }

    bool hasSelection() const { return !m_selMask.isNull() || !m_floatingImg.isNull(); }

    void clearSelection(bool commitFloating) {
        if (commitFloating && !m_floatingImg.isNull()) {
            m_owner->pushUndoSnapshot();
            QPainter p(&m_owner->activeImage());
            p.drawImage(m_floatingPos, m_floatingImg);
            m_owner->m_dirty = true;
        }
        m_floatingImg = QImage();
        m_selMask = QImage();
        m_selRect = QRect();
        m_polyPoints.clear();
        m_drawingPoly = false;
        update();
        m_owner->updatePreviewAndStatus();
    }

    void selectEntireImage() {
        clearSelection(true);
        const QImage& img = m_owner->activeImage();
        m_selMask = QImage(img.size(), QImage::Format_ARGB32);
        m_selMask.fill(Qt::white);
        m_selRect = img.rect();
        update();
    }

    QImage copySelectedRegion() const {
        if (!m_floatingImg.isNull()) return m_floatingImg.copy();
        const QImage& img = m_owner->activeImage();
        if (m_selMask.isNull()) return img.copy();
        const QRect r = m_selRect.intersected(img.rect());
        if (r.isEmpty()) return {};
        QImage out(r.size(), QImage::Format_ARGB32);
        out.fill(Qt::transparent);
        for (int y = 0; y < r.height(); ++y) {
            for (int x = 0; x < r.width(); ++x) {
                if (qAlpha(m_selMask.pixel(r.x() + x, r.y() + y)) > 0) {
                    out.setPixel(x, y, img.pixel(r.x() + x, r.y() + y));
                }
            }
        }
        return out;
    }

    void deleteSelectedPixels() {
        if (!m_floatingImg.isNull()) {
            m_floatingImg = QImage();
            m_selMask = QImage();
            m_selRect = QRect();
            update();
            return;
        }
        m_owner->pushUndoSnapshot();
        QImage& img = m_owner->activeImage();
        if (m_selMask.isNull()) {
            img.fill(Qt::transparent);
        } else {
            for (int y = 0; y < img.height(); ++y) {
                for (int x = 0; x < img.width(); ++x) {
                    if (qAlpha(m_selMask.pixel(x, y)) > 0) {
                        img.setPixel(x, y, 0u);
                    }
                }
            }
        }
        m_owner->m_dirty = true;
        update();
        m_owner->updatePreviewAndStatus();
    }

    void beginFloatingPaste(const QImage& img) {
        if (img.isNull()) return;
        clearSelection(true);
        m_floatingImg = img.convertToFormat(QImage::Format_ARGB32);
        m_floatingPos = QPoint(0, 0);
        m_selRect = QRect(m_floatingPos, m_floatingImg.size());
        update();
    }

    void nudgeFloating(int dx, int dy) {
        if (!m_floatingImg.isNull()) {
            m_floatingPos += QPoint(dx, dy);
            m_selRect.moveTopLeft(m_floatingPos);
            update();
        }
    }

protected:
    QPoint widgetToPixel(const QPoint& pt) const {
        const int z = m_owner->m_zoom;
        int px = (pt.x() - 4) / z;
        int py = (pt.y() - 4) / z;
        if (m_owner->m_showGrid && m_owner->m_gridSettings.snapToGrid) {
            const int gx = qMax(1, m_owner->m_gridSettings.hSize);
            const int gy = qMax(1, m_owner->m_gridSettings.vSize);
            if (gx > 1) px = (px / gx) * gx;
            if (gy > 1) py = (py / gy) * gy;
        }
        return QPoint(px, py);
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), SkinManager::instance().isDarkSkin() ? QColor(58, 58, 58) : QColor(128, 128, 128));

        const QImage& img = m_owner->activeImage();
        if (img.isNull()) return;
        const int z = m_owner->m_zoom;
        const QRect imgRect(4, 4, img.width() * z, img.height() * z);

        // Checkerboard background strictly behind sprite
        paintTransparencyBackground(p, imgRect);

        // Onion Skin Backwards (red-tinted) & Forward (blue-tinted) when in multi-frame mode
        if (m_owner->m_multiFrame && !m_owner->m_scratchMode && m_owner->m_onionAlpha > 0) {
            auto paintOnion = [&](int fIdx, const QColor& tint, double scaleA) {
                if (fIdx < 0 || fIdx >= m_owner->m_frames.size()) return;
                QImage tinted = m_owner->m_frames[fIdx].convertToFormat(QImage::Format_ARGB32);
                const double baseA = (m_owner->m_onionAlpha / 255.0) * scaleA;
                for (int y = 0; y < tinted.height(); ++y) {
                    auto* s = reinterpret_cast<QRgb*>(tinted.scanLine(y));
                    for (int x = 0; x < tinted.width(); ++x) {
                        const int a = qAlpha(s[x]);
                        if (a == 0) continue;
                        const int nr = (qRed(s[x]) + tint.red()) / 2;
                        const int ng = (qGreen(s[x]) + tint.green()) / 2;
                        const int nb = (qBlue(s[x]) + tint.blue()) / 2;
                        s[x] = qRgba(nr, ng, nb, qBound(0, qRound(a * baseA), 255));
                    }
                }
                p.drawImage(imgRect, tinted);
            };
            for (int k = m_owner->m_onionBackwards; k >= 1; --k) {
                paintOnion(m_owner->m_currentFrame - k, QColor(255, 80, 80), 1.0 / double(k));
            }
            for (int k = m_owner->m_onionForward; k >= 1; --k) {
                paintOnion(m_owner->m_currentFrame + k, QColor(80, 140, 255), 1.0 / double(k));
            }
        }

        // Main image (or active drag preview)
        const QImage& displayImg = m_previewOverlay.isNull() ? img : m_previewOverlay;
        p.drawImage(imgRect, displayImg);

        // Floating paste / selection layer
        if (!m_floatingImg.isNull()) {
            const QRect fRect(4 + m_floatingPos.x() * z, 4 + m_floatingPos.y() * z,
                              m_floatingImg.width() * z, m_floatingImg.height() * z);
            p.drawImage(fRect, m_floatingImg);
            QPen dash(Qt::white, 1, Qt::DashLine);
            p.setPen(Qt::black);
            p.drawRect(fRect.adjusted(0, 0, -1, -1));
            p.setPen(dash);
            p.drawRect(fRect.adjusted(0, 0, -1, -1));
        }

        // Active polygon rubber-band preview
        if (m_drawingPoly && !m_polyPoints.isEmpty()) {
            p.setPen(QPen(Qt::cyan, 1, Qt::DashLine));
            for (int i = 0; i + 1 < m_polyPoints.size(); ++i) {
                p.drawLine(4 + m_polyPoints[i].x() * z + z / 2, 4 + m_polyPoints[i].y() * z + z / 2,
                           4 + m_polyPoints[i + 1].x() * z + z / 2, 4 + m_polyPoints[i + 1].y() * z + z / 2);
            }
            if (m_hoverPx.x() >= 0) {
                const QPoint last = m_polyPoints.last();
                p.drawLine(4 + last.x() * z + z / 2, 4 + last.y() * z + z / 2,
                           4 + m_hoverPx.x() * z + z / 2, 4 + m_hoverPx.y() * z + z / 2);
            }
        }

        // Pixel / custom grid (honors TGridForm color, XOR mode, and H/V spacing)
        if (m_owner->m_showGrid && (z >= 3 || m_owner->m_gridSettings.hSize > 1 || m_owner->m_gridSettings.vSize > 1)) {
            p.save();
            if (m_owner->m_gridSettings.useXor) {
                p.setCompositionMode(QPainter::CompositionMode_Difference);
                p.setPen(Qt::white);
            } else {
                QColor gc = m_owner->m_gridSettings.color;
                if (gc.alpha() == 255) gc.setAlpha(150);
                p.setPen(gc);
            }
            const int gx = qMax(1, m_owner->m_gridSettings.hSize) * z;
            const int gy = qMax(1, m_owner->m_gridSettings.vSize) * z;
            for (int x = imgRect.left(); x <= imgRect.right() + 1; x += gx) {
                p.drawLine(x, imgRect.top(), x, imgRect.bottom());
            }
            for (int y = imgRect.top(); y <= imgRect.bottom() + 1; y += gy) {
                p.drawLine(imgRect.left(), y, imgRect.right(), y);
            }
            p.restore();
        }

        // Selection mask outline
        if (!m_selMask.isNull() && !m_selRect.isEmpty()) {
            const QRect sr(4 + m_selRect.x() * z, 4 + m_selRect.y() * z,
                           m_selRect.width() * z, m_selRect.height() * z);
            p.setPen(Qt::black);
            p.drawRect(sr.adjusted(0, 0, -1, -1));
            p.setPen(QPen(Qt::white, 1, Qt::DashLine));
            p.drawRect(sr.adjusted(0, 0, -1, -1));
        }
    }

    void wheelEvent(QWheelEvent* e) override {
        const int delta = e->angleDelta().y();
        if (delta != 0) {
            m_owner->stepZoom(delta > 0 ? 1 : -1);
            e->accept();
            return;
        }
        QWidget::wheelEvent(e);
    }

    void leaveEvent(QEvent* e) override {
        unsetCursor();
        m_hoverPx = QPoint(-1, -1);
        m_owner->updatePreviewAndStatus();
        QWidget::leaveEvent(e);
    }

    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() != Qt::LeftButton && e->button() != Qt::RightButton) return;
        const bool rightBtn = (e->button() == Qt::RightButton);
        const QPoint px = widgetToPixel(e->pos());
        updateHoverCursor(px, e->modifiers());
        const QImage& img = m_owner->activeImage();

        // Handle dragging floating selection / paste
        if (!m_floatingImg.isNull()) {
            const QRect fr(m_floatingPos, m_floatingImg.size());
            if (fr.contains(px)) {
                m_draggingFloat = true;
                m_floatGrabOffset = px - m_floatingPos;
                return;
            }
            clearSelection(true);
        }

        const QColor primaryCol = rightBtn ? m_owner->m_rightColor : m_owner->m_leftColor;
        const QColor secondaryCol = rightBtn ? m_owner->m_leftColor : m_owner->m_rightColor;
        const int diam = kBrushDiameters[qBound(0, m_owner->m_brushSizeIdx, 5)];
        const QImage* selPtr = m_selMask.isNull() ? nullptr : &m_selMask;

        m_activeButtonRight = rightBtn;
        m_startPx = px;
        m_lastPx = px;
        m_dragging = true;

        switch (m_owner->m_tool) {
        case ToolPaint:
            m_owner->pushUndoSnapshot();
            stampDisc(m_owner->activeImage(), px.x(), px.y(), diam, primaryCol,
                      m_owner->m_opacity, m_owner->m_replaceMode, false, selPtr);
            m_owner->m_dirty = true;
            update();
            m_owner->updatePreviewAndStatus(px);
            break;

        case ToolErase:
            m_owner->pushUndoSnapshot();
            stampDisc(m_owner->activeImage(), px.x(), px.y(), diam, Qt::transparent,
                      0, true, true, selPtr);
            m_owner->m_dirty = true;
            update();
            m_owner->updatePreviewAndStatus(px);
            break;

        case ToolSpray:
            m_owner->pushUndoSnapshot();
            applySpray(px, primaryCol, diam);
            m_owner->m_dirty = true;
            update();
            m_owner->updatePreviewAndStatus(px);
            break;

        case ToolGetColor:
            if (img.rect().contains(px)) {
                const QColor picked = QColor::fromRgba(img.pixel(px));
                if (rightBtn) {
                    m_owner->m_rightColor = QColor(picked.red(), picked.green(), picked.blue());
                    m_owner->m_rightSwatch->setColor(m_owner->m_rightColor);
                } else {
                    m_owner->m_leftColor = QColor(picked.red(), picked.green(), picked.blue());
                    m_owner->m_leftSwatch->setColor(m_owner->m_leftColor);
                }
                m_owner->m_opacity = picked.alpha();
                m_owner->m_alphaSpin->setValue(m_owner->m_opacity);
                m_owner->m_alphaBar->setValue(m_owner->m_opacity);
            }
            m_dragging = false;
            break;

        case ToolFill:
            if (img.rect().contains(px)) {
                m_owner->pushUndoSnapshot();
                applyFloodFill(px, primaryCol);
                m_owner->m_dirty = true;
                update();
                m_owner->updatePreviewAndStatus(px);
            }
            m_dragging = false;
            break;

        case ToolColorChange:
            if (img.rect().contains(px)) {
                m_owner->pushUndoSnapshot();
                const QRgb target = img.pixel(px);
                QImage& dst = m_owner->activeImage();
                for (int y = 0; y < dst.height(); ++y) {
                    for (int x = 0; x < dst.width(); ++x) {
                        if (selPtr && qAlpha(selPtr->pixel(x, y)) == 0) continue;
                        if (pixelsMatch(dst.pixel(x, y), target, m_owner->m_tolerance, m_owner->m_colorOnly)) {
                            dst.setPixel(x, y, blendPixel(dst.pixel(x, y), primaryCol, m_owner->m_opacity, m_owner->m_replaceMode));
                        }
                    }
                }
                m_owner->m_dirty = true;
                update();
                m_owner->updatePreviewAndStatus(px);
            }
            m_dragging = false;
            break;

        case ToolText: {
            m_dragging = false;
            VclTextPromptDialog dlg(ImageEditorForm::tr("Draw Text"), ImageEditorForm::tr("Text:"), m_owner);
            if (dlg.exec() == QDialog::Accepted && !dlg.text().isEmpty()) {
                const QString txt = dlg.text();
                m_owner->pushUndoSnapshot();
                QImage& dst = m_owner->activeImage();
                QPainter p(&dst);
                p.setFont(m_owner->m_textFont);
                QColor tc = primaryCol;
                tc.setAlpha(m_owner->m_opacity);
                p.setPen(tc);
                const Qt::Alignment align = (m_owner->m_textAlign == 1) ? Qt::AlignHCenter
                                          : (m_owner->m_textAlign == 2) ? Qt::AlignRight
                                                                        : Qt::AlignLeft;
                const QRect textBox(px.x(), px.y(), qMax(1, dst.width() - px.x()), qMax(1, dst.height() - px.y()));
                p.drawText(textBox, align | Qt::AlignTop, txt);
                m_owner->m_dirty = true;
                update();
                m_owner->updatePreviewAndStatus(px);
            }
            break;
        }

        case ToolPolygon:
            m_dragging = false;
            if (rightBtn) {
                // Right-click commits polygon
                if (m_polyPoints.size() >= 2) {
                    commitPolygon(m_owner->m_leftColor, m_owner->m_rightColor);
                }
                m_polyPoints.clear();
                m_drawingPoly = false;
                update();
            } else {
                m_drawingPoly = true;
                m_polyPoints.append(px);
                update();
            }
            break;

        case ToolSelectWand:
            m_dragging = false;
            if (img.rect().contains(px)) {
                applyMagicWandSelect(px);
                update();
            }
            break;

        case ToolSelectSpray:
            if (m_selMask.isNull()) {
                m_selMask = QImage(img.size(), QImage::Format_ARGB32);
                m_selMask.fill(Qt::transparent);
            }
            stampDisc(m_selMask, px.x(), px.y(), diam, Qt::white, 255, true, false, nullptr);
            recomputeSelectionBounds();
            update();
            break;

        case ToolSelectRect:
            m_selMask = QImage();
            m_selRect = QRect(px, px);
            update();
            break;

        case ToolLine:
        case ToolRectangle:
        case ToolEllipse:
        case ToolRoundRect:
            renderShapePreview(px, primaryCol, secondaryCol);
            update();
            break;
        }
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        const QPoint px = widgetToPixel(e->pos());
        m_hoverPx = px;
        updateHoverCursor(px, e->modifiers());
        m_owner->updatePreviewAndStatus(px);

        if (m_draggingFloat) {
            m_floatingPos = px - m_floatGrabOffset;
            m_selRect.moveTopLeft(m_floatingPos);
            update();
            return;
        }

        if (m_drawingPoly) {
            update();
            return;
        }

        if (!m_dragging) return;
        const QColor primaryCol = m_activeButtonRight ? m_owner->m_rightColor : m_owner->m_leftColor;
        const QColor secondaryCol = m_activeButtonRight ? m_owner->m_leftColor : m_owner->m_rightColor;
        const int diam = kBrushDiameters[qBound(0, m_owner->m_brushSizeIdx, 5)];
        const QImage* selPtr = m_selMask.isNull() ? nullptr : &m_selMask;

        switch (m_owner->m_tool) {
        case ToolPaint:
            drawBresenhamStroke(m_owner->activeImage(), m_lastPx, px, diam, primaryCol,
                                m_owner->m_opacity, m_owner->m_replaceMode, false, selPtr);
            m_lastPx = px;
            update();
            m_owner->updatePreviewAndStatus(px);
            break;
        case ToolErase:
            drawBresenhamStroke(m_owner->activeImage(), m_lastPx, px, diam, Qt::transparent,
                                0, true, true, selPtr);
            m_lastPx = px;
            update();
            m_owner->updatePreviewAndStatus(px);
            break;
        case ToolSpray:
            applySpray(px, primaryCol, diam);
            m_lastPx = px;
            update();
            break;
        case ToolSelectSpray:
            drawBresenhamStroke(m_selMask, m_lastPx, px, diam, Qt::white, 255, true, false, nullptr);
            m_lastPx = px;
            recomputeSelectionBounds();
            update();
            break;
        case ToolSelectRect: {
            const QImage& img = m_owner->activeImage();
            m_selRect = QRect(m_startPx, px).normalized().intersected(img.rect());
            m_selMask = QImage(img.size(), QImage::Format_ARGB32);
            m_selMask.fill(Qt::transparent);
            QPainter p(&m_selMask);
            p.fillRect(m_selRect, Qt::white);
            update();
            break;
        }
        case ToolLine:
        case ToolRectangle:
        case ToolEllipse:
        case ToolRoundRect:
            renderShapePreview(px, primaryCol, secondaryCol);
            update();
            break;
        default:
            break;
        }
    }

    void mouseReleaseEvent(QMouseEvent*) override {
        if (m_draggingFloat) {
            m_draggingFloat = false;
            return;
        }
        if (!m_dragging) return;
        m_dragging = false;

        if (!m_previewOverlay.isNull()) {
            m_owner->pushUndoSnapshot();
            m_owner->activeImage() = m_previewOverlay;
            m_previewOverlay = QImage();
            m_owner->m_dirty = true;
            update();
            m_owner->updatePreviewAndStatus();
        }
    }

    void mouseDoubleClickEvent(QMouseEvent* e) override {
        if (m_owner->m_tool == ToolPolygon && m_drawingPoly && m_polyPoints.size() >= 2) {
            commitPolygon(m_owner->m_leftColor, m_owner->m_rightColor);
            m_polyPoints.clear();
            m_drawingPoly = false;
            update();
            e->accept();
            return;
        }
        QWidget::mouseDoubleClickEvent(e);
    }

private:
    void applySpray(const QPoint& center, const QColor& col, int diam) {
        QImage& img = m_owner->activeImage();
        const QImage* selPtr = m_selMask.isNull() ? nullptr : &m_selMask;
        const int radius = qMax(2, diam);
        const int drops = qMax(4, (m_owner->m_hardness * radius) / 32);
        auto* rng = QRandomGenerator::global();
        for (int i = 0; i < drops; ++i) {
            const double ang = rng->generateDouble() * 2.0 * std::numbers::pi;
            const double dist = std::sqrt(rng->generateDouble()) * radius;
            const int px = center.x() + qRound(std::cos(ang) * dist);
            const int py = center.y() + qRound(std::sin(ang) * dist);
            if (px < 0 || py < 0 || px >= img.width() || py >= img.height()) continue;
            if (selPtr && qAlpha(selPtr->pixel(px, py)) == 0) continue;
            img.setPixel(px, py, blendPixel(img.pixel(px, py), col, m_owner->m_opacity, m_owner->m_replaceMode));
        }
    }

    void applyFloodFill(const QPoint& seed, const QColor& col) {
        QImage& img = m_owner->activeImage();
        const int w = img.width(), h = img.height();
        const QRgb target = img.pixel(seed);
        const QRgb replacement = blendPixel(target, col, m_owner->m_opacity, m_owner->m_replaceMode);
        if (target == replacement && m_owner->m_tolerance == 0) return;

        QVector<uchar> vis(w * h, 0);
        QQueue<QPoint> q;
        q.enqueue(seed);
        vis[seed.y() * w + seed.x()] = 1;
        while (!q.isEmpty()) {
            const QPoint pt = q.dequeue();
            img.setPixel(pt, blendPixel(img.pixel(pt), col, m_owner->m_opacity, m_owner->m_replaceMode));
            static constexpr int kDx[4] = {1, -1, 0, 0};
            static constexpr int kDy[4] = {0, 0, 1, -1};
            for (int d = 0; d < 4; ++d) {
                const int nx = pt.x() + kDx[d], ny = pt.y() + kDy[d];
                if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                if (vis[ny * w + nx]) continue;
                if (!m_selMask.isNull() && qAlpha(m_selMask.pixel(nx, ny)) == 0) continue;
                if (pixelsMatch(img.pixel(nx, ny), target, m_owner->m_tolerance, m_owner->m_colorOnly)) {
                    vis[ny * w + nx] = 1;
                    q.enqueue(QPoint(nx, ny));
                }
            }
        }
    }

    void applyMagicWandSelect(const QPoint& seed) {
        const QImage& img = m_owner->activeImage();
        const int w = img.width(), h = img.height();
        const QRgb target = img.pixel(seed);
        m_selMask = QImage(w, h, QImage::Format_ARGB32);
        m_selMask.fill(Qt::transparent);

        QVector<uchar> vis(w * h, 0);
        QQueue<QPoint> q;
        q.enqueue(seed);
        vis[seed.y() * w + seed.x()] = 1;
        while (!q.isEmpty()) {
            const QPoint pt = q.dequeue();
            m_selMask.setPixel(pt, 0xFFFFFFFFu);
            static constexpr int kDx[4] = {1, -1, 0, 0};
            static constexpr int kDy[4] = {0, 0, 1, -1};
            for (int d = 0; d < 4; ++d) {
                const int nx = pt.x() + kDx[d], ny = pt.y() + kDy[d];
                if (nx < 0 || ny < 0 || nx >= w || ny >= h || vis[ny * w + nx]) continue;
                if (pixelsMatch(img.pixel(nx, ny), target, m_owner->m_tolerance, m_owner->m_colorOnly)) {
                    vis[ny * w + nx] = 1;
                    q.enqueue(QPoint(nx, ny));
                }
            }
        }
        recomputeSelectionBounds();
    }

    void recomputeSelectionBounds() {
        if (m_selMask.isNull()) { m_selRect = QRect(); return; }
        int minX = m_selMask.width(), minY = m_selMask.height(), maxX = -1, maxY = -1;
        for (int y = 0; y < m_selMask.height(); ++y) {
            const auto* s = reinterpret_cast<const QRgb*>(m_selMask.constScanLine(y));
            for (int x = 0; x < m_selMask.width(); ++x) {
                if (qAlpha(s[x]) > 0) {
                    minX = qMin(minX, x); minY = qMin(minY, y);
                    maxX = qMax(maxX, x); maxY = qMax(maxY, y);
                }
            }
        }
        m_selRect = (maxX >= minX && maxY >= minY) ? QRect(QPoint(minX, minY), QPoint(maxX, maxY)) : QRect();
    }

    void renderShapePreview(const QPoint& endPx, const QColor& strokeCol, const QColor& fillCol) {
        m_previewOverlay = m_owner->activeImage().copy();
        QPainter p(&m_previewOverlay);
        if (m_owner->m_replaceMode) {
            p.setCompositionMode(QPainter::CompositionMode_Source);
        }
        const int penW = kBrushDiameters[qBound(0, m_owner->m_brushSizeIdx, 5)];
        QColor sCol = strokeCol; sCol.setAlpha(m_owner->m_opacity);
        QColor fCol = fillCol;   fCol.setAlpha(m_owner->m_opacity);

        if (m_owner->m_tool == ToolLine) {
            p.setRenderHint(QPainter::Antialiasing, m_owner->m_lineAA);
            p.setPen(QPen(sCol, penW, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(sCol);
            p.drawLine(m_startPx, endPx);
            if (m_owner->m_lineStyle == 1 || m_owner->m_lineStyle == 3) {
                drawArrowHead(p, m_startPx, endPx, penW);
            }
            if (m_owner->m_lineStyle == 2 || m_owner->m_lineStyle == 3) {
                drawArrowHead(p, endPx, m_startPx, penW);
            }
        } else {
            p.setRenderHint(QPainter::Antialiasing, m_owner->m_shapeAA);
            if (m_owner->m_shapeMode == 0) { // Outline only
                p.setPen(QPen(sCol, penW));
                p.setBrush(Qt::NoBrush);
            } else if (m_owner->m_shapeMode == 1) { // Outline + Fill
                p.setPen(QPen(sCol, penW));
                p.setBrush(fCol);
            } else { // Filled only
                p.setPen(Qt::NoPen);
                p.setBrush(sCol);
            }
            const QRect r = QRect(m_startPx, endPx).normalized();
            if (m_owner->m_tool == ToolRectangle) {
                p.drawRect(r);
            } else if (m_owner->m_tool == ToolEllipse) {
                p.drawEllipse(r);
            } else if (m_owner->m_tool == ToolRoundRect) {
                const int rad = qMax(2, qMin(r.width(), r.height()) / 4);
                p.drawRoundedRect(r, rad, rad);
            }
        }
    }

    void commitPolygon(const QColor& strokeCol, const QColor& fillCol) {
        m_owner->pushUndoSnapshot();
        QPainter p(&m_owner->activeImage());
        if (m_owner->m_replaceMode) {
            p.setCompositionMode(QPainter::CompositionMode_Source);
        }
        p.setRenderHint(QPainter::Antialiasing, m_owner->m_shapeAA);
        const int penW = kBrushDiameters[qBound(0, m_owner->m_brushSizeIdx, 5)];
        QColor sCol = strokeCol; sCol.setAlpha(m_owner->m_opacity);
        QColor fCol = fillCol;   fCol.setAlpha(m_owner->m_opacity);
        if (m_owner->m_shapeMode == 0) {
            p.setPen(QPen(sCol, penW)); p.setBrush(Qt::NoBrush);
        } else if (m_owner->m_shapeMode == 1) {
            p.setPen(QPen(sCol, penW)); p.setBrush(fCol);
        } else {
            p.setPen(Qt::NoPen); p.setBrush(sCol);
        }
        p.drawPolygon(QPolygon(m_polyPoints));
        m_owner->m_dirty = true;
        m_owner->updatePreviewAndStatus();
    }

    ImageEditorForm* m_owner = nullptr;
    bool m_dragging = false;
    bool m_activeButtonRight = false;
    QPoint m_startPx;
    QPoint m_lastPx;
    QPoint m_hoverPx{-1, -1};
    QImage m_previewOverlay;

    // Selection & floating paste layer
    QImage m_selMask;
    QRect m_selRect;
    QImage m_floatingImg;
    QPoint m_floatingPos;
    bool m_draggingFloat = false;
    QPoint m_floatGrabOffset;

    // Polygon builder
    QVector<QPoint> m_polyPoints;
    bool m_drawingPoly = false;
};

// ============================================================================
// ImageEditorForm Implementation
// ============================================================================
ImageEditorForm::ImageEditorForm(const QImage& image, const QString& title, QWidget* parent)
    : VclDialog(parent, VclTitleBar::AllButtons, true), m_multiFrame(false), m_currentFrame(0) {
    QImage base = image.isNull() ? QImage(32, 32, QImage::Format_ARGB32) : image.convertToFormat(QImage::Format_ARGB32);
    if (image.isNull()) base.fill(Qt::transparent);
    m_frames.append(base);
    m_palette = defaultGmPalette();
    initUi(title);
}

ImageEditorForm::ImageEditorForm(const QVector<QImage>& frames, int startFrame, const QString& title, QWidget* parent)
    : VclDialog(parent, VclTitleBar::AllButtons, true), m_multiFrame(true) {
    if (frames.isEmpty()) {
        QImage blank(32, 32, QImage::Format_ARGB32);
        blank.fill(Qt::transparent);
        m_frames.append(blank);
        m_currentFrame = 0;
    } else {
        for (const QImage& f : frames) {
            m_frames.append(f.convertToFormat(QImage::Format_ARGB32));
        }
        m_currentFrame = qBound(0, startFrame, m_frames.size() - 1);
    }
    m_palette = defaultGmPalette();
    initUi(title);
}

QImage ImageEditorForm::resultImage() const {
    return m_frames.isEmpty() ? QImage() : m_frames[qBound(0, m_currentFrame, m_frames.size() - 1)];
}

QImage& ImageEditorForm::activeImage() {
    if (m_scratchMode) {
        if (m_scratchImage.isNull()) {
            m_scratchImage = QImage(m_frames[m_currentFrame].size(), QImage::Format_ARGB32);
            m_scratchImage.fill(Qt::transparent);
        }
        return m_scratchImage;
    }
    return m_frames[m_currentFrame];
}

const QImage& ImageEditorForm::activeImage() const {
    if (m_scratchMode && !m_scratchImage.isNull()) return m_scratchImage;
    return m_frames[m_currentFrame];
}

void ImageEditorForm::initUi(const QString& title) {
    m_baseTitle = title;
    if (m_baseTitle.startsWith(QStringLiteral("Image Editor - "))) {
        m_baseTitle = m_baseTitle.mid(15);
    } else if (m_baseTitle.startsWith(QStringLiteral("Image Editor: "))) {
        m_baseTitle = m_baseTitle.mid(14);
    }
    setWindowIcon(SkinManager::instance().appIcon());
    // Exact TImageEditorForm.json client size 874x717
    resize(874, 717);
    setMinimumSize(640, 560);

    // Exact GMS 1.4 default zoom: 100% (1x)
    m_zoom = 1;

    auto* outer = new QVBoxLayout(contentWidget());
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    buildMenusAndToolBar();
    outer->addWidget(m_menuBar, 0);
    outer->addWidget(m_toolBar, 0);

    // Center row: LeftPanel (102px) | ImagePanel (alClient) | RightPanel (106px)
    auto* midWidget = new QWidget(contentWidget());
    auto* midLay = new QHBoxLayout(midWidget);
    midLay->setContentsMargins(0, 0, 0, 0);
    midLay->setSpacing(0);

    buildLeftPanel(midWidget);
    midLay->addWidget(m_leftPanel, 0);

    const bool dark = SkinManager::instance().isDarkSkin();
    m_canvasScroll = new QScrollArea(midWidget);
    m_canvasScroll->setStyleSheet(dark
        ? QStringLiteral("QScrollArea { background-color: #3A3A3A; border: 1px solid #6E6E6E; }")
        : QStringLiteral("QScrollArea { background-color: #808080; border: 1px solid #606060; }"));
    m_canvasScroll->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_canvas = new PixelCanvas(this, m_canvasScroll);
    m_canvasScroll->setWidget(m_canvas);
    m_canvasScroll->viewport()->installEventFilter(this);
    m_canvas->installEventFilter(this);
    midLay->addWidget(m_canvasScroll, 1);

    auto* rightPanel = new QWidget(midWidget);
    buildRightPanel(rightPanel);
    midLay->addWidget(rightPanel, 0);

    outer->addWidget(midWidget, 1);

    // Exact GMS 1.4 5-panel StatusBar1 (Hint | (x,y) | Zoom | Size | Memory)
    m_statusBar = new QStatusBar(this);
    m_statusBar->setFixedHeight(20);
    m_sbHint = new QLabel(m_statusBar);
    m_sbPos = new QLabel(m_statusBar);
    m_sbZoom = new QLabel(m_statusBar);
    m_sbSize = new QLabel(m_statusBar);
    m_sbMemory = new QLabel(m_statusBar);
    m_sbPos->setFixedWidth(78);
    m_sbZoom->setFixedWidth(92);
    m_sbSize->setFixedWidth(106);
    m_sbMemory->setFixedWidth(110);
    m_statusBar->addWidget(m_sbHint, 1);
    m_statusBar->addPermanentWidget(m_sbPos);
    m_statusBar->addPermanentWidget(m_sbZoom);
    m_statusBar->addPermanentWidget(m_sbSize);
    m_statusBar->addPermanentWidget(m_sbMemory);
    outer->addWidget(m_statusBar, 0);

    applyCurrentSkin();
    setProperty("gm_disableBareMnemonics", true);
    setActiveTool(ToolPaint);
    updateUndoRedoUi();
    updatePreviewAndStatus();
}

void ImageEditorForm::buildMenusAndToolBar() {
    auto& skin = SkinManager::instance();
    m_menuBar = new QMenuBar(this);
    m_toolBar = new QToolBar(this);
    m_toolBar->setIconSize(QSize(16, 16));
    m_toolBar->setFixedHeight(27);
    m_toolBar->setMovable(false);

    // --- File Menu ---
    auto* mFile = m_menuBar->addMenu(tr("&File"));
    auto* actNew = mFile->addAction(skin.toolbarIcon(47), tr("&New..."), QKeySequence::New, this, &ImageEditorForm::onNewImage);
    auto* actOpen = mFile->addAction(skin.toolbarIcon(1), tr("&Open..."), QKeySequence::Open, this, &ImageEditorForm::onOpenImage);
    mFile->addSeparator();
    auto* actSave = mFile->addAction(skin.toolbarIcon(2), tr("&Save as PNG File..."), QKeySequence::Save, this, &ImageEditorForm::onSavePng);
    mFile->addSeparator();
    mFile->addAction(tr("Save Colour Palette..."), this, &ImageEditorForm::onSavePalette);
    mFile->addAction(tr("Load Colour Palette..."), this, &ImageEditorForm::onLoadPalette);
    mFile->addSeparator();
    m_actPrev = mFile->addAction(skin.toolbarIcon(96), tr("&Previous Image"), [this]() { switchFrame(m_currentFrame - 1); });
    m_actNext = mFile->addAction(skin.toolbarIcon(97), tr("N&ext Image"), [this]() { switchFrame(m_currentFrame + 1); });
    m_actPrev->setEnabled(m_multiFrame && m_currentFrame > 0);
    m_actNext->setEnabled(m_multiFrame && m_currentFrame + 1 < m_frames.size());
    mFile->addSeparator();
    auto* actClose = mFile->addAction(skin.toolbarIcon(18), tr("&Close Saving Changes"), [this]() {
        m_canvas->clearSelection(true);
        m_acceptedClose = true;
        accept();
    });

    // --- Edit Menu ---
    auto* mEdit = m_menuBar->addMenu(tr("&Edit"));
    m_actUndo = mEdit->addAction(skin.toolbarIcon(4), tr("&Undo"), QKeySequence::Undo, this, &ImageEditorForm::undo);
    m_actRedo = mEdit->addAction(skin.toolbarIcon(60), tr("&Redo"), QKeySequence(QStringLiteral("Ctrl+Shift+Z")), this, &ImageEditorForm::redo);
    mEdit->addSeparator();
    mEdit->addAction(skin.toolbarIcon(68), tr("&Erase to Left Color"), this, &ImageEditorForm::eraseToLeftColor);
    mEdit->addSeparator();
    mEdit->addAction(skin.toolbarIcon(65), tr("&Delete"), QKeySequence::Delete, this, &ImageEditorForm::deleteSelection);
    auto* actCut = mEdit->addAction(skin.toolbarIcon(5), tr("Cu&t"), QKeySequence::Cut, this, &ImageEditorForm::cutSelection);
    auto* actCopy = mEdit->addAction(skin.toolbarIcon(6), tr("&Copy"), QKeySequence::Copy, this, &ImageEditorForm::copySelection);
    auto* actPaste = mEdit->addAction(skin.toolbarIcon(7), tr("&Paste"), QKeySequence::Paste, this, &ImageEditorForm::pasteFromClipboard);
    auto* actPasteFile = mEdit->addAction(skin.toolbarIcon(26), tr("Paste from &File..."), this, &ImageEditorForm::pasteFromFile);
    mEdit->addSeparator();
    mEdit->addAction(skin.toolbarIcon(107), tr("Select &All"), QKeySequence::SelectAll, this, &ImageEditorForm::selectAll);

    // --- View Menu ---
    auto* mView = m_menuBar->addMenu(tr("&View"));
    auto* actZoomOut = mView->addAction(skin.toolbarIcon(91), tr("Zoom &Out"), [this]() { stepZoom(-1); });
    auto* actZoomNo = mView->addAction(skin.toolbarIcon(105), tr("&No Zoom"), [this]() { setZoom(1); });
    auto* actZoomIn = mView->addAction(skin.toolbarIcon(92), tr("Zoom &In"), [this]() { stepZoom(1); });
    mView->addSeparator();
    m_actGrid = mView->addAction(skin.toolbarIcon(25), tr("Toggle &Grid"));
    m_actGrid->setCheckable(true);
    m_actGrid->setChecked(m_showGrid);
    connect(m_actGrid, &QAction::toggled, this, [this](bool on) { m_showGrid = on; m_canvas->update(); });
    mView->addAction(skin.toolbarIcon(39), tr("G&rid Settings..."), this, &ImageEditorForm::onGridSettings);
    mView->addSeparator();
    m_actPreview = mView->addAction(skin.toolbarIcon(15), tr("Show &Preview"));
    m_actPreview->setCheckable(true);
    m_actPreview->setChecked(m_showPreview);
    connect(m_actPreview, &QAction::toggled, this, [this](bool on) {
        m_showPreview = on;
        if (m_previewBox) m_previewBox->setVisible(on);
    });
    mView->addSeparator();
    mView->addAction(skin.toolbarIcon(108), tr("Set &Transparency Background..."), this, &ImageEditorForm::onTransparencyBackground);
    mView->addSeparator();
    m_actScratch = mView->addAction(tr("Toggle &Scratch Page"));
    m_actScratch->setCheckable(true);
    connect(m_actScratch, &QAction::triggered, this, &ImageEditorForm::onToggleScratchPage);

    // --- Transform Menu ---
    auto* mTrans = m_menuBar->addMenu(tr("&Transform"));
    mTrans->addAction(skin.toolbarIcon(86), tr("&Shift..."), this, &ImageEditorForm::onShift);
    mTrans->addAction(skin.toolbarIcon(83), tr("&Mirror/Flip..."), this, &ImageEditorForm::onMirrorFlip);
    mTrans->addAction(skin.toolbarIcon(84), tr("&Rotate..."), this, &ImageEditorForm::onRotate);
    mTrans->addAction(skin.toolbarIcon(85), tr("Sc&ale..."), this, &ImageEditorForm::onScale);
    mTrans->addAction(skin.toolbarIcon(109), tr("S&kew..."), this, &ImageEditorForm::onSkew);
    mTrans->addSeparator();
    mTrans->addAction(skin.toolbarIcon(81), tr("Resize &Canvas..."), this, &ImageEditorForm::onResizeCanvas);
    mTrans->addAction(skin.toolbarIcon(87), tr("Str&etch..."), this, &ImageEditorForm::onStretchImage);
    mTrans->addAction(skin.toolbarIcon(75), tr("&Trim"), this, &ImageEditorForm::onTrimImage);

    // --- Image Effects Menu (ALL items backed by 1:1 TChangeForm live-preview dialog!) ---
    auto* mImg = m_menuBar->addMenu(tr("&Image"));
    mImg->addAction(skin.toolbarIcon(72), tr("Black and &White..."), [this]() { runEffectDialog(ImageEffectDialog::BlackAndWhite); });
    mImg->addAction(skin.toolbarIcon(74), tr("&Colorize..."), this, &ImageEditorForm::onColorize);
    mImg->addAction(skin.toolbarIcon(74), tr("C&olorize Partial..."), this, &ImageEditorForm::onColorizePartial);
    mImg->addAction(skin.toolbarIcon(79), tr("&Intensity..."), this, &ImageEditorForm::onIntensity);
    mImg->addAction(skin.toolbarIcon(101), tr("In&vert..."), [this]() { runEffectDialog(ImageEffectDialog::Invert); });
    mImg->addSeparator();
    mImg->addAction(skin.toolbarIcon(99), tr("&Make Opaque..."), [this]() { runEffectDialog(ImageEffectDialog::MakeOpaque); });
    mImg->addAction(skin.toolbarIcon(100), tr("&Erase a Color..."), this, &ImageEditorForm::onEraseColor);
    mImg->addAction(skin.toolbarIcon(98), tr("&Smooth Edges..."), [this]() { runEffectDialog(ImageEffectDialog::SmoothEdges); });
    mImg->addAction(skin.toolbarIcon(80), tr("O&pacity..."), this, &ImageEditorForm::onOpacityEffect);
    mImg->addAction(skin.toolbarIcon(112), tr("Set &Alpha from File..."), this, &ImageEditorForm::onSetAlphaFromFile);
    mImg->addAction(skin.toolbarIcon(78), tr("&Fade..."), this, &ImageEditorForm::onFade);
    mImg->addAction(skin.toolbarIcon(73), tr("&Blur..."), this, &ImageEditorForm::onBlur);
    mImg->addAction(skin.toolbarIcon(111), tr("S&harpen..."), this, &ImageEditorForm::onSharpen);
    mImg->addSeparator();
    mImg->addAction(skin.toolbarIcon(102), tr("O&utline..."), this, &ImageEditorForm::onOutline);
    mImg->addAction(skin.toolbarIcon(104), tr("Sha&dow..."), this, &ImageEditorForm::onShadow);
    mImg->addAction(skin.toolbarIcon(103), tr("&Glow..."), this, &ImageEditorForm::onGlow);
    mImg->addAction(skin.toolbarIcon(110), tr("B&uttonize..."), this, &ImageEditorForm::onButtonize);
    mImg->addAction(skin.toolbarIcon(106), tr("G&radient Fill..."), this, &ImageEditorForm::onGradientFill);

    // --- Exact ToolBar button sequence matching TImageEditorForm.json ---
    m_toolBar->addAction(actClose);
    m_toolBar->addAction(m_actPrev);
    m_toolBar->addAction(m_actNext);
    m_toolBar->addSeparator();
    m_toolBar->addAction(actNew);
    m_toolBar->addAction(actOpen);
    m_toolBar->addAction(actPasteFile);
    m_toolBar->addAction(actSave);
    m_toolBar->addSeparator();
    m_toolBar->addAction(m_actUndo);
    m_toolBar->addAction(m_actRedo);
    m_toolBar->addSeparator();
    m_toolBar->addAction(actCut);
    m_toolBar->addAction(actCopy);
    m_toolBar->addAction(actPaste);
    m_toolBar->addSeparator();
    m_toolBar->addAction(actZoomOut);
    m_toolBar->addAction(actZoomNo);
    m_toolBar->addAction(actZoomIn);
    m_toolBar->addSeparator();
    m_toolBar->addAction(m_actGrid);
    m_toolBar->addAction(m_actPreview);

    KeyBindingsRuntime::instance().autoBindFormMenus(QStringLiteral("ImageEditorForm"), m_menuBar);
}

void ImageEditorForm::buildLeftPanel(QWidget* parent) {
    auto& skin = SkinManager::instance();
    m_leftPanel = new QWidget(parent);
    m_leftPanel->setFixedWidth(102);
    // Authentic GMS 1.4 3D framed TSpeedButton chrome (visible grey raised/sunken bevel frames)
    if (skin.isDarkSkin()) {
        m_leftPanel->setStyleSheet(QStringLiteral(
            "QToolButton { background-color: #4E4E4E; border-top: 1px solid #6E6E6E; border-left: 1px solid #6E6E6E; "
            "border-right: 1px solid #1C1C1C; border-bottom: 1px solid #1C1C1C; padding: 0px; }"
            "QToolButton:hover { background-color: #5A5A5A; border: 1px solid %1; }"
            "QToolButton:checked, QToolButton:pressed { background-color: #323232; "
            "border-top: 1px solid #181818; border-left: 1px solid #181818; "
            "border-right: 1px solid #6E6E6E; border-bottom: 1px solid #6E6E6E; }")
            .arg(skin.colors().accent.name()));
    } else {
        m_leftPanel->setStyleSheet(QStringLiteral(
            "QToolButton { background-color: #E4E4E4; border-top: 1px solid #FFFFFF; border-left: 1px solid #FFFFFF; "
            "border-right: 1px solid #808080; border-bottom: 1px solid #808080; padding: 0px; }"
            "QToolButton:checked, QToolButton:pressed { background-color: #C8C8C8; "
            "border-top: 1px solid #808080; border-left: 1px solid #808080; "
            "border-right: 1px solid #FFFFFF; border-bottom: 1px solid #FFFFFF; }"));
    }

    // --- ToolsBox (exact 6, 0, 90, 164) with ALL 15 extracted glyphs ---
    auto* toolsBox = new QGroupBox(tr(" Tools "), m_leftPanel);
    toolsBox->setGeometry(6, 2, 90, 164);

    auto* toolGroup = new QButtonGroup(this);
    toolGroup->setExclusive(true);

    struct ToolDef { Tool id; int x; int y; const char* glyph; const char* tip; };
    const ToolDef defs[15] = {
        {ToolPaint,       3,  16, "PaintBtn",       "Draw on the image (D)"},
        {ToolSpray,      33,  16, "SprayBtn",       "Spray paint on the image (A)"},
        {ToolErase,      63,  16, "EraseBtn",       "Erase parts of the image (E)"},
        {ToolGetColor,    3,  45, "GetColorBtn",    "Pick a color from the image (C)"},
        {ToolLine,       33,  45, "LineBtn",        "Draw a line (L)"},
        {ToolPolygon,    63,  45, "PolygonBtn",     "Draw a polygon (P)"},
        {ToolRectangle,   3,  74, "RectangleBtn",   "Draw a rectangle (R)"},
        {ToolEllipse,    33,  74, "EllipseBtn",     "Draw an ellipse (I)"},
        {ToolRoundRect,  63,  74, "RoundRectBtn",   "Draw a rounded rectangle (O)"},
        {ToolSelectRect,  3, 103, "SRectBtn",       "Selecting a region (S)"},
        {ToolFill,       33, 103, "FillBtn",        "Fill an area (F)"},
        {ToolColorChange,63, 103, "ColorChangeBtn", "Change all pixels with the same color (H)"},
        {ToolText,        3, 132, "TextBtn",        "Draw text (T)"},
        {ToolSelectWand, 33, 132, "SWandBtn",       "Selecting using a magic wand (W)"},
        {ToolSelectSpray,63, 132, "SSprayBtn",      "Selecting by spraying (Y)"},
    };

    for (const auto& d : defs) {
        auto* btn = new QToolButton(toolsBox);
        btn->setGeometry(d.x, d.y, 24, 24);
        btn->setCheckable(true);
        btn->setChecked(d.id == ToolPaint);
        btn->setToolTip(tr(d.tip));
        btn->setIconSize(QSize(16, 16));
        btn->setIcon(skin.dfmGlyph(QStringLiteral(
            "TImageEditorForm_ImageEditorForm_TPanel_LeftPanel_TGroupBox_ToolsBox_TSpeedButton_%1_Glyph_Data.png")
            .arg(QLatin1String(d.glyph))));
        toolGroup->addButton(btn, static_cast<int>(d.id));
        m_toolBtns[static_cast<int>(d.id)] = btn;
        connect(btn, &QToolButton::clicked, this, [this, t = d.id]() { setActiveTool(t); });
    }

    // --- SizeGroup (6, y, 90, 72) with Size0Btn..Size5Btn glyphs ---
    m_sizeGroup = new QGroupBox(tr(" Size "), m_leftPanel);
    m_sizeGroup->setGeometry(6, 170, 90, 74);
    auto* szGrp = new QButtonGroup(this);
    szGrp->setExclusive(true);
    const QPoint szPos[6] = {{3, 16}, {32, 16}, {61, 16}, {3, 45}, {32, 45}, {61, 45}};
    for (int i = 0; i < 6; ++i) {
        auto* b = new QToolButton(m_sizeGroup);
        b->setGeometry(szPos[i].x(), szPos[i].y(), 24, 24);
        b->setCheckable(true);
        b->setChecked(i == 0);
        b->setIconSize(QSize(16, 16));
        b->setIcon(skin.dfmGlyph(QStringLiteral(
            "TImageEditorForm_ImageEditorForm_TPanel_LeftPanel_TGroupBox_SizeGroup_TSpeedButton_Size%1Btn_Glyph_Data.png")
            .arg(i)));
        szGrp->addButton(b, i);
        connect(b, &QToolButton::clicked, this, [this, i]() { m_brushSizeIdx = i; });
    }

    // --- HardnessGroup (6, y, 90, 55) ---
    m_hardnessGroup = new QGroupBox(tr(" Hardness "), m_leftPanel);
    m_hardnessGroup->setGeometry(6, 250, 90, 56);
    auto* hardSpin = new QSpinBox(m_hardnessGroup);
    hardSpin->setRange(0, 255);
    hardSpin->setValue(m_hardness);
    hardSpin->setGeometry(9, 17, 73, 19);
    styleLightSpinBox(hardSpin);
    auto* hardBar = new ValueSliderBar(255, m_hardnessGroup);
    hardBar->setValue(m_hardness);
    hardBar->setGeometry(9, 39, 73, 11);
    connect(hardSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this, hardBar](int v) {
        m_hardness = v; hardBar->setValue(v);
    });
    hardBar->onChanged = [this, hardSpin](int v) { m_hardness = v; hardSpin->setValue(v); };

    // --- ShapeGroup (6, y, 90, 135) with SpeedButton8..10 (32x16 glyphs) ---
    m_shapeGroup = new QGroupBox(tr(" Shape "), m_leftPanel);
    m_shapeGroup->setGeometry(6, 250, 90, 135);
    auto* shGrp = new QButtonGroup(this);
    shGrp->setExclusive(true);
    const int shGlyphs[3] = {8, 9, 10};
    const int shTops[3] = {17, 48, 77};
    const char* shTips[3] = {"Outline Only", "Outline and Filled", "Filled Only"};
    for (int i = 0; i < 3; ++i) {
        auto* b = new QToolButton(m_shapeGroup);
        b->setGeometry(12, shTops[i], 65, 25);
        b->setCheckable(true);
        b->setChecked(i == 1);
        b->setToolTip(tr(shTips[i]));
        b->setIconSize(QSize(32, 16));
        b->setIcon(skin.dfmGlyph(QStringLiteral(
            "TImageEditorForm_ImageEditorForm_TPanel_LeftPanel_TGroupBox_ShapeGroup_TSpeedButton_SpeedButton%1_Glyph_Data.png")
            .arg(shGlyphs[i])));
        shGrp->addButton(b, i);
        connect(b, &QToolButton::clicked, this, [this, i]() { m_shapeMode = i; });
    }
    auto* shAA = new QCheckBox(tr("Anti-alias"), m_shapeGroup);
    shAA->setGeometry(12, 108, 72, 17);
    connect(shAA, &QCheckBox::toggled, this, [this](bool on) { m_shapeAA = on; });

    // --- LineGroup (6, y, 90, 154) with SpeedButton1..4 (32x12 glyphs) ---
    m_lineGroup = new QGroupBox(tr(" Line "), m_leftPanel);
    m_lineGroup->setGeometry(6, 250, 90, 154);
    auto* lnGrp = new QButtonGroup(this);
    lnGrp->setExclusive(true);
    const int lnTops[4] = {17, 45, 73, 101};
    const char* lnTips[4] = {"Straight Line", "Arrow Right", "Arrow Left", "Double Arrow"};
    for (int i = 0; i < 4; ++i) {
        auto* b = new QToolButton(m_lineGroup);
        b->setGeometry(12, lnTops[i], 65, 22);
        b->setCheckable(true);
        b->setChecked(i == 0);
        b->setToolTip(tr(lnTips[i]));
        b->setIconSize(QSize(32, 12));
        b->setIcon(skin.dfmGlyph(QStringLiteral(
            "TImageEditorForm_ImageEditorForm_TPanel_LeftPanel_TGroupBox_LineGroup_TSpeedButton_SpeedButton%1_Glyph_Data.png")
            .arg(i + 1)));
        lnGrp->addButton(b, i);
        connect(b, &QToolButton::clicked, this, [this, i]() { m_lineStyle = i; });
    }
    auto* lnAA = new QCheckBox(tr("Anti-alias"), m_lineGroup);
    lnAA->setGeometry(12, 129, 72, 17);
    connect(lnAA, &QCheckBox::toggled, this, [this](bool on) { m_lineAA = on; });

    // --- FillGroup / Tolerance (6, y, 90, 80) ---
    m_fillGroup = new QGroupBox(tr(" Tolerance "), m_leftPanel);
    m_fillGroup->setGeometry(6, 170, 90, 80);
    auto* tolSpin = new QSpinBox(m_fillGroup);
    tolSpin->setRange(0, 64);
    tolSpin->setValue(m_tolerance);
    tolSpin->setGeometry(9, 17, 73, 19);
    styleLightSpinBox(tolSpin);
    auto* tolBar = new ValueSliderBar(64, m_fillGroup);
    tolBar->setValue(m_tolerance);
    tolBar->setGeometry(9, 39, 73, 11);
    auto* colOnlyCheck = new QCheckBox(tr("Color only"), m_fillGroup);
    colOnlyCheck->setGeometry(9, 56, 78, 17);
    connect(tolSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this, tolBar](int v) {
        m_tolerance = v; tolBar->setValue(v);
    });
    tolBar->onChanged = [this, tolSpin](int v) { m_tolerance = v; tolSpin->setValue(v); };
    connect(colOnlyCheck, &QCheckBox::toggled, this, [this](bool on) { m_colorOnly = on; });

    // --- FontGroup (6, y, 90, 97) with AlignLeft/Center/Right glyphs ---
    m_fontGroup = new QGroupBox(tr(" Font "), m_leftPanel);
    m_fontGroup->setGeometry(6, 170, 90, 97);
    m_fontBtn = new QToolButton(m_fontGroup);
    m_fontBtn->setText(QStringLiteral("Aa"));
    m_fontBtn->setFont(m_textFont);
    m_fontBtn->setGeometry(6, 16, 77, 45);
    m_fontBtn->setToolTip(tr("Select Font"));
    connect(m_fontBtn, &QToolButton::clicked, this, [this]() {
        bool ok = false;
        const QFont f = QFontDialog::getFont(&ok, m_textFont, this, tr("Select Text Font"));
        if (ok) {
            m_textFont = f;
            m_fontBtn->setFont(f);
        }
    });
    auto* alGrp = new QButtonGroup(this);
    alGrp->setExclusive(true);
    const char* alGlyphs[3] = {"AlignLeftBtn", "AlignCenterBtn", "AlignRightBtn"};
    const int alX[3] = {3, 32, 61};
    for (int i = 0; i < 3; ++i) {
        auto* b = new QToolButton(m_fontGroup);
        b->setGeometry(alX[i], 67, 23, 22);
        b->setCheckable(true);
        b->setChecked(i == 0);
        b->setIconSize(QSize(16, 16));
        b->setIcon(skin.dfmGlyph(QStringLiteral(
            "TImageEditorForm_ImageEditorForm_TPanel_LeftPanel_TGroupBox_FontGroup_TSpeedButton_%1_Glyph_Data.png")
            .arg(QLatin1String(alGlyphs[i]))));
        alGrp->addButton(b, i);
        connect(b, &QToolButton::clicked, this, [this, i]() { m_textAlign = i; });
    }
}

void ImageEditorForm::buildRightPanel(QWidget* rightPanel) {
    rightPanel->setFixedWidth(106);

    // --- ColorGroup (exact 6, 6, 90, 264) ---
    auto* colorGrp = new QGroupBox(tr(" Colors "), rightPanel);
    colorGrp->setGeometry(6, 4, 92, 264);

    auto* lLbl = new QLabel(tr("Left:"), colorGrp);
    lLbl->setGeometry(10, 15, 33, 13);
    auto* rLbl = new QLabel(tr("Right:"), colorGrp);
    rLbl->setGeometry(49, 15, 35, 13);

    m_leftSwatch = new ColorSwatchWidget(colorGrp);
    m_leftSwatch->setGeometry(9, 29, 29, 29);
    m_leftSwatch->setColor(m_leftColor);
    m_leftSwatch->setToolTip(tr("Click to change the left drawing color"));
    m_leftSwatch->onClicked = [this]() {
        const QColor c = QColorDialog::getColor(m_leftColor, this, tr("Select Left Color"));
        if (c.isValid()) { m_leftColor = c; m_leftSwatch->setColor(c); }
    };

    m_rightSwatch = new ColorSwatchWidget(colorGrp);
    m_rightSwatch->setGeometry(49, 29, 29, 29);
    m_rightSwatch->setColor(m_rightColor);
    m_rightSwatch->setToolTip(tr("Click to change the right drawing color"));
    m_rightSwatch->onClicked = [this]() {
        const QColor c = QColorDialog::getColor(m_rightColor, this, tr("Select Right Color"));
        if (c.isValid()) { m_rightColor = c; m_rightSwatch->setColor(c); }
    };

    m_paletteGrid = new PaletteGridWidget(&m_palette, colorGrp);
    m_paletteGrid->setGeometry(9, 63, 71, 94);
    m_paletteGrid->onColorPicked = [this](const QColor& c, bool isRight) {
        if (isRight) { m_rightColor = c; m_rightSwatch->setColor(c); }
        else { m_leftColor = c; m_leftSwatch->setColor(c); }
    };

    auto* spectrum = new SpectrumWidget(colorGrp);
    spectrum->setGeometry(9, 163, 71, 94);
    spectrum->onColorPicked = [this](const QColor& c, bool isRight) {
        if (isRight) { m_rightColor = c; m_rightSwatch->setColor(c); }
        else { m_leftColor = c; m_leftSwatch->setColor(c); }
    };

    // --- TransparencyGroup / Opacity (exact 6, 272, 92, 54) ---
    auto* opGrp = new QGroupBox(tr(" Opacity "), rightPanel);
    opGrp->setGeometry(6, 272, 92, 54);
    m_alphaSpin = new QSpinBox(opGrp);
    m_alphaSpin->setRange(0, 255);
    m_alphaSpin->setValue(m_opacity);
    m_alphaSpin->setGeometry(9, 17, 73, 19);
    styleLightSpinBox(m_alphaSpin);
    m_alphaBar = new ValueSliderBar(255, opGrp);
    m_alphaBar->setValue(m_opacity);
    m_alphaBar->setGeometry(9, 38, 73, 11);
    connect(m_alphaSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this](int v) {
        m_opacity = v; m_alphaBar->setValue(v);
    });
    m_alphaBar->onChanged = [this](int v) { m_opacity = v; m_alphaSpin->setValue(v); };

    // --- DrawModeGroup / Color Mode (exact 6, 330, 92, 56) ---
    auto* modeGrp = new QGroupBox(tr(" Color Mode "), rightPanel);
    modeGrp->setGeometry(6, 330, 92, 56);
    auto* blendRad = new QRadioButton(tr("Blend"), modeGrp);
    blendRad->setGeometry(9, 16, 74, 17);
    blendRad->setChecked(true);
    auto* replRad = new QRadioButton(tr("Replace"), modeGrp);
    replRad->setGeometry(9, 34, 74, 17);
    connect(replRad, &QRadioButton::toggled, this, [this](bool on) { m_replaceMode = on; });

    // --- Onion Skin GroupBox (exact 6, 390, 92, 128) ---
    m_onionGroup = new QGroupBox(tr("Onion Skin"), rightPanel);
    m_onionGroup->setGeometry(6, 390, 92, 128);
    auto* onAlphaSpin = new QSpinBox(m_onionGroup);
    onAlphaSpin->setRange(0, 255);
    onAlphaSpin->setValue(m_onionAlpha);
    onAlphaSpin->setGeometry(9, 15, 73, 19);
    styleLightSpinBox(onAlphaSpin);
    auto* onBar = new ValueSliderBar(255, m_onionGroup);
    onBar->setValue(m_onionAlpha);
    onBar->setGeometry(9, 36, 73, 10);
    connect(onAlphaSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this, onBar](int v) {
        m_onionAlpha = v; onBar->setValue(v); m_canvas->update();
    });
    onBar->onChanged = [this, onAlphaSpin](int v) {
        m_onionAlpha = v; onAlphaSpin->setValue(v); m_canvas->update();
    };

    auto* fwdLbl = new QLabel(tr("Forward"), m_onionGroup);
    fwdLbl->setGeometry(10, 48, 60, 12);
    auto* fwdSpin = new QSpinBox(m_onionGroup);
    fwdSpin->setRange(0, 4);
    fwdSpin->setValue(m_onionForward);
    fwdSpin->setGeometry(9, 61, 73, 19);
    styleLightSpinBox(fwdSpin);
    connect(fwdSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this](int v) {
        m_onionForward = v; m_canvas->update();
    });

    auto* bwdLbl = new QLabel(tr("Backwards"), m_onionGroup);
    bwdLbl->setGeometry(10, 82, 65, 12);
    auto* bwdSpin = new QSpinBox(m_onionGroup);
    bwdSpin->setRange(0, 4);
    bwdSpin->setValue(m_onionBackwards);
    bwdSpin->setGeometry(9, 96, 73, 19);
    styleLightSpinBox(bwdSpin);
    connect(bwdSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this](int v) {
        m_onionBackwards = v; m_canvas->update();
    });
    m_onionGroup->setEnabled(m_multiFrame && m_frames.size() > 1);

    // --- PreviewBox (exact 6, 524, 92, 136 matching TImageEditorForm.json) ---
    m_previewBox = new QGroupBox(tr(" Preview "), rightPanel);
    m_previewBox->setGeometry(6, 524, 92, 136);
    m_previewThumb = new PreviewThumbWidget(m_previewBox);
    m_previewThumb->setGeometry(6, 17, 80, 113);
}

void ImageEditorForm::updateToolOptionVisibility() {
    m_sizeGroup->hide();
    m_hardnessGroup->hide();
    m_shapeGroup->hide();
    m_lineGroup->hide();
    m_fillGroup->hide();
    m_fontGroup->hide();

    int y = 170;
    auto place = [&](QGroupBox* box) {
        box->move(6, y);
        box->show();
        y += box->height() + 6;
    };

    switch (m_tool) {
    case ToolPaint:
    case ToolErase:
        place(m_sizeGroup);
        break;
    case ToolSpray:
    case ToolSelectSpray:
        place(m_sizeGroup);
        place(m_hardnessGroup);
        break;
    case ToolLine:
        place(m_sizeGroup);
        place(m_lineGroup);
        break;
    case ToolPolygon:
    case ToolRectangle:
    case ToolEllipse:
    case ToolRoundRect:
        place(m_sizeGroup);
        place(m_shapeGroup);
        break;
    case ToolFill:
    case ToolColorChange:
    case ToolSelectWand:
        place(m_fillGroup);
        break;
    case ToolText:
        place(m_fontGroup);
        break;
    case ToolGetColor:
    case ToolSelectRect:
        break;
    }
}

void ImageEditorForm::setActiveTool(Tool tool) {
    if (m_canvas && tool != ToolSelectRect && tool != ToolSelectWand && tool != ToolSelectSpray) {
        // Keep selection mask active for painting inside selection, only commit floating paste
    }
    m_tool = tool;
    if (m_toolBtns[static_cast<int>(tool)]) {
        m_toolBtns[static_cast<int>(tool)]->setChecked(true);
    }
    updateToolOptionVisibility();
    if (m_canvas) {
        m_canvas->refreshCursor();
    }
    if (m_sbHint) {
        m_sbHint->setText(QLatin1Char(' ') + toolStatusHint(m_tool));
    }
}

void ImageEditorForm::pushUndoSnapshot() {
    m_undoStack.append({m_currentFrame, activeImage().copy()});
    if (m_undoStack.size() > 64) {
        m_undoStack.removeFirst();
    }
    m_redoStack.clear();
    updateUndoRedoUi();
}

void ImageEditorForm::undo() {
    if (m_undoStack.isEmpty()) return;
    const UndoEntry prev = m_undoStack.takeLast();
    m_redoStack.append({m_currentFrame, activeImage().copy()});
    if (m_multiFrame && !m_scratchMode && prev.frameIndex >= 0 && prev.frameIndex < m_frames.size()) {
        m_currentFrame = prev.frameIndex;
    }
    activeImage() = prev.image;
    m_canvas->syncCanvasSize();
    updateUndoRedoUi();
    updatePreviewAndStatus();
}

void ImageEditorForm::redo() {
    if (m_redoStack.isEmpty()) return;
    const UndoEntry next = m_redoStack.takeLast();
    m_undoStack.append({m_currentFrame, activeImage().copy()});
    if (m_multiFrame && !m_scratchMode && next.frameIndex >= 0 && next.frameIndex < m_frames.size()) {
        m_currentFrame = next.frameIndex;
    }
    activeImage() = next.image;
    m_canvas->syncCanvasSize();
    updateUndoRedoUi();
    updatePreviewAndStatus();
}

void ImageEditorForm::updateUndoRedoUi() {
    if (m_actUndo) m_actUndo->setEnabled(!m_undoStack.isEmpty());
    if (m_actRedo) m_actRedo->setEnabled(!m_redoStack.isEmpty());
}

void ImageEditorForm::updatePreviewAndStatus(const QPoint& hoverPx) {
    const QImage& img = activeImage();
    if (m_previewThumb) m_previewThumb->setImage(img);

    // Exact GMS 1.4 title format: "Image Editor: spr_player (1/2)"
    if (m_multiFrame) {
        const QString name = m_baseTitle.isEmpty() ? tr("Sprite") : m_baseTitle;
        setWindowTitle(tr("Image Editor: %1 (%2/%3)").arg(name).arg(m_currentFrame + 1).arg(m_frames.size()));
    } else if (!m_baseTitle.isEmpty()) {
        setWindowTitle(tr("Image Editor: %1").arg(m_baseTitle));
    } else {
        setWindowTitle(tr("Image Editor"));
    }

    if (m_sbHint) m_sbHint->setText(QLatin1Char(' ') + toolStatusHint(m_tool));
    if (m_sbPos) {
        if (img.rect().contains(hoverPx)) {
            m_sbPos->setText(tr(" (%1,%2)").arg(hoverPx.x()).arg(hoverPx.y()));
        } else {
            m_sbPos->setText(QStringLiteral(" (0,0)"));
        }
    }
    if (m_sbZoom) m_sbZoom->setText(tr(" Zoom: %1%").arg(m_zoom * 100));
    if (m_sbSize) m_sbSize->setText(tr(" Size: %1 x %2").arg(img.width()).arg(img.height()));
    if (m_sbMemory) {
        const int memKb = qMax(1, (img.width() * img.height() * 4) / 1024);
        m_sbMemory->setText(tr(" Memory: %1 KB").arg(memKb));
    }
}

void ImageEditorForm::switchFrame(int newIndex) {
    if (!m_multiFrame || newIndex < 0 || newIndex >= m_frames.size()) return;
    m_canvas->clearSelection(true);
    m_currentFrame = newIndex;
    m_actPrev->setEnabled(m_currentFrame > 0);
    m_actNext->setEnabled(m_currentFrame + 1 < m_frames.size());
    m_canvas->syncCanvasSize();
    updatePreviewAndStatus();
}

void ImageEditorForm::commitFloatingSelection() { m_canvas->clearSelection(true); }
void ImageEditorForm::cancelSelection() { m_canvas->clearSelection(false); }
void ImageEditorForm::selectAll() { m_canvas->selectEntireImage(); }
void ImageEditorForm::deleteSelection() { m_canvas->deleteSelectedPixels(); }

void ImageEditorForm::cutSelection() {
    copySelection();
    deleteSelection();
}

void ImageEditorForm::copySelection() {
    const QImage sel = m_canvas->copySelectedRegion();
    if (!sel.isNull()) {
        QApplication::clipboard()->setImage(sel);
    }
}

void ImageEditorForm::pasteFromClipboard() {
    const QImage img = QApplication::clipboard()->image();
    if (!img.isNull()) {
        m_canvas->beginFloatingPaste(img);
    }
}

void ImageEditorForm::pasteFromFile() {
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Paste Image from File"), QString(),
        tr("Images (*.png *.bmp *.gif *.jpg *.jpeg);;All Files (*.*)"));
    if (path.isEmpty()) return;
    QImage img(path);
    if (!img.isNull()) {
        m_canvas->beginFloatingPaste(img);
    }
}

void ImageEditorForm::eraseToLeftColor() {
    pushUndoSnapshot();
    QColor c = m_leftColor;
    c.setAlpha(m_opacity);
    activeImage().fill(c);
    m_dirty = true;
    m_canvas->update();
    updatePreviewAndStatus();
}

void ImageEditorForm::onNewImage() {
    int w = activeImage().width();
    int h = activeImage().height();
    if (ProvideValuesDialog::askTwo(this, tr("Create New Image"),
            {tr("Width:"), w, 1, 4096},
            {tr("Height:"), h, 1, 4096}, &w, &h)) {
        pushUndoSnapshot();
        QImage blank(w, h, QImage::Format_ARGB32);
        blank.fill(Qt::transparent);
        activeImage() = blank;
        m_dirty = true;
        m_canvas->syncCanvasSize();
        updatePreviewAndStatus();
    }
}

void ImageEditorForm::onOpenImage() {
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Open Image"), QString(),
        tr("Images (*.png *.bmp *.gif *.jpg *.jpeg);;All Files (*.*)"));
    if (path.isEmpty()) return;
    QImage img(path);
    if (img.isNull()) {
        VclMessageBox::warning(this, tr("Open Image"), tr("Failed to load image file."));
        return;
    }
    pushUndoSnapshot();
    activeImage() = img.convertToFormat(QImage::Format_ARGB32);
    m_dirty = true;
    m_canvas->syncCanvasSize();
    updatePreviewAndStatus();
}

void ImageEditorForm::onSavePng() {
    const QString path = QFileDialog::getSaveFileName(this, tr("Save as PNG"), QString(), tr("PNG Images (*.png)"));
    if (!path.isEmpty()) {
        activeImage().save(path, "PNG");
    }
}

void ImageEditorForm::onSavePalette() {
    const QString path = QFileDialog::getSaveFileName(this, tr("Save Palette"), QString(), tr("Palette Files (*.pal *.txt)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        for (const QColor& c : m_palette) {
            f.write(QStringLiteral("%1 %2 %3\n").arg(c.red()).arg(c.green()).arg(c.blue()).toUtf8());
        }
    }
}

void ImageEditorForm::onLoadPalette() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Load Palette"), QString(), tr("Palette Files (*.pal *.txt)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return;
    QVector<QColor> loaded;
    while (!f.atEnd()) {
        const QStringList parts = QString::fromUtf8(f.readLine()).simplified().split(QLatin1Char(' '));
        if (parts.size() >= 3) {
            loaded.append(QColor(parts[0].toInt(), parts[1].toInt(), parts[2].toInt()));
        }
    }
    if (!loaded.isEmpty()) {
        m_palette = loaded;
        m_paletteGrid->update();
    }
}

void ImageEditorForm::setZoom(int zoom) {
    m_zoom = qBound(1, zoom, 32);
    m_canvas->syncCanvasSize();
    m_canvas->refreshCursor();
    updatePreviewAndStatus();
}

void ImageEditorForm::stepZoom(int direction) {
    static constexpr int kLevels[] = {1, 2, 3, 4, 5, 6, 8, 10, 12, 16, 20, 24, 32};
    constexpr int kCount = int(sizeof(kLevels) / sizeof(kLevels[0]));
    if (direction > 0) {
        for (int i = 0; i < kCount; ++i) {
            if (kLevels[i] > m_zoom) {
                setZoom(kLevels[i]);
                return;
            }
        }
        setZoom(32);
    } else if (direction < 0) {
        for (int i = kCount - 1; i >= 0; --i) {
            if (kLevels[i] < m_zoom) {
                setZoom(kLevels[i]);
                return;
            }
        }
        setZoom(1);
    }
}

bool ImageEditorForm::eventFilter(QObject* watched, QEvent* event) {
    const bool isCanvasArea = m_canvasScroll &&
                              (watched == m_canvasScroll->viewport() || watched == m_canvas);
    if (isCanvasArea) {
        if (event->type() == QEvent::Wheel && watched == m_canvasScroll->viewport()) {
            auto* we = static_cast<QWheelEvent*>(event);
            const int delta = we->angleDelta().y();
            if (delta != 0) {
                stepZoom(delta > 0 ? 1 : -1);
                we->accept();
                return true;
            }
        } else if (event->type() == QEvent::MouseButtonPress) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::MiddleButton) {
                auto* hbar = m_canvasScroll->horizontalScrollBar();
                auto* vbar = m_canvasScroll->verticalScrollBar();
                if ((hbar && hbar->maximum() > 0) || (vbar && vbar->maximum() > 0)) {
                    m_panning = true;
                    m_panLastGlobal = me->globalPosition().toPoint();
                    m_canvasScroll->viewport()->setCursor(Qt::ClosedHandCursor);
                    if (m_canvas) m_canvas->setCursor(Qt::ClosedHandCursor);
                    me->accept();
                    return true;
                }
            }
        } else if (event->type() == QEvent::MouseMove && m_panning) {
            auto* me = static_cast<QMouseEvent*>(event);
            const QPoint cur = me->globalPosition().toPoint();
            const QPoint delta = cur - m_panLastGlobal;
            m_panLastGlobal = cur;
            if (auto* hbar = m_canvasScroll->horizontalScrollBar()) {
                hbar->setValue(hbar->value() - delta.x());
            }
            if (auto* vbar = m_canvasScroll->verticalScrollBar()) {
                vbar->setValue(vbar->value() - delta.y());
            }
            me->accept();
            return true;
        } else if (event->type() == QEvent::MouseButtonRelease && m_panning) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::MiddleButton) {
                m_panning = false;
                m_canvasScroll->viewport()->unsetCursor();
                if (m_canvas) {
                    m_canvas->unsetCursor();
                    m_canvas->refreshCursor();
                }
                me->accept();
                return true;
            }
        }
    }
    return VclDialog::eventFilter(watched, event);
}

void ImageEditorForm::onGridSettings() {
    GridSettingsDialog dlg(m_gridSettings, this);
    if (dlg.exec() == QDialog::Accepted) {
        m_gridSettings = dlg.resultSettings();
        m_showGrid = true;
        m_actGrid->setChecked(true);
        m_canvas->update();
    }
}

void ImageEditorForm::onTransparencyBackground() {
    TransparencyBgDialog dlg(globalTransparencyBgStyle(), this);
    if (dlg.exec() == QDialog::Accepted) {
        globalTransparencyBgStyle() = dlg.resultStyle();
        m_canvas->update();
        m_previewThumb->update();
    }
}

void ImageEditorForm::onToggleScratchPage() {
    m_canvas->clearSelection(true);
    m_scratchMode = !m_scratchMode;
    m_actScratch->setChecked(m_scratchMode);
    m_canvas->syncCanvasSize();
    updatePreviewAndStatus();
}

void ImageEditorForm::applyTransformOrEffect(const std::function<QImage(const QImage&)>& fn) {
    m_canvas->clearSelection(true);
    pushUndoSnapshot();
    activeImage() = fn(activeImage());
    m_dirty = true;
    m_canvas->syncCanvasSize();
    updatePreviewAndStatus();
}

void ImageEditorForm::runEffectDialog(ImageEffectDialog::Mode mode) {
    m_canvas->clearSelection(true);
    ImageEffectDialog dlg(mode, activeImage(), false, m_leftColor, m_rightColor, this);
    if (dlg.exec() == QDialog::Accepted) {
        applyTransformOrEffect([&dlg](const QImage& s) { return dlg.applyTo(s); });
    }
}

void ImageEditorForm::onShift() {
    runEffectDialog(ImageEffectDialog::Shift);
}

void ImageEditorForm::onMirrorFlip() {
    runEffectDialog(ImageEffectDialog::MirrorFlip);
}

void ImageEditorForm::onRotate() {
    runEffectDialog(ImageEffectDialog::Rotate);
}

void ImageEditorForm::onScale() {
    runEffectDialog(ImageEffectDialog::Scale);
}

void ImageEditorForm::onSkew() {
    runEffectDialog(ImageEffectDialog::Skew);
}

void ImageEditorForm::onResizeCanvas() {
    ResizeCanvasDialog dlg(ResizeCanvasDialog::ResizeCanvas, activeImage().width(), activeImage().height(), false, this);
    if (dlg.exec() == QDialog::Accepted) {
        const int nw = dlg.newWidth(), nh = dlg.newHeight(), anc = dlg.anchorCorner();
        applyTransformOrEffect([nw, nh, anc](const QImage& s) { return ImageOps::resizeCanvas(s, nw, nh, anc); });
    }
}

void ImageEditorForm::onStretchImage() {
    ResizeCanvasDialog dlg(ResizeCanvasDialog::StretchImage, activeImage().width(), activeImage().height(), false, this);
    if (dlg.exec() == QDialog::Accepted) {
        const int nw = dlg.newWidth(), nh = dlg.newHeight(), ql = dlg.qualityLevel();
        applyTransformOrEffect([nw, nh, ql](const QImage& s) { return ImageOps::stretch(s, nw, nh, ql); });
    }
}

void ImageEditorForm::onTrimImage() {
    int border = 0;
    if (ProvideValuesDialog::askOne(this, tr("Crop the Image"), tr("Border:"), 0, 0, 512, &border)) {
        applyTransformOrEffect([border](const QImage& s) { return ImageOps::trim(s, border); });
    }
}

void ImageEditorForm::onColorize() {
    runEffectDialog(ImageEffectDialog::Colorize);
}

void ImageEditorForm::onColorizePartial() {
    runEffectDialog(ImageEffectDialog::ColorizePartial);
}

void ImageEditorForm::onIntensity() {
    runEffectDialog(ImageEffectDialog::Intensity);
}

void ImageEditorForm::onEraseColor() {
    runEffectDialog(ImageEffectDialog::EraseColor);
}

void ImageEditorForm::onOpacityEffect() {
    runEffectDialog(ImageEffectDialog::Opacity);
}

void ImageEditorForm::onSetAlphaFromFile() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Select Alpha Mask Image"), QString(), tr("Images (*.png *.bmp *.jpg)"));
    if (path.isEmpty()) return;
    QImage mask(path);
    if (!mask.isNull()) {
        applyTransformOrEffect([=](const QImage& s) { return ImageOps::setAlphaFromImage(s, mask); });
    }
}

void ImageEditorForm::onFade() {
    runEffectDialog(ImageEffectDialog::Fade);
}

void ImageEditorForm::onBlur() {
    runEffectDialog(ImageEffectDialog::Blur);
}

void ImageEditorForm::onSharpen() {
    runEffectDialog(ImageEffectDialog::Sharpen);
}

void ImageEditorForm::onOutline() {
    runEffectDialog(ImageEffectDialog::Outline);
}

void ImageEditorForm::onShadow() {
    runEffectDialog(ImageEffectDialog::Shadow);
}

void ImageEditorForm::onGlow() {
    runEffectDialog(ImageEffectDialog::Glow);
}

void ImageEditorForm::onButtonize() {
    runEffectDialog(ImageEffectDialog::Buttonize);
}

void ImageEditorForm::onGradientFill() {
    runEffectDialog(ImageEffectDialog::GradientFill);
}

void ImageEditorForm::keyPressEvent(QKeyEvent* e) {
    const Qt::KeyboardModifiers cleanMods = e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier);
    const QKeySequence pressed(QKeyCombination(cleanMods, static_cast<Qt::Key>(e->key())));
    const auto& kb = KeyBindingsManager::instance();
    const QString formId = QStringLiteral("ImageEditorForm");

    auto matchTool = [&](const char* name, const QKeySequence& fallback, Tool tool) -> bool {
        const QKeySequence seq = kb.keySequence(formId, QLatin1String(name), fallback);
        if (!seq.isEmpty() && seq == pressed) {
            setActiveTool(tool);
            return true;
        }
        return false;
    };

    if (matchTool("PaintTool1", QKeySequence(Qt::Key_D), ToolPaint)) return;
    if (matchTool("SprayTool1", QKeySequence(Qt::Key_A), ToolSpray)) return;
    if (matchTool("EraserTool1", QKeySequence(Qt::Key_E), ToolErase)) return;
    if (matchTool("ColourPicker1", QKeySequence(Qt::Key_C), ToolGetColor)) return;
    if (matchTool("LineTool1", QKeySequence(Qt::Key_L), ToolLine)) return;
    if (matchTool("PolygonTool1", QKeySequence(Qt::Key_P), ToolPolygon)) return;
    if (matchTool("RectangleTool1", QKeySequence(Qt::Key_R), ToolRectangle)) return;
    if (matchTool("EllipseTool1", QKeySequence(Qt::Key_I), ToolEllipse)) return;
    if (matchTool("RoundRectangleTool1", QKeySequence(Qt::Key_O), ToolRoundRect)) return;
    if (matchTool("RectangleSelect1", QKeySequence(Qt::Key_S), ToolSelectRect)) return;
    if (matchTool("FillTool1", QKeySequence(Qt::Key_F), ToolFill)) return;
    if (matchTool("ColourChangeTool1", QKeySequence(Qt::Key_H), ToolColorChange)) return;
    if (matchTool("extTool1", QKeySequence(Qt::Key_T), ToolText)) return;
    if (matchTool("WandSelect1", QKeySequence(Qt::Key_W), ToolSelectWand)) return;
    if (matchTool("SpraySelect1", QKeySequence(Qt::Key_Y), ToolSelectSpray)) return;

    const QKeySequence scratchSeq = kb.keySequence(formId, QStringLiteral("oggleScratchPage2"), QKeySequence(Qt::Key_J));
    if (!scratchSeq.isEmpty() && scratchSeq == pressed) {
        onToggleScratchPage();
        return;
    }

    if (e->modifiers() == Qt::NoModifier) {
        switch (e->key()) {
        case Qt::Key_Escape: cancelSelection(); return;
        case Qt::Key_Return:
        case Qt::Key_Enter: commitFloatingSelection(); return;
        case Qt::Key_Left:  m_canvas->nudgeFloating(-1, 0); return;
        case Qt::Key_Right: m_canvas->nudgeFloating(1, 0); return;
        case Qt::Key_Up:    m_canvas->nudgeFloating(0, -1); return;
        case Qt::Key_Down:  m_canvas->nudgeFloating(0, 1); return;
        default: break;
        }
    }
    QDialog::keyPressEvent(e);
}

void ImageEditorForm::closeEvent(QCloseEvent* event) {
    if (!m_acceptedClose && m_dirty) {
        const auto reply = VclMessageBox::question(
            this, tr("Image Editor"),
            tr("Save changes to the image before closing?"),
            QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel,
            QMessageBox::Yes);
        if (reply == QMessageBox::Cancel) {
            event->ignore();
            return;
        }
        if (reply == QMessageBox::Yes) {
            m_canvas->clearSelection(true);
            m_acceptedClose = true;
            accept();
            return;
        }
    }
    QDialog::closeEvent(event);
}

} // namespace gmide

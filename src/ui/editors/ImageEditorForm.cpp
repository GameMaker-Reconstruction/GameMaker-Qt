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
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace gmide {

namespace {

// Exact GMS 1.4 selection spray radii: round(power(2.0, brushSizeIdx))
constexpr int kSelectSprayRadii[6] = {1, 2, 4, 8, 16, 32};
// Exact GMS 1.4 airbrush (DM_Spray) diameters for Size0..Size5
constexpr int kSprayDiameters[6] = {4, 8, 16, 32, 48, 64};
// Exact GMS 1.4 eraser (DM_Erase) diameters for Size0..Size5 (Size0 = 1x1 hard pixel)
constexpr int kEraseDiameters[6] = {1, 4, 8, 16, 32, 64};

// Exact GMS 1.4 PaintImageList 6 pixel-art circular brush bitmasks (16x16 centered at (8,8))
struct PaintBrushMask {
    int size;
    int offset;
    const char* rows[16];
};

const PaintBrushMask kPaintBrushes[6] = {
    {1, 0, {
        "#"
    }},
    {4, 2, {
        ".##.",
        "####",
        "####",
        ".##."
    }},
    {6, 3, {
        ".####.",
        "######",
        "######",
        "######",
        "######",
        ".####."
    }},
    {10, 5, {
        "...####...",
        "..######..",
        ".########.",
        "##########",
        "##########",
        "##########",
        "##########",
        ".########.",
        "..######..",
        "...####..."
    }},
    {14, 7, {
        ".....####.....",
        "...########...",
        "..##########..",
        ".############.",
        ".############.",
        "##############",
        "##############",
        "##############",
        "##############",
        ".############.",
        ".############.",
        "..##########..",
        "...########...",
        ".....####....."
    }},
    {16, 8, {
        ".....######.....",
        "...##########...",
        "..############..",
        ".##############.",
        ".##############.",
        "################",
        "################",
        "################",
        "################",
        "################",
        "################",
        ".##############.",
        ".##############.",
        "..############..",
        "...##########...",
        ".....######....."
    }}
};

inline bool isSelectionTool(ImageEditorForm::Tool t) {
    return t == ImageEditorForm::ToolSelectRect
        || t == ImageEditorForm::ToolSelectWand
        || t == ImageEditorForm::ToolSelectSpray;
}

// Exact GMS 1.4 HardnessFilter factor (0x00700a58)
inline double hardnessFactor(int hardness) {
    if (hardness >= 255) return 255.0;
    if (hardness >= 128) {
        const double d = double(hardness - 128) / 40.0;
        return 1.0 + d * d;
    }
    if (hardness > 0) return double(hardness) / 128.0;
    return 0.0;
}

// Build a soft radial alpha kernel matching GMS 1.4 SprayImageList + HardnessFilter
QVector<uchar> buildSoftRadialBrush(int diameter, int hardness) {
    const int d = qMax(1, diameter);
    QVector<uchar> mask(d * d, 0);
    if (d == 1) {
        mask[0] = 255;
        return mask;
    }
    const double factor = hardnessFactor(hardness);
    const double center = (d - 1) * 0.5;
    const double radius = d * 0.5;
    for (int y = 0; y < d; ++y) {
        for (int x = 0; x < d; ++x) {
            const double dist = std::hypot(double(x) - center, double(y) - center);
            const double falloff = qMax(0.0, 1.0 - dist / radius);
            const int a = qBound(0, qRound(falloff * 255.0 * factor), 255);
            mask[y * d + x] = static_cast<uchar>(a);
        }
    }
    return mask;
}

// Exact GMS 1.4 DM_Line / DM_Polygon Shift constraint (0 / 45 / 90 degree snap)
QPoint constrainLine45(const QPoint& start, const QPoint& cur) {
    const int dx = cur.x() - start.x();
    const int dy = cur.y() - start.y();
    const int adx = std::abs(dx);
    const int ady = std::abs(dy);
    int ex = cur.x();
    int ey = cur.y();
    if (ady > adx) {
        const int sx = (dx > 0) ? 1 : (dx < 0 ? -1 : 0);
        ex = start.x() + sx * ady;
    } else {
        const int sy = (dy > 0) ? 1 : (dy < 0 ? -1 : 0);
        ey = start.y() + sy * adx;
    }
    if (adx < std::abs(ex - start.x()) / 2) ex = start.x();
    if (ady < std::abs(ey - start.y()) / 2) ey = start.y();
    return QPoint(ex, ey);
}

// Exact GMS 1.4 DM_Shape Shift constraint (perfect square / circle)
QPoint constrainSquare(const QPoint& start, const QPoint& cur) {
    const int dx = cur.x() - start.x();
    const int dy = cur.y() - start.y();
    const int adx = std::abs(dx);
    const int ady = std::abs(dy);
    if (adx < ady) {
        const int sx = (dx >= 0) ? 1 : -1;
        return QPoint(start.x() + sx * ady, cur.y());
    }
    const int sy = (dy >= 0) ? 1 : -1;
    return QPoint(cur.x(), start.y() + sy * adx);
}

// Exact GMS 1.4 DM_Text line splitter: '#' denotes newline (also supports '\n')
QStringList splitTextLines(const QString& raw) {
    QString normalized = raw;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    normalized.replace(QLatin1Char('#'), QLatin1Char('\n'));
    return normalized.split(QLatin1Char('\n'));
}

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

QString toolStatusHint(ImageEditorForm::Tool tool, Qt::KeyboardModifiers mods = Qt::NoModifier) {
    const bool addMod = (mods & Qt::ShiftModifier) != 0;
    const bool subMod = (mods & Qt::ControlModifier) != 0;
    switch (tool) {
    case ImageEditorForm::ToolPaint:       return ImageEditorForm::tr("Paint with the mouse, <Shift> for hor/vert");
    case ImageEditorForm::ToolSpray:       return ImageEditorForm::tr("Spray with the mouse, <Shift> for hor/vert");
    case ImageEditorForm::ToolErase:       return ImageEditorForm::tr("Erase with the mouse (based on transparency)");
    case ImageEditorForm::ToolGetColor:    return ImageEditorForm::tr("Click on the image to pick a color");
    case ImageEditorForm::ToolLine:        return ImageEditorForm::tr("Draw a line. <Shift> for diagonal");
    case ImageEditorForm::ToolPolygon:     return ImageEditorForm::tr("Draw a polygon. <Esc> to end");
    case ImageEditorForm::ToolRectangle:   return ImageEditorForm::tr("Draw a rectangle. <Shift> for square, <Ctrl> from center");
    case ImageEditorForm::ToolEllipse:     return ImageEditorForm::tr("Draw an ellipse. <Shift> for circle, <Ctrl> from center");
    case ImageEditorForm::ToolRoundRect:   return ImageEditorForm::tr("Draw a rounded rectangle. <Shift> for square, <Ctrl> from center");
    case ImageEditorForm::ToolSelectRect:
        return addMod ? ImageEditorForm::tr("Add a region with the mouse")
             : subMod ? ImageEditorForm::tr("Remove a region with the mouse")
                      : ImageEditorForm::tr("Select a region with the mouse");
    case ImageEditorForm::ToolFill:        return ImageEditorForm::tr("Click on the image to flood-fill an area");
    case ImageEditorForm::ToolColorChange: return ImageEditorForm::tr("Click on a color to replace it with the drawing color");
    case ImageEditorForm::ToolText:        return ImageEditorForm::tr("Click the mouse to start a new text");
    case ImageEditorForm::ToolSelectWand:
        return addMod ? ImageEditorForm::tr("Click to add with magic wand")
             : subMod ? ImageEditorForm::tr("Click to remove with magic wand")
                      : ImageEditorForm::tr("Click to select with magic wand");
    case ImageEditorForm::ToolSelectSpray:
        return addMod ? ImageEditorForm::tr("Add selection by spraying")
             : subMod ? ImageEditorForm::tr("Remove selection by spraying")
                      : ImageEditorForm::tr("Spray selection with the mouse");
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

// Blend destination pixel toward replacement RGBA by coverage weight [0..255]
inline QRgb replaceWithCoverage(QRgb dst, const QColor& src, int targetAlpha, int cov) {
    if (cov <= 0) return dst;
    if (cov >= 255) return qRgba(src.red(), src.green(), src.blue(), targetAlpha);
    const int inv = 255 - cov;
    const int r = (src.red() * cov + qRed(dst) * inv + 127) / 255;
    const int g = (src.green() * cov + qGreen(dst) * inv + 127) / 255;
    const int b = (src.blue() * cov + qBlue(dst) * inv + 127) / 255;
    const int a = (targetAlpha * cov + qAlpha(dst) * inv + 127) / 255;
    return qRgba(r, g, b, a);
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

bool hasAnyMaskPixel(const QImage& mask) {
    if (mask.isNull()) return false;
    for (int y = 0; y < mask.height(); ++y) {
        const auto* s = reinterpret_cast<const QRgb*>(mask.constScanLine(y));
        for (int x = 0; x < mask.width(); ++x) {
            if (qAlpha(s[x]) > 0) return true;
        }
    }
    return false;
}

QRect computeMaskBounds(const QImage& mask) {
    if (mask.isNull()) return {};
    int minX = mask.width(), minY = mask.height(), maxX = -1, maxY = -1;
    for (int y = 0; y < mask.height(); ++y) {
        const auto* s = reinterpret_cast<const QRgb*>(mask.constScanLine(y));
        for (int x = 0; x < mask.width(); ++x) {
            if (qAlpha(s[x]) > 0) {
                minX = qMin(minX, x); minY = qMin(minY, y);
                maxX = qMax(maxX, x); maxY = qMax(maxY, y);
            }
        }
    }
    return (maxX >= minX && maxY >= minY) ? QRect(QPoint(minX, minY), QPoint(maxX, maxY)) : QRect();
}

void stampSelectDisc(QImage& mask, int cx, int cy, int radius, bool subtract) {
    if (mask.isNull()) return;
    const int w = mask.width();
    const int h = mask.height();
    const int r = qMax(1, radius);
    const int r2 = r * r;
    const int x0 = qMax(0, cx - r);
    const int x1 = qMin(w - 1, cx + r);
    const int y0 = qMax(0, cy - r);
    const int y1 = qMin(h - 1, cy + r);
    const QRgb val = subtract ? 0u : 0xFFFFFFFFu;
    for (int y = y0; y <= y1; ++y) {
        auto* row = reinterpret_cast<QRgb*>(mask.scanLine(y));
        const int dy2 = (y - cy) * (y - cy);
        for (int x = x0; x <= x1; ++x) {
            const int dx = x - cx;
            if (dx * dx + dy2 <= r2) {
                row[x] = val;
            }
        }
    }
}

void strokeSelectDisc(QImage& mask, const QPoint& p0, const QPoint& p1, int radius, bool subtract) {
    const double dx = double(p1.x() - p0.x());
    const double dy = double(p1.y() - p0.y());
    const double dist = std::hypot(dx, dy);
    if (dist < 1.0) {
        stampSelectDisc(mask, p1.x(), p1.y(), radius, subtract);
        return;
    }
    const int steps = int(std::floor(dist));
    const double sx = dx / dist;
    const double sy = dy / dist;
    double x = p0.x();
    double y = p0.y();
    for (int i = 0; i <= steps; ++i) {
        stampSelectDisc(mask, qRound(x), qRound(y), radius, subtract);
        x += sx;
        y += sy;
    }
    stampSelectDisc(mask, p1.x(), p1.y(), radius, subtract);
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
    void setEraserMode(bool on) { m_eraserMode = on; update(); }
    QColor color() const { return m_color; }
    std::function<void()> onClicked;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const QRect inner = rect().adjusted(1, 1, -1, -1);
        paintTransparencyBackground(p, inner);
        if (m_eraserMode) {
            const QIcon ic = SkinManager::instance().dfmGlyph(QStringLiteral(
                "TImageEditorForm_ImageEditorForm_TPanel_LeftPanel_TGroupBox_ToolsBox_TSpeedButton_EraseBtn_Glyph_Data.png"));
            ic.paint(&p, inner.adjusted(4, 4, -4, -4));
        } else {
            p.fillRect(inner, m_color);
        }
        p.setPen(QColor(172, 168, 153));
        p.drawRect(rect().adjusted(0, 0, -1, -1));
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton && onClicked) onClicked();
    }

private:
    QColor m_color = Qt::black;
    bool m_eraserMode = false;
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
// Matches GMS 1.4 DM_Select, DM_Text, DM_Brush (Paint/Spray/Erase), DM_Line,
// DM_Shape, DM_Polygon, DM_Fill, DM_ChangeColor, and DM_GetColor 1:1.
// ============================================================================
class ImageEditorForm::PixelCanvas : public QWidget {
public:
    enum SelState {
        SelNone = 0,
        SelMaskOnly = 1,
        SelDraggingAdd = 2,
        SelDraggingSub = 3,
        SelDraggingFloat = 4,
        SelFloatingIdle = 5
    };

    explicit PixelCanvas(ImageEditorForm* owner, QWidget* parent = nullptr)
        : QWidget(parent), m_owner(owner) {
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        m_antsTimer = new QTimer(this);
        m_antsTimer->setInterval(200);
        connect(m_antsTimer, &QTimer::timeout, this, [this]() {
            if (m_selState != SelNone) {
                m_antsPhase = (m_antsPhase + 1) & 7;
                update();
            }
        });
        syncCanvasSize();
    }

    void syncCanvasSize() {
        const QImage& img = m_owner->activeImage();
        const int z = m_owner->m_zoom;
        setFixedSize(qMax(1, img.width()) * z + 8, qMax(1, img.height()) * z + 8);
        update();
    }

    bool hasSelection() const { return m_selState != SelNone; }
    bool hasFloatingText() const { return m_textActive; }
    bool hasActivePolygon() const { return m_drawingPoly && !m_polyPoints.isEmpty(); }

    void updateHoverCursor(const QPoint& px, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        if (m_owner->m_panning) {
            setCursor(Qt::ClosedHandCursor);
            return;
        }
        if (m_owner->m_spaceDown) {
            setCursor(Qt::OpenHandCursor);
            return;
        }

        // Active floating text hover cursor & dynamic status hint (exact GMS 1.4 DM_Text)
        if (m_textActive) {
            if (activeTextRect().contains(px)) {
                setCursor(SkinManager::instance().customCursor(QStringLiteral("MOVE_CURSOR")));
                m_owner->setStatusHintOverride(ImageEditorForm::tr("Left to move, Right to change text"));
                return;
            }
            m_owner->setStatusHintOverride(ImageEditorForm::tr("Click the mouse to start a new text"));
            if (m_owner->activeImage().rect().contains(px)) {
                setCursor(SkinManager::instance().customCursor(QStringLiteral("TEXT_CURSOR")));
            } else {
                unsetCursor();
            }
            return;
        }

        // Global Ctrl temporary eyedropper for non-selection drawing tools (exact GMS 1.4 0xadfa94)
        if (isTempEyedropperActive(mods)) {
            m_owner->setStatusHintOverride(toolStatusHint(ToolGetColor));
            if (m_owner->activeImage().rect().contains(px)) {
                setCursor(SkinManager::instance().customCursor(QStringLiteral("PICK_CURSOR")));
            } else {
                unsetCursor();
            }
            return;
        }

        // Active selection hover cursor & dynamic status hint (exact GMS 1.4 DM_Select)
        if (isSelectionTool(m_owner->m_tool)) {
            const bool addMod = (mods & Qt::ShiftModifier) != 0;
            const bool subMod = (mods & Qt::ControlModifier) != 0;
            const bool inFloating = (m_selState == SelFloatingIdle || m_selState == SelDraggingFloat)
                                    && pointInActiveSelection(px);
            const bool inMaskMove = (m_selState == SelMaskOnly && !addMod && !subMod)
                                    && pointInActiveSelection(px);
            if (inFloating || inMaskMove) {
                setCursor(SkinManager::instance().customCursor(QStringLiteral("MOVE_CURSOR")));
                m_owner->setStatusHintOverride(ImageEditorForm::tr("Move with the mouse, <Right> for copy"));
                return;
            }
            m_owner->setStatusHintOverride(toolStatusHint(m_owner->m_tool, mods));
        } else {
            m_owner->setStatusHintOverride(QString());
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
        } else {
            m_owner->setStatusHintOverride(QString());
        }
    }

    // Called when Color / Opacity / Blend-Replace / Size / Shape / Font / Align changes (exact GMS 1.4 vtable +0x08)
    void refreshActiveOverlay() {
        if (m_textActive) {
            update();
            return;
        }
        if (m_drawingPoly && !m_polyPoints.isEmpty()) {
            renderActivePolygonToImage();
            update();
            m_owner->updatePreviewAndStatus();
            return;
        }
        if (m_selState == SelFloatingIdle || m_selState == SelDraggingFloat) {
            update();
        }
    }

    // Commit any active floating selection, floating text, or live polygon (exact GMS 1.4 FinishCurrentTool)
    void commitAllActiveTools() {
        commitActiveText();
        finishPolygon();
        clearSelection(true);
    }

    // Clear transient floating state without pushing undo (used by Undo/Redo)
    void discardTransientState() {
        m_dragging = false;
        m_draggingText = false;
        m_textActive = false;
        m_textString.clear();
        m_drawingPoly = false;
        m_polyPoints.clear();
        m_polyBackup = QImage();
        m_previewOverlay = QImage();
        m_strokeBackup = QImage();
        m_strokeAlpha.clear();
        resetSelectionState();
        m_owner->setStatusHintOverride(QString());
        update();
    }

    void clearSelection(bool commitFloating) {
        if (commitFloating && (m_selState == SelFloatingIdle || m_selState == SelDraggingFloat) && !m_floatingImg.isNull()) {
            compositeFloatingInto(m_owner->activeImage());
            m_owner->m_dirty = true;
        }
        resetSelectionState();
        m_owner->setStatusHintOverride(QString());
        update();
        m_owner->updatePreviewAndStatus();
    }

    void commitActiveText() {
        if (!m_textActive) return;
        m_owner->pushUndoSnapshot();
        compositeTextInto(m_owner->activeImage());
        m_owner->m_dirty = true;
        m_textActive = false;
        m_draggingText = false;
        m_textString.clear();
        m_owner->setStatusHintOverride(QString());
        update();
        m_owner->updatePreviewAndStatus();
    }

    void cancelActiveText() {
        if (!m_textActive) return;
        m_textActive = false;
        m_draggingText = false;
        m_textString.clear();
        m_owner->setStatusHintOverride(QString());
        update();
        m_owner->updatePreviewAndStatus();
    }

    void finishPolygon() {
        if (!m_drawingPoly) return;
        m_drawingPoly = false;
        m_polyPoints.clear();
        m_polyBackup = QImage();
        update();
        m_owner->updatePreviewAndStatus();
    }

    void selectEntireImage() {
        commitActiveText();
        finishPolygon();
        clearSelection(true);
        const QImage& img = m_owner->activeImage();
        m_selMask = QImage(img.size(), QImage::Format_ARGB32);
        m_selMask.fill(Qt::white);
        m_selState = SelMaskOnly;
        syncAntsTimer();
        update();
    }

    QImage copySelectedRegion() const {
        if ((m_selState == SelFloatingIdle || m_selState == SelDraggingFloat) && !m_floatingImg.isNull()) {
            const QRect r = computeMaskBounds(m_floatingMask);
            if (r.isEmpty()) return m_floatingImg.copy();
            QImage out(r.size(), QImage::Format_ARGB32);
            out.fill(Qt::transparent);
            for (int y = 0; y < r.height(); ++y) {
                for (int x = 0; x < r.width(); ++x) {
                    if (qAlpha(m_floatingMask.pixel(r.x() + x, r.y() + y)) > 0) {
                        out.setPixel(x, y, m_floatingImg.pixel(r.x() + x, r.y() + y));
                    }
                }
            }
            return out;
        }
        const QImage& img = m_owner->activeImage();
        if (m_selState == SelNone || m_selMask.isNull()) return img.copy();
        const QRect r = computeMaskBounds(m_selMask).intersected(img.rect());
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
        if (m_textActive) {
            cancelActiveText();
            return;
        }
        if (m_selState == SelFloatingIdle || m_selState == SelDraggingFloat) {
            // Discarding a lifted/pasted floating layer leaves the cut hole underneath (exact DM_Select.Delete)
            resetSelectionState();
            m_owner->m_dirty = true;
            update();
            m_owner->updatePreviewAndStatus();
            return;
        }
        m_owner->pushUndoSnapshot();
        QImage& img = m_owner->activeImage();
        if (m_selState == SelNone || m_selMask.isNull()) {
            img.fill(Qt::transparent);
        } else {
            for (int y = 0; y < img.height(); ++y) {
                const auto* ms = reinterpret_cast<const QRgb*>(m_selMask.constScanLine(y));
                auto* dst = reinterpret_cast<QRgb*>(img.scanLine(y));
                for (int x = 0; x < img.width(); ++x) {
                    if (qAlpha(ms[x]) > 0) dst[x] = 0u;
                }
            }
            resetSelectionState();
        }
        m_owner->m_dirty = true;
        update();
        m_owner->updatePreviewAndStatus();
    }

    void beginFloatingPaste(const QImage& img, const QPoint& initialPos = QPoint(0, 0)) {
        if (img.isNull()) return;
        commitActiveText();
        finishPolygon();
        clearSelection(true);
        m_owner->pushUndoSnapshot();
        m_floatingImg = img.convertToFormat(QImage::Format_ARGB32);
        m_floatingMask = QImage(m_floatingImg.size(), QImage::Format_ARGB32);
        m_floatingMask.fill(Qt::white);
        m_floatingOffset = initialPos;
        m_selState = SelFloatingIdle;
        m_owner->m_dirty = true;
        syncAntsTimer();
        update();
    }

    void nudgeFloating(int dx, int dy) {
        if (m_textActive) {
            m_textPos += QPoint(dx, dy);
            update();
            return;
        }
        if (m_selState == SelMaskOnly && !m_selMask.isNull()) {
            liftSelectionToFloat(true);
            m_selState = SelFloatingIdle;
            m_floatingOffset += QPoint(dx, dy);
            update();
            return;
        }
        if (m_selState == SelFloatingIdle || m_selState == SelDraggingFloat) {
            m_floatingOffset += QPoint(dx, dy);
            update();
        }
    }

    // Programmatic helpers for unit verification and text placement
    QRect activeTextRect() const {
        if (!m_textActive) return {};
        const QStringList lines = splitTextLines(m_textString);
        // Use a 96-DPI QImage paint device so metrics match compositeTextInto() on HiDPI monitors
        static const QImage kDpiRef(1, 1, QImage::Format_ARGB32);
        const QFontMetrics fm(m_owner->m_textFont, &kDpiRef);
        const int lineH = qMax(1, fm.height());
        int maxW = 1;
        for (const QString& ln : lines) {
            const int w = qMax(fm.horizontalAdvance(ln), fm.boundingRect(ln).width()) + 2;
            if (w > maxW) maxW = w;
        }
        return QRect(m_textPos, QSize(maxW, qMax(1, int(lines.size()) * lineH)));
    }

    void beginFloatingText(const QString& text, const QPoint& pos, bool useRightColor) {
        if (text.isEmpty()) return;
        commitActiveText();
        m_textActive = true;
        m_textString = text;
        m_textPos = pos;
        m_textRightBtn = useRightColor;
        m_draggingText = false;
        update();
    }

    const QImage& currentSelectionMask() const {
        return (m_selState == SelFloatingIdle || m_selState == SelDraggingFloat) ? m_floatingMask : m_selMask;
    }
    SelState selectionState() const { return m_selState; }
    QPoint floatingOffset() const { return m_floatingOffset; }
    QPoint activeTextPos() const { return m_textPos; }
    QString activeTextString() const { return m_textString; }

protected:
    QPoint widgetToPixel(const QPoint& pt) const {
        const int z = m_owner->m_zoom;
        int px = int(std::floor(double(pt.x() - 4) / double(z)));
        int py = int(std::floor(double(pt.y() - 4) / double(z)));
        if (m_owner->m_showGrid && m_owner->m_gridSettings.snapToGrid) {
            const int gx = qMax(1, m_owner->m_gridSettings.hSize);
            const int gy = qMax(1, m_owner->m_gridSettings.vSize);
            if (gx > 1) px = int(std::floor(double(px) / double(gx))) * gx;
            if (gy > 1) py = int(std::floor(double(py) / double(gy))) * gy;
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

        // Main image (compositing live floating selection or floating text using exact Blend/Replace mode)
        const bool showFloat = (m_selState == SelFloatingIdle || m_selState == SelDraggingFloat) && !m_floatingImg.isNull();
        if (showFloat || m_textActive) {
            QImage composited = m_previewOverlay.isNull() ? img.copy() : m_previewOverlay.copy();
            if (showFloat) compositeFloatingInto(composited);
            if (m_textActive) compositeTextInto(composited);
            p.drawImage(imgRect, composited);
        } else {
            const QImage& displayImg = m_previewOverlay.isNull() ? img : m_previewOverlay;
            p.drawImage(imgRect, displayImg);
        }

        // Pixel / custom grid (exact GMS 1.4 pmXor + threshold gridSize * zoom >= 4)
        const int gxPx = qMax(1, m_owner->m_gridSettings.hSize) * z;
        const int gyPx = qMax(1, m_owner->m_gridSettings.vSize) * z;
        if (m_owner->m_showGrid && gxPx >= 4 && gyPx >= 4) {
            p.save();
            if (m_owner->m_gridSettings.useXor) {
                p.setCompositionMode(QPainter::RasterOp_SourceXorDestination);
                p.setPen(QPen(Qt::white, 0));
            } else {
                QColor gc = m_owner->m_gridSettings.color;
                p.setPen(QPen(gc, 0));
            }
            for (int x = imgRect.left(); x <= imgRect.right(); x += gxPx) {
                p.drawLine(x, imgRect.top(), x, imgRect.bottom());
            }
            for (int y = imgRect.top(); y <= imgRect.bottom(); y += gyPx) {
                p.drawLine(imgRect.left(), y, imgRect.right(), y);
            }
            p.restore();
        }

        // Exact GMS 1.4 arbitrary-shape marching-ants pixel contour for selection mask / floating layer
        if (showFloat && !m_floatingMask.isNull()) {
            drawMaskContour(p, m_floatingMask, m_floatingOffset, z, img.rect());
        } else if (m_selState != SelNone && !m_selMask.isNull()) {
            drawMaskContour(p, m_selMask, QPoint(0, 0), z, img.rect());
        }

        // Exact GMS 1.4 XOR rubber-band rectangle while dragging Rect Select (DM_Select.DrawRubberRect)
        if ((m_selState == SelDraggingAdd || m_selState == SelDraggingSub)
            && m_owner->m_tool == ToolSelectRect && m_dragSelMoved && !m_dragSelRect.isEmpty()) {
            const QRect clamped = m_dragSelRect.intersected(img.rect());
            if (!clamped.isEmpty()) {
                const QRect sr(4 + clamped.x() * z, 4 + clamped.y() * z,
                               clamped.width() * z, clamped.height() * z);
                p.save();
                p.setCompositionMode(QPainter::RasterOp_SourceXorDestination);
                p.setPen(QPen(Qt::white, 0));
                p.setBrush(Qt::NoBrush);
                p.drawRect(sr.adjusted(0, 0, -1, -1));
                p.restore();
            }
        }

        // Exact GMS 1.4 dashed black/white bounding box around floating live text (DM_Text.RenderText)
        if (m_textActive) {
            const QRect tr = activeTextRect();
            const QRect sr(4 + tr.x() * z, 4 + tr.y() * z,
                           qMax(1, tr.width() * z), qMax(1, tr.height() * z));
            p.save();
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(Qt::black, 1));
            p.drawRect(sr.adjusted(0, 0, -1, -1));
            QPen wdash(Qt::white, 1);
            wdash.setDashPattern({4.0, 4.0});
            p.setPen(wdash);
            p.drawRect(sr.adjusted(0, 0, -1, -1));
            p.restore();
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
        m_owner->setStatusHintOverride(QString());
        m_owner->updatePreviewAndStatus();
        QWidget::leaveEvent(e);
    }

    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() != Qt::LeftButton && e->button() != Qt::RightButton) return;
        const bool rightBtn = (e->button() == Qt::RightButton);
        const Qt::KeyboardModifiers mods = e->modifiers();
        const QPoint px = widgetToPixel(e->pos());
        const QImage& img = m_owner->activeImage();

        // Global Ctrl temporary eyedropper (exact GMS 1.4 0xadf91e)
        if (isTempEyedropperActive(mods)) {
            m_tempPicking = true;
            m_activeButtonRight = rightBtn;
            m_dragging = true;
            pickColorAt(px, rightBtn);
            updateHoverCursor(px, mods);
            return;
        }

        const QColor primaryCol = rightBtn ? m_owner->m_rightColor : m_owner->m_leftColor;
        const QColor secondaryCol = rightBtn ? m_owner->m_leftColor : m_owner->m_rightColor;

        m_activeButtonRight = rightBtn;
        m_startPx = px;
        m_lastPx = px;

        // Selection tools (exact GMS 1.4 DM_Select.MouseDown @ 0x00ad57c4)
        if (isSelectionTool(m_owner->m_tool)) {
            handleSelectionMouseDown(px, rightBtn, mods);
            updateHoverCursor(px, mods);
            return;
        }

        // Text tool (exact GMS 1.4 DM_Text.MouseDown @ 0x00ae97cc)
        if (m_owner->m_tool == ToolText) {
            handleTextMouseDown(px, rightBtn);
            updateHoverCursor(px, mods);
            return;
        }

        m_dragging = true;

        switch (m_owner->m_tool) {
        case ToolPaint: {
            const bool eraseRight = rightBtn && m_owner->m_rightEraseMode;
            beginBrushStroke(px, primaryCol, eraseRight, /*isSpray=*/false, mods);
            break;
        }
        case ToolErase:
            beginBrushStroke(px, Qt::transparent, /*isErase=*/true, /*isSpray=*/false, mods);
            break;

        case ToolSpray:
            beginBrushStroke(px, primaryCol, /*isErase=*/false, /*isSpray=*/true, mods);
            break;

        case ToolGetColor:
            pickColorAt(px, rightBtn);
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

        case ToolPolygon:
            // Exact GMS 1.4 DM_Polygon.MouseDown: first click saves undo & adds 2 points; dragging moves newest vertex
            m_polyRightBtn = rightBtn;
            if (!m_drawingPoly) {
                m_owner->pushUndoSnapshot();
                m_polyBackup = m_owner->activeImage().copy();
                m_polyPoints.clear();
                m_polyPoints.append(px);
                m_polyPoints.append(px);
                m_drawingPoly = true;
            } else if (m_polyPoints.size() < 1000) {
                m_polyPoints.append(px);
            }
            renderActivePolygonToImage();
            update();
            m_owner->updatePreviewAndStatus(px);
            break;

        case ToolLine:
        case ToolRectangle:
        case ToolEllipse:
        case ToolRoundRect:
            renderShapePreview(px, primaryCol, secondaryCol, mods);
            update();
            break;

        default:
            m_dragging = false;
            break;
        }
        updateHoverCursor(px, mods);
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        const QPoint px = widgetToPixel(e->pos());
        const Qt::KeyboardModifiers mods = e->modifiers();
        m_hoverPx = px;
        m_owner->updatePreviewAndStatus(px);

        if (m_tempPicking && m_dragging) {
            pickColorAt(px, m_activeButtonRight);
            updateHoverCursor(px, mods);
            return;
        }

        if (m_draggingText) {
            m_textPos = px - m_textGrabOffset;
            update();
            return;
        }

        if (isSelectionTool(m_owner->m_tool)) {
            handleSelectionMouseMove(px, mods);
            updateHoverCursor(px, mods);
            return;
        }

        if (!m_dragging) {
            updateHoverCursor(px, mods);
            return;
        }

        const QColor primaryCol = m_activeButtonRight ? m_owner->m_rightColor : m_owner->m_leftColor;
        const QColor secondaryCol = m_activeButtonRight ? m_owner->m_leftColor : m_owner->m_rightColor;

        switch (m_owner->m_tool) {
        case ToolPaint:
        case ToolErase:
        case ToolSpray:
            continueBrushStroke(px);
            break;

        case ToolGetColor:
            pickColorAt(px, m_activeButtonRight);
            break;

        case ToolPolygon:
            if (m_drawingPoly && m_polyPoints.size() >= 2) {
                QPoint target = px;
                if (mods & Qt::ShiftModifier) {
                    target = constrainLine45(m_polyPoints[m_polyPoints.size() - 2], px);
                }
                m_polyPoints.last() = target;
                renderActivePolygonToImage();
                update();
                m_owner->updatePreviewAndStatus(target);
            }
            break;

        case ToolLine:
        case ToolRectangle:
        case ToolEllipse:
        case ToolRoundRect:
            renderShapePreview(px, primaryCol, secondaryCol, mods);
            update();
            break;

        default:
            break;
        }
        updateHoverCursor(px, mods);
    }

    void mouseReleaseEvent(QMouseEvent* e) override {
        const Qt::KeyboardModifiers mods = e->modifiers();
        const QPoint px = widgetToPixel(e->pos());

        if (m_tempPicking) {
            m_tempPicking = false;
            m_dragging = false;
            updateHoverCursor(px, mods);
            return;
        }

        if (m_draggingText) {
            m_draggingText = false;
            updateHoverCursor(px, mods);
            return;
        }

        if (isSelectionTool(m_owner->m_tool)) {
            handleSelectionMouseUp();
            updateHoverCursor(px, mods);
            return;
        }

        if (!m_dragging) return;
        m_dragging = false;
        m_strokeBackup = QImage();
        m_strokeAlpha.clear();
        m_axisLock = -1;

        if (!m_previewOverlay.isNull()) {
            m_owner->pushUndoSnapshot();
            m_owner->activeImage() = m_previewOverlay;
            m_previewOverlay = QImage();
            m_owner->m_dirty = true;
            update();
            m_owner->updatePreviewAndStatus();
        }
        updateHoverCursor(px, mods);
    }

    void mouseDoubleClickEvent(QMouseEvent* e) override {
        if (m_owner->m_tool == ToolPolygon && m_drawingPoly) {
            finishPolygon();
            e->accept();
            return;
        }
        QWidget::mouseDoubleClickEvent(e);
    }

private:
    bool isTempEyedropperActive(Qt::KeyboardModifiers mods) const {
        // Exact GMS 1.4 0xadf91e: bare Ctrl triggers temporary eyedropper when idle
        // (excludes Selection tools, Eyedropper, and Eraser; Shift+Ctrl stays in shape tool)
        if (mods != Qt::ControlModifier) return false;
        if (m_dragging || m_draggingText || m_drawingPoly) return false;
        if (isSelectionTool(m_owner->m_tool) || m_owner->m_tool == ToolGetColor || m_owner->m_tool == ToolErase) {
            return false;
        }
        return true;
    }

    void syncAntsTimer() {
        if (m_selState != SelNone) {
            if (!m_antsTimer->isActive()) m_antsTimer->start();
        } else {
            m_antsTimer->stop();
        }
    }

    void resetSelectionState() {
        m_selState = SelNone;
        m_selMask = QImage();
        m_dragSelRect = QRect();
        m_floatingImg = QImage();
        m_floatingMask = QImage();
        m_floatingOffset = QPoint();
        syncAntsTimer();
    }

    static bool maskContains(const QImage& mask, const QPoint& pt) {
        return !mask.isNull() && mask.rect().contains(pt) && qAlpha(mask.pixel(pt)) > 0;
    }

    bool pointInActiveSelection(const QPoint& px) const {
        if (m_selState == SelFloatingIdle || m_selState == SelDraggingFloat) {
            return maskContains(m_floatingMask, px - m_floatingOffset);
        }
        if (m_selState == SelMaskOnly) {
            return maskContains(m_selMask, px);
        }
        return false;
    }

    void ensureMaskSized() {
        const QSize sz = m_owner->activeImage().size();
        if (m_selMask.size() != sz) {
            m_selMask = QImage(sz, QImage::Format_ARGB32);
            m_selMask.fill(Qt::transparent);
        }
    }

    void liftSelectionToFloat(bool cutFromImage) {
        QImage& img = m_owner->activeImage();
        m_owner->pushUndoSnapshot();
        m_floatingMask = m_selMask.copy();
        m_floatingImg = QImage(img.size(), QImage::Format_ARGB32);
        m_floatingImg.fill(Qt::transparent);
        m_floatingOffset = QPoint(0, 0);
        for (int y = 0; y < img.height(); ++y) {
            const auto* ms = reinterpret_cast<const QRgb*>(m_selMask.constScanLine(y));
            auto* src = reinterpret_cast<QRgb*>(img.scanLine(y));
            auto* flt = reinterpret_cast<QRgb*>(m_floatingImg.scanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                if (qAlpha(ms[x]) > 0) {
                    flt[x] = src[x];
                    if (cutFromImage) src[x] = 0u;
                }
            }
        }
        m_selMask = QImage();
        m_owner->m_dirty = true;
    }

    void compositeFloatingInto(QImage& dst) const {
        if (m_floatingImg.isNull() || m_floatingMask.isNull()) return;
        const int dw = dst.width(), dh = dst.height();
        const int fw = m_floatingImg.width(), fh = m_floatingImg.height();
        const int ox = m_floatingOffset.x(), oy = m_floatingOffset.y();
        for (int y = 0; y < fh; ++y) {
            const int dy = y + oy;
            if (dy < 0 || dy >= dh) continue;
            const auto* ms = reinterpret_cast<const QRgb*>(m_floatingMask.constScanLine(y));
            const auto* flt = reinterpret_cast<const QRgb*>(m_floatingImg.constScanLine(y));
            auto* out = reinterpret_cast<QRgb*>(dst.scanLine(dy));
            for (int x = 0; x < fw; ++x) {
                if (qAlpha(ms[x]) == 0) continue;
                const int dx = x + ox;
                if (dx < 0 || dx >= dw) continue;
                const QRgb sp = flt[x];
                if (m_owner->m_replaceMode) {
                    out[dx] = sp;
                } else {
                    out[dx] = blendPixel(out[dx], QColor::fromRgb(sp), qAlpha(sp), false);
                }
            }
        }
    }

    void drawMaskContour(QPainter& p, const QImage& mask, const QPoint& offset, int z, const QRect& imgBounds) const {
        if (mask.isNull() || z <= 0) return;
        const int mw = mask.width();
        const int mh = mask.height();
        const int iw = imgBounds.width();
        const int ih = imgBounds.height();
        const int ox = offset.x();
        const int oy = offset.y();

        auto isSel = [&](int mx, int my) -> bool {
            if (mx < 0 || my < 0 || mx >= mw || my >= mh) return false;
            return qAlpha(reinterpret_cast<const QRgb*>(mask.constScanLine(my))[mx]) > 0;
        };

        p.save();
        if (z == 1) {
            // Exact GMS 1.4 DM_Select.DrawMaskContour at 100% zoom
            for (int my = 0; my < mh; ++my) {
                const int dy = my + oy;
                if (dy < 0 || dy >= ih) continue;
                const auto* row = reinterpret_cast<const QRgb*>(mask.constScanLine(my));
                for (int mx = 0; mx < mw; ++mx) {
                    if (qAlpha(row[mx]) == 0) continue;
                    const int dx = mx + ox;
                    if (dx < 0 || dx >= iw) continue;
                    const bool boundary = (mx == 0 || mx == mw - 1 || my == 0 || my == mh - 1
                                           || !isSel(mx - 1, my) || !isSel(mx + 1, my)
                                           || !isSel(mx, my - 1) || !isSel(mx, my + 1));
                    if (!boundary) continue;
                    const int phase = (100000 - my - mx + m_antsPhase) & 7;
                    p.setPen(phase < 4 ? Qt::black : Qt::white);
                    p.drawPoint(4 + dx, 4 + dy);
                }
            }
            p.restore();
            return;
        }

        // At zoom >= 2: merge contiguous exposed pixel edges into crisp 1px screen-space marching-ants runs
        QPen blackPen(Qt::black, 1);
        QPen whitePen(Qt::white, 1);
        whitePen.setDashPattern({4.0, 4.0});

        auto drawHRun = [&](int dx0, int dx1, int sy) {
            const int sx0 = 4 + dx0 * z;
            const int sx1 = 4 + (dx1 + 1) * z - 1;
            p.setPen(blackPen);
            p.drawLine(sx0, sy, sx1, sy);
            whitePen.setDashOffset(double((sx0 + sy - m_antsPhase) & 7));
            p.setPen(whitePen);
            p.drawLine(sx0, sy, sx1, sy);
        };
        auto drawVRun = [&](int sx, int dy0, int dy1) {
            const int sy0 = 4 + dy0 * z;
            const int sy1 = 4 + (dy1 + 1) * z - 1;
            p.setPen(blackPen);
            p.drawLine(sx, sy0, sx, sy1);
            whitePen.setDashOffset(double((sx + sy0 - m_antsPhase) & 7));
            p.setPen(whitePen);
            p.drawLine(sx, sy0, sx, sy1);
        };

        // Horizontal exposed edges (top & bottom of selected pixels)
        for (int my = 0; my < mh; ++my) {
            const int dy = my + oy;
            if (dy < 0 || dy >= ih) continue;
            const int syTop = 4 + dy * z;
            const int syBot = 4 + (dy + 1) * z - 1;
            int topStart = -1, botStart = -1;
            for (int mx = 0; mx <= mw; ++mx) {
                const int dx = mx + ox;
                const bool inX = (mx < mw && dx >= 0 && dx < iw);
                const bool sel = inX && isSel(mx, my);
                const bool topEdge = sel && (dy == 0 || !isSel(mx, my - 1));
                const bool botEdge = sel && (dy == ih - 1 || !isSel(mx, my + 1));

                if (topEdge) {
                    if (topStart < 0) topStart = dx;
                } else if (topStart >= 0) {
                    drawHRun(topStart, dx - 1, syTop);
                    topStart = -1;
                }
                if (botEdge) {
                    if (botStart < 0) botStart = dx;
                } else if (botStart >= 0) {
                    drawHRun(botStart, dx - 1, syBot);
                    botStart = -1;
                }
            }
        }

        // Vertical exposed edges (left & right of selected pixels)
        for (int mx = 0; mx < mw; ++mx) {
            const int dx = mx + ox;
            if (dx < 0 || dx >= iw) continue;
            const int sxLeft = 4 + dx * z;
            const int sxRight = 4 + (dx + 1) * z - 1;
            int leftStart = -1, rightStart = -1;
            for (int my = 0; my <= mh; ++my) {
                const int dy = my + oy;
                const bool inY = (my < mh && dy >= 0 && dy < ih);
                const bool sel = inY && isSel(mx, my);
                const bool leftEdge = sel && (dx == 0 || !isSel(mx - 1, my));
                const bool rightEdge = sel && (dx == iw - 1 || !isSel(mx + 1, my));

                if (leftEdge) {
                    if (leftStart < 0) leftStart = dy;
                } else if (leftStart >= 0) {
                    drawVRun(sxLeft, leftStart, dy - 1);
                    leftStart = -1;
                }
                if (rightEdge) {
                    if (rightStart < 0) rightStart = dy;
                } else if (rightStart >= 0) {
                    drawVRun(sxRight, rightStart, dy - 1);
                    rightStart = -1;
                }
            }
        }
        p.restore();
    }

    void handleSelectionMouseDown(const QPoint& px, bool rightBtn, Qt::KeyboardModifiers mods) {
        const bool addMod = (mods & Qt::ShiftModifier) != 0;
        const bool subMod = (mods & Qt::ControlModifier) != 0;
        const int radius = kSelectSprayRadii[qBound(0, m_owner->m_brushSizeIdx, 5)];

        auto startNewSelection = [&](bool clearOld, bool subtract) {
            if (clearOld) {
                m_selMask = QImage(m_owner->activeImage().size(), QImage::Format_ARGB32);
                m_selMask.fill(Qt::transparent);
            } else {
                ensureMaskSized();
            }
            if (m_owner->m_tool == ToolSelectRect) {
                m_selState = subtract ? SelDraggingSub : SelDraggingAdd;
                m_dragSelRect = QRect(px, px);
                m_dragSelMoved = false;
            } else if (m_owner->m_tool == ToolSelectWand) {
                if (m_owner->activeImage().rect().contains(px)) {
                    applyMagicWandSelect(px, subtract);
                }
                m_selState = hasAnyMaskPixel(m_selMask) ? SelMaskOnly : SelNone;
            } else {
                // ToolSelectSpray: exact circular disc brush
                m_selState = subtract ? SelDraggingSub : SelDraggingAdd;
                stampSelectDisc(m_selMask, px.x(), px.y(), radius, subtract);
            }
            syncAntsTimer();
            update();
        };

        if (m_selState == SelNone) {
            startNewSelection(true, subMod);
            return;
        }

        if (m_selState == SelMaskOnly) {
            if (addMod) {
                startNewSelection(false, false);
                return;
            }
            if (subMod) {
                startNewSelection(false, true);
                return;
            }
            if (pointInActiveSelection(px)) {
                // Left-drag cuts & moves; Right-drag copies & moves (exact GMS 1.4 0xad5aa9)
                liftSelectionToFloat(/*cutFromImage=*/!rightBtn);
                m_selState = SelDraggingFloat;
                m_floatGrabOffset = px - m_floatingOffset;
                syncAntsTimer();
                update();
                return;
            }
            // Clicked outside existing selection -> clear and start fresh
            startNewSelection(true, false);
            return;
        }

        if (m_selState == SelFloatingIdle) {
            if (pointInActiveSelection(px)) {
                // Right-click inside floating selection stamps a copy underneath & keeps dragging (exact 0xad5c06)
                if (rightBtn) {
                    m_owner->pushUndoSnapshot();
                    compositeFloatingInto(m_owner->activeImage());
                    m_owner->m_dirty = true;
                }
                m_selState = SelDraggingFloat;
                m_floatGrabOffset = px - m_floatingOffset;
                update();
                return;
            }
            // Clicked outside floating selection -> commit floating layer & start new selection
            compositeFloatingInto(m_owner->activeImage());
            m_owner->m_dirty = true;
            resetSelectionState();
            startNewSelection(true, false);
        }
    }

    void handleSelectionMouseMove(const QPoint& px, Qt::KeyboardModifiers) {
        if (m_selState == SelDraggingFloat) {
            m_floatingOffset = px - m_floatGrabOffset;
            update();
            return;
        }
        if (m_selState == SelDraggingAdd || m_selState == SelDraggingSub) {
            const bool subtract = (m_selState == SelDraggingSub);
            if (m_owner->m_tool == ToolSelectRect) {
                if (px != m_startPx) m_dragSelMoved = true;
                m_dragSelRect = QRect(m_startPx, px).normalized();
                update();
            } else if (m_owner->m_tool == ToolSelectSpray) {
                const int radius = kSelectSprayRadii[qBound(0, m_owner->m_brushSizeIdx, 5)];
                strokeSelectDisc(m_selMask, m_lastPx, px, radius, subtract);
                m_lastPx = px;
                update();
            }
        }
    }

    void handleSelectionMouseUp() {
        if (m_selState == SelDraggingFloat) {
            m_selState = SelFloatingIdle;
            update();
            m_owner->updatePreviewAndStatus();
            return;
        }
        if (m_selState == SelDraggingAdd || m_selState == SelDraggingSub) {
            const bool subtract = (m_selState == SelDraggingSub);
            if (m_owner->m_tool == ToolSelectRect && m_dragSelMoved && !m_dragSelRect.isEmpty()) {
                ensureMaskSized();
                const QRect r = m_dragSelRect.intersected(m_selMask.rect());
                if (!r.isEmpty()) {
                    const QRgb val = subtract ? 0u : 0xFFFFFFFFu;
                    for (int y = r.top(); y <= r.bottom(); ++y) {
                        auto* row = reinterpret_cast<QRgb*>(m_selMask.scanLine(y));
                        for (int x = r.left(); x <= r.right(); ++x) row[x] = val;
                    }
                }
            }
            m_dragSelRect = QRect();
            m_dragSelMoved = false;
            m_selState = hasAnyMaskPixel(m_selMask) ? SelMaskOnly : SelNone;
            if (m_selState == SelNone) m_selMask = QImage();
            syncAntsTimer();
            update();
        }
    }

    // Exact GMS 1.4 DM_Text.MouseDown @ 0x00ae97cc
    void handleTextMouseDown(const QPoint& px, bool rightBtn) {
        if (m_textActive) {
            if (activeTextRect().contains(px)) {
                if (rightBtn) {
                    VclTextPromptDialog dlg(ImageEditorForm::tr("Drawing a Text"),
                                            ImageEditorForm::tr("The Text (use # for newline):"),
                                            m_owner, m_textString, /*singleLine=*/true);
                    if (dlg.exec() == QDialog::Accepted) {
                        if (dlg.text().isEmpty()) {
                            cancelActiveText();
                        } else {
                            m_textString = dlg.text();
                            update();
                        }
                    }
                    return;
                }
                // Left-click inside text box -> drag to move
                m_draggingText = true;
                m_textGrabOffset = px - m_textPos;
                return;
            }
            // Clicked outside text box -> commit current text, then immediately prompt for new text
            commitActiveText();
        }

        VclTextPromptDialog dlg(ImageEditorForm::tr("Drawing a Text"),
                                ImageEditorForm::tr("The Text (use # for newline):"),
                                m_owner, QString(), /*singleLine=*/true);
        if (dlg.exec() == QDialog::Accepted && !dlg.text().isEmpty()) {
            m_textActive = true;
            m_textString = dlg.text();
            m_textPos = QPoint(px.x(), px.y() - 7);
            m_textRightBtn = rightBtn;
            m_draggingText = false;
            update();
        }
    }

    void compositeTextInto(QImage& dst) const {
        if (!m_textActive || m_textString.isEmpty() || dst.isNull()) return;
        const QStringList lines = splitTextLines(m_textString);
        const QRect bounds = activeTextRect();
        if (bounds.isEmpty()) return;

        QImage buf(bounds.size(), QImage::Format_ARGB32_Premultiplied);
        buf.fill(Qt::transparent);
        const QFontMetrics fm(m_owner->m_textFont, &buf);
        const int lineH = qMax(1, fm.height());
        {
            QPainter tp(&buf);
            tp.setFont(m_owner->m_textFont);
            tp.setPen(Qt::white);
            int curY = 0;
            for (const QString& ln : lines) {
                const int lw = fm.horizontalAdvance(ln);
                int xOff = 0;
                if (m_owner->m_textAlign == 1) xOff = (bounds.width() - lw) / 2;
                else if (m_owner->m_textAlign == 2) xOff = bounds.width() - lw;
                tp.drawText(QRect(xOff, curY, qMax(1, bounds.width() - xOff), lineH),
                            Qt::AlignLeft | Qt::AlignTop, ln);
                curY += lineH;
            }
        }
        const QImage alphaImg = buf.convertToFormat(QImage::Format_ARGB32);
        const QColor col = m_textRightBtn ? m_owner->m_rightColor : m_owner->m_leftColor;
        const int dw = dst.width(), dh = dst.height();
        for (int y = 0; y < alphaImg.height(); ++y) {
            const int dy = bounds.y() + y;
            if (dy < 0 || dy >= dh) continue;
            const auto* srcRow = reinterpret_cast<const QRgb*>(alphaImg.constScanLine(y));
            auto* dstRow = reinterpret_cast<QRgb*>(dst.scanLine(dy));
            for (int x = 0; x < alphaImg.width(); ++x) {
                const int ta = qAlpha(srcRow[x]);
                if (ta == 0) continue;
                const int dx = bounds.x() + x;
                if (dx < 0 || dx >= dw) continue;
                const int effA = (ta * m_owner->m_opacity + 127) / 255;
                if (m_owner->m_replaceMode) {
                    dstRow[dx] = replaceWithCoverage(dstRow[dx], col, m_owner->m_opacity, ta);
                } else {
                    dstRow[dx] = blendPixel(dstRow[dx], col, effA, false);
                }
            }
        }
    }

    // Exact GMS 1.4 DM_Brush (Paint / Spray / Erase) with single-stroke accumulation & Shift axis-lock
    void beginBrushStroke(const QPoint& px, const QColor& col, bool isErase, bool isSpray, Qt::KeyboardModifiers mods) {
        QImage& img = m_owner->activeImage();
        m_owner->pushUndoSnapshot();
        m_strokeBackup = img.copy();
        m_strokeAlpha.assign(img.width() * img.height(), 0);
        m_strokeColor = col;
        m_strokeIsErase = isErase;
        m_strokeIsSpray = isSpray;
        m_axisLock = (mods & Qt::ShiftModifier) ? 0 : -1;

        const int idx = qBound(0, m_owner->m_brushSizeIdx, 5);
        if (m_strokeIsSpray) {
            m_strokeKernelDim = kSprayDiameters[idx];
            m_strokeKernel = buildSoftRadialBrush(m_strokeKernelDim, m_owner->m_hardness);
            m_strokeStep = (idx == 0) ? 1.0 : (idx == 1 ? 2.0 : 4.0);
        } else if (m_strokeIsErase) {
            m_strokeKernelDim = kEraseDiameters[idx];
            if (idx == 0) {
                m_strokeKernel = {255};
                m_strokeStep = 1.0;
            } else {
                m_strokeKernel = buildSoftRadialBrush(m_strokeKernelDim, m_owner->m_hardness);
                m_strokeStep = (idx == 1) ? 1.0 : (idx == 2 ? 2.0 : 4.0);
            }
        } else {
            m_strokeKernelDim = kPaintBrushes[idx].size;
            m_strokeKernel.clear();
            m_strokeStep = 1.0;
        }

        const QRect dirty = stampBrushIntoBuffer(px.x(), px.y());
        flushStrokeRect(dirty);
        m_owner->m_dirty = true;
        update();
        m_owner->updatePreviewAndStatus(px);
    }

    void continueBrushStroke(QPoint px) {
        if (m_strokeBackup.isNull()) return;
        // Exact GMS 1.4 DM_Brush Shift hor/vert lock (0xae854d)
        if (m_axisLock >= 0) {
            if (m_axisLock == 0) {
                const int adx = std::abs(px.x() - m_startPx.x());
                const int ady = std::abs(px.y() - m_startPx.y());
                if (adx <= 1 && ady <= 1) return;
                m_axisLock = (adx >= ady) ? 1 : 2;
            }
            if (m_axisLock == 1) px.setY(m_startPx.y());
            else px.setX(m_startPx.x());
        }

        const double dx = double(px.x() - m_lastPx.x());
        const double dy = double(px.y() - m_lastPx.y());
        const double dist = std::hypot(dx, dy);
        if (dist < m_strokeStep) return;

        const double sx = dx * m_strokeStep / dist;
        const double sy = dy * m_strokeStep / dist;
        const int steps = qMax(1, int(std::floor(dist / m_strokeStep)));
        double x = m_lastPx.x();
        double y = m_lastPx.y();
        QRect dirty;
        for (int i = 0; i <= steps; ++i) {
            dirty = dirty.united(stampBrushIntoBuffer(qRound(x), qRound(y)));
            x += sx;
            y += sy;
        }
        m_lastPx = px;
        flushStrokeRect(dirty);
        update();
        m_owner->updatePreviewAndStatus(px);
    }

    QRect stampBrushIntoBuffer(int cx, int cy) {
        const int w = m_strokeBackup.width();
        const int h = m_strokeBackup.height();
        QRect dirty;
        if (!m_strokeIsSpray && !m_strokeIsErase) {
            const int idx = qBound(0, m_owner->m_brushSizeIdx, 5);
            const auto& bm = kPaintBrushes[idx];
            const int x0 = cx - bm.offset;
            const int y0 = cy - bm.offset;
            for (int row = 0; row < bm.size; ++row) {
                const int py = y0 + row;
                if (py < 0 || py >= h) continue;
                for (int col = 0; col < bm.size; ++col) {
                    if (bm.rows[row][col] != '#') continue;
                    const int px = x0 + col;
                    if (px < 0 || px >= w) continue;
                    m_strokeAlpha[py * w + px] = 255;
                }
            }
            dirty = QRect(x0, y0, bm.size, bm.size).intersected(QRect(0, 0, w, h));
        } else {
            const int d = m_strokeKernelDim;
            const int half = d / 2;
            const int x0 = cx - half;
            const int y0 = cy - half;
            for (int ky = 0; ky < d; ++ky) {
                const int py = y0 + ky;
                if (py < 0 || py >= h) continue;
                for (int kx = 0; kx < d; ++kx) {
                    const int ba = m_strokeKernel[ky * d + kx];
                    if (ba == 0) continue;
                    const int px = x0 + kx;
                    if (px < 0 || px >= w) continue;
                    const int idx = py * w + px;
                    const int oldA = m_strokeAlpha[idx];
                    // Alpha-over accumulation into stroke buffer (matches GMS 1.4 0xae869c)
                    m_strokeAlpha[idx] = static_cast<uchar>(oldA + ((255 - oldA) * ba + 127) / 255);
                }
            }
            dirty = QRect(x0, y0, d, d).intersected(QRect(0, 0, w, h));
        }
        return dirty;
    }

    void flushStrokeRect(const QRect& dirty) {
        if (dirty.isEmpty() || m_strokeBackup.isNull()) return;
        QImage& dst = m_owner->activeImage();
        const int w = dst.width();
        const int opacity = m_owner->m_opacity;
        const bool repl = m_owner->m_replaceMode;
        for (int y = dirty.top(); y <= dirty.bottom(); ++y) {
            const auto* bak = reinterpret_cast<const QRgb*>(m_strokeBackup.constScanLine(y));
            auto* out = reinterpret_cast<QRgb*>(dst.scanLine(y));
            for (int x = dirty.left(); x <= dirty.right(); ++x) {
                const int sa = m_strokeAlpha[y * w + x];
                if (sa == 0) continue;
                if (m_strokeIsErase) {
                    const int eraseA = (sa * opacity + 127) / 255;
                    const int oldA = qAlpha(bak[x]);
                    const int newA = (oldA * (255 - eraseA) + 127) / 255;
                    out[x] = (newA <= 0) ? 0u : qRgba(qRed(bak[x]), qGreen(bak[x]), qBlue(bak[x]), newA);
                } else if (repl) {
                    out[x] = replaceWithCoverage(bak[x], m_strokeColor, opacity, sa);
                } else {
                    const int effA = (sa * opacity + 127) / 255;
                    out[x] = blendPixel(bak[x], m_strokeColor, effA, false);
                }
            }
        }
    }

    void pickColorAt(const QPoint& px, bool rightBtn) {
        const QImage& img = m_owner->activeImage();
        if (!img.rect().contains(px)) return;
        const QColor picked = QColor::fromRgba(img.pixel(px));
        if (rightBtn) {
            m_owner->setRightEraseMode(false);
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
                if (pixelsMatch(img.pixel(nx, ny), target, m_owner->m_tolerance, m_owner->m_colorOnly)) {
                    vis[ny * w + nx] = 1;
                    q.enqueue(QPoint(nx, ny));
                }
            }
        }
    }

    void applyMagicWandSelect(const QPoint& seed, bool subtract) {
        const QImage& img = m_owner->activeImage();
        const int w = img.width(), h = img.height();
        const QRgb target = img.pixel(seed);
        ensureMaskSized();
        const QRgb val = subtract ? 0u : 0xFFFFFFFFu;

        QVector<uchar> vis(w * h, 0);
        QQueue<QPoint> q;
        q.enqueue(seed);
        vis[seed.y() * w + seed.x()] = 1;
        while (!q.isEmpty()) {
            const QPoint pt = q.dequeue();
            m_selMask.setPixel(pt, val);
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
    }

    void renderShapePreview(const QPoint& rawEndPx,
                            const QColor& strokeCol,
                            const QColor& fillCol,
                            Qt::KeyboardModifiers mods) {
        m_previewOverlay = m_owner->activeImage().copy();
        QPainter p(&m_previewOverlay);
        if (m_owner->m_replaceMode) {
            p.setCompositionMode(QPainter::CompositionMode_Source);
        }
        const int idx = qBound(0, m_owner->m_brushSizeIdx, 5);
        QColor sCol = strokeCol; sCol.setAlpha(m_owner->m_opacity);
        QColor fCol = fillCol;   fCol.setAlpha(m_owner->m_opacity);

        if (m_owner->m_tool == ToolLine) {
            const int penW = idx * 2 + 1; // Exact GMS 1.4 DM_Line: 1, 3, 5, 7, 9, 11
            const QPoint endPx = (mods & Qt::ShiftModifier) ? constrainLine45(m_startPx, rawEndPx) : rawEndPx;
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
            const int penW = qMax(1, idx * 2); // Exact GMS 1.4 DM_Shape outline width
            QPoint endPx = (mods & Qt::ShiftModifier) ? constrainSquare(m_startPx, rawEndPx) : rawEndPx;
            QPoint p0 = m_startPx;
            if (mods & Qt::ControlModifier) {
                // Exact GMS 1.4 DM_Shape Ctrl = draw from center (0xae7f4e)
                p0 = QPoint(m_startPx.x() - (endPx.x() - m_startPx.x()),
                            m_startPx.y() - (endPx.y() - m_startPx.y()));
            }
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
            QRect r = QRect(p0, endPx).normalized();
            // Qt's QPainter::drawRect/Ellipse/RoundedRect strokes to (x + w, y + h), 1px past r.right()/bottom()
            if (m_owner->m_shapeMode != 2) {
                r = QRect(r.left(), r.top(), qMax(0, r.width() - 1), qMax(0, r.height() - 1));
            }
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

    void renderActivePolygonToImage() {
        if (!m_drawingPoly || m_polyPoints.isEmpty() || m_polyBackup.isNull()) return;
        QImage dst = m_polyBackup.copy();
        QPainter p(&dst);
        if (m_owner->m_replaceMode) {
            p.setCompositionMode(QPainter::CompositionMode_Source);
        }
        p.setRenderHint(QPainter::Antialiasing, m_owner->m_shapeAA);
        const int idx = qBound(0, m_owner->m_brushSizeIdx, 5);
        const int penW = idx * 2 + 1;
        const QColor primary = m_polyRightBtn ? m_owner->m_rightColor : m_owner->m_leftColor;
        const QColor secondary = m_polyRightBtn ? m_owner->m_leftColor : m_owner->m_rightColor;
        QColor sCol = primary;   sCol.setAlpha(m_owner->m_opacity);
        QColor fCol = secondary; fCol.setAlpha(m_owner->m_opacity);
        if (m_owner->m_shapeMode == 0) {
            p.setPen(QPen(sCol, penW)); p.setBrush(Qt::NoBrush);
        } else if (m_owner->m_shapeMode == 1) {
            p.setPen(QPen(sCol, penW)); p.setBrush(fCol);
        } else {
            p.setPen(Qt::NoPen); p.setBrush(sCol);
        }
        if (m_polyPoints.size() == 2) {
            p.setPen(QPen(sCol, penW));
            p.drawLine(m_polyPoints[0], m_polyPoints[1]);
        } else {
            p.drawPolygon(QPolygon(m_polyPoints));
        }
        m_owner->activeImage() = dst;
        m_owner->m_dirty = true;
    }

    ImageEditorForm* m_owner = nullptr;
    bool m_dragging = false;
    bool m_activeButtonRight = false;
    bool m_tempPicking = false;
    QPoint m_startPx;
    QPoint m_lastPx;
    QPoint m_hoverPx{-1, -1};
    QImage m_previewOverlay;

    // Single-stroke brush/spray/erase accumulation buffer
    QImage m_strokeBackup;
    QVector<uchar> m_strokeAlpha;
    QVector<uchar> m_strokeKernel;
    int m_strokeKernelDim = 1;
    double m_strokeStep = 1.0;
    QColor m_strokeColor = Qt::black;
    bool m_strokeIsErase = false;
    bool m_strokeIsSpray = false;
    int m_axisLock = -1; // -1=free, 0=pending Shift, 1=horizontal, 2=vertical

    // Selection & floating layer state (1:1 DM_Select)
    SelState m_selState = SelNone;
    QImage m_selMask;
    QRect m_dragSelRect;
    bool m_dragSelMoved = false;
    QImage m_floatingImg;
    QImage m_floatingMask;
    QPoint m_floatingOffset;
    QPoint m_floatGrabOffset;
    QTimer* m_antsTimer = nullptr;
    int m_antsPhase = 0;

    // Floating live text state (1:1 DM_Text)
    bool m_textActive = false;
    QString m_textString;
    QPoint m_textPos;
    bool m_textRightBtn = false;
    bool m_draggingText = false;
    QPoint m_textGrabOffset;

    // Live polygon builder (1:1 DM_Polygon)
    QImage m_polyBackup;
    QVector<QPoint> m_polyPoints;
    bool m_drawingPoly = false;
    bool m_polyRightBtn = false;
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
        m_canvas->commitAllActiveTools();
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
        if (d.id == ToolErase) {
            btn->installEventFilter(this);
        }
    }

    // --- SizeGroup (6, 170, 90, 74) ALWAYS visible below ToolsBox (exact GMS 1.4 ImageEditorForm.dfm) ---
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
        connect(b, &QToolButton::clicked, this, [this, i]() {
            m_brushSizeIdx = i;
            notifyToolOptionChanged();
        });
    }

    // --- HardnessGroup (6, 250, 90, 56) ---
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

    // --- ShapeGroup (6, 250, 90, 135) with SpeedButton8..10 (32x16 glyphs) ---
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
        connect(b, &QToolButton::clicked, this, [this, i]() {
            m_shapeMode = i;
            notifyToolOptionChanged();
        });
    }
    auto* shAA = new QCheckBox(tr("Anti-alias"), m_shapeGroup);
    shAA->setGeometry(12, 108, 72, 17);
    connect(shAA, &QCheckBox::toggled, this, [this](bool on) {
        m_shapeAA = on;
        notifyToolOptionChanged();
    });

    // --- LineGroup (6, 250, 90, 154) with SpeedButton1..4 (32x12 glyphs) ---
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

    // --- FillGroup / Tolerance (6, 250, 90, 80) ---
    m_fillGroup = new QGroupBox(tr(" Tolerance "), m_leftPanel);
    m_fillGroup->setGeometry(6, 250, 90, 80);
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

    // --- FontGroup (6, 250, 90, 97) with AlignLeft/Center/Right glyphs ---
    m_fontGroup = new QGroupBox(tr(" Font "), m_leftPanel);
    m_fontGroup->setGeometry(6, 250, 90, 97);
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
            QFont previewFont = f;
            if (previewFont.pointSize() > 24) previewFont.setPointSize(24);
            m_fontBtn->setFont(previewFont);
            notifyToolOptionChanged();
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
        connect(b, &QToolButton::clicked, this, [this, i]() {
            m_textAlign = i;
            notifyToolOptionChanged();
        });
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
        if (c.isValid()) {
            m_leftColor = c;
            m_leftSwatch->setColor(c);
            notifyToolOptionChanged();
        }
    };

    m_rightSwatch = new ColorSwatchWidget(colorGrp);
    m_rightSwatch->setGeometry(49, 29, 29, 29);
    m_rightSwatch->setColor(m_rightColor);
    m_rightSwatch->setToolTip(tr("Click to change the right drawing color"));
    m_rightSwatch->onClicked = [this]() {
        setRightEraseMode(false);
        const QColor c = QColorDialog::getColor(m_rightColor, this, tr("Select Right Color"));
        if (c.isValid()) {
            m_rightColor = c;
            m_rightSwatch->setColor(c);
            notifyToolOptionChanged();
        }
    };

    m_paletteGrid = new PaletteGridWidget(&m_palette, colorGrp);
    m_paletteGrid->setGeometry(9, 63, 71, 94);
    m_paletteGrid->onColorPicked = [this](const QColor& c, bool isRight) {
        if (isRight) {
            setRightEraseMode(false);
            m_rightColor = c;
            m_rightSwatch->setColor(c);
        } else {
            m_leftColor = c;
            m_leftSwatch->setColor(c);
        }
        notifyToolOptionChanged();
    };

    auto* spectrum = new SpectrumWidget(colorGrp);
    spectrum->setGeometry(9, 163, 71, 94);
    spectrum->onColorPicked = [this](const QColor& c, bool isRight) {
        if (isRight) {
            setRightEraseMode(false);
            m_rightColor = c;
            m_rightSwatch->setColor(c);
        } else {
            m_leftColor = c;
            m_leftSwatch->setColor(c);
        }
        notifyToolOptionChanged();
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
        m_opacity = v;
        m_alphaBar->setValue(v);
        notifyToolOptionChanged();
    });
    m_alphaBar->onChanged = [this](int v) {
        m_opacity = v;
        m_alphaSpin->setValue(v);
        notifyToolOptionChanged();
    };

    // --- DrawModeGroup / Color Mode (exact 6, 330, 92, 56) ---
    auto* modeGrp = new QGroupBox(tr(" Color Mode "), rightPanel);
    modeGrp->setGeometry(6, 330, 92, 56);
    auto* blendRad = new QRadioButton(tr("Blend"), modeGrp);
    blendRad->setGeometry(9, 16, 74, 17);
    blendRad->setChecked(true);
    auto* replRad = new QRadioButton(tr("Replace"), modeGrp);
    replRad->setGeometry(9, 34, 74, 17);
    connect(replRad, &QRadioButton::toggled, this, [this](bool on) {
        m_replaceMode = on;
        notifyToolOptionChanged();
    });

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
    // Exact GMS 1.4 LeftPanel: SizeGroup stays visible at y=170; tool-specific group shows at y=250
    m_sizeGroup->show();
    m_hardnessGroup->hide();
    m_shapeGroup->hide();
    m_lineGroup->hide();
    m_fillGroup->hide();
    m_fontGroup->hide();

    auto placeBelowSize = [&](QGroupBox* box) {
        box->move(6, 250);
        box->show();
    };

    switch (m_tool) {
    case ToolSpray:
    case ToolErase:
        placeBelowSize(m_hardnessGroup);
        break;
    case ToolLine:
        placeBelowSize(m_lineGroup);
        break;
    case ToolPolygon:
    case ToolRectangle:
    case ToolEllipse:
    case ToolRoundRect:
        placeBelowSize(m_shapeGroup);
        break;
    case ToolFill:
    case ToolColorChange:
    case ToolSelectWand:
        placeBelowSize(m_fillGroup);
        break;
    case ToolText:
        placeBelowSize(m_fontGroup);
        break;
    case ToolPaint:
    case ToolGetColor:
    case ToolSelectRect:
    case ToolSelectSpray:
        break;
    }
}

void ImageEditorForm::setRightEraseMode(bool on) {
    m_rightEraseMode = on;
    if (m_rightSwatch) {
        m_rightSwatch->setEraserMode(on);
    }
}

void ImageEditorForm::notifyToolOptionChanged() {
    if (m_canvas) {
        m_canvas->refreshActiveOverlay();
    }
}

void ImageEditorForm::setStatusHintOverride(const QString& hint) {
    if (m_statusHintOverride == hint) return;
    m_statusHintOverride = hint;
    if (m_sbHint) {
        const QString text = m_statusHintOverride.isEmpty() ? toolStatusHint(m_tool) : m_statusHintOverride;
        m_sbHint->setText(QLatin1Char(' ') + text);
    }
}

void ImageEditorForm::setActiveTool(Tool tool) {
    // Exact GMS 1.4 IE.DrawStartClick: switching among SRect/SWand/SSpray preserves active selection!
    if (m_canvas) {
        const bool stayingInSelect = isSelectionTool(m_tool) && isSelectionTool(tool);
        if (!stayingInSelect) {
            m_canvas->commitAllActiveTools();
        }
    }
    m_tool = tool;
    m_statusHintOverride.clear();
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
    if (m_canvas && m_canvas->hasFloatingText()) {
        m_canvas->cancelActiveText();
        return;
    }
    if (m_undoStack.isEmpty()) return;
    if (m_canvas) m_canvas->discardTransientState();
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
    if (m_canvas) m_canvas->discardTransientState();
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

    if (m_sbHint) {
        const QString hint = m_statusHintOverride.isEmpty() ? toolStatusHint(m_tool) : m_statusHintOverride;
        m_sbHint->setText(QLatin1Char(' ') + hint);
    }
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
    m_canvas->commitAllActiveTools();
    m_currentFrame = newIndex;
    m_actPrev->setEnabled(m_currentFrame > 0);
    m_actNext->setEnabled(m_currentFrame + 1 < m_frames.size());
    m_canvas->syncCanvasSize();
    updatePreviewAndStatus();
}

void ImageEditorForm::commitFloatingSelection() { m_canvas->commitAllActiveTools(); }
void ImageEditorForm::cancelSelection() { m_canvas->commitAllActiveTools(); }

void ImageEditorForm::selectAll() {
    setActiveTool(ToolSelectRect);
    m_canvas->selectEntireImage();
}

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
        setActiveTool(ToolSelectRect);
        int vx = 0, vy = 0;
        if (m_canvasScroll) {
            if (auto* hbar = m_canvasScroll->horizontalScrollBar()) vx = qMax(0, hbar->value() / qMax(1, m_zoom));
            if (auto* vbar = m_canvasScroll->verticalScrollBar()) vy = qMax(0, vbar->value() / qMax(1, m_zoom));
        }
        m_canvas->beginFloatingPaste(img, QPoint(vx, vy));
    }
}

void ImageEditorForm::pasteFromFile() {
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Paste Image from File"), QString(),
        tr("Images (*.png *.bmp *.gif *.jpg *.jpeg);;All Files (*.*)"));
    if (path.isEmpty()) return;
    QImage img(path);
    if (!img.isNull()) {
        setActiveTool(ToolSelectRect);
        int vx = 0, vy = 0;
        if (m_canvasScroll) {
            if (auto* hbar = m_canvasScroll->horizontalScrollBar()) vx = qMax(0, hbar->value() / qMax(1, m_zoom));
            if (auto* vbar = m_canvasScroll->verticalScrollBar()) vy = qMax(0, vbar->value() / qMax(1, m_zoom));
        }
        m_canvas->beginFloatingPaste(img, QPoint(vx, vy));
    }
}

void ImageEditorForm::eraseToLeftColor() {
    m_canvas->commitAllActiveTools();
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
    // Exact GMS 1.4 EraseBtnMouseUp: right-clicking Erase tool toggles right-button erase mode in Paint tool
    if (watched == m_toolBtns[static_cast<int>(ToolErase)] && event->type() == QEvent::MouseButtonRelease) {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::RightButton) {
            setRightEraseMode(!m_rightEraseMode);
            me->accept();
            return true;
        }
    }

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
            const bool panTrigger = (me->button() == Qt::MiddleButton)
                                    || (m_spaceDown && me->button() == Qt::LeftButton);
            if (panTrigger) {
                auto* hbar = m_canvasScroll->horizontalScrollBar();
                auto* vbar = m_canvasScroll->verticalScrollBar();
                if ((hbar && hbar->maximum() > 0) || (vbar && vbar->maximum() > 0) || m_spaceDown) {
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
            if (me->button() == Qt::MiddleButton || me->button() == Qt::LeftButton) {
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
    m_canvas->commitAllActiveTools();
    m_scratchMode = !m_scratchMode;
    m_actScratch->setChecked(m_scratchMode);
    m_canvas->syncCanvasSize();
    updatePreviewAndStatus();
}

void ImageEditorForm::applyTransformOrEffect(const std::function<QImage(const QImage&)>& fn) {
    m_canvas->commitAllActiveTools();
    pushUndoSnapshot();
    activeImage() = fn(activeImage());
    m_dirty = true;
    m_canvas->syncCanvasSize();
    updatePreviewAndStatus();
}

void ImageEditorForm::runEffectDialog(ImageEffectDialog::Mode mode) {
    m_canvas->commitAllActiveTools();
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
    // Live Shift/Ctrl/Space modifier feedback (selection +/- cursor, Ctrl eyedropper, Space hand pan)
    if (e->key() == Qt::Key_Space && !e->isAutoRepeat()) {
        if (!qobject_cast<QLineEdit*>(focusWidget()) && !qobject_cast<QSpinBox*>(focusWidget())) {
            m_spaceDown = true;
            if (m_canvas) m_canvas->refreshCursor();
            e->accept();
            return;
        }
    }
    if (e->key() == Qt::Key_Shift || e->key() == Qt::Key_Control) {
        if (m_canvas) m_canvas->refreshCursor();
    }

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
        const bool inNumericEdit = (qobject_cast<QLineEdit*>(focusWidget()) != nullptr
                                    || qobject_cast<QSpinBox*>(focusWidget()) != nullptr);
        if (!inNumericEdit) {
            if (e->key() == Qt::Key_1 && m_multiFrame) { switchFrame(m_currentFrame - 1); return; }
            if (e->key() == Qt::Key_2 && m_multiFrame) { switchFrame(m_currentFrame + 1); return; }
        }
        switch (e->key()) {
        case Qt::Key_Escape: commitFloatingSelection(); return;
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

void ImageEditorForm::keyReleaseEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Space && !e->isAutoRepeat()) {
        m_spaceDown = false;
        if (m_canvas) m_canvas->refreshCursor();
    } else if (e->key() == Qt::Key_Shift || e->key() == Qt::Key_Control) {
        if (m_canvas) m_canvas->refreshCursor();
    }
    QDialog::keyReleaseEvent(e);
}

void ImageEditorForm::closeEvent(QCloseEvent* event) {
    if (!m_acceptedClose && (m_dirty || (m_canvas && (m_canvas->hasFloatingText() || m_canvas->hasSelection())))) {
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
            m_canvas->commitAllActiveTools();
            m_acceptedClose = true;
            accept();
            return;
        }
    }
    QDialog::closeEvent(event);
}

} // namespace gmide

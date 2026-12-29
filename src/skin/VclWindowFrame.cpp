#include "skin/VclWindowFrame.h"
#include "skin/SkinManager.h"

#include <QCloseEvent>
#include <QEvent>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QHoverEvent>
#include <QLabel>
#include <QLinearGradient>
#include <QMdiArea>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRegion>
#include <QVBoxLayout>
#include <QWindow>

namespace gmide {

namespace {

constexpr int kTitleBarHeight = 29;
constexpr int kMdiTitleBarHeight = 26;
constexpr int kBorderSide = 4;
constexpr int kBorderBottom = 5;
constexpr int kResizeMargin = 6;

// Builds the exact GMS VCLSkin 4-pixel top-left and top-right chamfered corner mask:
//   y=0: inset 4px each side
//   y=1: inset 3px each side
//   y=2: inset 2px each side
//   y=3: inset 1px each side
//   y>=4: full width (sharp 90-degree bottom corners)
QRegion buildTopChamferMask(int w, int h) {
    if (w <= 10 || h <= 10) {
        return QRegion(0, 0, w, h);
    }
    QRegion reg(0, 4, w, h - 4);
    reg += QRegion(4, 0, w - 8, 1);
    reg += QRegion(3, 1, w - 6, 1);
    reg += QRegion(2, 2, w - 4, 1);
    reg += QRegion(1, 3, w - 2, 1);
    return reg;
}

void drawTopChamferAccent(QPainter& p, int w, int h, const QColor& edgeColor) {
    p.setPen(edgeColor);
    // Top horizontal edge (between chamfers)
    p.drawLine(4, 0, w - 5, 0);
    // Top-left 4px diagonal chamfer (exact reference pixels: (3,1),(2,2),(1,3),(0,4))
    p.drawPoint(3, 1);
    p.drawPoint(2, 2);
    p.drawPoint(1, 3);
    // Top-right 4px diagonal chamfer
    p.drawPoint(w - 4, 1);
    p.drawPoint(w - 3, 2);
    p.drawPoint(w - 2, 3);
    // Left, right, and bottom edges
    p.drawLine(0, 4, 0, h - 1);
    p.drawLine(w - 1, 4, w - 1, h - 1);
    p.drawLine(0, h - 1, w - 1, h - 1);
}

// Computes opaque bounding rect inside frame 0 of a 6-frame VCLSkin button strip
// (e.g. 210x21 -> 6 frames of 35x21, opaque inner button is ~25x15).
QRect opaqueTrimRect(const QPixmap& strip, int frameCount) {
    if (strip.isNull() || frameCount <= 0) {
        return {};
    }
    const int fw = strip.width() / frameCount;
    const int fh = strip.height();
    const QImage img = strip.copy(0, 0, fw, fh).toImage().convertToFormat(QImage::Format_ARGB32);
    int minX = fw, minY = fh, maxX = -1, maxY = -1;
    for (int y = 0; y < fh; ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        for (int x = 0; x < fw; ++x) {
            if (qAlpha(row[x]) > 16) {
                minX = qMin(minX, x);
                minY = qMin(minY, y);
                maxX = qMax(maxX, x);
                maxY = qMax(maxY, y);
            }
        }
    }
    if (maxX < minX || maxY < minY) {
        return QRect(0, 0, fw, fh);
    }
    return QRect(minX, minY, maxX - minX + 1, maxY - minY + 1);
}

void drawThreeSliceHorizontal(QPainter& p,
                              const QRect& dest,
                              const QPixmap& src,
                              const QRect& srcFrame,
                              int leftCap,
                              int rightCap) {
    if (src.isNull() || dest.isEmpty() || srcFrame.isEmpty()) {
        return;
    }
    const int l = qMin(leftCap, qMin(srcFrame.width() / 2, dest.width() / 2));
    const int r = qMin(rightCap, qMin(srcFrame.width() - l, dest.width() - l));
    const int smw = qMax(1, srcFrame.width() - l - r);
    const int dmw = qMax(0, dest.width() - l - r);

    if (l > 0) {
        p.drawPixmap(QRect(dest.x(), dest.y(), l, dest.height()),
                     src, QRect(srcFrame.x(), srcFrame.y(), l, srcFrame.height()));
    }
    if (dmw > 0) {
        p.drawPixmap(QRect(dest.x() + l, dest.y(), dmw, dest.height()),
                     src, QRect(srcFrame.x() + l, srcFrame.y(), smw, srcFrame.height()));
    }
    if (r > 0) {
        p.drawPixmap(QRect(dest.x() + l + dmw, dest.y(), r, dest.height()),
                     src, QRect(srcFrame.right() - r + 1, srcFrame.y(), r, srcFrame.height()));
    }
}

void drawVerticalBorder(QPainter& p,
                        const QRect& dest,
                        const QPixmap& strip,
                        bool active) {
    if (strip.isNull() || dest.isEmpty()) {
        return;
    }
    // frameLeft / frameRight are 8x100 = 2 horizontal frames of 4x100 (0=active, 1=inactive)
    const int fw = strip.width() / 2;
    const int fx = active ? 0 : fw;
    // Skip top 31px titlecap area (handled by titlebar), stretch middle section cleanly
    const int sy = qMin(32, strip.height() / 3);
    const int sh = qMax(1, strip.height() - sy - 6);
    p.drawPixmap(dest, strip, QRect(fx, sy, fw, sh));
}

} // namespace

// ===========================================================================
// VclTitleBar
// ===========================================================================

VclTitleBar::VclTitleBar(QWidget* targetWindow,
                         ButtonFlags buttons,
                         bool isMdiSubWindow,
                         QWidget* parent)
    : QWidget(parent),
      m_target(targetWindow),
      m_buttons(buttons),
      m_isMdi(isMdiSubWindow) {
    setFixedHeight(isMdiSubWindow ? kMdiTitleBarHeight : kTitleBarHeight);
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
}

void VclTitleBar::setButtons(ButtonFlags buttons) {
    m_buttons = buttons;
    update();
}

void VclTitleBar::setActiveAppearance(bool active) {
    if (m_active != active) {
        m_active = active;
        update();
    }
}

void VclTitleBar::setShowIcon(bool show) {
    if (m_showIcon != show) {
        m_showIcon = show;
        update();
    }
}

QRect VclTitleBar::closeButtonRect() const {
    if (!(m_buttons & CloseButton)) {
        return {};
    }
    const int bw = 22;
    const int bh = 15;
    const int rightPad = (m_target && m_target->isMaximized()) ? 6 : 2;
    const int y = m_isMdi ? 5 : 6;
    return QRect(width() - rightPad - bw, y, bw, bh);
}

QRect VclTitleBar::maxButtonRect() const {
    if (!(m_buttons & MaximizeButton)) {
        return {};
    }
    const int bw = 22;
    const int bh = 15;
    const int rightPad = (m_target && m_target->isMaximized()) ? 6 : 2;
    const int y = m_isMdi ? 5 : 6;
    const int rightAnchor = (m_buttons & CloseButton) ? (closeButtonRect().left() - 2) : (width() - rightPad);
    return QRect(rightAnchor - bw, y, bw, bh);
}

QRect VclTitleBar::minButtonRect() const {
    if (!(m_buttons & MinimizeButton)) {
        return {};
    }
    const int bw = 22;
    const int bh = 15;
    const int rightPad = (m_target && m_target->isMaximized()) ? 6 : 2;
    const int y = m_isMdi ? 5 : 6;
    int rightAnchor = width() - rightPad;
    if (m_buttons & MaximizeButton) {
        rightAnchor = maxButtonRect().left() - 2;
    } else if (m_buttons & CloseButton) {
        rightAnchor = closeButtonRect().left() - 2;
    }
    return QRect(rightAnchor - bw, y, bw, bh);
}

VclTitleBar::HitButton VclTitleBar::hitTestButton(const QPoint& pos) const {
    if (closeButtonRect().contains(pos)) {
        return HitButton::Close;
    }
    if (maxButtonRect().contains(pos)) {
        return HitButton::Maximize;
    }
    if (minButtonRect().contains(pos)) {
        return HitButton::Minimize;
    }
    return HitButton::None;
}

void VclTitleBar::drawTitleButton(QPainter& p,
                                  const QRect& rect,
                                  const QPixmap& strip,
                                  HitButton which) const {
    if (rect.isEmpty() || strip.isNull()) {
        return;
    }
    // 6-frame strip: 0=active normal, 1=active hover, 2=active pressed,
    //                3=inactive normal, 4=inactive hover, 5=inactive pressed
    int frame = m_active ? 0 : 3;
    if (m_pressedBtn == which) {
        frame = m_active ? 2 : 5;
    } else if (m_hoverBtn == which) {
        frame = m_active ? 1 : 4;
    }
    const int fw = strip.width() / 6;
    const QRect trim = opaqueTrimRect(strip, 6);
    const QRect src(frame * fw + trim.x(), trim.y(), trim.width(), trim.height());
    p.drawPixmap(rect, strip, src);
}

void VclTitleBar::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    const auto& skin = SkinManager::instance();
    const auto& bm = skin.bitmaps();

    if (!bm.frameTop.isNull()) {
        // frameTop is 142x62 = 2 vertical frames of 142x31.
        // Rows 0..1 are magenta; row 2 is the 1px accent top line; rows 3..30 are the glossy gradient.
        // Trim left/right 4px rounded corner shadow caps (x=4..w-5) so edges stay completely clean.
        const int fh = bm.frameTop.height() / 2;
        const int fy = (m_active ? 0 : fh) + 2;
        const QRect srcFrame(4, fy, bm.frameTop.width() - 8, fh - 2);
        drawThreeSliceHorizontal(p, rect(), bm.frameTop, srcFrame, 16, 16);
    } else {
        p.fillRect(rect(), QColor(24, 24, 24));
        p.setPen(m_active ? skin.colors().accent : QColor(70, 70, 70));
        p.drawLine(0, 0, width() - 1, 0);
    }

    // Window icon matching skin.ini [Button4] XCoord=8, YCoord=7 (4px local when 4px left border present)
    const int iconX = (m_target && m_target->isMaximized()) ? 8 : 3;
    int textLeft = m_showIcon ? iconX : 7;
    if (m_target && m_showIcon) {
        QIcon ico = m_target->windowIcon();
        if (ico.isNull()) {
            ico = skin.appIcon();
        }
        const QPixmap pm = ico.pixmap(16, 16);
        if (!pm.isNull()) {
            p.drawPixmap(iconX, (height() - 16) / 2, pm);
            textLeft = iconX + 20;
        }
    }

    // Title buttons (Min, Max/Restore, Close)
    const bool isMax = m_target && m_target->isMaximized();
    drawTitleButton(p, minButtonRect(), bm.minBtn, HitButton::Minimize);
    drawTitleButton(p, maxButtonRect(), isMax ? bm.restoreBtn : bm.maxBtn, HitButton::Maximize);
    drawTitleButton(p, closeButtonRect(), bm.closeBtn, HitButton::Close);

    // Title caption text (exact GMS crisp Tahoma 8pt regular weight)
    int rightLimit = width() - 8;
    if (m_buttons & MinimizeButton) {
        rightLimit = minButtonRect().left() - 6;
    } else if (m_buttons & MaximizeButton) {
        rightLimit = maxButtonRect().left() - 6;
    } else if (m_buttons & CloseButton) {
        rightLimit = closeButtonRect().left() - 6;
    }

    if (m_target) {
        p.setFont(SkinManager::titleBarFont());
        p.setPen(m_active ? skin.colors().titleTextActive : skin.colors().titleTextInactive);
        const QRect textRect(textLeft, 1, qMax(0, rightLimit - textLeft), height() - 2);
        const QString elided = p.fontMetrics().elidedText(m_target->windowTitle(), Qt::ElideRight, textRect.width());
        p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, elided);
    }
}

void VclTitleBar::toggleMaximizeRestore() {
    if (!m_target || !(m_buttons & MaximizeButton)) {
        return;
    }
    if (m_target->isMaximized()) {
        m_target->showNormal();
    } else {
        m_target->showMaximized();
    }
    update();
}

void VclTitleBar::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }

    const QPoint pt = event->position().toPoint();
    const HitButton hb = hitTestButton(pt);
    if (hb != HitButton::None) {
        m_pressedBtn = hb;
        update();
        return;
    }

    // Top-edge resize pass-through if user grabs top 4 pixels of a non-maximized resizable window
    if (!m_isMdi && m_target && !m_target->isMaximized() && pt.y() <= 4) {
        if (QWindow* wh = m_target->windowHandle()) {
            wh->startSystemResize(Qt::TopEdge);
            return;
        }
    }

    if (m_isMdi && m_target) {
        if (auto* sub = qobject_cast<QMdiSubWindow*>(m_target)) {
            if (sub->mdiArea()) {
                sub->mdiArea()->setActiveSubWindow(sub);
            }
        }
        if (!m_target->isMaximized()) {
            m_mdiDragging = true;
            m_mdiDragOffset = event->globalPosition().toPoint() - m_target->pos();
        }
    } else if (m_target) {
        if (QWindow* wh = m_target->windowHandle()) {
            wh->startSystemMove();
        }
    }
}

void VclTitleBar::mouseMoveEvent(QMouseEvent* event) {
    const QPoint pt = event->position().toPoint();

    if (m_mdiDragging && m_target && (event->buttons() & Qt::LeftButton)) {
        QPoint nextPos = event->globalPosition().toPoint() - m_mdiDragOffset;
        nextPos.setY(qMax(0, nextPos.y()));
        m_target->move(nextPos);
        return;
    }

    const HitButton hb = hitTestButton(pt);
    if (hb != m_hoverBtn) {
        m_hoverBtn = hb;
        update();
    }

    if (!m_isMdi && m_target && !m_target->isMaximized() && pt.y() <= 4 && hb == HitButton::None) {
        setCursor(Qt::SizeVerCursor);
    } else {
        unsetCursor();
    }
}

void VclTitleBar::mouseReleaseEvent(QMouseEvent* event) {
    if (m_mdiDragging) {
        m_mdiDragging = false;
        return;
    }

    if (event->button() == Qt::LeftButton && m_pressedBtn != HitButton::None) {
        const HitButton releasedOn = hitTestButton(event->position().toPoint());
        const HitButton fired = (releasedOn == m_pressedBtn) ? m_pressedBtn : HitButton::None;
        m_pressedBtn = HitButton::None;
        update();

        if (m_target) {
            if (fired == HitButton::Close) {
                // Queue close() so mouseReleaseEvent unwinds safely before the host window/dialog
                // is hidden or deleted (prevents use-after-free on WA_DeleteOnClose / modal QDialog).
                QPointer<QWidget> tgt = m_target;
                QMetaObject::invokeMethod(tgt, [tgt]() {
                    if (tgt) tgt->close();
                }, Qt::QueuedConnection);
            } else if (fired == HitButton::Minimize) {
                m_target->showMinimized();
            } else if (fired == HitButton::Maximize) {
                toggleMaximizeRestore();
            }
        }
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void VclTitleBar::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && hitTestButton(event->position().toPoint()) == HitButton::None) {
        toggleMaximizeRestore();
    }
}

void VclTitleBar::leaveEvent(QEvent* /*event*/) {
    if (m_hoverBtn != HitButton::None) {
        m_hoverBtn = HitButton::None;
        update();
    }
    unsetCursor();
}

// ===========================================================================
// VclWindowBorderController
// ===========================================================================

VclWindowBorderController::VclWindowBorderController(QWidget* window,
                                                     VclTitleBar* titleBar,
                                                     bool resizable,
                                                     QObject* parent)
    : QObject(parent ? parent : window),
      m_window(window),
      m_titleBar(titleBar),
      m_resizable(resizable),
      m_nativeFlags(window ? window->windowFlags() : Qt::Window) {
    if (m_window) {
        m_window->setAttribute(Qt::WA_Hover, true);
        m_window->installEventFilter(this);
    }
}

int VclWindowBorderController::borderLeft() const {
    return (m_skinned && m_window && !m_window->isMaximized()) ? kBorderSide : 0;
}

int VclWindowBorderController::borderRight() const {
    return (m_skinned && m_window && !m_window->isMaximized()) ? kBorderSide : 0;
}

int VclWindowBorderController::borderBottom() const {
    return (m_skinned && m_window && !m_window->isMaximized()) ? kBorderBottom : 0;
}

void VclWindowBorderController::syncMargins() {
    if (!m_window) {
        return;
    }
    m_window->setContentsMargins(borderLeft(), 0, borderRight(), borderBottom());
    if (m_skinned && !m_window->isMaximized()) {
        m_window->setMask(buildTopChamferMask(m_window->width(), m_window->height()));
    } else {
        m_window->clearMask();
    }
}

void VclWindowBorderController::applyCurrentSkin() {
    if (!m_window) {
        return;
    }
    const bool wantSkinned = SkinManager::instance().isDarkSkin();
    const bool wasVisible = m_window->isVisible();
    const QRect savedGeom = m_window->geometry();
    const bool wasMax = m_window->isMaximized();

    m_skinned = wantSkinned;

    if (m_titleBar) {
        m_titleBar->setVisible(m_skinned);
        m_titleBar->setActiveAppearance(m_window->isActiveWindow());
    }

    Qt::WindowFlags newFlags = m_nativeFlags;
    if (m_skinned) {
        newFlags |= Qt::FramelessWindowHint | Qt::WindowSystemMenuHint;
        if (m_resizable) {
            newFlags |= Qt::WindowMinimizeButtonHint | Qt::WindowMaximizeButtonHint;
        }
    } else {
        newFlags &= ~Qt::FramelessWindowHint;
    }

    if (m_window->windowFlags() != newFlags) {
        m_window->setWindowFlags(newFlags);
        if (wasVisible) {
            if (wasMax) {
                m_window->showMaximized();
            } else {
                m_window->setGeometry(savedGeom);
                m_window->show();
            }
        }
    }

    syncMargins();
    if (!m_skinned) {
        SkinManager::instance().applyWindowChrome(m_window);
    }
    m_window->update();
}

void VclWindowBorderController::paintBorders(QPainter& painter) const {
    if (!m_skinned || !m_window || m_window->isMaximized()) {
        return;
    }
    const auto& skin = SkinManager::instance();
    const auto& bm = skin.bitmaps();
    const bool active = m_window->isActiveWindow();
    const int w = m_window->width();
    const int h = m_window->height();
    const int titleH = m_titleBar ? m_titleBar->height() : 0;

    // 1. Paint bottom 5px frame strip across full width first
    if (!bm.frameBottom.isNull()) {
        const int fh = bm.frameBottom.height() / 2;
        const int fy = active ? 0 : fh;
        drawThreeSliceHorizontal(painter, QRect(0, h - kBorderBottom, w, kBorderBottom),
                                 bm.frameBottom, QRect(0, fy, bm.frameBottom.width(), fh), 32, 32);
    }

    // 2. Paint left & right 4px side strips from titlebar bottom down to bottom-1
    //    so vertical accent lines meet the bottom 1px accent line cleanly at (0, h-1) & (w-1, h-1).
    drawVerticalBorder(painter, QRect(0, titleH, kBorderSide, qMax(0, h - titleH - 1)), bm.frameLeft, active);
    drawVerticalBorder(painter, QRect(w - kBorderSide, titleH, kBorderSide, qMax(0, h - titleH - 1)), bm.frameRight, active);

    // 3. Paint top-left & top-right 4x(titleH) corner caps using frameLeft/frameRight
    //    rows 2..30 (which contain the exact dark inner bevel behind the 4px chamfer)
    if (titleH > 0 && !bm.frameTop.isNull()) {
        const int fh = bm.frameTop.height() / 2;
        const int fy = (active ? 0 : fh) + 2;
        const QRect cleanSlice(16, fy, kBorderSide, fh - 2);
        painter.drawPixmap(QRect(0, 0, kBorderSide, titleH), bm.frameTop, cleanSlice);
        painter.drawPixmap(QRect(w - kBorderSide, 0, kBorderSide, titleH), bm.frameTop, cleanSlice);

        // Inner dark 1px shadow just inside the diagonal chamfer (matches ref y=21..24)
        painter.setPen(QColor(21, 21, 21));
        painter.drawLine(4, 1, w - 5, 1);
        painter.drawPoint(3, 2);
        painter.drawPoint(2, 3);
        painter.drawPoint(1, 4);
        painter.drawPoint(w - 4, 2);
        painter.drawPoint(w - 3, 3);
        painter.drawPoint(w - 2, 4);
    }

    // 4. Crisp 1px outer perimeter border line with exact 4px top-left & top-right chamfers
    //    (Inactive frameTop/frameLeft/frameBottom in VCLSkin use rgb(21,21,21) outer edge.)
    const QColor edgeColor = active ? skin.colors().accent : QColor(21, 21, 21);
    drawTopChamferAccent(painter, w, h, edgeColor);
}

Qt::Edges VclWindowBorderController::hitTestEdges(const QPoint& pos) const {
    if (!m_skinned || !m_resizable || !m_window || m_window->isMaximized()) {
        return {};
    }
    Qt::Edges edges;
    if (pos.x() <= kResizeMargin) {
        edges |= Qt::LeftEdge;
    } else if (pos.x() >= m_window->width() - kResizeMargin) {
        edges |= Qt::RightEdge;
    }
    if (pos.y() >= m_window->height() - kResizeMargin) {
        edges |= Qt::BottomEdge;
    } else if (pos.y() <= 4) {
        edges |= Qt::TopEdge;
    }
    return edges;
}

void VclWindowBorderController::updateCursorForPos(const QPoint& pos) {
    const Qt::Edges e = hitTestEdges(pos);
    if (e == (Qt::LeftEdge | Qt::TopEdge) || e == (Qt::RightEdge | Qt::BottomEdge)) {
        m_window->setCursor(Qt::SizeFDiagCursor);
    } else if (e == (Qt::RightEdge | Qt::TopEdge) || e == (Qt::LeftEdge | Qt::BottomEdge)) {
        m_window->setCursor(Qt::SizeBDiagCursor);
    } else if (e == Qt::LeftEdge || e == Qt::RightEdge) {
        m_window->setCursor(Qt::SizeHorCursor);
    } else if (e == Qt::TopEdge || e == Qt::BottomEdge) {
        m_window->setCursor(Qt::SizeVerCursor);
    } else {
        m_window->unsetCursor();
    }
}

bool VclWindowBorderController::eventFilter(QObject* watched, QEvent* event) {
    if (!m_window || watched != m_window) {
        return QObject::eventFilter(watched, event);
    }

    switch (event->type()) {
    case QEvent::WindowActivate:
    case QEvent::WindowDeactivate:
        if (m_titleBar) {
            m_titleBar->setActiveAppearance(m_window->isActiveWindow());
        }
        m_window->update();
        break;

    case QEvent::WindowTitleChange:
    case QEvent::WindowIconChange:
        if (m_titleBar) {
            m_titleBar->update();
        }
        break;

    case QEvent::WindowStateChange:
    case QEvent::Resize:
        syncMargins();
        if (m_titleBar) {
            m_titleBar->update();
        }
        break;

    case QEvent::HoverMove:
        if (m_skinned) {
            auto* he = static_cast<QHoverEvent*>(event);
            updateCursorForPos(he->position().toPoint());
        }
        break;

    case QEvent::MouseButtonPress:
        if (m_skinned) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton) {
                const Qt::Edges edges = hitTestEdges(me->position().toPoint());
                if (edges != Qt::Edges()) {
                    if (QWindow* wh = m_window->windowHandle()) {
                        wh->startSystemResize(edges);
                        return true;
                    }
                }
            }
        }
        break;

    default:
        break;
    }

    return QObject::eventFilter(watched, event);
}

// ===========================================================================
// VclMdiSubWindow
// ===========================================================================

VclMdiSubWindow::VclMdiSubWindow(QWidget* parent) : QMdiSubWindow(parent) {
    setAttribute(Qt::WA_Hover, true);
    installEventFilter(this);

    m_shell = new QWidget(this);
    auto* lay = new QVBoxLayout(m_shell);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    m_titleBar = new VclTitleBar(this, VclTitleBar::AllButtons, true, m_shell);
    lay->addWidget(m_titleBar, 0);

    setWidget(m_shell);
    applyCurrentSkin();
}

void VclMdiSubWindow::setEditorContent(QWidget* editor) {
    if (!editor) {
        return;
    }
    m_content = editor;
    editor->setParent(m_shell);
    if (auto* lay = qobject_cast<QVBoxLayout*>(m_shell->layout())) {
        lay->addWidget(editor, 1);
    }
    setWindowTitle(editor->windowTitle());
    connect(editor, &QWidget::windowTitleChanged, this, [this](const QString& t) {
        setWindowTitle(t);
        m_titleBar->update();
    });
    connect(editor, &QObject::destroyed, this, [this]() {
        notifyContentClosed();
    });
}

void VclMdiSubWindow::notifyContentClosed() {
    if (m_inCloseForward) {
        m_content = nullptr;
        return;
    }
    m_closingFromContent = true;
    m_content = nullptr;
    close();
}

void VclMdiSubWindow::closeEvent(QCloseEvent* event) {
    if (!m_closingFromContent && m_content) {
        m_inCloseForward = true;
        const bool ok = m_content->close();
        m_inCloseForward = false;
        if (!ok) {
            event->ignore();
            return;
        }
        m_content = nullptr;
    }
    QMdiSubWindow::closeEvent(event);
}

void VclMdiSubWindow::applyCurrentSkin() {
    m_skinned = SkinManager::instance().isDarkSkin();
    if (m_skinned) {
        setWindowFlags(Qt::SubWindow | Qt::FramelessWindowHint);
        m_titleBar->setVisible(true);
        m_shell->layout()->setContentsMargins(kBorderSide, 0, kBorderSide, kBorderBottom);
    } else {
        setWindowFlags(Qt::SubWindow);
        m_titleBar->setVisible(false);
        m_shell->layout()->setContentsMargins(0, 0, 0, 0);
    }
    if (m_skinned && !isMaximized()) {
        setMask(buildTopChamferMask(width(), height()));
    } else {
        clearMask();
    }
    update();
}

void VclMdiSubWindow::paintEvent(QPaintEvent* event) {
    if (!m_skinned) {
        QMdiSubWindow::paintEvent(event);
        return;
    }
    QPainter p(this);
    const auto& skin = SkinManager::instance();
    const auto& bm = skin.bitmaps();
    const bool active = mdiArea() ? (mdiArea()->activeSubWindow() == this) : true;
    const int w = width();
    const int h = height();
    const int titleH = m_titleBar->height();

    if (!bm.frameBottom.isNull()) {
        const int fh = bm.frameBottom.height() / 2;
        const int fy = active ? 0 : fh;
        drawThreeSliceHorizontal(p, QRect(0, h - kBorderBottom, w, kBorderBottom),
                                 bm.frameBottom, QRect(0, fy, bm.frameBottom.width(), fh), 32, 32);
    }
    drawVerticalBorder(p, QRect(0, titleH, kBorderSide, qMax(0, h - titleH - 1)), bm.frameLeft, active);
    drawVerticalBorder(p, QRect(w - kBorderSide, titleH, kBorderSide, qMax(0, h - titleH - 1)), bm.frameRight, active);
    if (titleH > 0 && !bm.frameTop.isNull()) {
        const int fh = bm.frameTop.height() / 2;
        const int fy = (active ? 0 : fh) + 2;
        const QRect cleanSlice(16, fy, kBorderSide, fh - 2);
        p.drawPixmap(QRect(0, 0, kBorderSide, titleH), bm.frameTop, cleanSlice);
        p.drawPixmap(QRect(w - kBorderSide, 0, kBorderSide, titleH), bm.frameTop, cleanSlice);
        p.setPen(QColor(21, 21, 21));
        p.drawLine(4, 1, w - 5, 1);
        p.drawPoint(3, 2);
        p.drawPoint(2, 3);
        p.drawPoint(1, 4);
        p.drawPoint(w - 4, 2);
        p.drawPoint(w - 3, 3);
        p.drawPoint(w - 2, 4);
    }
    drawTopChamferAccent(p, w, h, active ? skin.colors().accent : QColor(21, 21, 21));
}

void VclMdiSubWindow::changeEvent(QEvent* event) {
    QMdiSubWindow::changeEvent(event);
    if (event->type() == QEvent::ActivationChange || event->type() == QEvent::WindowStateChange) {
        const bool active = mdiArea() ? (mdiArea()->activeSubWindow() == this) : isActiveWindow();
        m_titleBar->setActiveAppearance(active);
        update();
    }
}

Qt::Edges VclMdiSubWindow::hitTestMdiEdges(const QPoint& pos) const {
    if (!m_skinned || isMaximized()) {
        return {};
    }
    Qt::Edges e;
    if (pos.x() <= kResizeMargin) e |= Qt::LeftEdge;
    else if (pos.x() >= width() - kResizeMargin) e |= Qt::RightEdge;
    if (pos.y() >= height() - kResizeMargin) e |= Qt::BottomEdge;
    return e;
}

bool VclMdiSubWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched != this || !m_skinned) {
        return QMdiSubWindow::eventFilter(watched, event);
    }
    if (event->type() == QEvent::Resize) {
        if (!isMaximized()) {
            setMask(buildTopChamferMask(width(), height()));
        } else {
            clearMask();
        }
    } else if (event->type() == QEvent::HoverMove && !m_resizing) {
        const Qt::Edges e = hitTestMdiEdges(static_cast<QHoverEvent*>(event)->position().toPoint());
        if (e == (Qt::LeftEdge | Qt::BottomEdge)) setCursor(Qt::SizeBDiagCursor);
        else if (e == (Qt::RightEdge | Qt::BottomEdge)) setCursor(Qt::SizeFDiagCursor);
        else if (e == Qt::LeftEdge || e == Qt::RightEdge) setCursor(Qt::SizeHorCursor);
        else if (e == Qt::BottomEdge) setCursor(Qt::SizeVerCursor);
        else unsetCursor();
    } else if (event->type() == QEvent::MouseButtonPress) {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::LeftButton) {
            const Qt::Edges e = hitTestMdiEdges(me->position().toPoint());
            if (e != Qt::Edges()) {
                m_resizing = true;
                m_resizeEdges = e;
                m_resizeStartGlobal = me->globalPosition().toPoint();
                m_resizeStartGeom = geometry();
                return true;
            }
        }
    } else if (event->type() == QEvent::MouseMove && m_resizing) {
        auto* me = static_cast<QMouseEvent*>(event);
        const QPoint d = me->globalPosition().toPoint() - m_resizeStartGlobal;
        QRect g = m_resizeStartGeom;
        if (m_resizeEdges & Qt::LeftEdge) g.setLeft(qMin(g.right() - 180, g.left() + d.x()));
        if (m_resizeEdges & Qt::RightEdge) g.setRight(qMax(g.left() + 180, g.right() + d.x()));
        if (m_resizeEdges & Qt::BottomEdge) g.setBottom(qMax(g.top() + 100, g.bottom() + d.y()));
        setGeometry(g);
        return true;
    } else if (event->type() == QEvent::MouseButtonRelease && m_resizing) {
        m_resizing = false;
        return true;
    }
    return QMdiSubWindow::eventFilter(watched, event);
}

// ===========================================================================
// VclPopOutWindow
// ===========================================================================

VclPopOutWindow::VclPopOutWindow(QWidget* parent)
    : QWidget(parent, Qt::Window) {
    setAttribute(Qt::WA_DeleteOnClose, true);

    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    m_titleBar = new VclTitleBar(this, VclTitleBar::AllButtons, false, this);
    lay->addWidget(m_titleBar, 0);

    m_borderCtrl = new VclWindowBorderController(this, m_titleBar, true, this);
    applyCurrentSkin();
}

VclPopOutWindow::~VclPopOutWindow() {
    m_destroying = true;
    if (m_borderCtrl) {
        removeEventFilter(m_borderCtrl);
    }
}

void VclPopOutWindow::setResourceIcon(const QIcon& icon) {
    m_resourceIcon = icon;
    updateWindowIconForSkin();
}

void VclPopOutWindow::updateWindowIconForSkin() {
    auto& skin = SkinManager::instance();
    // GMS 1.4 uses the YoYo Games app icon on all skinned top-level pop-out forms;
    // GM 8 classic uses the specific resource icon.
    if (skin.isDarkSkin() || m_resourceIcon.isNull()) {
        setWindowIcon(skin.appIcon());
    } else {
        setWindowIcon(m_resourceIcon);
    }
    if (m_titleBar) {
        m_titleBar->update();
    }
}

void VclPopOutWindow::setEditorContent(QWidget* editor) {
    if (!editor) {
        return;
    }
    m_content = editor;
    editor->setParent(this);
    if (auto* lay = qobject_cast<QVBoxLayout*>(layout())) {
        lay->addWidget(editor, 1);
    }
    setWindowTitle(editor->windowTitle());
    connect(editor, &QWidget::windowTitleChanged, this, [this](const QString& t) {
        setWindowTitle(t);
        if (m_titleBar) {
            m_titleBar->update();
        }
    });
    connect(editor, &QObject::destroyed, this, [this]() {
        notifyContentClosed();
    });
}

void VclPopOutWindow::notifyContentClosed() {
    if (m_destroying || m_inCloseForward) {
        m_content = nullptr;
        return;
    }
    m_closingFromContent = true;
    m_content = nullptr;
    close();
}

void VclPopOutWindow::applyCurrentSkin() {
    updateWindowIconForSkin();
    if (m_borderCtrl) {
        m_borderCtrl->applyCurrentSkin();
    }
    update();
}

void VclPopOutWindow::paintEvent(QPaintEvent* event) {
    QWidget::paintEvent(event);
    if (m_borderCtrl) {
        QPainter p(this);
        m_borderCtrl->paintBorders(p);
    }
}

void VclPopOutWindow::closeEvent(QCloseEvent* event) {
    if (!m_closingFromContent && m_content) {
        m_inCloseForward = true;
        const bool ok = m_content->close();
        m_inCloseForward = false;
        if (!ok) {
            event->ignore();
            return;
        }
        m_content = nullptr;
    }
    QWidget::closeEvent(event);
}

// ===========================================================================
// VclDialog
// ===========================================================================

VclDialog::VclDialog(QWidget* parent, VclTitleBar::ButtonFlags buttons, bool resizable)
    : QDialog(parent) {
    setWindowIcon(SkinManager::instance().appIcon());
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    m_titleBar = new VclTitleBar(this, buttons, false, this);
    lay->addWidget(m_titleBar, 0);

    m_body = new QWidget(this);
    lay->addWidget(m_body, 1);

    m_borderCtrl = new VclWindowBorderController(this, m_titleBar, resizable, this);
    m_borderCtrl->applyCurrentSkin();
}

VclDialog::~VclDialog() {
    if (m_borderCtrl) {
        removeEventFilter(m_borderCtrl);
    }
}

void VclDialog::setClientFixedSize(int w, int h) {
    if (m_body) {
        m_body->setFixedSize(w, h);
    }
    const bool dark = SkinManager::instance().isDarkSkin();
    const int padW = dark ? (m_borderCtrl ? (m_borderCtrl->borderLeft() + m_borderCtrl->borderRight()) : 8) : 0;
    const int titleH = (dark && m_titleBar) ? m_titleBar->minimumHeight() : 0;
    const int padH = dark ? (titleH + (m_borderCtrl ? m_borderCtrl->borderBottom() : 5)) : 0;
    setFixedSize(w + padW, h + padH);
}

void VclDialog::applyCurrentSkin() {
    if (m_borderCtrl) {
        m_borderCtrl->applyCurrentSkin();
    }
    update();
}

void VclDialog::paintEvent(QPaintEvent* event) {
    QDialog::paintEvent(event);
    if (m_borderCtrl) {
        QPainter p(this);
        m_borderCtrl->paintBorders(p);
    }
}

// ===========================================================================
// VclMessageBox
// ===========================================================================

namespace {

class MsgIconWidget : public QWidget {
public:
    explicit MsgIconWidget(VclMessageBox::IconType type, QWidget* parent = nullptr)
        : QWidget(parent), m_type(type) {
        setFixedSize(32, 32);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        if (m_type == VclMessageBox::IconType::AppIcon) {
            const QPixmap pm = SkinManager::instance().appIcon().pixmap(32, 32);
            if (!pm.isNull()) {
                p.drawPixmap((width() - pm.width()) / 2, (height() - pm.height()) / 2, pm);
            }
            return;
        }

        if (m_type == VclMessageBox::IconType::Information ||
            m_type == VclMessageBox::IconType::Question) {
            // Crisp 32x32 Windows blue sphere with white 'i' (exact GMS 1.4 Confirm icon)
            QLinearGradient grad(16.0, 1.0, 16.0, 31.0);
            grad.setColorAt(0.0, QColor(24, 152, 240));
            grad.setColorAt(1.0, QColor(0, 106, 200));
            p.setBrush(grad);
            p.setPen(QPen(QColor(0, 94, 174), 1.0));
            p.drawEllipse(QRectF(1.0, 1.0, 30.0, 30.0));

            p.setPen(Qt::NoPen);
            p.setBrush(Qt::white);
            // Dot of 'i'
            p.drawEllipse(QRectF(14.5, 7.2, 3.0, 3.0));
            // Stem of 'i'
            p.drawRoundedRect(QRectF(14.7, 12.6, 2.6, 11.4), 0.9, 0.9);
            return;
        }

        if (m_type == VclMessageBox::IconType::Warning) {
            // Crisp 32x32 amber/gold rounded warning triangle with dark '!'
            QPainterPath tri;
            tri.moveTo(16.0, 2.5);
            tri.lineTo(30.0, 27.5);
            tri.lineTo(2.0, 27.5);
            tri.closeSubpath();

            QLinearGradient grad(16.0, 2.5, 16.0, 27.5);
            grad.setColorAt(0.0, QColor(255, 214, 48));
            grad.setColorAt(1.0, QColor(232, 158, 0));
            p.setBrush(grad);
            p.setPen(QPen(QColor(176, 112, 0), 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPath(tri);

            p.setPen(Qt::NoPen);
            p.setBrush(QColor(28, 28, 28));
            p.drawRoundedRect(QRectF(14.6, 10.5, 2.8, 9.2), 1.0, 1.0);
            p.drawEllipse(QRectF(14.5, 21.8, 3.0, 3.0));
            return;
        }

        if (m_type == VclMessageBox::IconType::Critical) {
            // Crisp 32x32 red error circle with white 'X'
            QLinearGradient grad(16.0, 1.0, 16.0, 31.0);
            grad.setColorAt(0.0, QColor(235, 68, 68));
            grad.setColorAt(1.0, QColor(184, 22, 22));
            p.setBrush(grad);
            p.setPen(QPen(QColor(145, 16, 16), 1.0));
            p.drawEllipse(QRectF(1.0, 1.0, 30.0, 30.0));

            p.setPen(QPen(Qt::white, 2.6, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(10.5, 10.5), QPointF(21.5, 21.5));
            p.drawLine(QPointF(21.5, 10.5), QPointF(10.5, 21.5));
        }
    }

private:
    VclMessageBox::IconType m_type;
};

QString standardButtonLabel(QMessageBox::StandardButton btn) {
    switch (btn) {
    case QMessageBox::Ok: return QObject::tr("OK");
    case QMessageBox::Yes: return QObject::tr("Yes");
    case QMessageBox::YesToAll: return QObject::tr("Yes to All");
    case QMessageBox::No: return QObject::tr("No");
    case QMessageBox::NoToAll: return QObject::tr("No to All");
    case QMessageBox::Cancel: return QObject::tr("Cancel");
    case QMessageBox::Close: return QObject::tr("Close");
    case QMessageBox::Retry: return QObject::tr("Retry");
    case QMessageBox::Ignore: return QObject::tr("Ignore");
    case QMessageBox::Abort: return QObject::tr("Abort");
    case QMessageBox::Save: return QObject::tr("Save");
    case QMessageBox::Discard: return QObject::tr("Discard");
    default: return QObject::tr("OK");
    }
}

} // namespace

VclMessageBox::VclMessageBox(IconType icon,
                             const QString& title,
                             const QString& text,
                             QMessageBox::StandardButtons buttons,
                             QMessageBox::StandardButton defaultButton,
                             QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false) {
    setWindowTitle(title);
    setModal(true);
    if (titleBar()) {
        titleBar()->setShowIcon(false);
    }

    if (buttons == QMessageBox::NoButton) {
        buttons = QMessageBox::Ok;
    }

    // Determine Escape / Close [x] button result
    if (buttons & QMessageBox::Cancel) {
        m_escapeButton = QMessageBox::Cancel;
    } else if (buttons & QMessageBox::No) {
        m_escapeButton = QMessageBox::No;
    } else if (buttons & QMessageBox::Close) {
        m_escapeButton = QMessageBox::Close;
    } else if (buttons & QMessageBox::Ok) {
        m_escapeButton = QMessageBox::Ok;
    } else {
        m_escapeButton = QMessageBox::Cancel;
    }

    const auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    const QColor topBg = dark ? skin.colors().windowFace : QColor(255, 255, 255);
    const QColor divCol = dark ? QColor(32, 32, 32) : QColor(223, 223, 223);
    const QColor botBg = dark ? QColor(44, 44, 44) : QColor(240, 240, 240);
    const QColor txtCol = dark ? skin.colors().textPrimary : QColor(0, 0, 0);

    auto* root = new QVBoxLayout(contentWidget());
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // Top content band (matches GMS Confirm dialog top pane, dark-themed in dark skins)
    auto* topBand = new QWidget(contentWidget());
    topBand->setAutoFillBackground(true);
    {
        QPalette pal = topBand->palette();
        pal.setColor(QPalette::Window, topBg);
        topBand->setPalette(pal);
    }
    auto* topLay = new QHBoxLayout(topBand);
    topLay->setContentsMargins(12, 12, 20, 12);
    topLay->setSpacing(12);

    if (icon != IconType::None) {
        auto* iconWidget = new MsgIconWidget(icon, topBand);
        topLay->addWidget(iconWidget, 0, Qt::AlignVCenter);
    }

    auto* msgLabel = new QLabel(text, topBand);
    msgLabel->setFont(SkinManager::titleBarFont());
    msgLabel->setWordWrap(true);
    msgLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    msgLabel->setTextFormat(Qt::PlainText);
    {
        QPalette pal = msgLabel->palette();
        pal.setColor(QPalette::WindowText, txtCol);
        msgLabel->setPalette(pal);
    }
    topLay->addWidget(msgLabel, 1, Qt::AlignVCenter);
    root->addWidget(topBand, 1);

    // 1px horizontal divider
    auto* divider = new QFrame(contentWidget());
    divider->setFixedHeight(1);
    divider->setAutoFillBackground(true);
    {
        QPalette pal = divider->palette();
        pal.setColor(QPalette::Window, divCol);
        divider->setPalette(pal);
    }
    root->addWidget(divider, 0);

    // Bottom button strip (42px height, right-aligned 72x23 buttons, 8px spacing)
    auto* btnBand = new QWidget(contentWidget());
    btnBand->setFixedHeight(42);
    btnBand->setAutoFillBackground(true);
    {
        QPalette pal = btnBand->palette();
        pal.setColor(QPalette::Window, botBg);
        btnBand->setPalette(pal);
    }
    auto* btnLay = new QHBoxLayout(btnBand);
    btnLay->setContentsMargins(12, 9, 10, 10);
    btnLay->setSpacing(8);
    btnLay->addStretch(1);

    static constexpr QMessageBox::StandardButton kOrder[] = {
        QMessageBox::Ok,
        QMessageBox::Yes,
        QMessageBox::YesToAll,
        QMessageBox::No,
        QMessageBox::NoToAll,
        QMessageBox::Save,
        QMessageBox::Discard,
        QMessageBox::Retry,
        QMessageBox::Ignore,
        QMessageBox::Abort,
        QMessageBox::Cancel,
        QMessageBox::Close,
    };

    QPushButton* firstBtn = nullptr;
    QPushButton* defBtn = nullptr;
    int btnCount = 0;
    int totalBtnWidth = 22; // left+right margins

    for (QMessageBox::StandardButton sb : kOrder) {
        if (!(buttons & sb)) {
            continue;
        }
        auto* pb = new QPushButton(standardButtonLabel(sb), btnBand);
        pb->setFont(SkinManager::titleBarFont());
        pb->setFixedHeight(23);
        const int textW = pb->fontMetrics().horizontalAdvance(pb->text()) + 24;
        const int bw = qMax(72, textW);
        pb->setFixedWidth(bw);
        if (sb == QMessageBox::Yes) {
            pb->setShortcut(QKeySequence(Qt::Key_Y));
        } else if (sb == QMessageBox::No) {
            pb->setShortcut(QKeySequence(Qt::Key_N));
        }
        btnLay->addWidget(pb);

        if (!firstBtn) {
            firstBtn = pb;
        }
        if (sb == defaultButton) {
            defBtn = pb;
        }
        if (btnCount > 0) {
            totalBtnWidth += 8;
        }
        totalBtnWidth += bw;
        ++btnCount;

        connect(pb, &QPushButton::clicked, this, [this, sb]() {
            m_result = sb;
            accept();
        });
    }

    if (!defBtn) {
        defBtn = firstBtn;
    }
    if (defBtn) {
        defBtn->setDefault(true);
        defBtn->setAutoDefault(true);
        defBtn->setFocus();
    }

    root->addWidget(btnBand, 0);

    // Compute exact compact client dimensions matching GMS Confirm dialog (~360x95 for 1-line)
    const QFontMetrics fm(SkinManager::titleBarFont());
    const int iconArea = (icon != IconType::None) ? (12 + 32 + 12) : 14;
    const int rightPad = 24;
    int maxLineW = 0;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString& ln : lines) {
        maxLineW = qMax(maxLineW, fm.horizontalAdvance(ln));
    }

    const int desiredW = qMax(qMax(358, totalBtnWidth + 24), iconArea + maxLineW + rightPad);
    const int clientW = qMin(520, desiredW);
    const int availTextW = qMax(140, clientW - iconArea - rightPad);
    const QRect wrapped = fm.boundingRect(QRect(0, 0, availTextW, 2000),
                                          Qt::AlignLeft | Qt::TextWordWrap, text);
    const int topH = qMax(52, wrapped.height() + 24);
    topBand->setFixedHeight(topH);

    setClientFixedSize(clientW, topH + 1 + 42);
}

void VclMessageBox::reject() {
    m_result = m_escapeButton;
    VclDialog::reject();
}

QMessageBox::StandardButton VclMessageBox::question(QWidget* parent,
                                                    const QString& title,
                                                    const QString& text,
                                                    QMessageBox::StandardButtons buttons,
                                                    QMessageBox::StandardButton defaultButton) {
    VclMessageBox dlg(IconType::Question, title, text, buttons, defaultButton, parent);
    dlg.exec();
    return dlg.clickedStandardButton();
}

QMessageBox::StandardButton VclMessageBox::information(QWidget* parent,
                                                       const QString& title,
                                                       const QString& text,
                                                       QMessageBox::StandardButtons buttons,
                                                       QMessageBox::StandardButton defaultButton) {
    VclMessageBox dlg(IconType::Information, title, text, buttons, defaultButton, parent);
    dlg.exec();
    return dlg.clickedStandardButton();
}

QMessageBox::StandardButton VclMessageBox::warning(QWidget* parent,
                                                   const QString& title,
                                                   const QString& text,
                                                   QMessageBox::StandardButtons buttons,
                                                   QMessageBox::StandardButton defaultButton) {
    VclMessageBox dlg(IconType::Warning, title, text, buttons, defaultButton, parent);
    dlg.exec();
    return dlg.clickedStandardButton();
}

QMessageBox::StandardButton VclMessageBox::critical(QWidget* parent,
                                                    const QString& title,
                                                    const QString& text,
                                                    QMessageBox::StandardButtons buttons,
                                                    QMessageBox::StandardButton defaultButton) {
    VclMessageBox dlg(IconType::Critical, title, text, buttons, defaultButton, parent);
    dlg.exec();
    return dlg.clickedStandardButton();
}

void VclMessageBox::about(QWidget* parent, const QString& title, const QString& text) {
    VclMessageBox dlg(IconType::AppIcon, title, text, QMessageBox::Ok, QMessageBox::Ok, parent);
    dlg.exec();
}

} // namespace gmide

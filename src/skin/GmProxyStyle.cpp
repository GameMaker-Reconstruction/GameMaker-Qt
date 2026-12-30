#include "skin/GmProxyStyle.h"
#include "skin/SkinManager.h"

#include <QPainter>
#include <QPainterPath>
#include <QStyleOptionButton>
#include <QStyleOptionComboBox>
#include <QStyleOptionMenuItem>
#include <QStyleOptionProgressBar>
#include <QStyleOptionSlider>
#include <QStyleOptionSpinBox>
#include <QStyleOptionTab>
#include <QStyleOptionTabWidgetFrame>
#include <QStyleOptionToolButton>
#include <QTabBar>
#include <QToolBar>

namespace gmide {

GmProxyStyle::GmProxyStyle(QStyle* baseStyle, SkinManager* skinManager)
    : QProxyStyle(baseStyle), m_skin(skinManager) {}

void GmProxyStyle::drawNineSlice(QPainter* painter,
                                 const QRect& target,
                                 const QPixmap& strip,
                                 int frameIndex,
                                 int frameCount,
                                 int l,
                                 int t,
                                 int r,
                                 int b) {
    if (strip.isNull() || frameCount <= 0 || target.isEmpty()) {
        return;
    }
    const int fw = strip.width() / frameCount;
    const int fh = strip.height();
    const int fx = qBound(0, frameIndex, frameCount - 1) * fw;

    const int sl = qMin(l, fw / 2);
    const int sr = qMin(r, fw - sl);
    const int st = qMin(t, fh / 2);
    const int sb = qMin(b, fh - st);
    const int smw = qMax(1, fw - sl - sr);
    const int smh = qMax(1, fh - st - sb);

    const int dl = qMin(sl, target.width() / 2);
    const int dr = qMin(sr, target.width() - dl);
    const int dt = qMin(st, target.height() / 2);
    const int db = qMin(sb, target.height() - dt);
    const int dmw = qMax(0, target.width() - dl - dr);
    const int dmh = qMax(0, target.height() - dt - db);

    const int x0 = target.x();
    const int y0 = target.y();

    // 4 corners
    if (dl > 0 && dt > 0) {
        painter->drawPixmap(QRect(x0, y0, dl, dt), strip, QRect(fx, 0, sl, st));
    }
    if (dr > 0 && dt > 0) {
        painter->drawPixmap(QRect(x0 + dl + dmw, y0, dr, dt), strip, QRect(fx + fw - sr, 0, sr, st));
    }
    if (dl > 0 && db > 0) {
        painter->drawPixmap(QRect(x0, y0 + dt + dmh, dl, db), strip, QRect(fx, fh - sb, sl, sb));
    }
    if (dr > 0 && db > 0) {
        painter->drawPixmap(QRect(x0 + dl + dmw, y0 + dt + dmh, dr, db), strip, QRect(fx + fw - sr, fh - sb, sr, sb));
    }
    // 4 edges
    if (dmw > 0 && dt > 0) {
        painter->drawPixmap(QRect(x0 + dl, y0, dmw, dt), strip, QRect(fx + sl, 0, smw, st));
    }
    if (dmw > 0 && db > 0) {
        painter->drawPixmap(QRect(x0 + dl, y0 + dt + dmh, dmw, db), strip, QRect(fx + sl, fh - sb, smw, sb));
    }
    if (dl > 0 && dmh > 0) {
        painter->drawPixmap(QRect(x0, y0 + dt, dl, dmh), strip, QRect(fx, st, sl, smh));
    }
    if (dr > 0 && dmh > 0) {
        painter->drawPixmap(QRect(x0 + dl + dmw, y0 + dt, dr, dmh), strip, QRect(fx + fw - sr, st, sr, smh));
    }
    // Center
    if (dmw > 0 && dmh > 0) {
        painter->drawPixmap(QRect(x0 + dl, y0 + dt, dmw, dmh), strip, QRect(fx + sl, st, smw, smh));
    }
}

void GmProxyStyle::drawPrimitive(PrimitiveElement element,
                                 const QStyleOption* option,
                                 QPainter* painter,
                                 const QWidget* widget) const {
    // Dark theme QMenu panel & 1px frame (rendered in proxy style so QMenu::item
    // always reserves a consistent left icon gutter matching Win32 / GMS 1.4)
    if (m_skin && m_skin->isDarkSkin()) {
        if (element == PE_PanelMenu) {
            painter->fillRect(option->rect, m_skin->colors().menuBackground);
            return;
        }
        if (element == PE_FrameMenu) {
            painter->save();
            painter->setPen(QColor(0xC8, 0xC8, 0xC8));
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(option->rect.adjusted(0, 0, -1, -1));
            painter->restore();
            return;
        }
    }

    if (!m_skin || !m_skin->bitmaps().loaded) {
        QProxyStyle::drawPrimitive(element, option, painter, widget);
        return;
    }

    const SkinBitmaps& bm = m_skin->bitmaps();

    // VCLSkin 12-frame CheckBox (13x13 per frame):
    // Frame 0 = unchecked dark box, Frame 4 = checked dark box with green/orange tick.
    if (element == PE_IndicatorCheckBox && !bm.checkBox.isNull()) {
        const bool checked = (option->state & State_On);
        const int idx = checked ? 4 : 0;
        const int fw = bm.checkBox.width() / bm.checkBoxFrames;
        const int fh = bm.checkBox.height();
        const int x = option->rect.x() + (option->rect.width() - fw) / 2;
        const int y = option->rect.y() + (option->rect.height() - fh) / 2;
        painter->save();
        if (!(option->state & State_Enabled)) {
            painter->setOpacity(0.45);
        }
        painter->drawPixmap(x, y, bm.checkBox, idx * fw, 0, fw, fh);
        if ((option->state & State_MouseOver) && (option->state & State_Enabled)) {
            // The 13x13 VCLSkin checkbox reserves 2px on top & right for the checkmark tail;
            // the actual box border sits at (0..10, 2..12).
            painter->setPen(m_skin->colors().accent);
            if (!checked) {
                painter->drawRect(x, y + 2, 10, 10);
            } else {
                painter->drawLine(x, y + 2, x + 8, y + 2);
                painter->drawLine(x, y + 2, x, y + 12);
                painter->drawLine(x, y + 12, x + 10, y + 12);
                painter->drawLine(x + 10, y + 5, x + 10, y + 12);
            }
        }
        painter->restore();
        return;
    }

    // VCLSkin 8-frame RadioButton (13x13 per frame): Frame 0 = unchecked, Frame 4 = checked
    if (element == PE_IndicatorRadioButton && !bm.radioButton.isNull()) {
        const int idx = (option->state & State_On) ? 4 : 0;
        const int fw = bm.radioButton.width() / bm.radioButtonFrames;
        const int fh = bm.radioButton.height();
        const int x = option->rect.x() + (option->rect.width() - fw) / 2;
        const int y = option->rect.y() + (option->rect.height() - fh) / 2;
        painter->save();
        if (!(option->state & State_Enabled)) {
            painter->setOpacity(0.45);
        }
        painter->drawPixmap(x, y, bm.radioButton, idx * fw, 0, fw, fh);
        painter->restore();
        return;
    }

    // VCLSkin 5-frame 9-slice PushButton:
    // 0=normal, 1=pressed, 2=disabled, 3=hover (accent border), 4=focused/default
    if (element == PE_PanelButtonCommand && !bm.buttons.isNull()) {
        const auto* btnOpt = qstyleoption_cast<const QStyleOptionButton*>(option);
        const bool isDefault = btnOpt && (btnOpt->features & QStyleOptionButton::DefaultButton);
        int frame = 0;
        if (!(option->state & State_Enabled)) {
            frame = 2;
        } else if (option->state & (State_Sunken | State_On)) {
            frame = 1;
        } else if (option->state & State_MouseOver) {
            frame = 3;
        } else if ((option->state & State_HasFocus) || isDefault) {
            frame = 4;
        }
        drawNineSlice(painter, option->rect, bm.buttons, frame, 5,
                      bm.buttonsMargins.left, bm.buttonsMargins.top,
                      bm.buttonsMargins.right, bm.buttonsMargins.bottom);
        return;
    }

    // Classic GMS/Win32 dotted tree lines + crisp 9x9 [+] / [-] square expander boxes
    if (element == PE_IndicatorBranch) {
        const QRect r = option->rect;
        const int midX = r.x() + r.width() / 2;
        const int midY = r.y() + r.height() / 2;

        painter->save();
        QPen dotPen(QColor(115, 115, 115), 1, Qt::DotLine);
        painter->setPen(dotPen);

        if (option->state & State_Item) {
            // Horizontal connector to right
            painter->drawLine(midX, midY, r.right(), midY);
            // Vertical line from top to center (and bottom if siblings follow)
            painter->drawLine(midX, r.top(), midX, (option->state & State_Sibling) ? r.bottom() : midY);
        } else if (option->state & State_Sibling) {
            painter->drawLine(midX, r.top(), midX, r.bottom());
        }

        if (option->state & State_Children) {
            const QRect box(midX - 4, midY - 4, 8, 8);
            painter->fillRect(box, QColor(20, 20, 20));
            painter->setPen(QColor(140, 140, 140));
            painter->drawRect(box);
            painter->setPen(QColor(210, 210, 210));
            painter->drawLine(midX - 2, midY, midX + 2, midY);
            if (!(option->state & State_Open)) {
                painter->drawLine(midX, midY - 2, midX, midY + 2);
            }
        }
        painter->restore();
        return;
    }

    // Authentic GMS 1.4 VCLSkin '<' / '>' scroll buttons on overflowing QTabBars
    if (widget && qobject_cast<QTabBar*>(widget->parentWidget()) != nullptr) {
        if (element == PE_PanelButtonTool && !bm.buttons.isNull()) {
            const bool enabled = (option->state & State_Enabled);
            const bool sunken = (option->state & State_Sunken);
            const bool hover = (option->state & State_MouseOver);
            int frame = 0;
            if (!enabled) frame = 2;
            else if (sunken) frame = 1;
            else if (hover) frame = 3;
            drawNineSlice(painter, option->rect.adjusted(0, 1, 0, -1), bm.buttons, frame, 5,
                          bm.buttonsMargins.left, bm.buttonsMargins.top,
                          bm.buttonsMargins.right, bm.buttonsMargins.bottom);
            return;
        }
        if (element == PE_IndicatorArrowLeft || element == PE_IndicatorArrowRight ||
            element == PE_IndicatorArrowUp || element == PE_IndicatorArrowDown) {
            const bool enabled = (option->state & State_Enabled);
            painter->save();
            painter->setPen(enabled ? QColor(235, 235, 235) : QColor(120, 120, 120));
            const QString ch = (element == PE_IndicatorArrowLeft)
                                   ? QStringLiteral("<")
                                   : ((element == PE_IndicatorArrowRight)
                                          ? QStringLiteral(">")
                                          : ((element == PE_IndicatorArrowUp) ? QStringLiteral("^")
                                                                              : QStringLiteral("v")));
            painter->drawText(option->rect.adjusted(0, -1, 0, 0), Qt::AlignCenter, ch);
            painter->restore();
            return;
        }
    }

    // VCLSkin TabWidget pane border + authentic clBtnFace (#3A3A3A) tab sheet interior
    if (element == PE_FrameTabWidget && !bm.tabPane.isNull()) {
        drawNineSlice(painter, option->rect, bm.tabPane, 0, 1,
                      bm.tabPaneMargins.left, bm.tabPaneMargins.top,
                      bm.tabPaneMargins.right, bm.tabPaneMargins.bottom);
        const QRect inner = option->rect.adjusted(3, 4, -3, -3);
        if (inner.isValid()) {
            painter->fillRect(inner, m_skin->colors().windowFace);
        }
        return;
    }

    // Dark scroll-area corner between horizontal and vertical scrollbars
    if (element == PE_PanelScrollAreaCorner && m_skin->isDarkSkin()) {
        painter->fillRect(option->rect, QColor(36, 36, 36));
        return;
    }

    QProxyStyle::drawPrimitive(element, option, painter, widget);
}

void GmProxyStyle::drawControl(ControlElement element,
                               const QStyleOption* option,
                               QPainter* painter,
                               const QWidget* widget) const {
    // Dark theme QMenu empty area & menu items:
    // Always reserve a consistent left icon/check column (even for menus without icons,
    // such as the Scripts menu) so text and separators align identically to classic GM / Win32.
    if (m_skin && m_skin->isDarkSkin()) {
        if (element == CE_MenuEmptyArea) {
            painter->fillRect(option->rect, m_skin->colors().menuBackground);
            return;
        }
        if (element == CE_MenuItem) {
            if (const auto* mi = qstyleoption_cast<const QStyleOptionMenuItem*>(option)) {
                painter->save();
                const QRect r = mi->rect;
                painter->fillRect(r, m_skin->colors().menuBackground);

                if (mi->menuItemType == QStyleOptionMenuItem::Scroller) {
                    const bool enabled = (mi->state & State_Enabled);
                    const bool selected = enabled && (mi->state & State_Selected);
                    if (selected) {
                        painter->fillRect(r.adjusted(1, 0, -1, 0), QColor(0x3E, 0x46, 0x52));
                    }
                    const int cx = r.center().x();
                    const int cy = r.center().y();
                    painter->setPen(Qt::NoPen);
                    painter->setBrush(enabled ? m_skin->colors().textPrimary : QColor(0x88, 0x88, 0x88));
                    QPolygon tri;
                    if (mi->state & State_DownArrow) {
                        tri << QPoint(cx - 4, cy - 2) << QPoint(cx + 4, cy - 2) << QPoint(cx, cy + 2);
                    } else {
                        tri << QPoint(cx - 4, cy + 2) << QPoint(cx + 4, cy + 2) << QPoint(cx, cy - 2);
                    }
                    painter->drawPolygon(tri);
                    painter->restore();
                    return;
                }

                const int iconCol = qMax(26, mi->maxIconWidth + 10);
                constexpr int kRightCol = 20;

                if (mi->menuItemType == QStyleOptionMenuItem::Separator) {
                    const int cy = r.center().y();
                    if (!mi->text.isEmpty()) {
                        QFont sf = mi->font;
                        sf.setBold(true);
                        painter->setFont(sf);
                        painter->setPen(QColor(0xB0, 0xB0, 0xB0));
                        const QRect tr(r.x() + iconCol, r.y(), qMax(0, r.width() - iconCol - 6), r.height());
                        painter->drawText(tr, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, mi->text);
                        const int tw = QFontMetrics(sf).horizontalAdvance(mi->text);
                        const int lx = r.x() + iconCol + tw + 6;
                        if (lx < r.right() - 5) {
                            painter->setPen(QColor(0x9A, 0x9A, 0x9A));
                            painter->drawLine(lx, cy, r.right() - 5, cy);
                        }
                    } else {
                        painter->setPen(QColor(0xA8, 0xA8, 0xA8));
                        painter->drawLine(r.x() + iconCol, cy, r.right() - 5, cy);
                    }
                    painter->restore();
                    return;
                }

                if (mi->menuItemType == QStyleOptionMenuItem::EmptyArea) {
                    painter->restore();
                    return;
                }

                const bool enabled = (mi->state & State_Enabled);
                const bool selected = enabled && (mi->state & State_Selected);

                if (selected) {
                    painter->fillRect(r.adjusted(1, 0, -1, 0), QColor(0x3E, 0x46, 0x52));
                }

                const QRect gutterRect(r.x() + 2, r.y(), iconCol - 4, r.height());

                // Left icon or check/radio indicator
                if (!mi->icon.isNull()) {
                    if (mi->checkType != QStyleOptionMenuItem::NotCheckable && mi->checked) {
                        const QRect chkBox(gutterRect.center().x() - 9, gutterRect.center().y() - 9, 19, 19);
                        painter->fillRect(chkBox, QColor(0x2A, 0x32, 0x3C));
                        painter->setPen(m_skin->colors().accent);
                        painter->drawRect(chkBox.adjusted(0, 0, -1, -1));
                    }
                    const int iconDim = qMin(qMax(16, mi->maxIconWidth), qMax(16, r.height() - 4));
                    const QIcon::Mode mode = !enabled ? QIcon::Disabled : (selected ? QIcon::Active : QIcon::Normal);
                    const QIcon::State st = mi->checked ? QIcon::On : QIcon::Off;
                    const QPixmap pm = mi->icon.pixmap(QSize(iconDim, iconDim), mode, st);
                    if (!pm.isNull()) {
                        const QSize lsz = pm.deviceIndependentSize().toSize();
                        const int ix = gutterRect.x() + (gutterRect.width() - lsz.width()) / 2;
                        const int iy = gutterRect.y() + (gutterRect.height() - lsz.height()) / 2;
                        painter->drawPixmap(ix, iy, pm);
                    }
                } else if (mi->checkType != QStyleOptionMenuItem::NotCheckable && mi->checked) {
                    const QColor chkCol = enabled ? QColor(0xE8, 0xE8, 0xE8) : QColor(0x88, 0x88, 0x88);
                    const int cx = gutterRect.center().x();
                    const int cy = gutterRect.center().y();
                    if (mi->checkType == QStyleOptionMenuItem::Exclusive) {
                        painter->setRenderHint(QPainter::Antialiasing, true);
                        painter->setPen(Qt::NoPen);
                        painter->setBrush(chkCol);
                        painter->drawEllipse(QPointF(cx, cy), 2.5, 2.5);
                    } else {
                        painter->setRenderHint(QPainter::Antialiasing, true);
                        QPen pen(chkCol, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
                        painter->setPen(pen);
                        QPainterPath tick;
                        tick.moveTo(cx - 4.0, cy + 0.0);
                        tick.lineTo(cx - 1.2, cy + 3.0);
                        tick.lineTo(cx + 4.2, cy - 3.0);
                        painter->drawPath(tick);
                    }
                    painter->setRenderHint(QPainter::Antialiasing, false);
                }

                // Label + right-aligned shortcut
                QFont f = mi->font;
                if (mi->menuItemType == QStyleOptionMenuItem::DefaultItem) {
                    f.setBold(true);
                }
                painter->setFont(f);
                const QColor textCol = !enabled
                                           ? QColor(0x88, 0x88, 0x88)
                                           : (selected ? QColor(0xFF, 0xFF, 0xFF) : m_skin->colors().textPrimary);
                painter->setPen(textCol);

                QString label = mi->text;
                QString shortcut;
                const int tabIdx = mi->text.indexOf(QLatin1Char('\t'));
                if (tabIdx >= 0) {
                    label = mi->text.left(tabIdx);
                    shortcut = mi->text.mid(tabIdx + 1);
                }

                const QFontMetrics fm(f);
                const int shortcutSpace = shortcut.isEmpty() ? 0 : (fm.horizontalAdvance(shortcut) + 12);
                const int labelW = qMax(0, r.width() - iconCol - kRightCol - shortcutSpace);
                const QRect labelRect(r.x() + iconCol, r.y(), labelW, r.height());
                int textFlags = Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine;
                textFlags |= styleHint(SH_UnderlineShortcut, mi, widget) ? Qt::TextShowMnemonic : Qt::TextHideMnemonic;
                painter->drawText(labelRect, textFlags, label);

                if (!shortcut.isEmpty()) {
                    const QRect scRect(r.x() + iconCol, r.y(), qMax(0, r.width() - iconCol - kRightCol), r.height());
                    painter->drawText(scRect, Qt::AlignVCenter | Qt::AlignRight | Qt::TextSingleLine, shortcut);
                }

                // Submenu arrow
                if (mi->menuItemType == QStyleOptionMenuItem::SubMenu) {
                    const int ax = r.right() - 10;
                    const int cy = r.center().y();
                    painter->setPen(Qt::NoPen);
                    painter->setBrush(textCol);
                    QPolygon tri;
                    tri << QPoint(ax, cy - 4) << QPoint(ax + 4, cy) << QPoint(ax, cy + 4);
                    painter->drawPolygon(tri);
                }

                painter->restore();
                return;
            }
        }
    }

    if (!m_skin || !m_skin->bitmaps().loaded) {
        // Dark VCLSkin ComboBox text label (cohesive dark #151515 field + light text)
        if (element == CE_ComboBoxLabel && m_skin && m_skin->isDarkSkin()) {
            if (const auto* cb = qstyleoption_cast<const QStyleOptionComboBox*>(option)) {
                QRect editRect = subControlRect(CC_ComboBox, cb, SC_ComboBoxEditField, widget);
                painter->save();
                int textX = editRect.x() + 4;
                if (!cb->currentIcon.isNull()) {
                    const QSize isz = cb->iconSize.isValid() ? cb->iconSize : QSize(16, 16);
                    const QPixmap pm = cb->currentIcon.pixmap(isz, (cb->state & State_Enabled) ? QIcon::Normal : QIcon::Disabled);
                    if (!pm.isNull()) {
                        painter->drawPixmap(textX, editRect.y() + (editRect.height() - pm.height()) / 2, pm);
                        textX += pm.width() + 4;
                    }
                }
                painter->setPen((cb->state & State_Enabled) ? m_skin->colors().textPrimary : QColor(120, 120, 120));
                const QRect textRect(textX, editRect.y(), qMax(0, editRect.right() - textX - 2), editRect.height());
                painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, cb->currentText);
                painter->restore();
                return;
            }
        }

        QProxyStyle::drawControl(element, option, painter, widget);
        return;
    }

    const SkinBitmaps& bm = m_skin->bitmaps();

    // Pixel-exact 1:1 unscaled icon blit for icon-only QToolButtons (toolbars, pickers, toolboxes)
    // so 16x16 / 24x24 pixel art is NEVER bilinear-downscaled by Qt's default button margin clamping.
    if (element == CE_ToolButtonLabel) {
        if (const auto* tb = qstyleoption_cast<const QStyleOptionToolButton*>(option)) {
            if (!tb->icon.isNull() &&
                (tb->toolButtonStyle == Qt::ToolButtonIconOnly || tb->text.isEmpty())) {
                const QIcon::Mode mode = !(tb->state & State_Enabled)
                                             ? QIcon::Disabled
                                             : ((tb->state & State_MouseOver) ? QIcon::Active : QIcon::Normal);
                const QIcon::State st = (tb->state & State_On) ? QIcon::On : QIcon::Off;
                const QSize targetSize = tb->iconSize.isValid() ? tb->iconSize : QSize(16, 16);
                const QPixmap pm = tb->icon.pixmap(targetSize, mode, st);
                if (!pm.isNull()) {
                    const QSize logicalSz = pm.deviceIndependentSize().toSize();
                    const int shiftX = (tb->state & (State_Sunken | State_On)) ? 1 : 0;
                    const int shiftY = (tb->state & State_Sunken) ? 1 : 0;
                    const int x = tb->rect.x() + (tb->rect.width() - logicalSz.width()) / 2 + shiftX;
                    const int y = tb->rect.y() + (tb->rect.height() - logicalSz.height()) / 2 + shiftY;
                    painter->drawPixmap(x, y, pm);
                    return;
                }
            }
        }
    }

    // VCLSkin 5-frame 9-slice TabBar tab:
    // 0=normal, 1=selected (accent top bar), 2=disabled, 3=hover, 4=focused
    // Rotates cleanly for East/West vertical tabs (e.g. Object/Timeline ActionPages).
    if (element == CE_TabBarTabShape && !bm.tab.isNull()) {
        int frame = 0;
        if (!(option->state & State_Enabled)) {
            frame = 2;
        } else if (option->state & State_Selected) {
            frame = 1;
        }
        const auto* tabOpt = qstyleoption_cast<const QStyleOptionTab*>(option);
        const bool isEast = tabOpt && (tabOpt->shape == QTabBar::RoundedEast || tabOpt->shape == QTabBar::TriangularEast);
        const bool isWest = tabOpt && (tabOpt->shape == QTabBar::RoundedWest || tabOpt->shape == QTabBar::TriangularWest);
        if (isEast || isWest) {
            painter->save();
            const QRect r = option->rect;
            painter->translate(r.center().x() + 0.5, r.center().y() + 0.5);
            painter->rotate(isEast ? 90.0 : -90.0);
            const QRect rotatedRect(-r.height() / 2, -r.width() / 2, r.height(), r.width());
            drawNineSlice(painter, rotatedRect, bm.tab, frame, 5,
                          bm.tabMargins.left, bm.tabMargins.top,
                          bm.tabMargins.right, bm.tabMargins.bottom);
            painter->restore();
        } else {
            drawNineSlice(painter, option->rect, bm.tab, frame, 5,
                          bm.tabMargins.left, bm.tabMargins.top,
                          bm.tabMargins.right, bm.tabMargins.bottom);
        }
        return;
    }

    // Crisp VCLSkin TabBar label (compact horizontal 20px tabs + West vertical bottom-to-top tabs)
    if (element == CE_TabBarTabLabel && !bm.tab.isNull()) {
        if (const auto* tabOpt = qstyleoption_cast<const QStyleOptionTab*>(option)) {
            const bool isHoriz = (tabOpt->shape == QTabBar::RoundedNorth ||
                                  tabOpt->shape == QTabBar::TriangularNorth ||
                                  tabOpt->shape == QTabBar::RoundedSouth ||
                                  tabOpt->shape == QTabBar::TriangularSouth);
            const bool isWest = (tabOpt->shape == QTabBar::RoundedWest ||
                                 tabOpt->shape == QTabBar::TriangularWest);
            if ((isHoriz || isWest) && tabOpt->icon.isNull()) {
                painter->save();
                const bool enabled = (tabOpt->state & State_Enabled);
                const bool selected = (tabOpt->state & State_Selected);
                painter->setPen(!enabled
                                    ? QColor(128, 128, 128)
                                    : (selected ? QColor(255, 255, 255) : m_skin->colors().textPrimary));
                if (isWest) {
                    const QRect r = tabOpt->rect;
                    painter->translate(r.center().x() + 0.5, r.center().y() + 0.5);
                    painter->rotate(-90.0);
                    const QRect tr(-r.height() / 2 + 2, -r.width() / 2 + 1, r.height() - 4, r.width() - 2);
                    painter->drawText(tr, Qt::AlignCenter | Qt::TextShowMnemonic, tabOpt->text);
                } else {
                    const QRect tr = tabOpt->rect.adjusted(3, 1, -3, 0);
                    painter->drawText(tr, Qt::AlignCenter | Qt::TextShowMnemonic, tabOpt->text);
                }
                painter->restore();
                return;
            }
        }
    }

    // VCLSkin 9-slice ProgressBar (LE4-BLACKC__Progress groove + 2px-inset ProgressChunk gradient).
    // Handle CE_ProgressBar as well as CE_ProgressBarGroove / CE_ProgressBarContents / CE_ProgressBarLabel
    // because QStyleSheetStyle splits CE_ProgressBar into its sub-controls when delegating to baseStyle().
    if (!bm.progress.isNull()) {
        if (element == CE_ProgressBar) {
            if (const auto* pb = qstyleoption_cast<const QStyleOptionProgressBar*>(option)) {
                QStyleOptionProgressBar sub = *pb;
                sub.rect = subElementRect(SE_ProgressBarGroove, pb, widget);
                drawControl(CE_ProgressBarGroove, &sub, painter, widget);
                sub.rect = subElementRect(SE_ProgressBarContents, pb, widget);
                drawControl(CE_ProgressBarContents, &sub, painter, widget);
                if (pb->textVisible && !pb->text.isEmpty()) {
                    sub.rect = subElementRect(SE_ProgressBarLabel, pb, widget);
                    drawControl(CE_ProgressBarLabel, &sub, painter, widget);
                }
                return;
            }
        }
        if (element == CE_ProgressBarGroove) {
            drawNineSlice(painter, option->rect, bm.progress, 0, 1, 3, 3, 3, 3);
            return;
        }
        if (element == CE_ProgressBarContents) {
            if (const auto* pb = qstyleoption_cast<const QStyleOptionProgressBar*>(option)) {
                const QRect inner = pb->rect;
                if (inner.isValid() && !bm.progressChunk.isNull() && pb->maximum > pb->minimum) {
                    const double ratio = qBound(
                        0.0,
                        double(pb->progress - pb->minimum) / double(pb->maximum - pb->minimum),
                        1.0);
                    const bool vertical = !(pb->state & State_Horizontal);
                    if (vertical) {
                        const int fillH = qRound(ratio * inner.height());
                        if (fillH > 0) {
                            const QRect fillRect(inner.x(), inner.bottom() - fillH + 1, inner.width(), fillH);
                            if (fillH < 5) {
                                painter->drawPixmap(fillRect, bm.progressChunk);
                            } else {
                                drawNineSlice(painter, fillRect, bm.progressChunk, 0, 1, 2, 2, 2, 2);
                            }
                        }
                    } else {
                        const int fillW = qRound(ratio * inner.width());
                        if (fillW > 0) {
                            const int fx = pb->invertedAppearance ? (inner.right() - fillW + 1) : inner.x();
                            const QRect fillRect(fx, inner.y(), fillW, inner.height());
                            if (fillW < 5) {
                                painter->drawPixmap(fillRect, bm.progressChunk);
                            } else {
                                drawNineSlice(painter, fillRect, bm.progressChunk, 0, 1, 2, 2, 2, 2);
                            }
                        }
                    }
                }
                return;
            }
        }
        if (element == CE_ProgressBarLabel) {
            if (const auto* pb = qstyleoption_cast<const QStyleOptionProgressBar*>(option)) {
                if (pb->textVisible && !pb->text.isEmpty()) {
                    painter->save();
                    painter->setPen(m_skin->colors().textPrimary);
                    painter->drawText(pb->rect, Qt::AlignCenter, pb->text);
                    painter->restore();
                }
                return;
            }
        }
    }

    // Dark VCLSkin ComboBox text label (cohesive #151515 dark field + light text)
    if (element == CE_ComboBoxLabel && m_skin && m_skin->isDarkSkin()) {
        if (const auto* cb = qstyleoption_cast<const QStyleOptionComboBox*>(option)) {
            QRect editRect = subControlRect(CC_ComboBox, cb, SC_ComboBoxEditField, widget);
            painter->save();
            int textX = editRect.x() + 4;
            if (!cb->currentIcon.isNull()) {
                const QSize isz = cb->iconSize.isValid() ? cb->iconSize : QSize(16, 16);
                const QPixmap pm = cb->currentIcon.pixmap(isz, (cb->state & State_Enabled) ? QIcon::Normal : QIcon::Disabled);
                if (!pm.isNull()) {
                    painter->drawPixmap(textX, editRect.y() + (editRect.height() - pm.height()) / 2, pm);
                    textX += pm.width() + 4;
                }
            }
            painter->setPen((cb->state & State_Enabled) ? m_skin->colors().textPrimary : QColor(120, 120, 120));
            const QRect textRect(textX, editRect.y(), qMax(0, editRect.right() - textX - 2), editRect.height());
            painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, cb->currentText);
            painter->restore();
            return;
        }
    }

    QProxyStyle::drawControl(element, option, painter, widget);
}

void GmProxyStyle::drawComplexControl(ComplexControl control,
                                      const QStyleOptionComplex* option,
                                      QPainter* painter,
                                      const QWidget* widget) const {
    if (control == CC_ComboBox && m_skin && m_skin->bitmaps().loaded &&
        !m_skin->bitmaps().comboButton.isNull()) {
        if (const auto* cb = qstyleoption_cast<const QStyleOptionComboBox*>(option)) {
            painter->save();
            const QRect r = cb->rect;
            const bool enabled = (cb->state & State_Enabled);
            const bool focused = enabled && (cb->state & (State_HasFocus | State_Sunken));
            // Cohesive dark VCLSkin ComboBox matching dark QLineEdit (#151515) + VCLSkin arrow button
            painter->fillRect(r, enabled ? QColor(21, 21, 21) : QColor(42, 42, 42));
            painter->setPen(focused ? m_skin->colors().accent : QColor(110, 110, 110));
            painter->drawRect(r.adjusted(0, 0, -1, -1));

            const QPixmap& strip = m_skin->bitmaps().comboButton;
            const int fw = strip.width() / 4;
            const int fh = strip.height();
            const QRect arrowRect(r.right() - fw, r.top() + 1, fw, r.height() - 2);
            int frame = 0;
            if (!enabled) {
                frame = 2;
            } else if (cb->state & State_Sunken) {
                frame = 1;
            } else if (cb->state & State_MouseOver) {
                frame = 3;
            }
            painter->drawPixmap(arrowRect, strip, QRect(frame * fw, 0, fw, fh));
            painter->restore();
            return;
        }
    }

    if (control == CC_SpinBox && m_skin && m_skin->isDarkSkin()) {
        if (const auto* sb = qstyleoption_cast<const QStyleOptionSpinBox*>(option)) {
            const bool lightSpin = widget && widget->property("gmLightSpin").toBool();
            painter->save();
            const QRect r = sb->rect;
            const bool enabled = (sb->state & State_Enabled);
            const bool focused = (sb->state & State_HasFocus);
            const bool hover = (sb->state & State_MouseOver);
            const bool sunken = (sb->state & State_Sunken);

            if (lightSpin) {
                painter->fillRect(r, enabled ? Qt::white : QColor(235, 235, 235));
                painter->setPen(QColor(127, 157, 185));
                painter->drawRect(r.adjusted(0, 0, -1, -1));
                auto drawLightBtn = [&](SubControl sc, bool up) {
                    const QRect br = subControlRect(CC_SpinBox, sb, sc, widget);
                    if (br.isEmpty()) return;
                    const bool hot = enabled && hover && (sb->activeSubControls & sc);
                    const bool down = enabled && sunken && (sb->activeSubControls & sc);
                    painter->fillRect(br, down ? QColor(153, 180, 209) : (hot ? QColor(218, 234, 252) : QColor(196, 213, 239)));
                    painter->setPen(QColor(127, 157, 185));
                    painter->drawRect(br.adjusted(0, 0, -1, -1));
                    painter->setPen(Qt::NoPen);
                    painter->setBrush(enabled ? QColor(45, 78, 125) : QColor(140, 140, 140));
                    const int cx = br.center().x();
                    const int cy = br.center().y();
                    QPolygon tri;
                    if (up) tri << QPoint(cx, cy - 2) << QPoint(cx - 3, cy + 2) << QPoint(cx + 4, cy + 2);
                    else    tri << QPoint(cx, cy + 2) << QPoint(cx - 3, cy - 2) << QPoint(cx + 4, cy - 2);
                    painter->drawPolygon(tri);
                };
                drawLightBtn(SC_SpinBoxUp, true);
                drawLightBtn(SC_SpinBoxDown, false);
                painter->restore();
                return;
            }

            painter->fillRect(r, m_skin->colors().inputBackground);
            painter->setPen(focused ? m_skin->colors().accent : QColor(110, 110, 110));
            painter->drawRect(r.adjusted(0, 0, -1, -1));

            const SkinBitmaps& bm = m_skin->bitmaps();
            auto drawSpinBtn = [&](SubControl sc, bool up) {
                const QRect br = subControlRect(CC_SpinBox, sb, sc, widget);
                if (br.isEmpty()) return;
                int frame = 0;
                if (!enabled) frame = 2;
                else if (sunken && (sb->activeSubControls & sc)) frame = 1;
                else if (hover && (sb->activeSubControls & sc)) frame = 3;

                if (!bm.buttons.isNull()) {
                    drawNineSlice(painter, br, bm.buttons, frame, 5, 2, 2, 2, 2);
                } else {
                    painter->fillRect(br, QColor(58, 58, 58));
                    painter->setPen(QColor(96, 96, 96));
                    painter->drawRect(br.adjusted(0, 0, -1, -1));
                }

                // Crisp green/orange/light triangle arrow
                const QColor arrowCol = !enabled
                                            ? QColor(120, 120, 120)
                                            : ((hover && (sb->activeSubControls & sc))
                                                   ? m_skin->colors().accent
                                                   : QColor(215, 215, 215));
                painter->setPen(Qt::NoPen);
                painter->setBrush(arrowCol);
                const int cx = br.center().x();
                const int cy = br.center().y();
                QPolygon tri;
                if (up) {
                    tri << QPoint(cx, cy - 2) << QPoint(cx - 3, cy + 2) << QPoint(cx + 4, cy + 2);
                } else {
                    tri << QPoint(cx, cy + 2) << QPoint(cx - 3, cy - 2) << QPoint(cx + 4, cy - 2);
                }
                painter->drawPolygon(tri);
            };

            drawSpinBtn(SC_SpinBoxUp, true);
            drawSpinBtn(SC_SpinBoxDown, false);
            painter->restore();
            return;
        }
    }

    if (control == CC_ScrollBar && m_skin && m_skin->bitmaps().loaded &&
        !m_skin->bitmaps().scrollArrow.isNull() && !m_skin->bitmaps().scrollVThumb.isNull()) {
        if (const auto* sb = qstyleoption_cast<const QStyleOptionSlider*>(option)) {
            const SkinBitmaps& bm = m_skin->bitmaps();
            const bool horiz = (sb->orientation == Qt::Horizontal);
            const bool enabled = (sb->state & State_Enabled);
            const bool hover = (sb->state & State_MouseOver);
            const bool sunken = (sb->state & State_Sunken);

            painter->save();

            // 1. Track groove (exact VCLSkin ScrollbarVBar / ScrollbarHBar)
            const QPixmap& trackStrip = horiz ? bm.scrollHBar : bm.scrollVBar;
            if (!trackStrip.isNull()) {
                const int tf = enabled ? 0 : 3;
                drawNineSlice(painter, sb->rect, trackStrip, tf, 4,
                              horiz ? 0 : 1, horiz ? 1 : 0, horiz ? 0 : 1, horiz ? 1 : 0);
            } else {
                painter->fillRect(sb->rect, QColor(83, 83, 83));
            }

            // Helper to compute VCLSkin 4-state index for arrow buttons:
            //   0=normal, 1=pressed, 2=disabled, 3=hover
            auto arrowStateOffset = [&](SubControl sc) -> int {
                if (!enabled) return 2;
                if (sunken && (sb->activeSubControls & sc)) return 1;
                if (hover && (sb->activeSubControls & sc)) return 3;
                return 0;
            };

            const int arrowFw = bm.scrollArrow.width() / 23;
            const int arrowFh = bm.scrollArrow.height();

            // 2. SubLine button (Left=0..3, Up=8..11)
            const QRect subRect = subControlRect(CC_ScrollBar, sb, SC_ScrollBarSubLine, widget);
            if (!subRect.isEmpty()) {
                const int base = horiz ? 0 : 8;
                const int idx = base + arrowStateOffset(SC_ScrollBarSubLine);
                painter->drawPixmap(subRect, bm.scrollArrow, QRect(idx * arrowFw, 0, arrowFw, arrowFh));
            }

            // 3. AddLine button (Right=4..7, Down=12..15)
            const QRect addRect = subControlRect(CC_ScrollBar, sb, SC_ScrollBarAddLine, widget);
            if (!addRect.isEmpty()) {
                const int base = horiz ? 4 : 12;
                const int idx = base + arrowStateOffset(SC_ScrollBarAddLine);
                painter->drawPixmap(addRect, bm.scrollArrow, QRect(idx * arrowFw, 0, arrowFw, arrowFh));
            }

            // 4. Slider Thumb (VCLSkin 4-state: 0=normal, 1=pressed, 2=hover, 3=disabled)
            //    + Centered 4-bar grip icon from scrollArrow frames 16..18 (H) / 19..21 (V)
            const QRect sliderRect = subControlRect(CC_ScrollBar, sb, SC_ScrollBarSlider, widget);
            if (!sliderRect.isEmpty() && sb->maximum > sb->minimum) {
                int thumbFrame = 0;
                int gripOffset = 0;
                if (!enabled) {
                    thumbFrame = 3;
                    gripOffset = 0;
                } else if (sunken && (sb->activeSubControls & SC_ScrollBarSlider)) {
                    thumbFrame = 1;
                    gripOffset = 1;
                } else if (hover && (sb->activeSubControls & SC_ScrollBarSlider)) {
                    thumbFrame = 2;
                    gripOffset = 2;
                }

                const QPixmap& thumbStrip = horiz ? bm.scrollHThumb : bm.scrollVThumb;
                const NineSliceMargins& m = horiz ? bm.scrollHThumbMargins : bm.scrollVThumbMargins;
                drawNineSlice(painter, sliderRect, thumbStrip, thumbFrame, 4, m.left, m.top, m.right, m.bottom);

                const int gripLen = horiz ? sliderRect.width() : sliderRect.height();
                if (enabled && gripLen >= 20) {
                    const int gripIdx = (horiz ? 16 : 19) + gripOffset;
                    const int gx = sliderRect.x() + (sliderRect.width() - arrowFw) / 2;
                    const int gy = sliderRect.y() + (sliderRect.height() - arrowFh) / 2;
                    painter->drawPixmap(gx, gy, bm.scrollArrow, gripIdx * arrowFw, 0, arrowFw, arrowFh);
                }
            }

            painter->restore();
            return;
        }
    }

    // VCLSkin Horizontal / Vertical TrackBar (QSlider):
    // Exact crisp 4px white groove with #808080 top edge + unpacked 11x21 Trackbar.ThumbHorz bitmap
    if (control == CC_Slider && m_skin && m_skin->bitmaps().loaded && !m_skin->bitmaps().trackThumbH.isNull()) {
        const SkinBitmaps& bm = m_skin->bitmaps();
        if (const auto* sl = qstyleoption_cast<const QStyleOptionSlider*>(option)) {
            painter->save();
            const bool horiz = (sl->orientation == Qt::Horizontal);
            const bool enabled = (sl->state & State_Enabled);
            const QRect groove = subControlRect(CC_Slider, sl, SC_SliderGroove, widget);
            const QRect handle = subControlRect(CC_Slider, sl, SC_SliderHandle, widget);

            if (horiz) {
                const bool ticksBelow = (sl->tickPosition == QSlider::TicksBelow || sl->tickPosition == QSlider::TicksBothSides);
                const bool ticksAbove = (sl->tickPosition == QSlider::TicksAbove || sl->tickPosition == QSlider::TicksBothSides);
                const int cy = (ticksBelow && !ticksAbove && sl->rect.height() >= 28)
                                   ? (sl->rect.top() + 11)
                                   : sl->rect.center().y();
                const int fw = bm.trackThumbH.width() / 5;
                const int fh = bm.trackThumbH.height();
                const int trackLeft = groove.left() + fw / 2;
                const int trackRight = groove.right() - fw / 2;
                const QRect tr(trackLeft, cy - 2, qMax(2, trackRight - trackLeft + 1), 4);
                painter->fillRect(tr, Qt::white);
                painter->setPen(QColor(128, 128, 128));
                painter->drawLine(tr.left(), tr.top(), tr.right(), tr.top());
                painter->drawLine(tr.left(), tr.top(), tr.left(), tr.bottom());

                // Draw authentic VCLSkin TrackBar tick marks (matches Delphi TTrackBar TickMarks/Frequency)
                if ((ticksBelow || ticksAbove) && sl->maximum > sl->minimum) {
                    const int span = sl->maximum - sl->minimum;
                    int step = sl->tickInterval > 0 ? sl->tickInterval : qMax(1, span / 16);
                    if (span / step > 48) {
                        step = qMax(1, span / 32);
                    }
                    painter->setPen(enabled ? QColor(185, 185, 185) : QColor(110, 110, 110));
                    auto drawTickAtVal = [&](int v) {
                        const double ratio = double(v - sl->minimum) / double(span);
                        const int tx = trackLeft + qRound(ratio * qMax(1, trackRight - trackLeft));
                        if (ticksBelow) {
                            painter->drawLine(tx, cy + fh / 2 + 1, tx, cy + fh / 2 + 4);
                        }
                        if (ticksAbove) {
                            painter->drawLine(tx, cy - fh / 2 - 4, tx, cy - fh / 2 - 1);
                        }
                    };
                    for (int v = sl->minimum; v <= sl->maximum; v += step) {
                        drawTickAtVal(v);
                    }
                    if ((span % step) != 0) {
                        drawTickAtVal(sl->maximum);
                    }
                }

                int frame = 0;
                if (!enabled) frame = 4;
                else if ((sl->state & State_Sunken) && (sl->activeSubControls & SC_SliderHandle)) frame = 2;
                else if ((sl->state & State_MouseOver) && (sl->activeSubControls & SC_SliderHandle)) frame = 1;

                const int tx = handle.center().x() - fw / 2;
                const int ty = cy - fh / 2;
                if (!enabled) painter->setOpacity(0.5);
                painter->drawPixmap(tx, ty, bm.trackThumbH, frame * fw, 0, fw, fh);
            } else {
                const int cx = sl->rect.center().x();
                const QRect tr(cx - 2, groove.top() + 4, 4, qMax(2, groove.height() - 8));
                painter->fillRect(tr, Qt::white);
                painter->setPen(QColor(128, 128, 128));
                painter->drawLine(tr.left(), tr.top(), tr.left(), tr.bottom());
                painter->drawLine(tr.left(), tr.top(), tr.right(), tr.top());
                painter->fillRect(handle.adjusted(2, 2, -2, -2), m_skin->colors().accent);
            }

            painter->restore();
            return;
        }
    }

    // Authentic GMS 1.4 Win32 ComCtl32 ToolbarWindow32 (Aero TP_BUTTON) 3-state QToolButton:
    //   Normal/Unchecked: transparent
    //   Hover:            #E5F3FF fill, #CCE8FF 1px border, 2.5px radius
    //   Checked/Pressed:  #CCE8FF fill, #99D1FF 1px border, 2.5px radius
    // Plus standalone dark-skin QToolButtons (picker / prev-next buttons without local stylesheets).
    if (control == CC_ToolButton) {
        if (const auto* tb = qstyleoption_cast<const QStyleOptionToolButton*>(option)) {
            const bool inTabBar = (widget && qobject_cast<QTabBar*>(widget->parentWidget()) != nullptr);
            if (inTabBar && m_skin && m_skin->bitmaps().loaded && !m_skin->bitmaps().buttons.isNull()) {
                const SkinBitmaps& bm = m_skin->bitmaps();
                const bool enabled = (tb->state & State_Enabled);
                const bool sunken = (tb->state & State_Sunken);
                const bool hover = (tb->state & State_MouseOver);
                const QRect r = tb->rect.adjusted(0, 1, 0, -1);
                int frame = 0;
                if (!enabled) frame = 2;
                else if (sunken) frame = 1;
                else if (hover) frame = 3;

                painter->save();
                drawNineSlice(painter, r, bm.buttons, frame, 5,
                              bm.buttonsMargins.left, bm.buttonsMargins.top,
                              bm.buttonsMargins.right, bm.buttonsMargins.bottom);
                painter->setPen(enabled ? QColor(235, 235, 235) : QColor(120, 120, 120));
                const QString ch = (tb->arrowType == Qt::LeftArrow)
                                       ? QStringLiteral("<")
                                       : ((tb->arrowType == Qt::RightArrow)
                                              ? QStringLiteral(">")
                                              : ((tb->arrowType == Qt::UpArrow) ? QStringLiteral("^")
                                                                                : QStringLiteral("v")));
                painter->drawText(r.adjusted(0, -1, 0, 0), Qt::AlignCenter, ch);
                painter->restore();
                return;
            }

            const bool inToolBar = (widget && qobject_cast<QToolBar*>(widget->parentWidget()) != nullptr);
            const bool enabled = (tb->state & State_Enabled);
            const bool checked = (tb->state & State_On);
            const bool sunken = (tb->state & State_Sunken);
            const bool hover = (tb->state & State_MouseOver);
            const QRect r = tb->rect;

            painter->save();
            if (inToolBar) {
                if (enabled && (checked || sunken)) {
                    painter->setRenderHint(QPainter::Antialiasing, true);
                    QPainterPath path;
                    path.addRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 2.5, 2.5);
                    painter->fillPath(path, QColor(204, 232, 255)); // #CCE8FF
                    painter->setPen(QPen(QColor(153, 209, 255), 1.0)); // #99D1FF
                    painter->drawPath(path);
                    painter->setRenderHint(QPainter::Antialiasing, false);
                } else if (enabled && hover) {
                    painter->setRenderHint(QPainter::Antialiasing, true);
                    QPainterPath path;
                    path.addRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 2.5, 2.5);
                    painter->fillPath(path, QColor(229, 243, 255)); // #E5F3FF
                    painter->setPen(QPen(QColor(204, 232, 255), 1.0)); // #CCE8FF
                    painter->drawPath(path);
                    painter->setRenderHint(QPainter::Antialiasing, false);
                }
            } else if (m_skin && m_skin->isDarkSkin()) {
                if (enabled && (checked || sunken)) {
                    painter->fillRect(r, QColor(42, 42, 42));
                    painter->setPen(m_skin->colors().accent);
                    painter->drawRect(r.adjusted(0, 0, -1, -1));
                } else if (enabled && hover) {
                    painter->fillRect(r, QColor(74, 74, 74));
                    painter->setPen(m_skin->colors().accent);
                    painter->drawRect(r.adjusted(0, 0, -1, -1));
                }
            }

            const bool hasMenu = (tb->features & QStyleOptionToolButton::HasMenu);
            const bool iconOnly = !tb->icon.isNull() &&
                                  (tb->toolButtonStyle == Qt::ToolButtonIconOnly || tb->text.isEmpty());
            if (iconOnly) {
                const QIcon::Mode mode = !enabled
                                             ? QIcon::Disabled
                                             : (hover ? QIcon::Active : QIcon::Normal);
                const QIcon::State st = checked ? QIcon::On : QIcon::Off;
                const QSize targetSize = tb->iconSize.isValid() ? tb->iconSize : QSize(16, 16);
                const QPixmap pm = tb->icon.pixmap(targetSize, mode, st);
                if (!pm.isNull()) {
                    const QSize logicalSz = pm.deviceIndependentSize().toSize();
                    const int shiftX = (sunken || checked) ? 1 : 0;
                    const int shiftY = sunken ? 1 : 0;
                    const int ix = hasMenu
                                       ? (r.x() + 3 + shiftX)
                                       : (r.x() + (r.width() - logicalSz.width()) / 2 + shiftX);
                    const int iy = r.y() + (r.height() - logicalSz.height()) / 2 + shiftY;
                    painter->drawPixmap(ix, iy, pm);
                }
                if (hasMenu) {
                    // Crisp 7x4 downward triangle matching GMS 1.4 TToolButton tbsDropDown
                    const int shiftX = (sunken || checked) ? 1 : 0;
                    const int shiftY = sunken ? 1 : 0;
                    const int ax = r.right() - 10 + shiftX;
                    const int ay = r.y() + (r.height() - 4) / 2 + shiftY;
                    painter->setPen(enabled ? QColor(37, 37, 37) : QColor(85, 85, 85));
                    painter->drawLine(ax, ay, ax + 6, ay);
                    painter->drawLine(ax + 1, ay + 1, ax + 5, ay + 1);
                    painter->drawLine(ax + 2, ay + 2, ax + 4, ay + 2);
                    painter->drawPoint(ax + 3, ay + 3);
                }
            } else {
                drawControl(CE_ToolButtonLabel, tb, painter, widget);
            }

            painter->restore();
            return;
        }
    }

    QProxyStyle::drawComplexControl(control, option, painter, widget);
}

int GmProxyStyle::pixelMetric(PixelMetric metric,
                              const QStyleOption* option,
                              const QWidget* widget) const {
    if (m_skin && m_skin->bitmaps().loaded) {
        if (metric == PM_IndicatorWidth || metric == PM_IndicatorHeight ||
            metric == PM_ExclusiveIndicatorWidth || metric == PM_ExclusiveIndicatorHeight) {
            return 13;
        }
        if (metric == PM_ScrollBarExtent) {
            return 17;
        }
        if (metric == PM_ScrollBarSliderMin) {
            return 22;
        }
        if (metric == PM_SliderLength) {
            return 11;
        }
        if (metric == PM_SliderThickness || metric == PM_SliderControlThickness) {
            return 21;
        }
        if (metric == PM_TabBarScrollButtonWidth) {
            return 16;
        }
    }
    if (metric == PM_SmallIconSize) {
        return 16;
    }
    if (m_skin && m_skin->isDarkSkin()) {
        if (metric == PM_MenuPanelWidth) {
            return 1;
        }
        if (metric == PM_MenuHMargin) {
            return 1;
        }
        if (metric == PM_MenuVMargin) {
            return 2;
        }
        if (metric == PM_MenuDesktopFrameWidth) {
            return 0;
        }
    }
    return QProxyStyle::pixelMetric(metric, option, widget);
}

QSize GmProxyStyle::sizeFromContents(ContentsType type,
                                     const QStyleOption* option,
                                     const QSize& contentsSize,
                                     const QWidget* widget) const {
    if (type == CT_TabBarTab && m_skin && m_skin->bitmaps().loaded && !m_skin->bitmaps().tab.isNull()) {
        if (const auto* tabOpt = qstyleoption_cast<const QStyleOptionTab*>(option)) {
            const bool isHoriz = (tabOpt->shape == QTabBar::RoundedNorth ||
                                  tabOpt->shape == QTabBar::TriangularNorth ||
                                  tabOpt->shape == QTabBar::RoundedSouth ||
                                  tabOpt->shape == QTabBar::TriangularSouth);
            const bool isWest = (tabOpt->shape == QTabBar::RoundedWest ||
                                 tabOpt->shape == QTabBar::TriangularWest);
            if ((isHoriz || isWest) && tabOpt->icon.isNull()) {
                QString clean = tabOpt->text;
                clean.remove(QLatin1Char('&'));
                const int textW = tabOpt->fontMetrics.horizontalAdvance(clean);
                if (isWest) {
                    return QSize(21, qMax(36, textW + 14));
                }
                return QSize(qMax(28, textW + 12), 20);
            }
        }
    }
    if (type == CT_ToolButton && widget && qobject_cast<QToolBar*>(widget->parentWidget()) != nullptr) {
        if (const auto* tb = qstyleoption_cast<const QStyleOptionToolButton*>(option)) {
            if (!tb->icon.isNull() &&
                (tb->toolButtonStyle == Qt::ToolButtonIconOnly || tb->text.isEmpty())) {
                const bool hasMenu = (tb->features & QStyleOptionToolButton::HasMenu);
                const QSize iconSz = tb->iconSize.isValid() ? tb->iconSize : QSize(16, 16);
                if (iconSz.width() <= 16 && iconSz.height() <= 16) {
                    return hasMenu ? QSize(34, 21) : QSize(23, 21);
                }
            }
        }
    }
    if (type == CT_MenuItem && m_skin && m_skin->isDarkSkin()) {
        if (const auto* mi = qstyleoption_cast<const QStyleOptionMenuItem*>(option)) {
            if (mi->menuItemType == QStyleOptionMenuItem::Separator) {
                if (!mi->text.isEmpty()) {
                    QFont sf = mi->font;
                    sf.setBold(true);
                    const QFontMetrics sfm(sf);
                    const int iconCol = qMax(26, mi->maxIconWidth + 10);
                    return QSize(iconCol + sfm.horizontalAdvance(mi->text) + 20, sfm.height() + 8);
                }
                return QSize(contentsSize.width(), 7);
            }
            if (mi->menuItemType == QStyleOptionMenuItem::Scroller) {
                return QProxyStyle::sizeFromContents(type, option, contentsSize, widget);
            }
            QFont f = mi->font;
            if (mi->menuItemType == QStyleOptionMenuItem::DefaultItem) {
                f.setBold(true);
            }
            const QFontMetrics fm(f);
            QString label = mi->text;
            QString shortcut;
            const int tabIdx = mi->text.indexOf(QLatin1Char('\t'));
            if (tabIdx >= 0) {
                label = mi->text.left(tabIdx);
                shortcut = mi->text.mid(tabIdx + 1);
            }
            const int labelW = fm.boundingRect(QRect(), Qt::TextSingleLine | Qt::TextShowMnemonic, label).width();
            const int iconCol = qMax(26, mi->maxIconWidth + 10);
            // QMenu::updateActionRects() adds tabWidth (max shortcut width across the menu)
            // on top of the returned item width, so only reserve the label-to-shortcut gap here.
            const int shortcutGap = shortcut.isEmpty() ? 0 : 12;
            constexpr int kRightCol = 20;
            const int h = qMax(22, fm.height() + 6);
            return QSize(iconCol + labelW + shortcutGap + kRightCol, h);
        }
    }
    return QProxyStyle::sizeFromContents(type, option, contentsSize, widget);
}

QRect GmProxyStyle::subElementRect(SubElement element,
                                   const QStyleOption* option,
                                   const QWidget* widget) const {
    if (m_skin && m_skin->bitmaps().loaded && !m_skin->bitmaps().progress.isNull()) {
        if (element == SE_ProgressBarGroove || element == SE_ProgressBarLabel) {
            return option->rect;
        }
        if (element == SE_ProgressBarContents) {
            return option->rect.adjusted(2, 2, -2, -2);
        }
    }
    return QProxyStyle::subElementRect(element, option, widget);
}

int GmProxyStyle::styleHint(StyleHint hint,
                            const QStyleOption* option,
                            const QWidget* widget,
                            QStyleHintReturn* returnData) const {
    if (hint == SH_ComboBox_Popup) {
        // Classic Win32 drop-down list directly below the combobox (never Fusion's overlay popup)
        return 0;
    }
    return QProxyStyle::styleHint(hint, option, widget, returnData);
}

} // namespace gmide

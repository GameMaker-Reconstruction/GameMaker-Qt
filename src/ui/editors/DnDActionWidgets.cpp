#include "ui/editors/DnDActionWidgets.h"
#include "core/KeyBindingsManager.h"
#include "skin/GmProxyStyle.h"
#include "skin/SkinManager.h"
#include "ui/dialogs/KeyBindingsRuntime.h"

#include <QApplication>
#include <QDataStream>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <functional>
#include <memory>

namespace gmide {

QVector<ActionData> ActionListWidget::s_clipboard;

namespace {

const QString kDndMimeType = QStringLiteral("application/x-gmide-dnd-action");
constexpr int kRoleIndent = Qt::UserRole + 10;
constexpr int kRoleLibId = Qt::UserRole + 11;
constexpr int kRoleActionId = Qt::UserRole + 12;

bool isAlphaNumVk(int vk) {
    return (vk >= 48 && vk <= 57) || (vk >= 65 && vk <= 90);
}

// Owner-draw delegate painting the exact GMS / GM8 Actions list:
//   - Left 28px line-number gutter (1, 2, 3...) + 1px #9999CC vertical divider
//   - Exact 1:1 native 24x24 .lib action icon indented by block depth
//   - Action description text (supporting @FI italic / @FB bold)
class ActionListDelegate : public QStyledItemDelegate {
public:
    explicit ActionListDelegate(ProjectDialect* dialectPtr, QObject* parent = nullptr)
        : QStyledItemDelegate(parent), m_dialectPtr(dialectPtr) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QSize sz = QStyledItemDelegate::sizeHint(option, index);
        sz.setHeight(26);
        return sz;
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);

        painter->save();
        const bool selected = (opt.state & QStyle::State_Selected);
        const bool darkSkin = SkinManager::instance().isDarkSkin();

        if (selected) {
            painter->fillRect(opt.rect, QColor(0, 120, 212));
        }

        // GMS 1.4 numbered left gutter (28px wide) + 1px lavender-blue (#9999CC) divider
        constexpr int kGutterWidth = 28;
        const QColor gutterColor = darkSkin ? QColor(153, 153, 204) : QColor(128, 128, 160);
        const QRect numRect(opt.rect.x(), opt.rect.y(), kGutterWidth - 5, opt.rect.height());
        painter->setFont(SkinManager::uiFont());
        painter->setPen(gutterColor);
        painter->drawText(numRect, Qt::AlignVCenter | Qt::AlignRight, QString::number(index.row() + 1));
        painter->drawLine(opt.rect.x() + kGutterWidth, opt.rect.top(),
                          opt.rect.x() + kGutterWidth, opt.rect.bottom());

        // Native 24x24 skin-colored action bitmap (zero scaling distortion)
        const int indent = index.data(kRoleIndent).toInt();
        const int libId = index.data(kRoleLibId).toInt();
        const int actId = index.data(kRoleActionId).toInt();
        const ProjectDialect d = m_dialectPtr ? *m_dialectPtr : ProjectDialect::GMS14;
        const QPixmap pm = actionDisplayPixmap(libId, actId, d);

        const int xBase = opt.rect.x() + kGutterWidth + 2 + indent * 16;
        const int iconY = opt.rect.y() + (opt.rect.height() - 24) / 2;
        if (!pm.isNull()) {
            painter->drawPixmap(xBase, iconY, 24, 24, pm);
        } else if (!opt.icon.isNull()) {
            opt.icon.paint(painter, QRect(xBase, iconY, 24, 24), Qt::AlignCenter);
        }

        const int textLeft = xBase + 24 + 6;
        const QRect textRect(textLeft, opt.rect.y(), qMax(0, opt.rect.right() - textLeft - 4), opt.rect.height());
        QFont textFont = SkinManager::uiFont(opt.font.bold());
        textFont.setItalic(opt.font.italic());
        painter->setFont(textFont);
        if (selected) {
            painter->setPen(Qt::white);
        } else {
            painter->setPen(SkinManager::instance().colors().textPrimary);
        }
        painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, opt.text);
        painter->restore();
    }

private:
    ProjectDialect* m_dialectPtr = nullptr;
};

// Pixel-exact 24x24 draggable action tile (zero Qt button padding shrinkage).
class DraggableActionTile : public QWidget {
public:
    DraggableActionTile(int libId,
                        int actionId,
                        ProjectDialect dialect,
                        const QString& tip,
                        QWidget* parent = nullptr)
        : QWidget(parent), m_libId(libId), m_actionId(actionId), m_dialect(dialect) {
        setFixedSize(24, 24);
        setToolTip(tip);
        refreshPixmap();
    }

    void refreshPixmap() {
        m_pixmap = actionDisplayPixmap(m_libId, m_actionId, m_dialect);
        update();
    }

    std::function<void(int, int)> onDoubleClick;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const int off = m_pressed ? 1 : 0;
        if (!m_pixmap.isNull()) {
            p.drawPixmap(off, off, 24, 24, m_pixmap);
        }
    }

    void leaveEvent(QEvent* event) override {
        if (m_pressed) {
            m_pressed = false;
            update();
        }
        QWidget::leaveEvent(event);
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) {
            m_pressPos = event->pos();
            m_pressed = true;
            update();
        }
        QWidget::mousePressEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (m_pressed) {
            m_pressed = false;
            update();
        }
        QWidget::mouseReleaseEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if ((event->buttons() & Qt::LeftButton) &&
            (event->pos() - m_pressPos).manhattanLength() >= QApplication::startDragDistance()) {
            m_pressed = false;
            update();
            auto* drag = new QDrag(this);
            auto* mime = new QMimeData();
            QByteArray payload;
            QDataStream ds(&payload, QIODevice::WriteOnly);
            ds << m_libId << m_actionId;
            mime->setData(kDndMimeType, payload);
            drag->setMimeData(mime);
            if (!m_pixmap.isNull()) {
                drag->setPixmap(m_pixmap);
                drag->setHotSpot(QPoint(12, 12));
            }
            drag->exec(Qt::CopyAction);
            return;
        }
        QWidget::mouseMoveEvent(event);
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && onDoubleClick) {
            onDoubleClick(m_libId, m_actionId);
            event->accept();
            return;
        }
        QWidget::mouseDoubleClickEvent(event);
    }

private:
    int m_libId = 1;
    int m_actionId = 0;
    ProjectDialect m_dialect = ProjectDialect::GMS14;
    QPixmap m_pixmap;
    bool m_pressed = false;
    QPoint m_pressPos;
};

// Left-aligned section header matching GMS 1.4 DnD palette ("- Move --------")
class PaletteSectionHeader : public QWidget {
public:
    explicit PaletteSectionHeader(const QString& text, QWidget* parent = nullptr)
        : QWidget(parent), m_text(text) {
        setFixedHeight(14);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const bool dark = SkinManager::instance().isDarkSkin();
        const QFont f = SkinManager::uiFont();
        p.setFont(f);
        const QFontMetrics fm(f);
        const int textW = fm.horizontalAdvance(m_text);
        const int cy = height() / 2;

        auto drawEtchedLine = [&](int x1, int x2) {
            if (x2 < x1) return;
            p.setPen(dark ? QColor(145, 145, 145) : QColor(130, 130, 130));
            p.drawLine(x1, cy, x2, cy);
            p.setPen(dark ? QColor(235, 235, 235) : QColor(255, 255, 255));
            p.drawLine(x1, cy + 1, x2, cy + 1);
        };

        // Short 6px dash on left, label, long line to right (exact GMS 1.4)
        drawEtchedLine(0, 5);
        p.setPen(dark ? QColor(230, 230, 230) : QColor(0, 0, 0));
        p.drawText(QRect(8, 0, textW + 2, height()), Qt::AlignVCenter | Qt::AlignLeft, m_text);
        drawEtchedLine(8 + textW + 3, width() - 1);
    }

private:
    QString m_text;
};

} // namespace

// ============================================================================
// MultiColEastTabBar: 1:1 Delphi TPageControl (TabPosition=tpRight, MultiLine)
// Renders 2 vertical columns of rotated East tabs matching GMS 1.4 exactly:
//   Inner column: move | main1 | main2 | control
//   Outer column: score | extra | draw
// Clicking a tab in the outer column brings its column to the inner edge.
// ============================================================================
class ActionPaletteWidget::MultiColEastTabBar : public QWidget {
public:
    explicit MultiColEastTabBar(QWidget* parent = nullptr) : QWidget(parent) {}

    void setTabs(const QStringList& captions) {
        m_captions = captions;
        m_current = m_captions.isEmpty() ? -1 : 0;
        syncWidthForHeight();
        update();
    }

    void setCurrentIndex(int index) {
        if (index >= 0 && index < m_captions.size() && index != m_current) {
            m_current = index;
            update();
            if (onCurrentChanged) onCurrentChanged(m_current);
        }
    }

    int currentIndex() const { return m_current; }
    std::function<void(int)> onCurrentChanged;
    std::function<void(int)> onWidthChanged;

protected:
    static constexpr int kColWidth = 21;

    int singleColNaturalHeight() const {
        const QFontMetrics fm(SkinManager::uiFont());
        int total = 0;
        for (const QString& cap : m_captions) {
            total += qMax(48, fm.horizontalAdvance(cap) + 24);
        }
        return total;
    }

    int columnCount() const {
        if (m_captions.size() < 5) return 1;
        // Dynamically collapse from 2 columns to 1 column when height fits all tabs (exact Win32 TCS_MULTILINE!)
        return (height() >= singleColNaturalHeight() + 6) ? 1 : 2;
    }

    void syncWidthForHeight() {
        const int targetW = columnCount() * kColWidth;
        if (width() != targetW || minimumWidth() != targetW || maximumWidth() != targetW) {
            setFixedWidth(targetW);
            if (onWidthChanged) onWidthChanged(targetW);
        }
    }

    void resizeEvent(QResizeEvent* event) override {
        QWidget::resizeEvent(event);
        syncWidthForHeight();
    }

    struct TabSlot {
        int index = 0;
        QRect rect;
    };

    QVector<TabSlot> computeLayout() const {
        QVector<TabSlot> out;
        const int n = m_captions.size();
        if (n == 0) return out;

        const int cols = columnCount();
        if (cols == 1) {
            const QFontMetrics fm(SkinManager::uiFont());
            int y = 0;
            for (int i = 0; i < n; ++i) {
                const int th = qMax(48, fm.horizontalAdvance(m_captions[i]) + 24);
                out.append({i, QRect(0, y, kColWidth, th)});
                y += th;
            }
            return out;
        }

        // Split into 2 groups: Group A = [0 .. split-1], Group B = [split .. n-1]
        // For 7 standard tabs -> Group A = [move, main1, main2, control], Group B = [score, extra, draw]
        const int split = (n + 1) / 2;
        const bool groupBActive = (m_current >= split);

        auto addCol = [&](int startIdx, int count, int colPos) {
            const int h = qMax(1, height());
            const int x = colPos * kColWidth;
            for (int k = 0; k < count; ++k) {
                const int y0 = (k * h) / count;
                const int y1 = ((k + 1) * h) / count;
                out.append({startIdx + k, QRect(x, y0, kColWidth, y1 - y0)});
            }
        };

        if (groupBActive) {
            // Outer column first, inner (active) column second so active tab paints cleanly on top
            addCol(0, split, 1);
            addCol(split, n - split, 0);
        } else {
            addCol(split, n - split, 1);
            addCol(0, split, 0);
        }
        return out;
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const auto& skin = SkinManager::instance();
        const auto& bm = skin.bitmaps();
        const bool dark = skin.isDarkSkin();

        p.fillRect(rect(), skin.colors().windowFace);

        const auto tabSlots = computeLayout();
        const QFont f = SkinManager::uiFont();
        p.setFont(f);

        for (const TabSlot& slot : tabSlots) {
            const bool selected = (slot.index == m_current);
            const QRect r = slot.rect;

            if (dark && !bm.tab.isNull()) {
                const int frame = selected ? 1 : 0;

                p.save();
                p.translate(r.center().x() + 0.5, r.center().y() + 0.5);
                p.rotate(90.0);
                const QRect rotRect(-r.height() / 2, -r.width() / 2, r.height(), r.width());
                GmProxyStyle::drawNineSlice(&p, rotRect, bm.tab, frame, 5,
                                            bm.tabMargins.left, bm.tabMargins.top,
                                            bm.tabMargins.right, bm.tabMargins.bottom);
                p.restore();
            } else {
                // Classic GM8 raised Win32 East tab
                p.fillRect(r, selected ? QColor(248, 248, 248) : QColor(225, 225, 225));
                p.setPen(QColor(130, 135, 144));
                p.drawRect(r.adjusted(0, 0, -1, -1));
                if (selected) {
                    p.setPen(QColor(248, 248, 248));
                    p.drawLine(r.left(), r.top() + 1, r.left(), r.bottom() - 1);
                }
            }

            // Rotated 90° clockwise caption centered inside tab
            p.save();
            p.translate(r.center().x() + 0.5, r.center().y() + 0.5);
            p.rotate(90.0);
            p.setPen(dark ? (selected ? Qt::white : QColor(218, 218, 218)) : Qt::black);
            const QRect textRect(-r.height() / 2 + 2, -r.width() / 2, r.height() - 4, r.width());
            p.drawText(textRect, Qt::AlignCenter, m_captions[slot.index]);
            p.restore();
        }
    }

    int hitTest(const QPoint& pos) const {
        const auto tabSlots = computeLayout();
        for (int i = tabSlots.size() - 1; i >= 0; --i) {
            if (tabSlots[i].rect.contains(pos)) {
                return tabSlots[i].index;
            }
        }
        return -1;
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) {
            const int idx = hitTest(event->pos());
            if (idx >= 0) {
                setCurrentIndex(idx);
            }
        }
        QWidget::mousePressEvent(event);
    }

private:
    QStringList m_captions;
    int m_current = 0;
};

// ============================================================================
// Event & Key Name Formatters (1:1 GM 8.1 / GMS 1.4)
// ============================================================================
QString keyCodeDisplayName(int vk) {
    switch (vk) {
    case 0:   return QStringLiteral("<No key>");
    case 1:   return QStringLiteral("<Any key>");
    case 8:   return QStringLiteral("<Backspace>");
    case 13:  return QStringLiteral("<Enter>");
    case 16:  return QStringLiteral("<Shift>");
    case 17:  return QStringLiteral("<Ctrl>");
    case 18:  return QStringLiteral("<Alt>");
    case 27:  return QStringLiteral("<Escape>");
    case 32:  return QStringLiteral("<Space>");
    case 33:  return QStringLiteral("<Page up>");
    case 34:  return QStringLiteral("<Page down>");
    case 35:  return QStringLiteral("<End>");
    case 36:  return QStringLiteral("<Home>");
    case 37:  return QStringLiteral("<Left>");
    case 38:  return QStringLiteral("<Up>");
    case 39:  return QStringLiteral("<Right>");
    case 40:  return QStringLiteral("<Down>");
    case 45:  return QStringLiteral("<Insert>");
    case 46:  return QStringLiteral("<Delete>");
    case 106: return QStringLiteral("Keypad *");
    case 107: return QStringLiteral("Keypad +");
    case 109: return QStringLiteral("Keypad -");
    case 110: return QStringLiteral("Keypad .");
    case 111: return QStringLiteral("Keypad /");
    default: break;
    }
    if (vk >= 48 && vk <= 57) return QString(QLatin1Char(static_cast<char>(vk)));
    if (vk >= 65 && vk <= 90) return QString(QLatin1Char(static_cast<char>(vk)));
    if (vk >= 96 && vk <= 105) return QStringLiteral("Keypad %1").arg(vk - 96);
    if (vk >= 112 && vk <= 123) return QStringLiteral("F%1").arg(vk - 111);
    return QStringLiteral("Key %1").arg(vk);
}

QString eventDisplayName(const ObjectEvent& ev) {
    switch (ev.eventType) {
    case 0: return QStringLiteral("Create");
    case 1: return QStringLiteral("Destroy");
    case 2: return QStringLiteral("Alarm %1").arg(ev.eventNumb);
    case 3:
        if (ev.eventNumb == 1) return QStringLiteral("Begin Step");
        if (ev.eventNumb == 2) return QStringLiteral("End Step");
        return QStringLiteral("Step");
    case 4: return ev.eventObjName.isEmpty() ? QStringLiteral("Collision") : ev.eventObjName;
    case 5: {
        const QString k = keyCodeDisplayName(ev.eventNumb);
        return isAlphaNumVk(ev.eventNumb) ? QStringLiteral("%1-key").arg(k) : k;
    }
    case 6: {
        switch (ev.eventNumb) {
        case 0:  return QStringLiteral("Left Button");
        case 1:  return QStringLiteral("Right Button");
        case 2:  return QStringLiteral("Middle Button");
        case 3:  return QStringLiteral("No Button");
        case 4:  return QStringLiteral("Left Pressed");
        case 5:  return QStringLiteral("Right Pressed");
        case 6:  return QStringLiteral("Middle Pressed");
        case 7:  return QStringLiteral("Left Released");
        case 8:  return QStringLiteral("Right Released");
        case 9:  return QStringLiteral("Middle Released");
        case 10: return QStringLiteral("Mouse Enter");
        case 11: return QStringLiteral("Mouse Leave");
        case 50: return QStringLiteral("Global Left Button");
        case 51: return QStringLiteral("Global Right Button");
        case 52: return QStringLiteral("Global Middle Button");
        case 53: return QStringLiteral("Global Left Pressed");
        case 54: return QStringLiteral("Global Right Pressed");
        case 55: return QStringLiteral("Global Middle Pressed");
        case 56: return QStringLiteral("Global Left Released");
        case 57: return QStringLiteral("Global Right Released");
        case 58: return QStringLiteral("Global Middle Released");
        case 60: return QStringLiteral("Mouse Wheel Up");
        case 61: return QStringLiteral("Mouse Wheel Down");
        default: return QStringLiteral("Mouse %1").arg(ev.eventNumb);
        }
    }
    case 7: {
        if (ev.eventNumb >= 10 && ev.eventNumb <= 25) return QStringLiteral("User Defined %1").arg(ev.eventNumb - 10);
        if (ev.eventNumb >= 40 && ev.eventNumb <= 47) return QStringLiteral("Outside View %1").arg(ev.eventNumb - 40);
        if (ev.eventNumb >= 50 && ev.eventNumb <= 57) return QStringLiteral("Boundary View %1").arg(ev.eventNumb - 50);
        switch (ev.eventNumb) {
        case 0:  return QStringLiteral("Outside Room");
        case 1:  return QStringLiteral("Intersect Boundary");
        case 2:  return QStringLiteral("Game Start");
        case 3:  return QStringLiteral("Game End");
        case 4:  return QStringLiteral("Room Start");
        case 5:  return QStringLiteral("Room End");
        case 6:  return QStringLiteral("No More Lives");
        case 7:  return QStringLiteral("Animation End");
        case 8:  return QStringLiteral("End of Path");
        case 9:  return QStringLiteral("No More Health");
        case 58: return QStringLiteral("Animation Update");
        case 59: return QStringLiteral("Animation Event");
        case 60: return QStringLiteral("Async - Image Loaded");
        case 62: return QStringLiteral("Async - HTTP");
        case 63: return QStringLiteral("Async - Dialog");
        case 66: return QStringLiteral("Async - IAP");
        case 67: return QStringLiteral("Async - Cloud");
        case 68: return QStringLiteral("Async - Networking");
        case 69: return QStringLiteral("Async - Steam");
        case 70: return QStringLiteral("Async - Social");
        case 71: return QStringLiteral("Async - Push Notification");
        case 72: return QStringLiteral("Async - Save / Load");
        case 73: return QStringLiteral("Async - Audio Recording");
        case 74: return QStringLiteral("Async - Audio Playback");
        case 75: return QStringLiteral("Async - System");
        default: return QStringLiteral("Other %1").arg(ev.eventNumb);
        }
    }
    case 8: {
        switch (ev.eventNumb) {
        case 0:  return QStringLiteral("Draw");
        case 64: return QStringLiteral("Draw GUI");
        case 65: return QStringLiteral("Resize");
        case 72: return QStringLiteral("Draw Begin");
        case 73: return QStringLiteral("Draw End");
        case 74: return QStringLiteral("Draw GUI Begin");
        case 75: return QStringLiteral("Draw GUI End");
        case 76: return QStringLiteral("PreDraw");
        case 77: return QStringLiteral("PostDraw");
        default: return QStringLiteral("Draw %1").arg(ev.eventNumb);
        }
    }
    case 9: {
        const QString k = keyCodeDisplayName(ev.eventNumb);
        return isAlphaNumVk(ev.eventNumb)
                   ? QStringLiteral("press %1-key").arg(k)
                   : QStringLiteral("press %1").arg(k);
    }
    case 10: {
        const QString k = keyCodeDisplayName(ev.eventNumb);
        return isAlphaNumVk(ev.eventNumb)
                   ? QStringLiteral("release %1-key").arg(k)
                   : QStringLiteral("release %1").arg(k);
    }
    case 11: return ev.triggerName.isEmpty() ? QStringLiteral("Trigger") : ev.triggerName;
    default: return QStringLiteral("Event %1:%2").arg(ev.eventType).arg(ev.eventNumb);
    }
}

QIcon eventDisplayIcon(const ObjectEvent& ev) {
    int idx = qBound(0, ev.eventType, 11);
    if (ev.eventType == 7 && ev.eventNumb >= 60) {
        idx = 12; // GMS Async green globe icon
    }
    return SkinManager::instance().eventIcon(idx);
}

// ============================================================================
// Action Description & Skin-Aware Icon Helpers
// ============================================================================
QString formatActionDescription(const ActionData& action, ProjectDialect dialect) {
    // Execute Code (603): shows first /// header comment line if present,
    // otherwise standard "Execute a piece of code" (exact GMS 1.4 behavior:
    // only triple-slash /// at the start of line 1 overrides the action caption).
    if (action.libId == 1 && action.id == 603) {
        if (!action.arguments.isEmpty()) {
            QString firstLine = action.arguments.first().value.section(QLatin1Char('\n'), 0, 0);
            if (firstLine.endsWith(QLatin1Char('\r'))) {
                firstLine.chop(1);
            }
            if (firstLine.startsWith(QStringLiteral("///"))) {
                const QString c = firstLine.mid(3).trimmed();
                if (!c.isEmpty()) {
                    return c;
                }
            }
        }
        const QString label = QStringLiteral("Execute a piece of code");
        if (action.useApplyTo && !action.whoName.isEmpty() && action.whoName != QStringLiteral("self")) {
            return QStringLiteral("for %1: %2").arg(action.whoName, label);
        }
        return label;
    }

    const ActionDef* def = ActionLibraryRegistry::instance().findAction(dialect, action.libId, action.id);
    if (!def) {
        return QStringLiteral("Action (%1:%2)").arg(action.libId).arg(action.id);
    }

    QString text = def->listText;
    if (text.isEmpty()) {
        text = def->description.isEmpty() ? def->name : def->description;
    }

    // Substitute @0..@7 placeholders
    for (int i = 0; i < action.arguments.size(); ++i) {
        QString val = action.arguments[i].value;
        if (i < def->args.size()) {
            const auto& ad = def->args[i];
            if (ad.type == 4 && !ad.menuOptions.isEmpty()) {
                const QStringList items = ad.menuOptions.split(QLatin1Char('|'));
                bool ok = false;
                const int idx = val.toInt(&ok);
                if (ok && idx >= 0 && idx < items.size()) {
                    val = items[idx];
                }
            } else if (ad.type == 3) {
                val = (val == QStringLiteral("1") || val == QStringLiteral("-1") || val.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0)
                          ? QStringLiteral("true")
                          : QStringLiteral("false");
            }
        }
        if (val.isEmpty()) {
            val = QStringLiteral("<none>");
        }
        text.replace(QStringLiteral("@%1").arg(i), val);
    }

    // Substitute @w (applies to), @r (relative), @n (not)
    if (text.contains(QStringLiteral("@w"))) {
        const QString wStr = (action.whoName.isEmpty() || action.whoName == QStringLiteral("self"))
                                 ? QString()
                                 : QStringLiteral("for %1: ").arg(action.whoName);
        text.replace(QStringLiteral("@w"), wStr);
    } else if (action.useApplyTo && !action.whoName.isEmpty() && action.whoName != QStringLiteral("self")) {
        text.prepend(QStringLiteral("for %1: ").arg(action.whoName));
    }

    if (text.contains(QStringLiteral("@r"))) {
        text.replace(QStringLiteral("@r"), action.relative ? QStringLiteral("relative ") : QString());
    } else if (action.relative) {
        text.append(QStringLiteral(" (relative)"));
    }

    if (text.contains(QStringLiteral("@n"), Qt::CaseInsensitive)) {
        text.replace(QStringLiteral("@n"), action.isNot ? QStringLiteral("not ") : QString(), Qt::CaseInsensitive);
    } else if (action.isNot) {
        text.prepend(QStringLiteral("NOT "));
    }

    // Strip GameMaker .lib font style directives (@FI italic, @FB bold, @FU underline, @FN normal)
    text.remove(QStringLiteral("@FI"));
    text.remove(QStringLiteral("@FB"));
    text.remove(QStringLiteral("@FU"));
    text.remove(QStringLiteral("@FN"));
    text.replace(QStringLiteral("##"), QStringLiteral(" "));

    return text.simplified();
}

QPixmap actionDisplayPixmap(int libId, int actionId, ProjectDialect dialect) {
    auto& skin = SkinManager::instance();
    const ProjectDialect visualDialect = skin.isDarkSkin() ? ProjectDialect::GMS14 : ProjectDialect::GM81;

    // Prefer skin-matched .lib artwork (dark icons in GMGreen/GMHTML5, classic colorful in GM8)
    const ActionDef* visualDef = ActionLibraryRegistry::instance().findAction(visualDialect, libId, actionId);
    if (visualDef && !visualDef->iconImage.isNull()) {
        return skin.skinizeActionIcon(visualDef->iconImage);
    }
    const ActionDef* def = ActionLibraryRegistry::instance().findAction(dialect, libId, actionId);
    if (def && !def->iconImage.isNull()) {
        return skin.skinizeActionIcon(def->iconImage);
    }
    return skin.toolbarIcon(16).pixmap(24, 24);
}

QIcon actionDisplayIcon(const ActionData& action, ProjectDialect dialect) {
    const QPixmap pm = actionDisplayPixmap(action.libId, action.id, dialect);
    return pm.isNull() ? SkinManager::instance().toolbarIcon(16) : QIcon(pm);
}

ActionData createDefaultAction(ProjectDialect dialect, int libId, int actionId) {
    ActionData a;
    a.libId = libId;
    a.id = actionId;
    a.whoName = QStringLiteral("self");

    const ActionDef* def = ActionLibraryRegistry::instance().findAction(dialect, libId, actionId);
    if (def) {
        a.kind = def->kind;
        a.useRelative = def->showRelative;
        a.isQuestion = def->isQuestion;
        a.useApplyTo = def->showApplyTo;
        a.execType = def->execType;
        a.functionName = def->execFunction;
        a.codeString = def->execCode;
        const int cnt = qMin(def->argCount, def->args.size());
        a.arguments.reserve(cnt);
        for (int i = 0; i < cnt; ++i) {
            ActionArgument arg;
            arg.kind = def->args[i].type;
            arg.value = def->args[i].defaultValue;
            if (arg.kind == 5 || arg.kind == 6 || arg.kind == 7 || arg.kind == 8 ||
                arg.kind == 9 || arg.kind == 10 || arg.kind == 11 || arg.kind == 12 || arg.kind == 14) {
                bool isNum = false;
                const int n = arg.value.toInt(&isNum);
                if (isNum && n <= 0) {
                    arg.value.clear();
                }
            }
            a.arguments.append(std::move(arg));
        }
    }
    return a;
}

static QPixmap makeSquareThumbnail16(const QImage& src) {
    if (src.isNull() || src.width() <= 0 || src.height() <= 0) {
        return {};
    }
    QImage canvas(16, 16, QImage::Format_ARGB32);
    canvas.fill(Qt::transparent);
    const QImage scaled = src.scaled(16, 16, Qt::KeepAspectRatio, Qt::FastTransformation);
    QPainter p(&canvas);
    p.drawImage((16 - scaled.width()) / 2, (16 - scaled.height()) / 2, scaled);
    p.end();
    return QPixmap::fromImage(canvas);
}

static QIcon makeTransparentIcon16() {
    static const QIcon kBlank = []() {
        QPixmap pm(16, 16);
        pm.fill(Qt::transparent);
        return QIcon(pm);
    }();
    return kBlank;
}

QPixmap objectSpriteThumbnail16(const Project* project, const QString& objectName) {
    if (!project || objectName.isEmpty()) {
        return {};
    }
    const auto* obj = project->objects.findByName(objectName);
    if (!obj || obj->spriteName.isEmpty()) {
        return {};
    }
    const auto* spr = project->sprites.findByName(obj->spriteName);
    if (!spr || spr->frames.isEmpty()) {
        return {};
    }
    return makeSquareThumbnail16(spr->frames.first());
}

QIcon resourcePickerIcon(const Project* project, ResourceCategory category, const QString& name) {
    auto& skin = SkinManager::instance();
    if (project) {
        if (category == ResourceCategory::Sprites) {
            if (const auto* spr = project->sprites.findByName(name); spr && !spr->frames.isEmpty()) {
                const QPixmap pm = makeSquareThumbnail16(spr->frames.first());
                if (!pm.isNull()) return QIcon(pm);
            }
            return makeTransparentIcon16();
        }
        if (category == ResourceCategory::Backgrounds) {
            if (const auto* bg = project->backgrounds.findByName(name); bg && !bg->image.isNull()) {
                const QPixmap pm = makeSquareThumbnail16(bg->image);
                if (!pm.isNull()) return QIcon(pm);
            }
            return makeTransparentIcon16();
        }
        if (category == ResourceCategory::Objects) {
            const QPixmap pm = objectSpriteThumbnail16(project, name);
            return pm.isNull() ? makeTransparentIcon16() : QIcon(pm);
        }
        if (category == ResourceCategory::Sounds) {
            if (const auto* snd = project->sounds.findByName(name)) {
                if (snd->kind == 1) return skin.resourceTreeIcon(15);
                if (snd->kind == 2) return skin.resourceTreeIcon(10);
                if (snd->kind == 3) return skin.resourceTreeIcon(17);
            }
            return skin.resourceTreeIcon(14);
        }
    }
    switch (category) {
    case ResourceCategory::Paths:       return skin.resourceTreeIcon(18);
    case ResourceCategory::Scripts:     return skin.resourceTreeIcon(11);
    case ResourceCategory::Shaders:     return skin.resourceTreeIcon(11);
    case ResourceCategory::Fonts:       return skin.resourceTreeIcon(9);
    case ResourceCategory::Timelines:   return skin.resourceTreeIcon(19);
    case ResourceCategory::Rooms:       return skin.resourceTreeIcon(8);
    case ResourceCategory::Triggers:    return skin.iconById(135);
    default:                            return {};
    }
}

void populateResourcePickerMenu(QMenu* menu,
                                const Project* project,
                                ResourceCategory category,
                                bool includeNone,
                                const QString& noneLabel,
                                const std::function<void(const QString&)>& onSelected) {
    if (!menu) return;
    if (includeNone) {
        QAction* noneAct = menu->addAction(noneLabel.isEmpty() ? QStringLiteral("<none>") : noneLabel);
        QObject::connect(noneAct, &QAction::triggered, menu, [onSelected]() { onSelected(QString()); });
        menu->addSeparator();
    }
    if (!project) return;

    const auto* root = project->findCategoryTree(category);
    if (!root || root->children.isEmpty()) {
        QAction* emptyAct = menu->addAction(QStringLiteral("(None)"));
        emptyAct->setEnabled(false);
        return;
    }

    auto populateLevel = std::make_shared<std::function<void(QMenu*, const QVector<ResourceTreeNode>&)>>();
    *populateLevel = [populateLevel, project, category, onSelected](QMenu* dst, const QVector<ResourceTreeNode>& nodes) {
        auto& skin = SkinManager::instance();
        for (const auto& n : nodes) {
            if (n.isGroup) {
                QMenu* sub = dst->addMenu(skin.resourceTreeIcon(1), n.name);
                if (!n.children.isEmpty()) {
                    // Placeholder ensures QMenu never treats the lazy submenu as empty before aboutToShow
                    sub->addAction(QString());
                    const QVector<ResourceTreeNode> childNodes = n.children;
                    auto populated = std::make_shared<bool>(false);
                    QObject::connect(sub, &QMenu::aboutToShow, sub, [sub, childNodes, populated, populateLevel]() {
                        if (*populated) return;
                        *populated = true;
                        sub->clear();
                        (*populateLevel)(sub, childNodes);
                    });
                }
            } else {
                const QString resName = n.name;
                QAction* act = dst->addAction(resourcePickerIcon(project, category, resName), resName);
                QObject::connect(act, &QAction::triggered, dst, [onSelected, resName]() {
                    onSelected(resName);
                });
            }
        }
    };
    (*populateLevel)(menu, root->children);
}

// ============================================================================
// ActionListWidget
// ============================================================================
ActionListWidget::ActionListWidget(QWidget* parent) : QListWidget(parent) {
    setItemDelegate(new ActionListDelegate(&m_dialect, this));
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setDragEnabled(true);
    setAcceptDrops(true);
    setDropIndicatorShown(true);
    setDragDropMode(QAbstractItemView::DragDrop);
    setDefaultDropAction(Qt::MoveAction);
    setContextMenuPolicy(Qt::CustomContextMenu);
    setUniformItemSizes(true);

    connect(this, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        const int r = row(item);
        if (r >= 0) emit editActionRequested(r);
    });
    connect(this, &QWidget::customContextMenuRequested, this, &ActionListWidget::onContextMenu);
    connect(&SkinManager::instance(), &SkinManager::skinChanged, this, [this]() {
        viewport()->update();
    });
}

void ActionListWidget::setDialect(ProjectDialect dialect) {
    m_dialect = dialect;
    refreshDisplay();
}

void ActionListWidget::setActions(const QVector<ActionData>& actions) {
    m_actions = actions;
    refreshDisplay();
}

void ActionListWidget::refreshDisplay() {
    const int prevRow = currentRow();
    clear();

    int blockIndent = 0;
    bool nextIndented = false;

    for (int i = 0; i < m_actions.size(); ++i) {
        const ActionData& a = m_actions[i];
        int drawIndent = blockIndent;
        if (a.kind == 2) { // End block
            blockIndent = qMax(0, blockIndent - 1);
            drawIndent = blockIndent;
            nextIndented = false;
        } else if (nextIndented) {
            drawIndent = blockIndent + 1;
            if (a.kind != 1 && !a.isQuestion && a.kind != 5) {
                nextIndented = false;
            }
        }

        auto* item = new QListWidgetItem(formatActionDescription(a, m_dialect), this);
        item->setData(kRoleIndent, drawIndent);
        item->setData(kRoleLibId, a.libId);
        item->setData(kRoleActionId, a.id);
        if (const ActionDef* def = ActionLibraryRegistry::instance().findAction(m_dialect, a.libId, a.id)) {
            if (def->listText.contains(QStringLiteral("@FI"))) {
                QFont f = SkinManager::uiFont();
                f.setItalic(true);
                item->setFont(f);
            } else if (def->listText.contains(QStringLiteral("@FB"))) {
                item->setFont(SkinManager::uiFont(true));
            }
        }

        if (a.kind == 1) { // Begin block
            ++blockIndent;
            nextIndented = false;
        } else if (a.isQuestion || a.kind == 3 || a.kind == 5) { // Question, Else, Repeat
            nextIndented = true;
        }
    }

    if (prevRow >= 0 && prevRow < count()) {
        setCurrentRow(prevRow);
    } else if (count() > 0) {
        setCurrentRow(0);
    }
}

void ActionListWidget::insertActionAt(int index, const ActionData& action) {
    const int pos = qBound(0, index, m_actions.size());
    m_actions.insert(pos, action);
    refreshDisplay();
    setCurrentRow(pos);
    emit actionsChanged();
}

void ActionListWidget::updateActionAt(int index, const ActionData& action) {
    if (index < 0 || index >= m_actions.size()) return;
    m_actions[index] = action;
    refreshDisplay();
    setCurrentRow(index);
    emit actionsChanged();
}

void ActionListWidget::removeActionAt(int index) {
    if (index < 0 || index >= m_actions.size()) return;
    m_actions.removeAt(index);
    refreshDisplay();
    emit actionsChanged();
}

void ActionListWidget::clearAllActions() {
    if (m_actions.isEmpty()) return;
    m_actions.clear();
    refreshDisplay();
    emit actionsChanged();
}

void ActionListWidget::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasFormat(kDndMimeType)) {
        event->acceptProposedAction();
        return;
    }
    if (event->source() == this) {
        event->acceptProposedAction();
        return;
    }
    QListWidget::dragEnterEvent(event);
}

void ActionListWidget::dragMoveEvent(QDragMoveEvent* event) {
    if (event->mimeData()->hasFormat(kDndMimeType) || event->source() == this) {
        event->acceptProposedAction();
        return;
    }
    QListWidget::dragMoveEvent(event);
}

void ActionListWidget::dropEvent(QDropEvent* event) {
    const QModelIndex targetIdx = indexAt(event->position().toPoint());
    int insertRow = targetIdx.isValid() ? targetIdx.row() : m_actions.size();

    if (event->mimeData()->hasFormat(kDndMimeType)) {
        QByteArray bytes = event->mimeData()->data(kDndMimeType);
        QDataStream ds(&bytes, QIODevice::ReadOnly);
        int libId = 1, actId = 0;
        ds >> libId >> actId;
        event->acceptProposedAction();
        emit paletteActionDropped(libId, actId, insertRow);
        return;
    }

    if (event->source() == this) {
        const int srcRow = currentRow();
        if (srcRow >= 0 && srcRow < m_actions.size() && srcRow != insertRow) {
            ActionData moved = m_actions.takeAt(srcRow);
            if (insertRow > srcRow) --insertRow;
            insertRow = qBound(0, insertRow, m_actions.size());
            m_actions.insert(insertRow, std::move(moved));
            refreshDisplay();
            setCurrentRow(insertRow);
            emit actionsChanged();
        }
        event->acceptProposedAction();
        return;
    }

    QListWidget::dropEvent(event);
}

void ActionListWidget::keyPressEvent(QKeyEvent* event) {
    const Qt::KeyboardModifiers cleanMods = event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier);
    const QKeySequence pressed(QKeyCombination(cleanMods, static_cast<Qt::Key>(event->key())));
    const auto& kb = KeyBindingsManager::instance();
    const QString formId = QStringLiteral("ObjectForm");

    auto matchKey = [&](const char* name, const QKeySequence& fallback) {
        const QKeySequence seq = kb.keySequence(formId, QLatin1String(name), fallback);
        return !seq.isEmpty() && seq == pressed;
    };

    if (matchKey("Delete1", QKeySequence(Qt::Key_Delete))) {
        QList<int> rows;
        for (const auto* it : selectedItems()) rows.append(row(it));
        std::sort(rows.begin(), rows.end(), std::greater<int>());
        for (int r : rows) {
            if (r >= 0 && r < m_actions.size()) m_actions.removeAt(r);
        }
        if (!rows.isEmpty()) {
            refreshDisplay();
            emit actionsChanged();
        }
        return;
    }
    if (matchKey("Cut1", QKeySequence::Cut)) {
        if (!selectedItems().isEmpty()) {
            s_clipboard.clear();
            QList<int> rows;
            for (const auto* it : selectedItems()) rows.append(row(it));
            std::sort(rows.begin(), rows.end());
            for (int r : rows) s_clipboard.append(m_actions[r]);
            std::sort(rows.begin(), rows.end(), std::greater<int>());
            for (int r : rows) m_actions.removeAt(r);
            refreshDisplay();
            emit actionsChanged();
        }
        return;
    }
    if (matchKey("Copy1", QKeySequence::Copy)) {
        if (!selectedItems().isEmpty()) {
            s_clipboard.clear();
            QList<int> rows;
            for (const auto* it : selectedItems()) rows.append(row(it));
            std::sort(rows.begin(), rows.end());
            for (int r : rows) s_clipboard.append(m_actions[r]);
        }
        return;
    }
    if (matchKey("Paste1", QKeySequence::Paste)) {
        if (!s_clipboard.isEmpty()) {
            const int cur = currentRow();
            int ins = (cur >= 0) ? cur + 1 : m_actions.size();
            for (const auto& a : s_clipboard) {
                m_actions.insert(ins++, a);
            }
            refreshDisplay();
            emit actionsChanged();
        }
        return;
    }
    if (matchKey("SelectAll1", QKeySequence::SelectAll)) {
        selectAll();
        return;
    }
    QListWidget::keyPressEvent(event);
}

void ActionListWidget::onContextMenu(const QPoint& pos) {
    QMenu menu(this);
    const int cur = currentRow();
    const bool hasSel = !selectedItems().isEmpty();

    QAction* editAct = menu.addAction(tr("Edit Values..."));
    editAct->setEnabled(cur >= 0);
    connect(editAct, &QAction::triggered, this, [this, cur]() { emit editActionRequested(cur); });

    menu.addSeparator();
    QAction* cutAct = menu.addAction(tr("Cut"));
    cutAct->setEnabled(hasSel);
    connect(cutAct, &QAction::triggered, this, [this]() {
        s_clipboard.clear();
        QList<int> rows;
        for (const auto* it : selectedItems()) rows.append(row(it));
        std::sort(rows.begin(), rows.end());
        for (int r : rows) s_clipboard.append(m_actions[r]);
        std::sort(rows.begin(), rows.end(), std::greater<int>());
        for (int r : rows) m_actions.removeAt(r);
        refreshDisplay();
        emit actionsChanged();
    });

    QAction* copyAct = menu.addAction(tr("Copy"));
    copyAct->setEnabled(hasSel);
    connect(copyAct, &QAction::triggered, this, [this]() {
        s_clipboard.clear();
        QList<int> rows;
        for (const auto* it : selectedItems()) rows.append(row(it));
        std::sort(rows.begin(), rows.end());
        for (int r : rows) s_clipboard.append(m_actions[r]);
    });

    QAction* pasteAct = menu.addAction(tr("Paste"));
    pasteAct->setEnabled(!s_clipboard.isEmpty());
    connect(pasteAct, &QAction::triggered, this, [this, cur]() {
        int ins = (cur >= 0) ? cur + 1 : m_actions.size();
        for (const auto& a : s_clipboard) {
            m_actions.insert(ins++, a);
        }
        refreshDisplay();
        emit actionsChanged();
    });

    menu.addSeparator();
    QAction* delAct = menu.addAction(tr("Delete"));
    delAct->setEnabled(hasSel);
    connect(delAct, &QAction::triggered, this, [this]() {
        QList<int> rows;
        for (const auto* it : selectedItems()) rows.append(row(it));
        std::sort(rows.begin(), rows.end(), std::greater<int>());
        for (int r : rows) m_actions.removeAt(r);
        refreshDisplay();
        emit actionsChanged();
    });

    menu.addSeparator();
    QAction* selAllAct = menu.addAction(tr("Select All"), this, &QListWidget::selectAll);
    QAction* clearAct = menu.addAction(tr("Clear"), this, &ActionListWidget::clearAllActions);

    auto& kb = KeyBindingsRuntime::instance();
    const QString formId = QStringLiteral("ObjectForm");
    kb.applyPopupAction(formId, QStringLiteral("EditProperties1"), editAct, QStringLiteral("E"));
    kb.applyPopupAction(formId, QStringLiteral("Cut1"), cutAct, QStringLiteral("u"), QKeySequence::Cut);
    kb.applyPopupAction(formId, QStringLiteral("Copy1"), copyAct, QStringLiteral("C"), QKeySequence::Copy);
    kb.applyPopupAction(formId, QStringLiteral("Paste1"), pasteAct, QStringLiteral("P"), QKeySequence::Paste);
    kb.applyPopupAction(formId, QStringLiteral("Delete1"), delAct, QStringLiteral("D"), QKeySequence::Delete);
    kb.applyPopupAction(formId, QStringLiteral("SelectAll1"), selAllAct, QStringLiteral("A"), QKeySequence::SelectAll);
    kb.applyPopupAction(formId, QStringLiteral("Clear1"), clearAct, QStringLiteral("l"));
    KeyBindingsRuntime::ensureMenuAutoMnemonics(&menu);

    menu.exec(viewport()->mapToGlobal(pos));
}

// ============================================================================
// ActionPaletteWidget (exact 1:1 multi-column East-tabbed .lib palette)
// ============================================================================
ActionPaletteWidget::ActionPaletteWidget(QWidget* parent) : QWidget(parent) {
    setFixedWidth(146);
    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    // Subtle recessed 1px pane border around icon grid matching GMS 1.4
    auto* paneFrame = new QFrame(this);
    paneFrame->setObjectName(QStringLiteral("ActionPalettePane"));
    paneFrame->setFrameShape(QFrame::NoFrame);
    auto* paneLay = new QVBoxLayout(paneFrame);
    paneLay->setContentsMargins(1, 1, 1, 1);
    paneLay->setSpacing(0);

    m_stack = new QStackedWidget(paneFrame);
    paneLay->addWidget(m_stack, 1);

    m_tabBar = new MultiColEastTabBar(this);
    m_tabBar->onCurrentChanged = [this](int idx) {
        if (idx >= 0 && idx < m_stack->count()) {
            m_stack->setCurrentIndex(idx);
        }
    };
    m_tabBar->onWidthChanged = [this](int tabBarW) {
        setFixedWidth(104 + tabBarW);
    };

    lay->addWidget(paneFrame, 1);
    lay->addWidget(m_tabBar, 0);

    connect(&SkinManager::instance(), &SkinManager::skinChanged, this, &ActionPaletteWidget::refreshSkinIcons);
}

void ActionPaletteWidget::loadForDialect(ProjectDialect dialect) {
    m_dialect = dialect;
    m_tileRefreshers.clear();
    while (m_stack->count() > 0) {
        QWidget* w = m_stack->widget(0);
        m_stack->removeWidget(w);
        w->deleteLater();
    }

    if (auto* paneFrame = findChild<QFrame*>(QStringLiteral("ActionPalettePane"))) {
        const bool dark = SkinManager::instance().isDarkSkin();
        paneFrame->setStyleSheet(
            dark ? QStringLiteral("QFrame#ActionPalettePane { border: 1px solid #222222; background-color: #3A3A3A; }")
                 : QStringLiteral("QFrame#ActionPalettePane { border: 1px solid #A0A0A0; background-color: #F0F0F0; }"));
    }

    QStringList captions;
    const auto& tabs = ActionLibraryRegistry::instance().tabs(dialect);

    for (const ActionTab& tab : tabs) {
        auto* scroll = new QScrollArea(m_stack);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);

        auto* content = new QWidget(scroll);
        auto* vlay = new QVBoxLayout(content);
        vlay->setContentsMargins(6, 2, 6, 2);
        vlay->setSpacing(3);

        QGridLayout* currentGrid = nullptr;
        int col = 0;
        int row = 0;

        auto ensureGrid = [&]() {
            if (!currentGrid) {
                // Always lock all 3 columns to fixed 24px width + 8px gap (32px pitch),
                // left-aligned so 1-item and 2-item rows (Paths, Steps, Jump, etc.)
                // stay strictly in columns 0 and 1 instead of stretching to column 2!
                auto* gridWrap = new QWidget(content);
                auto* hl = new QHBoxLayout(gridWrap);
                hl->setContentsMargins(0, 0, 0, 0);
                hl->setSpacing(0);
                currentGrid = new QGridLayout();
                currentGrid->setContentsMargins(0, 0, 0, 0);
                currentGrid->setHorizontalSpacing(8);
                currentGrid->setVerticalSpacing(7);
                currentGrid->setColumnMinimumWidth(0, 24);
                currentGrid->setColumnMinimumWidth(1, 24);
                currentGrid->setColumnMinimumWidth(2, 24);
                currentGrid->setSizeConstraint(QLayout::SetFixedSize);
                hl->addLayout(currentGrid, 0);
                hl->addStretch(1);
                vlay->addWidget(gridWrap);
                col = 0;
                row = 0;
            }
        };

        for (const ActionDef& act : tab.actions) {
            if (act.hidden) {
                continue;
            }
            if (act.kind == 10) {
                // Left-aligned section header ("- Move --------") matching GMS 1.4
                currentGrid = nullptr;
                vlay->addWidget(new PaletteSectionHeader(act.name, content));
                continue;
            }
            if (act.kind == 9) {
                currentGrid = nullptr;
                vlay->addSpacing(2);
                continue;
            }
            if (act.kind == 8) {
                // Explicit empty cell placeholder (advances column in fixed 3-col grid)
                ensureGrid();
                ++col;
                if (col >= 3) { col = 0; ++row; }
                continue;
            }

            ensureGrid();
            const QString tip = act.description.isEmpty() ? act.name : act.description;
            auto* tile = new DraggableActionTile(act.libraryId, act.actionId, m_dialect, tip, content);
            tile->onDoubleClick = [this](int libId, int actId) {
                emit actionClicked(libId, actId);
            };
            m_tileRefreshers.append([tile]() { tile->refreshPixmap(); });
            currentGrid->addWidget(tile, row, col, Qt::AlignLeft | Qt::AlignTop);
            ++col;
            if (col >= 3) {
                col = 0;
                ++row;
            }
        }

        vlay->addStretch(1);
        scroll->setWidget(content);
        m_stack->addWidget(scroll);
        captions.append(tab.caption);
    }

    m_tabBar->setTabs(captions);
    if (m_stack->count() > 0) {
        m_stack->setCurrentIndex(0);
    }
}

void ActionPaletteWidget::refreshSkinIcons() {
    if (auto* paneFrame = findChild<QFrame*>(QStringLiteral("ActionPalettePane"))) {
        const bool dark = SkinManager::instance().isDarkSkin();
        paneFrame->setStyleSheet(
            dark ? QStringLiteral("QFrame#ActionPalettePane { border: 1px solid #222222; background-color: #3A3A3A; }")
                 : QStringLiteral("QFrame#ActionPalettePane { border: 1px solid #A0A0A0; background-color: #F0F0F0; }"));
    }
    for (const auto& fn : m_tileRefreshers) {
        if (fn) fn();
    }
    if (m_tabBar) {
        m_tabBar->update();
    }
}

} // namespace gmide

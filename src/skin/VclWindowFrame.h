#pragma once

#include <QDialog>
#include <QMessageBox>
#include <QObject>
#include <QMdiSubWindow>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QWidget>

namespace gmide {

// Authentic VCLSkin titlebar rendering unpacked frameTop + close/max/restore/min
// bitmaps from GMGreen.skn / GMHTML5.skn. Works for top-level windows, dialogs,
// and MDI subwindows.
class VclTitleBar : public QWidget {
    Q_OBJECT
public:
    enum ButtonFlag {
        NoButtons = 0,
        MinimizeButton = 1 << 0,
        MaximizeButton = 1 << 1,
        CloseButton = 1 << 2,
        CloseOnly = CloseButton,
        AllButtons = MinimizeButton | MaximizeButton | CloseButton
    };
    Q_DECLARE_FLAGS(ButtonFlags, ButtonFlag)

    explicit VclTitleBar(QWidget* targetWindow,
                         ButtonFlags buttons = AllButtons,
                         bool isMdiSubWindow = false,
                         QWidget* parent = nullptr);

    void setButtons(ButtonFlags buttons);
    void setActiveAppearance(bool active);
    bool isActiveAppearance() const { return m_active; }
    void setShowIcon(bool show);
    bool showIcon() const { return m_showIcon; }

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    enum class HitButton { None, Minimize, Maximize, Close };

    QRect closeButtonRect() const;
    QRect maxButtonRect() const;
    QRect minButtonRect() const;
    HitButton hitTestButton(const QPoint& pos) const;
    void drawTitleButton(QPainter& p, const QRect& rect, const QPixmap& strip, HitButton which) const;
    void toggleMaximizeRestore();

    QPointer<QWidget> m_target;
    ButtonFlags m_buttons = AllButtons;
    bool m_isMdi = false;
    bool m_active = true;
    bool m_showIcon = true;
    HitButton m_hoverBtn = HitButton::None;
    HitButton m_pressedBtn = HitButton::None;

    // MDI drag tracking (top-level windows use Qt6 native startSystemMove())
    bool m_mdiDragging = false;
    QPoint m_mdiDragOffset;
};

Q_DECLARE_OPERATORS_FOR_FLAGS(VclTitleBar::ButtonFlags)

// Event filter installed on top-level QMainWindow / QDialog / Pop-Out windows
// to paint exact VCLSkin 4px left/right & 5px bottom borders, handle native Qt6
// 8-direction edge resizing, and toggle cleanly between frameless VCLSkin mode
// (GMGreen / GMHTML5) and native OS chrome (GM8).
class VclWindowBorderController : public QObject {
    Q_OBJECT
public:
    explicit VclWindowBorderController(QWidget* window,
                                       VclTitleBar* titleBar,
                                       bool resizable = true,
                                       QObject* parent = nullptr);

    void applyCurrentSkin();
    void paintBorders(QPainter& painter) const;
    int borderLeft() const;
    int borderRight() const;
    int borderBottom() const;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    Qt::Edges hitTestEdges(const QPoint& pos) const;
    void updateCursorForPos(const QPoint& pos);
    void syncMargins();

    QPointer<QWidget> m_window;
    QPointer<VclTitleBar> m_titleBar;
    bool m_resizable = true;
    bool m_skinned = false;
    Qt::WindowFlags m_nativeFlags;
};

// Custom QMdiSubWindow that renders VCLSkin titlebar + 4px/5px borders under
// GMGreen / GMHTML5 and falls back to native MDI chrome under GM8.
class VclMdiSubWindow : public QMdiSubWindow {
    Q_OBJECT
public:
    explicit VclMdiSubWindow(QWidget* parent = nullptr);

    void setEditorContent(QWidget* editor);
    void notifyContentClosed();
    void applyCurrentSkin();

protected:
    void paintEvent(QPaintEvent* event) override;
    void changeEvent(QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    Qt::Edges hitTestMdiEdges(const QPoint& pos) const;

    QPointer<QWidget> m_shell;
    QPointer<VclTitleBar> m_titleBar;
    QPointer<QWidget> m_content;
    bool m_skinned = false;
    bool m_closingFromContent = false;
    bool m_inCloseForward = false;

    bool m_resizing = false;
    Qt::Edges m_resizeEdges;
    QPoint m_resizeStartGlobal;
    QRect m_resizeStartGeom;
};

// Top-level Pop-Out window host for ResourceEditorWindow when
// Preferences -> "Enable Pop Out Windows" is enabled. Renders exact VCLSkin
// titlebar + chamfered 4px/5px borders under GMGreen / GMHTML5 and native OS
// chrome under GM8.
class VclPopOutWindow : public QWidget {
    Q_OBJECT
public:
    explicit VclPopOutWindow(QWidget* parent = nullptr);
    ~VclPopOutWindow() override;

    void setEditorContent(QWidget* editor);
    void notifyContentClosed();
    void applyCurrentSkin();
    void setResourceIcon(const QIcon& icon);

protected:
    void paintEvent(QPaintEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    void updateWindowIconForSkin();

    QPointer<VclTitleBar> m_titleBar;
    QPointer<VclWindowBorderController> m_borderCtrl;
    QPointer<QWidget> m_content;
    QIcon m_resourceIcon;
    bool m_closingFromContent = false;
    bool m_inCloseForward = false;
    bool m_destroying = false;
};

// Lightweight QDialog subclass with automatic VCLSkin border painting for ad-hoc info dialogs.
class VclDialog : public QDialog {
    Q_OBJECT
public:
    explicit VclDialog(QWidget* parent = nullptr,
                       VclTitleBar::ButtonFlags buttons = VclTitleBar::CloseOnly,
                       bool resizable = true);
    ~VclDialog() override;

    QWidget* contentWidget() const { return m_body; }
    VclTitleBar* titleBar() const { return m_titleBar; }
    void setClientFixedSize(int w, int h);
    void applyCurrentSkin();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QPointer<VclTitleBar> m_titleBar;
    QPointer<QWidget> m_body;
    QPointer<VclWindowBorderController> m_borderCtrl;
};

// VCLSkin-framed two-band message / confirmation dialog matching GMS 1.4's
// Confirm dialog layout (iconless VCLSkin titlebar, top message band with 32x32
// icon, 1px divider, and bottom button strip), themed for both dark skins
// (GMGreen / GMHTML5) and GM8 light skin.
class VclMessageBox : public VclDialog {
    Q_OBJECT
public:
    enum class IconType { None, Information, Question, Warning, Critical, AppIcon };

    explicit VclMessageBox(IconType icon,
                           const QString& title,
                           const QString& text,
                           QMessageBox::StandardButtons buttons,
                           QMessageBox::StandardButton defaultButton,
                           QWidget* parent = nullptr);

    QMessageBox::StandardButton clickedStandardButton() const { return m_result; }

    static QMessageBox::StandardButton question(
        QWidget* parent,
        const QString& title,
        const QString& text,
        QMessageBox::StandardButtons buttons = QMessageBox::Yes | QMessageBox::No,
        QMessageBox::StandardButton defaultButton = QMessageBox::NoButton);

    static QMessageBox::StandardButton information(
        QWidget* parent,
        const QString& title,
        const QString& text,
        QMessageBox::StandardButtons buttons = QMessageBox::Ok,
        QMessageBox::StandardButton defaultButton = QMessageBox::NoButton);

    static QMessageBox::StandardButton warning(
        QWidget* parent,
        const QString& title,
        const QString& text,
        QMessageBox::StandardButtons buttons = QMessageBox::Ok,
        QMessageBox::StandardButton defaultButton = QMessageBox::NoButton);

    static QMessageBox::StandardButton critical(
        QWidget* parent,
        const QString& title,
        const QString& text,
        QMessageBox::StandardButtons buttons = QMessageBox::Ok,
        QMessageBox::StandardButton defaultButton = QMessageBox::NoButton);

    static void about(QWidget* parent, const QString& title, const QString& text);

protected:
    void reject() override;

private:
    QMessageBox::StandardButton m_result = QMessageBox::NoButton;
    QMessageBox::StandardButton m_escapeButton = QMessageBox::Cancel;
};

} // namespace gmide

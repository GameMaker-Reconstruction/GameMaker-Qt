#pragma once

#include <QPoint>
#include <QWidget>

class QLabel;
class QMoveEvent;
class QPlainTextEdit;
class QPushButton;
class QResizeEvent;
class QSplitter;
class QTabWidget;
class QTimer;

namespace gmide {

class VclTitleBar;
class VclWindowBorderController;

// 1:1 recreation of GMS TCompileForm:
//   - Docked at the bottom of the MDI workspace with a compact draggable header bar
//   - Dragging the header bar out (or double-clicking) floats it as an independent
//     top-level VCLSkin window (chamfered corners, Min/Max/Close buttons)
//   - Dragging the floating window back to the bottom of the workspace re-docks it
class CompileForm : public QWidget {
    Q_OBJECT
public:
    explicit CompileForm(QSplitter* dockHostSplitter, QWidget* mainWindow, QWidget* parent = nullptr);
    ~CompileForm() override;

    bool isFloating() const { return m_floating; }
    bool isShownToUser() const { return m_userVisible; }

    void setUserVisible(bool visible);
    void setFloating(bool floating, const QPoint& globalPos = QPoint());
    void applyCurrentSkin();

    void clearCompileOutput();
    void appendCompileLine(const QString& text);
    void appendSourceControlLine(const QString& text);
    void setCompileStatus(const QString& statusSuffix);
    void showCompileTab();
    void showSourceControlTab();

signals:
    void userVisibilityChanged(bool visible);
    void floatingChanged(bool floating);

protected:
    void paintEvent(QPaintEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
#ifdef Q_OS_WIN
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
#endif

private:
    bool isPointInDockZone(const QPoint& globalPos) const;
    void updateDockPreview(const QPoint& globalPos);
    void hideDockPreview();
    void refreshHeaderStyle();

    QSplitter* m_dockHost = nullptr;
    QWidget* m_mainWindow = nullptr;
    QWidget* m_dockPreview = nullptr;

    bool m_floating = false;
    bool m_userVisible = true;

    // Floating VCLSkin chrome
    VclTitleBar* m_floatingTitleBar = nullptr;
    VclWindowBorderController* m_borderCtrl = nullptr;

    // Docked header strip (matches GMS docked "Compile Messages" bar)
    QWidget* m_dockHeader = nullptr;
    QLabel* m_dockTitleLabel = nullptr;
    QPushButton* m_dockCloseBtn = nullptr;

    QWidget* m_bodyHost = nullptr;
    QTabWidget* m_tabs = nullptr;
    QPlainTextEdit* m_compileOutput = nullptr;
    QPlainTextEdit* m_scmOutput = nullptr;

    // Drag-to-undock / drag-to-redock tracking
    bool m_dockDragPending = false;
    QPoint m_dockDragStartGlobal;
    bool m_floatDragging = false;
    QPoint m_floatDragOffset;

    // Native OS title-bar drag-to-redock tracking (used in light themes)
    bool m_nativeSizeMove = false;
    bool m_nativeMoved = false;
    bool m_suppressNativeMove = false;
    QSize m_lastFloatSize;
    QTimer* m_nativeMoveEndTimer = nullptr;
};

} // namespace gmide

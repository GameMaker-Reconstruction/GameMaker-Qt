#include "ui/main/CompileForm.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"

#include <QApplication>
#include <QCloseEvent>
#include <QCursor>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QMoveEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollBar>
#include <QSplitter>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace gmide {

CompileForm::CompileForm(QSplitter* dockHostSplitter, QWidget* mainWindow, QWidget* parent)
    : QWidget(parent ? parent : dockHostSplitter),
      m_dockHost(dockHostSplitter),
      m_mainWindow(mainWindow) {
    setObjectName(QStringLiteral("CompileFormPanel"));
    setWindowTitle(tr("Compile Messages"));
    setWindowIcon(SkinManager::instance().appIcon());
    setMinimumHeight(110);

    auto* outerLay = new QVBoxLayout(this);
    outerLay->setContentsMargins(0, 0, 0, 0);
    outerLay->setSpacing(0);

    // Floating VCLSkin titlebar (visible only when floating under dark skins)
    m_floatingTitleBar = new VclTitleBar(this, VclTitleBar::AllButtons, false, this);
    m_floatingTitleBar->setVisible(false);
    m_floatingTitleBar->installEventFilter(this);
    outerLay->addWidget(m_floatingTitleBar, 0);

    // Compact docked header bar (visible only when docked inside MainWindow)
    m_dockHeader = new QWidget(this);
    m_dockHeader->setObjectName(QStringLiteral("CompileDockHeader"));
    m_dockHeader->setFixedHeight(22);
    m_dockHeader->setCursor(Qt::SizeAllCursor);
    m_dockHeader->installEventFilter(this);

    auto* hdrLay = new QHBoxLayout(m_dockHeader);
    hdrLay->setContentsMargins(6, 0, 4, 0);
    hdrLay->setSpacing(4);

    m_dockTitleLabel = new QLabel(tr("Compile Messages"), m_dockHeader);
    m_dockCloseBtn = new QPushButton(QStringLiteral("\u00D7"), m_dockHeader);
    m_dockCloseBtn->setObjectName(QStringLiteral("CompileDockCloseBtn"));
    m_dockCloseBtn->setFixedSize(16, 16);
    m_dockCloseBtn->setCursor(Qt::ArrowCursor);
    m_dockCloseBtn->setToolTip(tr("Close Compile Messages"));
    connect(m_dockCloseBtn, &QPushButton::clicked, this, [this]() { setUserVisible(false); });

    hdrLay->addWidget(m_dockTitleLabel, 1);
    hdrLay->addWidget(m_dockCloseBtn, 0);
    outerLay->addWidget(m_dockHeader, 0);

    // Body tabs
    m_bodyHost = new QWidget(this);
    auto* bodyLay = new QVBoxLayout(m_bodyHost);
    bodyLay->setContentsMargins(0, 0, 0, 0);
    bodyLay->setSpacing(0);

    m_tabs = new QTabWidget(m_bodyHost);
    m_tabs->setDocumentMode(false);

    m_compileOutput = new QPlainTextEdit(m_tabs);
    m_compileOutput->setObjectName(QStringLiteral("CompileOutput"));
    m_compileOutput->setReadOnly(true);
    m_compileOutput->setLineWrapMode(QPlainTextEdit::NoWrap);

    m_scmOutput = new QPlainTextEdit(m_tabs);
    m_scmOutput->setObjectName(QStringLiteral("SourceControlOutput"));
    m_scmOutput->setReadOnly(true);
    m_scmOutput->setLineWrapMode(QPlainTextEdit::NoWrap);

    m_tabs->addTab(m_compileOutput, tr("Compile"));
    m_tabs->addTab(m_scmOutput, tr("Source Control"));

    bodyLay->addWidget(m_tabs, 1);
    outerLay->addWidget(m_bodyHost, 1);

    m_nativeMoveEndTimer = new QTimer(this);
    m_nativeMoveEndTimer->setSingleShot(true);
    connect(m_nativeMoveEndTimer, &QTimer::timeout, this, [this]() {
        if (!m_floating || SkinManager::instance().isDarkSkin()) {
            hideDockPreview();
            return;
        }
        if (QGuiApplication::mouseButtons() & Qt::LeftButton) {
            updateDockPreview(QCursor::pos());
            m_nativeMoveEndTimer->start(100);
            return;
        }
        const QPoint curPos = QCursor::pos();
        hideDockPreview();
        if (isPointInDockZone(curPos)) {
            setFloating(false);
        }
    });

    refreshHeaderStyle();
}

CompileForm::~CompileForm() {
    delete m_dockPreview;
    m_dockPreview = nullptr;
}

void CompileForm::refreshHeaderStyle() {
    const auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    if (dark) {
        const QString accentHex = skin.colors().accent.name();
        m_dockHeader->setStyleSheet(QStringLiteral(
            "QWidget#CompileDockHeader {"
            "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #3A3A3A, stop:0.5 #262626, stop:1 #1B1B1B);"
            "  border-top: 1px solid #525252;"
            "  border-bottom: 1px solid #151515;"
            "}"
            "QWidget#CompileDockHeader QLabel { color: #E4E4E4; background: transparent; }"
            "QPushButton#CompileDockCloseBtn {"
            "  background-color: #2C2C2C; color: #CCCCCC; border: 1px solid #555555; padding: 0px; font-weight: bold;"
            "}"
            "QPushButton#CompileDockCloseBtn:hover {"
            "  background-color: #3E3E3E; color: #FFFFFF; border: 1px solid %1;"
            "}"
            "QPushButton#CompileDockCloseBtn:pressed {"
            "  background-color: #1F1F1F; color: #FFFFFF; border: 1px solid %1;"
            "}").arg(accentHex));
    } else {
        m_dockHeader->setStyleSheet(QStringLiteral(
            "QWidget#CompileDockHeader { background-color: #E8E8E8; border-top: 1px solid #A0A0A0; border-bottom: 1px solid #C0C0C0; }"
            "QWidget#CompileDockHeader QLabel { color: #000000; background: transparent; }"
            "QPushButton#CompileDockCloseBtn { background-color: #E0E0E0; color: #000000; border: 1px solid #A0A0A0; padding: 0px; }"));
    }
}

void CompileForm::applyCurrentSkin() {
    setWindowIcon(SkinManager::instance().appIcon());
    refreshHeaderStyle();
    if (m_floating && m_borderCtrl) {
        m_borderCtrl->applyCurrentSkin();
    } else {
        m_floatingTitleBar->setVisible(false);
        setContentsMargins(0, 0, 0, 0);
        clearMask();
    }
    update();
}

void CompileForm::setUserVisible(bool visible) {
    m_userVisible = visible;
    setVisible(visible);
    if (visible && m_floating) {
        raise();
        activateWindow();
    }
    emit userVisibilityChanged(m_userVisible);
}

void CompileForm::setFloating(bool floating, const QPoint& globalPos) {
    if (m_floating == floating) {
        return;
    }

    m_floating = floating;
    hideDockPreview();

    if (m_floating) {
        m_suppressNativeMove = true;
        const QSize curSz = size().expandedTo(QSize(635, 260));
        setParent(m_mainWindow, Qt::Window);
        m_dockHeader->setVisible(false);

        if (!m_borderCtrl) {
            m_borderCtrl = new VclWindowBorderController(this, m_floatingTitleBar, true, this);
        }
        m_borderCtrl->applyCurrentSkin();

        resize(curSz);
        m_lastFloatSize = curSz;
        if (!globalPos.isNull()) {
            move(globalPos);
        } else if (m_mainWindow) {
            move(m_mainWindow->frameGeometry().center() - QPoint(curSz.width() / 2, curSz.height() / 2));
        }

        if (m_userVisible) {
            show();
            raise();
            activateWindow();
        }
        QTimer::singleShot(0, this, [this]() { m_suppressNativeMove = false; });
    } else {
        m_nativeSizeMove = false;
        m_nativeMoved = false;
        m_floatDragging = false;
        if (m_nativeMoveEndTimer) {
            m_nativeMoveEndTimer->stop();
        }
        if (m_borderCtrl) {
            delete m_borderCtrl;
            m_borderCtrl = nullptr;
        }
        clearMask();
        setContentsMargins(0, 0, 0, 0);
        m_floatingTitleBar->setVisible(false);
        m_dockHeader->setVisible(true);

        setParent(m_dockHost, Qt::Widget);
        if (m_dockHost) {
            m_dockHost->addWidget(this);
            m_dockHost->setStretchFactor(0, 1);
            m_dockHost->setStretchFactor(1, 0);
            const int totalH = qMax(300, m_dockHost->height());
            const int dockH = qBound(120, totalH / 4, 240);
            m_dockHost->setSizes({totalH - dockH, dockH});
        }
        setVisible(m_userVisible);
    }

    emit floatingChanged(m_floating);
}

bool CompileForm::isPointInDockZone(const QPoint& globalPos) const {
    if (!m_dockHost || !m_mainWindow || !m_mainWindow->isVisible()) {
        return false;
    }
    const QPoint tl = m_dockHost->mapToGlobal(QPoint(0, 0));
    const QRect hostRect(tl, m_dockHost->size());
    const QRect dockBand(hostRect.left(), hostRect.bottom() - 110, hostRect.width(), 125);
    return dockBand.contains(globalPos);
}

void CompileForm::updateDockPreview(const QPoint& globalPos) {
    if (isPointInDockZone(globalPos)) {
        if (!m_dockPreview) {
            m_dockPreview = new QWidget(
                nullptr,
                Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus);
            m_dockPreview->setAttribute(Qt::WA_ShowWithoutActivating, true);
            m_dockPreview->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            m_dockPreview->setWindowOpacity(0.35);
        }
        const QColor accent = SkinManager::instance().colors().accent;
        m_dockPreview->setStyleSheet(
            QStringLiteral("background-color: %1; border: 2px solid #FFFFFF;").arg(accent.name()));
        const QPoint tl = m_dockHost->mapToGlobal(QPoint(0, m_dockHost->height() - 150));
        m_dockPreview->setGeometry(tl.x(), tl.y(), m_dockHost->width(), 150);
        if (!m_dockPreview->isVisible()) {
            m_dockPreview->show();
        }
    } else {
        hideDockPreview();
    }
}

void CompileForm::hideDockPreview() {
    if (m_dockPreview) {
        m_dockPreview->hide();
    }
}

void CompileForm::paintEvent(QPaintEvent* event) {
    QWidget::paintEvent(event);
    if (m_floating && m_borderCtrl) {
        QPainter p(this);
        m_borderCtrl->paintBorders(p);
    }
}

void CompileForm::closeEvent(QCloseEvent* event) {
    // Closing the floating Compile Messages window hides it rather than destroying it
    event->ignore();
    setUserVisible(false);
}

void CompileForm::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (m_floating) {
        m_lastFloatSize = event->size();
        if (m_nativeMoveEndTimer) {
            m_nativeMoveEndTimer->stop();
        }
        hideDockPreview();
    }
}

void CompileForm::moveEvent(QMoveEvent* event) {
    QWidget::moveEvent(event);
#ifndef Q_OS_WIN
    // On Linux / macOS under light themes (native WM title bar), detect user drag-to-bottom
    // via move events (ignoring programmatic moves and resizes) and settle via short timer.
    if (m_floating && !SkinManager::instance().isDarkSkin() && !m_suppressNativeMove && !isMaximized()) {
        if (size() == m_lastFloatSize) {
            updateDockPreview(QCursor::pos());
            if (m_nativeMoveEndTimer) {
                m_nativeMoveEndTimer->start(220);
            }
        }
    }
#endif
}

bool CompileForm::event(QEvent* event) {
#ifndef Q_OS_WIN
    if (event->type() == QEvent::NonClientAreaMouseButtonRelease &&
        m_floating && !SkinManager::instance().isDarkSkin()) {
        if (m_nativeMoveEndTimer) {
            m_nativeMoveEndTimer->stop();
        }
        const QPoint curPos = QCursor::pos();
        hideDockPreview();
        if (isPointInDockZone(curPos)) {
            QTimer::singleShot(0, this, [this]() {
                if (m_floating) setFloating(false);
            });
        }
    }
#endif
    return QWidget::event(event);
}

#ifdef Q_OS_WIN
bool CompileForm::nativeEvent(const QByteArray& eventType, void* message, qintptr* result) {
    if (m_floating && !SkinManager::instance().isDarkSkin() && message) {
        const MSG* msg = static_cast<const MSG*>(message);
        switch (msg->message) {
        case WM_ENTERSIZEMOVE:
            if (!isMaximized()) {
                m_nativeSizeMove = true;
                m_nativeMoved = false;
            }
            break;
        case WM_MOVING:
            if (!isMaximized()) {
                m_nativeSizeMove = true;
                m_nativeMoved = true;
                updateDockPreview(QCursor::pos());
            }
            break;
        case WM_EXITSIZEMOVE:
            if (m_nativeSizeMove) {
                const bool wasMoving = m_nativeMoved;
                m_nativeSizeMove = false;
                m_nativeMoved = false;
                const QPoint curPos = QCursor::pos();
                hideDockPreview();
                if (wasMoving && m_floating && isPointInDockZone(curPos)) {
                    QTimer::singleShot(0, this, [this]() {
                        if (m_floating) {
                            setFloating(false);
                        }
                    });
                }
            }
            break;
        default:
            break;
        }
    }
    return QWidget::nativeEvent(eventType, message, result);
}
#endif

bool CompileForm::eventFilter(QObject* watched, QEvent* event) {
    // --- Docked header drag-to-float & double-click-to-float ---
    if (watched == m_dockHeader && !m_floating) {
        if (event->type() == QEvent::MouseButtonDblClick) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton) {
                setFloating(true);
                return true;
            }
        } else if (event->type() == QEvent::MouseButtonPress) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton) {
                m_dockDragPending = true;
                m_dockDragStartGlobal = me->globalPosition().toPoint();
                return true;
            }
        } else if (event->type() == QEvent::MouseMove && m_dockDragPending) {
            auto* me = static_cast<QMouseEvent*>(event);
            const QPoint gpos = me->globalPosition().toPoint();
            if ((gpos - m_dockDragStartGlobal).manhattanLength() >= 14) {
                m_dockDragPending = false;
                const QPoint targetTopLeft = gpos - QPoint(120, 14);
                setFloating(true, targetTopLeft);
                // Seamlessly continue dragging the newly floated window
                if (SkinManager::instance().isDarkSkin()) {
                    m_floatDragging = true;
                    m_floatDragOffset = gpos - pos();
                    m_floatingTitleBar->grabMouse();
                } else if (QWindow* wh = windowHandle()) {
                    wh->startSystemMove();
                }
                return true;
            }
        } else if (event->type() == QEvent::MouseButtonRelease && m_dockDragPending) {
            m_dockDragPending = false;
            return true;
        }
    }

    // --- Floating VclTitleBar drag-to-move & drop-to-redock ---
    if (watched == m_floatingTitleBar && m_floating) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto* me = static_cast<QMouseEvent*>(event);
            // Let VclTitleBar handle its Min/Max/Close buttons on the right 82px
            if (me->button() == Qt::LeftButton && me->position().x() < m_floatingTitleBar->width() - 82 && !isMaximized()) {
                m_floatDragging = true;
                m_floatDragOffset = me->globalPosition().toPoint() - pos();
                return true;
            }
        } else if (event->type() == QEvent::MouseMove && m_floatDragging) {
            auto* me = static_cast<QMouseEvent*>(event);
            const QPoint gpos = me->globalPosition().toPoint();
            move(gpos - m_floatDragOffset);
            updateDockPreview(gpos);
            return true;
        } else if (event->type() == QEvent::MouseButtonRelease && m_floatDragging) {
            auto* me = static_cast<QMouseEvent*>(event);
            const QPoint gpos = me->globalPosition().toPoint();
            m_floatDragging = false;
            if (QWidget::mouseGrabber() == m_floatingTitleBar) {
                m_floatingTitleBar->releaseMouse();
            }
            const bool shouldDock = isPointInDockZone(gpos);
            hideDockPreview();
            if (shouldDock) {
                setFloating(false);
            }
            return true;
        }
    }

    return QWidget::eventFilter(watched, event);
}

void CompileForm::clearCompileOutput() {
    m_compileOutput->clear();
}

void CompileForm::appendCompileLine(const QString& text) {
    m_compileOutput->appendPlainText(text);
    if (auto* sb = m_compileOutput->verticalScrollBar()) {
        sb->setValue(sb->maximum());
    }
    if (auto* hsb = m_compileOutput->horizontalScrollBar()) {
        hsb->setValue(0);
    }
}

void CompileForm::appendSourceControlLine(const QString& text) {
    m_scmOutput->appendPlainText(text);
    if (auto* sb = m_scmOutput->verticalScrollBar()) {
        sb->setValue(sb->maximum());
    }
    if (auto* hsb = m_scmOutput->horizontalScrollBar()) {
        hsb->setValue(0);
    }
}

void CompileForm::setCompileStatus(const QString& statusSuffix) {
    const QString title = statusSuffix.isEmpty()
                              ? tr("Compile Messages")
                              : tr("CompileForm - %1").arg(statusSuffix);
    setWindowTitle(title);
    m_dockTitleLabel->setText(title);
    if (m_floatingTitleBar) {
        m_floatingTitleBar->update();
    }
}

void CompileForm::showCompileTab() {
    m_tabs->setCurrentWidget(m_compileOutput);
}

void CompileForm::showSourceControlTab() {
    m_tabs->setCurrentWidget(m_scmOutput);
}

} // namespace gmide

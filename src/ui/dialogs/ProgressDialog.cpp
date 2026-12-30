#include "ui/dialogs/ProgressDialog.h"
#include "skin/SkinManager.h"

#include <QCloseEvent>
#include <QCoreApplication>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLabel>
#include <QPainter>
#include <QProgressBar>
#include <QScreen>
#include <QVBoxLayout>

namespace gmide {

namespace {

// Authentic Delphi TPanel (BevelOuter = bvRaised, Align = alClient)
class RaisedProgressPanel : public QWidget {
public:
    explicit RaisedProgressPanel(QWidget* parent = nullptr) : QWidget(parent) {
        setAttribute(Qt::WA_OpaquePaintEvent, true);
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        const auto& skin = SkinManager::instance();
        const QColor face = skin.colors().windowFace;
        // Delphi TPanel BevelOuter=bvRaised: 1px #FFFFFF top/left, 1px #A0A0A0 bottom/right.
        const QColor hi = Qt::white;
        const QColor sh(160, 160, 160);

        p.fillRect(rect(), face);
        const int w = width();
        const int h = height();
        if (w >= 2 && h >= 2) {
            p.setPen(hi);
            p.drawLine(0, 0, w - 2, 0);
            p.drawLine(0, 0, 0, h - 2);
            p.setPen(sh);
            p.drawLine(0, h - 1, w - 1, h - 1);
            p.drawLine(w - 1, 0, w - 1, h - 1);
        }
    }
};

} // namespace

ProgressDialog::ProgressDialog(const QString& title, QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false) {
    setWindowTitle(title);
    setWindowModality(Qt::ApplicationModal);
    setWindowFlag(Qt::WindowStaysOnTopHint, true);

    auto* root = new QVBoxLayout(contentWidget());
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto* panel = new RaisedProgressPanel(contentWidget());
    panel->setFixedSize(299, 46);
    root->addWidget(panel);

    m_label = new QLabel(panel);
    m_label->setFont(SkinManager::uiFont());
    m_label->setTextFormat(Qt::PlainText);
    m_label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_label->setGeometry(8, 2, 283, 14);
    {
        QPalette pal = m_label->palette();
        pal.setColor(QPalette::WindowText, SkinManager::instance().colors().textPrimary);
        m_label->setPalette(pal);
    }

    m_bar = new QProgressBar(panel);
    m_bar->setRange(0, 100);
    m_bar->setValue(0);
    m_bar->setTextVisible(false);
    m_bar->setGeometry(8, 17, 281, 17);

    setClientFixedSize(299, 46);
    centerOnHostOrScreen(parent);
}

void ProgressDialog::centerOnHostOrScreen(QWidget* host) {
    if (host && host->isVisible()) {
        const QRect hostRect = host->frameGeometry();
        move(hostRect.center().x() - width() / 2, hostRect.center().y() - height() / 2);
        return;
    }
    if (QScreen* scr = QGuiApplication::primaryScreen()) {
        const QRect sr = scr->availableGeometry();
        move(sr.center().x() - width() / 2, sr.center().y() - height() / 2);
    }
}

void ProgressDialog::setProgress(int percent, const QString& label, bool forceRepaint) {
    const int clamped = qBound(0, percent, 100);
    const bool shouldPaint = forceRepaint || !m_paintTimer.isValid() || m_paintTimer.elapsed() >= 16;
    if (!shouldPaint) {
        return;
    }

    m_label->setText(label);
    m_bar->setValue(clamped);

    if (!isVisible()) {
        show();
        raise();
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    }
    repaint();
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    m_paintTimer.restart();
}

void ProgressDialog::finishAndClose() {
    m_allowClose = true;
    if (isVisible()) {
        hide();
    }
    accept();
}

void ProgressDialog::closeEvent(QCloseEvent* event) {
    if (!m_allowClose) {
        event->ignore();
        return;
    }
    VclDialog::closeEvent(event);
}

void ProgressDialog::reject() {
    if (!m_allowClose) {
        return;
    }
    VclDialog::reject();
}

QString ProgressDialog::formatTitle(const QString& projectPath, ProjectDialect dialect, bool saving) {
    QString name = QFileInfo(projectPath).fileName();
    if (name.endsWith(QStringLiteral(".project.gmx"), Qt::CaseInsensitive)) {
        name.chop(12);
    } else {
        name = QFileInfo(projectPath).completeBaseName();
    }
    if (name.isEmpty()) {
        name = QStringLiteral("Project");
    }

    QString formatTag;
    switch (dialect) {
    case ProjectDialect::GMS14: formatTag = QStringLiteral("GMX"); break;
    case ProjectDialect::GM82:  formatTag = QStringLiteral("GM8.2"); break;
    case ProjectDialect::GM81:  formatTag = QStringLiteral("GM8.1"); break;
    case ProjectDialect::GM80:  formatTag = QStringLiteral("GMK"); break;
    }

    return QStringLiteral("%1 - %2 %3")
        .arg(name, formatTag, saving ? QStringLiteral("Saving") : QStringLiteral("Loading"));
}

} // namespace gmide

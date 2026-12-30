#include "ui/editors/ResourceEditorWindow.h"
#include "skin/VclWindowFrame.h"

#include <QCloseEvent>
#include <QMessageBox>

namespace gmide {

ResourceEditorWindow::ResourceEditorWindow(const QString& resourceKey, QWidget* parent)
    : QWidget(parent), m_resourceKey(resourceKey) {
    setAttribute(Qt::WA_DeleteOnClose, true);
}

void ResourceEditorWindow::setDirty(bool dirty) {
    if (m_dirty == dirty) {
        return;
    }
    m_dirty = dirty;
    emit dirtyChanged(m_dirty);
}

bool ResourceEditorWindow::acceptAndClose() {
    if (!validateAndCommit()) {
        return false;
    }
    m_dirty = false;
    m_forceClosing = true;
    emit committed(m_resourceKey);
    close();
    return true;
}

void ResourceEditorWindow::forceCloseWithoutPrompt() {
    m_dirty = false;
    m_forceClosing = true;
    close();
}

void ResourceEditorWindow::closeEvent(QCloseEvent* event) {
    if (!m_forceClosing && m_dirty) {
        if (m_isCodeEditor && m_skipClosePrompt) {
            if (!validateAndCommit()) {
                event->ignore();
                return;
            }
            m_dirty = false;
            emit committed(m_resourceKey);
        } else {
            const auto reply = VclMessageBox::question(
                this,
                tr("Confirm"),
                tr("Do you want to save changes to '%1'?").arg(windowTitle()),
                QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel,
                QMessageBox::Yes);

            if (reply == QMessageBox::Cancel) {
                event->ignore();
                return;
            }
            if (reply == QMessageBox::Yes) {
                if (!validateAndCommit()) {
                    event->ignore();
                    return;
                }
                m_dirty = false;
                emit committed(m_resourceKey);
            }
        }
    }

    emit editorClosed(m_resourceKey);
    QWidget::closeEvent(event);
}

} // namespace gmide

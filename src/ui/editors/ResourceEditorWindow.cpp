#include "ui/editors/ResourceEditorWindow.h"
#include "skin/VclWindowFrame.h"

#include <QCloseEvent>
#include <QMessageBox>
#include <algorithm>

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

void ResourceEditorWindow::registerChildEditor(ResourceEditorWindow* child) {
    if (!child || child == this) {
        return;
    }
    m_childEditors.erase(
        std::remove_if(m_childEditors.begin(), m_childEditors.end(),
                       [child](const QPointer<ResourceEditorWindow>& p) { return p.isNull() || p.data() == child; }),
        m_childEditors.end());
    m_childEditors.append(child);
}

bool ResourceEditorWindow::hasDirtyChildEditors() const {
    for (const auto& child : m_childEditors) {
        if (child && (child->isDirty() || child->hasDirtyChildEditors())) {
            return true;
        }
    }
    return false;
}

bool ResourceEditorWindow::commitWithoutClosing() {
    if (!commitChildEditorsWithoutClosing()) {
        return false;
    }
    if (!validateAndCommit()) {
        return false;
    }
    setDirty(false);
    emit committed(m_resourceKey);
    return true;
}

bool ResourceEditorWindow::commitChildEditorsWithoutClosing() {
    const auto snapshot = m_childEditors;
    for (const auto& child : snapshot) {
        if (child && (child->isDirty() || child->hasDirtyChildEditors())) {
            if (!child->commitWithoutClosing()) {
                return false;
            }
        }
    }
    return true;
}

void ResourceEditorWindow::closeChildEditorsWithoutPrompt() {
    const auto snapshot = m_childEditors;
    m_childEditors.clear();
    for (const auto& child : snapshot) {
        if (child) {
            child->forceCloseWithoutPrompt();
        }
    }
}

bool ResourceEditorWindow::acceptAndClose() {
    if (!commitChildEditorsWithoutClosing()) {
        return false;
    }
    if (!validateAndCommit()) {
        return false;
    }
    closeChildEditorsWithoutPrompt();
    setDirty(false);
    m_forceClosing = true;
    emit committed(m_resourceKey);
    close();
    return true;
}

void ResourceEditorWindow::forceCloseWithoutPrompt() {
    closeChildEditorsWithoutPrompt();
    setDirty(false);
    m_forceClosing = true;
    close();
}

void ResourceEditorWindow::closeEvent(QCloseEvent* event) {
    if (!m_forceClosing && (m_dirty || hasDirtyChildEditors())) {
        if (m_isCodeEditor && m_skipClosePrompt) {
            if (!commitChildEditorsWithoutClosing() || !validateAndCommit()) {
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
                if (!commitChildEditorsWithoutClosing() || !validateAndCommit()) {
                    event->ignore();
                    return;
                }
                m_dirty = false;
                emit committed(m_resourceKey);
            }
        }
    }

    closeChildEditorsWithoutPrompt();
    emit editorClosed(m_resourceKey);
    QWidget::closeEvent(event);
}

} // namespace gmide

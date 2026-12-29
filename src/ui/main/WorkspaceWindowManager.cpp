#include "ui/main/WorkspaceWindowManager.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"
#include "ui/editors/ResourceEditorWindow.h"

#include <QMdiSubWindow>

namespace gmide {

WorkspaceWindowManager::WorkspaceWindowManager(QWidget* parent) : QMdiArea(parent) {
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setViewMode(QMdiArea::SubWindowView);
}

WorkspaceWindowManager::~WorkspaceWindowManager() {
    m_destroying = true;
    m_windows.clear();
}

void WorkspaceWindowManager::setPopOutMode(bool popOut) {
    m_popOutMode = popOut;
}

bool WorkspaceWindowManager::focusEditor(const QString& resourceKey) {
    auto it = m_windows.find(resourceKey);
    if (it == m_windows.end() || !it->editor) {
        m_windows.remove(resourceKey);
        return false;
    }

    if (it->mdiSub) {
        setActiveSubWindow(it->mdiSub);
        it->mdiSub->showNormal();
        it->mdiSub->raise();
    } else if (it->popOut) {
        it->popOut->showNormal();
        it->popOut->raise();
        it->popOut->activateWindow();
    } else {
        it->editor->showNormal();
        it->editor->raise();
        it->editor->activateWindow();
    }
    return true;
}

void WorkspaceWindowManager::openEditor(ResourceEditorWindow* editor, const QIcon& icon) {
    if (!editor) {
        return;
    }
    if (focusEditor(editor->resourceKey())) {
        editor->deleteLater();
        return;
    }

    editor->setWindowIcon(icon);
    const QSize clientSz = editor->size();

    if (m_popOutMode) {
        auto* host = new VclPopOutWindow(window());
        host->setResourceIcon(icon);
        host->setEditorContent(editor);
        const bool dark = SkinManager::instance().isDarkSkin();
        const QSize chromePad = dark ? QSize(8, 34) : QSize(0, 0);
        host->resize(clientSz + chromePad);

        const QPoint basePos = window() ? window()->frameGeometry().topLeft() + QPoint(80, 80) : QPoint(120, 120);
        const int offset = (m_popOutCascadeStep++ % 10) * 28;
        host->move(basePos + QPoint(offset, offset));
        trackEditor(editor, nullptr, host);
        host->show();
        host->raise();
        host->activateWindow();
    } else {
        auto* sub = new VclMdiSubWindow();
        sub->setEditorContent(editor);
        sub->setWindowIcon(SkinManager::instance().isDarkSkin() ? SkinManager::instance().appIcon() : icon);
        sub->setAttribute(Qt::WA_DeleteOnClose, true);
        addSubWindow(sub);
        sub->resize(clientSz + QSize(8, 31));
        trackEditor(editor, sub, nullptr);
        sub->show();
    }
}

void WorkspaceWindowManager::trackEditor(ResourceEditorWindow* editor,
                                         QMdiSubWindow* mdiSub,
                                         VclPopOutWindow* popOut) {
    const QString key = editor->resourceKey();
    m_windows.insert(key, {editor, mdiSub, popOut});

    QPointer<QMdiSubWindow> subPtr(mdiSub);
    QPointer<VclPopOutWindow> popPtr(popOut);
    connect(editor, &ResourceEditorWindow::editorClosed, this, [this, subPtr, popPtr](const QString& closedKey) {
        if (m_destroying) {
            return;
        }
        m_windows.remove(closedKey);
        if (auto* vclSub = qobject_cast<VclMdiSubWindow*>(subPtr.data())) {
            vclSub->notifyContentClosed();
        }
        if (popPtr) {
            popPtr->notifyContentClosed();
        }
        emit openWindowsChanged();
    });

    connect(editor, &QObject::destroyed, this, [this, key]() {
        if (m_destroying) {
            return;
        }
        if (m_windows.remove(key)) {
            emit openWindowsChanged();
        }
    });

    emit openWindowsChanged();
}

void WorkspaceWindowManager::cascadeAllWindows() {
    if (!m_popOutMode) {
        cascadeSubWindows();
        return;
    }
    const QPoint basePos = window() ? window()->frameGeometry().topLeft() + QPoint(80, 80) : QPoint(120, 120);
    int idx = 0;
    for (const auto& entry : m_windows) {
        QWidget* target = entry.popOut ? static_cast<QWidget*>(entry.popOut.data())
                                       : static_cast<QWidget*>(entry.editor.data());
        if (target) {
            target->showNormal();
            target->move(basePos + QPoint(idx * 28, idx * 28));
            target->raise();
            ++idx;
        }
    }
}

void WorkspaceWindowManager::tileAllWindows() {
    if (!m_popOutMode) {
        tileSubWindows();
    }
}

bool WorkspaceWindowManager::closeAllEditors() {
    const QList<QString> keys = m_windows.keys();
    for (const QString& key : keys) {
        auto it = m_windows.find(key);
        if (it == m_windows.end()) {
            continue;
        }
        bool closed = true;
        if (it->mdiSub) {
            closed = it->mdiSub->close();
        } else if (it->popOut) {
            closed = it->popOut->close();
        } else if (it->editor) {
            closed = it->editor->close();
        }
        if (!closed) {
            return false; // User cancelled save prompt
        }
    }
    return true;
}

QList<ResourceEditorWindow*> WorkspaceWindowManager::openEditors() const {
    QList<ResourceEditorWindow*> list;
    for (const auto& entry : m_windows) {
        if (entry.editor) {
            list.append(entry.editor);
        }
    }
    return list;
}

void WorkspaceWindowManager::refreshSkinForSubWindows() {
    for (const auto& entry : m_windows) {
        if (auto* vclSub = qobject_cast<VclMdiSubWindow*>(entry.mdiSub.data())) {
            vclSub->applyCurrentSkin();
        }
        if (entry.popOut) {
            entry.popOut->applyCurrentSkin();
        }
    }
}

} // namespace gmide

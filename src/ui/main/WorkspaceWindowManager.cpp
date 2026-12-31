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

void WorkspaceWindowManager::setSharedPopOutActions(const QList<QAction*>& actions) {
    // Detach previous shared actions from any already-open pop-out hosts
    for (auto it = m_windows.constBegin(); it != m_windows.constEnd(); ++it) {
        if (it->popOut) {
            for (const auto& oldAct : m_sharedPopOutActions) {
                if (oldAct) it->popOut->removeAction(oldAct.data());
            }
        }
    }

    m_sharedPopOutActions.clear();
    m_sharedPopOutActions.reserve(actions.size());
    for (QAction* act : actions) {
        if (act) m_sharedPopOutActions.append(act);
    }

    // Attach new shared actions to any already-open pop-out hosts
    for (auto it = m_windows.constBegin(); it != m_windows.constEnd(); ++it) {
        if (it->popOut) {
            for (const auto& act : m_sharedPopOutActions) {
                if (act) it->popOut->addAction(act.data());
            }
        }
    }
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

ResourceEditorWindow* WorkspaceWindowManager::findEditor(const QString& resourceKey) const {
    const auto it = m_windows.constFind(resourceKey);
    if (it == m_windows.constEnd()) {
        return nullptr;
    }
    return it->editor.data();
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
        for (const auto& act : m_sharedPopOutActions) {
            if (act) host->addAction(act.data());
        }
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
    ResourceEditorWindow* rawEditor = editor;
    connect(editor, &ResourceEditorWindow::dirtyChanged, this, [this](bool) {
        if (!m_destroying) {
            emit dirtyStateChanged();
        }
    });
    connect(editor, &ResourceEditorWindow::editorClosed, this, [this, rawEditor, subPtr, popPtr](const QString& closedKey) {
        if (m_destroying) {
            return;
        }
        if (!m_windows.remove(closedKey)) {
            for (auto it = m_windows.begin(); it != m_windows.end(); ) {
                if (it->editor.data() == rawEditor || it->editor.isNull()) {
                    it = m_windows.erase(it);
                } else {
                    ++it;
                }
            }
        }
        if (auto* vclSub = qobject_cast<VclMdiSubWindow*>(subPtr.data())) {
            vclSub->notifyContentClosed();
        }
        if (popPtr) {
            popPtr->notifyContentClosed();
        }
        emit openWindowsChanged();
        emit dirtyStateChanged();
    });

    connect(editor, &QObject::destroyed, this, [this, rawEditor]() {
        if (m_destroying) {
            return;
        }
        bool removed = false;
        for (auto it = m_windows.begin(); it != m_windows.end(); ) {
            if (it->editor.data() == rawEditor || it->editor.isNull()) {
                it = m_windows.erase(it);
                removed = true;
            } else {
                ++it;
            }
        }
        if (removed) {
            emit openWindowsChanged();
            emit dirtyStateChanged();
        }
    });

    emit openWindowsChanged();
    if (editor->isDirty()) {
        emit dirtyStateChanged();
    }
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

void WorkspaceWindowManager::notifyResourceRenamed(ResourceCategory cat,
                                                   const QString& oldName,
                                                   const QString& newName) {
    if (m_destroying || oldName == newName) {
        return;
    }
    const QList<QString> keys = m_windows.keys();
    bool windowListChanged = false;
    for (const QString& oldKey : keys) {
        auto it = m_windows.find(oldKey);
        if (it == m_windows.end() || !it->editor) {
            continue;
        }
        QPointer<ResourceEditorWindow> ed = it->editor;
        const QString prevTitle = ed->windowTitle();
        ed->onProjectResourceRenamed(cat, oldName, newName);
        if (!ed) {
            continue;
        }
        const QString newKey = ed->resourceKey();
        if (newKey != oldKey) {
            TrackedWindow tracked = m_windows.take(oldKey);
            m_windows.insert(newKey, tracked);
            windowListChanged = true;
        } else if (ed->windowTitle() != prevTitle) {
            windowListChanged = true;
        }
    }
    if (windowListChanged) {
        emit openWindowsChanged();
    }
}

void WorkspaceWindowManager::notifyResourceDeleted(ResourceCategory cat, const QString& name) {
    if (m_destroying || name.isEmpty()) {
        return;
    }
    QList<QPointer<ResourceEditorWindow>> snapshot;
    for (const auto& entry : m_windows) {
        if (entry.editor) {
            snapshot.append(entry.editor);
        }
    }
    for (const auto& ed : snapshot) {
        if (!ed) {
            continue;
        }
        if (ed->onProjectResourceDeleted(cat, name)) {
            if (ed) {
                ed->forceCloseWithoutPrompt();
            }
        }
    }
}

void WorkspaceWindowManager::notifyResourceUpdated(ResourceCategory cat, const QString& name) {
    if (m_destroying || name.isEmpty()) {
        return;
    }
    QList<QPointer<ResourceEditorWindow>> snapshot;
    for (const auto& entry : m_windows) {
        if (entry.editor) {
            snapshot.append(entry.editor);
        }
    }
    for (const auto& ed : snapshot) {
        if (ed) {
            ed->onProjectResourceUpdated(cat, name);
        }
    }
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

bool WorkspaceWindowManager::hasDirtyEditors() const {
    for (const auto& entry : m_windows) {
        if (entry.editor && entry.editor->isDirty()) {
            return true;
        }
    }
    return false;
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

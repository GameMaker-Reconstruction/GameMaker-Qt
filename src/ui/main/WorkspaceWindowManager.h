#pragma once

#include <QAction>
#include <QHash>
#include <QList>
#include <QMdiArea>
#include <QPointer>

class QMdiSubWindow;

namespace gmide {

enum class ResourceCategory;
class ResourceEditorWindow;
class VclPopOutWindow;

// Manages all open resource editor windows in either:
//   - Classic MDI child window mode (inside QMdiArea)
//   - GMS Pop-Out independent top-level window mode (Preferences -> Enable Pop Out Windows)
class WorkspaceWindowManager : public QMdiArea {
    Q_OBJECT
public:
    explicit WorkspaceWindowManager(QWidget* parent = nullptr);
    ~WorkspaceWindowManager() override;

    void setPopOutMode(bool popOut);
    bool isPopOutMode() const { return m_popOutMode; }

    // Attaches IDE-level shortcut actions (e.g. Ctrl+S, F5, F6, F7, Ctrl+Alt+*)
    // to every pop-out editor window so global shortcuts work while editors/code boxes are focused
    // without colliding with independent windows like GmsDebuggerWindow or modal dialogs.
    void setSharedPopOutActions(const QList<QAction*>& actions);

    // Registers and displays an editor window (or focuses existing window for the same resourceKey).
    void openEditor(ResourceEditorWindow* editor, const QIcon& icon);
    bool focusEditor(const QString& resourceKey);
    ResourceEditorWindow* findEditor(const QString& resourceKey) const;

    void cascadeAllWindows();
    void tileAllWindows();
    bool closeAllEditors();
    void refreshSkinForSubWindows();

    // Propagates project resource lifecycle events to all open editors (and re-keys / closes as needed).
    void notifyResourceRenamed(ResourceCategory cat, const QString& oldName, const QString& newName);
    void notifyResourceDeleted(ResourceCategory cat, const QString& name);
    void notifyResourceUpdated(ResourceCategory cat, const QString& name);

    QList<ResourceEditorWindow*> openEditors() const;
    bool hasDirtyEditors() const;

signals:
    void openWindowsChanged();
    void dirtyStateChanged();

private:
    void trackEditor(ResourceEditorWindow* editor, QMdiSubWindow* mdiSub, VclPopOutWindow* popOut);

    bool m_popOutMode = true;
    bool m_destroying = false;
    int m_popOutCascadeStep = 0;
    QList<QPointer<QAction>> m_sharedPopOutActions;

    struct TrackedWindow {
        QPointer<ResourceEditorWindow> editor;
        QPointer<QMdiSubWindow> mdiSub;
        QPointer<VclPopOutWindow> popOut;
    };
    QHash<QString, TrackedWindow> m_windows;
};

} // namespace gmide

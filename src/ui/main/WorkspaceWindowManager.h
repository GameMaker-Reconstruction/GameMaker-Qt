#pragma once

#include <QHash>
#include <QList>
#include <QMdiArea>
#include <QPointer>

class QMdiSubWindow;

namespace gmide {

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

    // Registers and displays an editor window (or focuses existing window for the same resourceKey).
    void openEditor(ResourceEditorWindow* editor, const QIcon& icon);
    bool focusEditor(const QString& resourceKey);

    void cascadeAllWindows();
    void tileAllWindows();
    bool closeAllEditors();
    void refreshSkinForSubWindows();

    QList<ResourceEditorWindow*> openEditors() const;

signals:
    void openWindowsChanged();

private:
    void trackEditor(ResourceEditorWindow* editor, QMdiSubWindow* mdiSub, VclPopOutWindow* popOut);

    bool m_popOutMode = false;
    bool m_destroying = false;
    int m_popOutCascadeStep = 0;

    struct TrackedWindow {
        QPointer<ResourceEditorWindow> editor;
        QPointer<QMdiSubWindow> mdiSub;
        QPointer<VclPopOutWindow> popOut;
    };
    QHash<QString, TrackedWindow> m_windows;
};

} // namespace gmide

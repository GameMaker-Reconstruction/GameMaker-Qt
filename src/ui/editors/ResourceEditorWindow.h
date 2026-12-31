#pragma once

#include <QList>
#include <QPointer>
#include <QString>
#include <QWidget>

namespace gmide {

enum class ResourceCategory;
struct Project;

// Base class for all GameMaker resource editor windows.
// Implements the original explicit OK transaction model: edits modify a working
// clone and are only committed on OK; closing with unsaved changes prompts
// Save / Discard / Cancel. Uncommitted live edits can still be overlaid onto an
// in-memory compile snapshot via applyLiveEditsTo() so F5 reflects live changes.
class ResourceEditorWindow : public QWidget {
    Q_OBJECT
public:
    explicit ResourceEditorWindow(const QString& resourceKey, QWidget* parent = nullptr);
    ~ResourceEditorWindow() override = default;

    QString resourceKey() const { return m_resourceKey; }
    void setResourceKey(const QString& key) { m_resourceKey = key; }
    bool isDirty() const { return m_dirty; }
    bool isCodeEditor() const { return m_isCodeEditor; }

    void setDirty(bool dirty);
    void setSkipClosePrompt(bool skip) { m_skipClosePrompt = skip; }

    // Overlay ordering when applying uncommitted live edits onto a compile snapshot:
    // -10 = Path (references Rooms), -5 = Room (references Objects/Backgrounds),
    //   0 = Object/Timeline/Script/Shader/Font/Sound/GameInfo/Extension,
    //   5 = Sprite/Background (leaf visual assets referenced by Objects/Rooms),
    //  10 = child code editors (CodeActionEditorForm) that override parent actions/code.
    virtual int liveOverlayPriority() const { return 0; }
    virtual void applyLiveEditsTo(Project& snapshot) const { Q_UNUSED(snapshot); }

    // Live cross-editor synchronization when project resources are renamed, deleted, or committed.
    // Return true from onProjectResourceDeleted() if this window owns the deleted resource and
    // should be closed immediately without prompting.
    virtual void onProjectResourceRenamed(ResourceCategory cat, const QString& oldName, const QString& newName) {
        Q_UNUSED(cat); Q_UNUSED(oldName); Q_UNUSED(newName);
    }
    virtual bool onProjectResourceDeleted(ResourceCategory cat, const QString& name) {
        Q_UNUSED(cat); Q_UNUSED(name);
        return false;
    }
    virtual void onProjectResourceUpdated(ResourceCategory cat, const QString& name) {
        Q_UNUSED(cat); Q_UNUSED(name);
    }

    // Commits working copy via validateAndCommit() and closes on success.
    bool acceptAndClose();

    // Commits working copy via validateAndCommit() without closing this window.
    bool commitWithoutClosing();

    // Discards any unsaved working edits and closes immediately without prompting.
    void forceCloseWithoutPrompt();

    // Registers a child code/sub-editor owned by this resource editor so closing or
    // confirming this parent editor commits/closes all its child editors together.
    void registerChildEditor(ResourceEditorWindow* child);
    bool hasDirtyChildEditors() const;

signals:
    void dirtyChanged(bool dirty);
    void committed(const QString& resourceKey);
    void editorClosed(const QString& resourceKey);

protected:
    // Override in subclasses to validate and write working copy back to the project.
    virtual bool validateAndCommit() { return true; }

    void setIsCodeEditor(bool v) { m_isCodeEditor = v; }
    void closeEvent(QCloseEvent* event) override;

private:
    bool commitChildEditorsWithoutClosing();
    void closeChildEditorsWithoutPrompt();

    QString m_resourceKey;
    bool m_dirty = false;
    bool m_isCodeEditor = false;
    bool m_skipClosePrompt = false;
    bool m_forceClosing = false;
    QList<QPointer<ResourceEditorWindow>> m_childEditors;
};

} // namespace gmide

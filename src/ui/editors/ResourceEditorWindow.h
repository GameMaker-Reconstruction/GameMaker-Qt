#pragma once

#include <QString>
#include <QWidget>

namespace gmide {

// Base class for all GameMaker resource editor windows.
// Implements the original explicit OK transaction model: edits modify a working
// clone and are only committed on OK; closing with unsaved changes prompts
// Save / Discard / Cancel.
class ResourceEditorWindow : public QWidget {
    Q_OBJECT
public:
    explicit ResourceEditorWindow(const QString& resourceKey, QWidget* parent = nullptr);
    ~ResourceEditorWindow() override = default;

    QString resourceKey() const { return m_resourceKey; }
    bool isDirty() const { return m_dirty; }
    bool isCodeEditor() const { return m_isCodeEditor; }

    void setDirty(bool dirty);
    void setSkipClosePrompt(bool skip) { m_skipClosePrompt = skip; }

    // Commits working copy via validateAndCommit() and closes on success.
    bool acceptAndClose();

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
    QString m_resourceKey;
    bool m_dirty = false;
    bool m_isCodeEditor = false;
    bool m_skipClosePrompt = false;
    bool m_forceClosing = false;
};

} // namespace gmide

#pragma once

#include "core/ProjectModel.h"
#include "ui/editors/ResourceEditorWindow.h"

class QAction;
class QFontComboBox;
class QSpinBox;
class QTextEdit;

namespace gmide {

// 1:1 recreation of GMS 1.4 / GM 8.1 THelpForm ("Game Information", 691x402)
// with RTF reader/writer, rich-text formatting toolbar, and GM 8.x THelpOptionsForm.
class GameInfoEditorForm : public ResourceEditorWindow {
    Q_OBJECT
public:
    GameInfoEditorForm(const QString& resourceKey,
                       const GameInfoResource& info,
                       ProjectDialect dialect,
                       QWidget* parent = nullptr);

    void applyLiveEditsTo(Project& snapshot) const override;

signals:
    void gameInfoCommitted(const GameInfoResource& updated);

protected:
    bool validateAndCommit() override;

private slots:
    void onLoadRtf();
    void onSaveRtf();
    void onPickTextColor();
    void onPickBackColor();
    void onWindowOptions();
    void onSyncToolbarState();

private:
    void applyEditorBackgroundColor();
    void loadRtfIntoEditor(const QString& rtf);
    QString exportEditorToRtf() const;

    GameInfoResource m_working;
    ProjectDialect m_dialect;

    QTextEdit* m_editor = nullptr;
    QFontComboBox* m_fontCombo = nullptr;
    QSpinBox* m_sizeSpin = nullptr;
    QAction* m_actBold = nullptr;
    QAction* m_actItalic = nullptr;
    QAction* m_actUnderline = nullptr;
    QAction* m_actLeft = nullptr;
    QAction* m_actCenter = nullptr;
    QAction* m_actRight = nullptr;
    QAction* m_actBullets = nullptr;
};

} // namespace gmide

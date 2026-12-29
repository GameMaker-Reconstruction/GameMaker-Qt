#pragma once

#include "core/AppSettings.h"
#include "core/ProjectModel.h"

#include <QDialog>

class QAction;
class QLabel;
class QLineEdit;
class QRadioButton;
class QToolBar;
class QToolButton;

namespace gmide {

class CodeEditorWidget;
class CodeSearchPanel;
class VclTitleBar;
class VclWindowBorderController;

// 1:1 recreation of GMS 1.4 / GM 8.1 TCodeForm:
// Used for DnD 603 Execute Code actions (with Applies To: Self/Other/Object),
// Room/Instance creation code, and Trigger condition code.
class CodeActionEditorForm : public QDialog {
    Q_OBJECT
public:
    CodeActionEditorForm(const QString& title,
                         const QString& initialCode,
                         const QString& initialWhoName,
                         bool showAppliesTo,
                         const Project* project,
                         const AppSettings& settings,
                         QWidget* parent = nullptr);

    QString resultCode() const;
    QString resultWhoName() const;

protected:
    void paintEvent(QPaintEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private slots:
    void onAcceptAndClose();
    void onLoadFromFile();
    void onSaveToFile();
    void onCheckSyntax();
    void onToggleFindPanel();
    void onChooseObjectPopup();
    void onUpdateCursorStatus();
    void onCalltipChanged(const QString& signature, int activeArg);

private:
    const Project* m_project = nullptr;
    AppSettings m_settings;
    bool m_showAppliesTo = true;
    bool m_dirty = false;
    bool m_accepted = false;

    VclTitleBar* m_titleBar = nullptr;
    VclWindowBorderController* m_borderCtrl = nullptr;

    QToolBar* m_toolBar = nullptr;
    QAction* m_actFind = nullptr;
    QAction* m_actComplete = nullptr;

    QRadioButton* m_whoSelf = nullptr;
    QRadioButton* m_whoOther = nullptr;
    QRadioButton* m_whoObject = nullptr;
    QLineEdit* m_whoNameEdit = nullptr;
    QToolButton* m_whoMenuBtn = nullptr;

    CodeEditorWidget* m_editor = nullptr;
    CodeSearchPanel* m_searchPanel = nullptr;
    QLabel* m_posLabel = nullptr;
    QLabel* m_calltipLabel = nullptr;
};

} // namespace gmide

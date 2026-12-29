#pragma once

#include "core/ActionLibrary.h"
#include "core/AppSettings.h"
#include "core/ProjectModel.h"

#include <QDialog>
#include <QVector>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QToolButton;

namespace gmide {

class VclTitleBar;
class VclWindowBorderController;

// 1:1 recreation of GMS 1.4 / GM 8.1 TActionForm (dynamic DnD action parameters dialog).
// Handles both standard argument rows (expressions, strings, bools, pipe-delimited menus,
// colors, and project resource pickers) and the 3x3 directional MotionBox (interfaceKind == 2).
class ActionParamsDialog : public QDialog {
    Q_OBJECT
public:
    ActionParamsDialog(const ActionData& action,
                       const Project* project,
                       QWidget* parent = nullptr);

    ActionData resultAction() const { return m_working; }

    // Unified entry point: dispatches 603 -> CodeActionEditorForm, parameterless block actions
    // -> immediate accept, all others -> ActionParamsDialog.
    static bool editAction(ActionData& inOutAction,
                           const Project* project,
                           const AppSettings& settings,
                           QWidget* parent);

protected:
    void paintEvent(QPaintEvent* event) override;

private slots:
    void onAccept();

private:
    struct ArgRow {
        int type = 0;
        QLineEdit* edit = nullptr;
        QComboBox* combo = nullptr;
        QPushButton* colorBtn = nullptr;
        quint32 colorValue = 0;
    };

    ActionData m_working;
    const Project* m_project = nullptr;
    const ActionDef* m_def = nullptr;
    bool m_isMotionBox = false;

    VclTitleBar* m_titleBar = nullptr;
    VclWindowBorderController* m_borderCtrl = nullptr;

    QRadioButton* m_whoSelf = nullptr;
    QRadioButton* m_whoOther = nullptr;
    QRadioButton* m_whoObject = nullptr;
    QLineEdit* m_whoNameEdit = nullptr;

    QPushButton* m_motionBtns[9] = {};
    QLineEdit* m_motionSpeedEdit = nullptr;

    QVector<ArgRow> m_rows;
    QCheckBox* m_relativeCheck = nullptr;
    QCheckBox* m_notCheck = nullptr;
};

} // namespace gmide

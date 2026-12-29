#pragma once

#include "core/AppSettings.h"
#include "core/ProjectModel.h"

#include <QDialog>

class QLineEdit;
class QListWidget;
class QRadioButton;

namespace gmide {

class CodeEditorWidget;
class VclTitleBar;
class VclWindowBorderController;

// 1:1 recreation of GM 8.1 TTriggerForm ("Triggers", 812x432).
class TriggerEditorDialog : public QDialog {
    Q_OBJECT
public:
    TriggerEditorDialog(const Project& project,
                        const AppSettings& settings,
                        const QString& initialTriggerName = QString(),
                        QWidget* parent = nullptr);

    const SlotList<TriggerResource>& resultTriggers() const { return m_working; }

protected:
    void paintEvent(QPaintEvent* event) override;

private slots:
    void onSelectionChanged(int row);
    void onAddTrigger();
    void onDeleteTrigger();
    void onClearTriggers();
    void onLoadTriggers();
    void onSaveTriggers();
    void onOpenCodeEditor();
    void onAccept();

private:
    void saveCurrentToWorking();
    void refreshList(int selectRow = -1);

    const Project& m_project;
    AppSettings m_settings;
    SlotList<TriggerResource> m_working;
    QVector<int> m_rowToSlot;
    int m_currentRow = -1;
    bool m_updating = false;

    VclTitleBar* m_titleBar = nullptr;
    VclWindowBorderController* m_borderCtrl = nullptr;

    QListWidget* m_triggerList = nullptr;
    QLineEdit* m_nameEdit = nullptr;
    CodeEditorWidget* m_conditionEdit = nullptr;
    QRadioButton* m_momentBegin = nullptr;
    QRadioButton* m_momentMiddle = nullptr;
    QRadioButton* m_momentEnd = nullptr;
    QLineEdit* m_constNameEdit = nullptr;
};

} // namespace gmide

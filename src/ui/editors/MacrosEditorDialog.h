#pragma once

#include "core/ProjectModel.h"
#include "skin/VclWindowFrame.h"

class QGroupBox;
class QPushButton;
class QTableWidget;

namespace gmide {

// Exact 1:1 recreation of GMS 1.4 / GM 8.1 TConstantForm
// ("User-Defined Macros: All Configurations" / "Constants", 417x444 client).
class MacrosEditorDialog : public VclDialog {
    Q_OBJECT
public:
    MacrosEditorDialog(const QVector<MacroEntry>& macros,
                       ProjectDialect dialect,
                       QWidget* parent = nullptr,
                       const QString& scopeTitle = QString());

    QVector<MacroEntry> resultMacros() const;

protected:
    void resizeEvent(QResizeEvent* event) override;

private slots:
    void onAddRow();
    void onInsertRow();
    void onDeleteRow();
    void onClearRows();
    void onMoveUp();
    void onMoveDown();
    void onSortRows();
    void onLoadFromFile();
    void onSaveToFile();

private:
    void updateLayoutGeometry();

    QGroupBox* m_groupBox = nullptr;
    QTableWidget* m_table = nullptr;
    QPushButton* m_btnInsert = nullptr;
    QPushButton* m_btnAdd = nullptr;
    QPushButton* m_btnDelete = nullptr;
    QPushButton* m_btnClear = nullptr;
    QPushButton* m_btnUp = nullptr;
    QPushButton* m_btnDown = nullptr;
    QPushButton* m_btnSort = nullptr;
    QPushButton* m_btnLoad = nullptr;
    QPushButton* m_btnSave = nullptr;
    QPushButton* m_okBtn = nullptr;
    QPushButton* m_cancelBtn = nullptr;
};

} // namespace gmide

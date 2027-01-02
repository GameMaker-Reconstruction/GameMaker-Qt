#pragma once

#include "core/KeyBindingsManager.h"
#include "skin/VclWindowFrame.h"

#include <QVector>

class QTableWidget;
class QTabWidget;

namespace gmide {

// Exact 1:1 recreation of GMS 1.4 "GameMaker:Studio Key Bindings" (TKeyBinds, 691x516).
// Allows customizing both Key shortcuts (type 0) and Anchor mnemonics (type 0 & 1),
// plus Import / Export (official GMS 1.4 KeyBindings.xml) and Defaults reset.
class KeyBindingsDialog : public VclDialog {
    Q_OBJECT
public:
    explicit KeyBindingsDialog(QWidget* parent = nullptr);

private slots:
    void onImportClicked();
    void onExportClicked();
    void onDefaultsClicked();
    void onOkClicked();

private:
    void rebuildTabs(int selectTabIndex = 0);
    QTableWidget* createSectionTable(int sectionIdx);
    void refreshRowDisplay(QTableWidget* table, int sectionIdx, int row);

    void showKeyPopupMenu(QTableWidget* table, int sectionIdx, int row, const QPoint& globalPos);
    void showAnchorPopupMenu(QTableWidget* table, int sectionIdx, int row, const QPoint& globalPos);
    void promptCustomKey(QTableWidget* table, int sectionIdx, int row);
    void setEntryKey(QTableWidget* table, int sectionIdx, int row, const QString& keyStr, int vkWord);
    void setEntryAnchor(QTableWidget* table, int sectionIdx, int row, const QString& anchor);

    bool eventFilter(QObject* watched, QEvent* event) override;

    QVector<KeyBindingSection> m_working;
    QTabWidget* m_tabs = nullptr;
    QVector<QTableWidget*> m_tables;
};

} // namespace gmide

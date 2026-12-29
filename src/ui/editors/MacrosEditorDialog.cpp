#include "ui/editors/MacrosEditorDialog.h"
#include "skin/SkinManager.h"

#include <QFile>
#include <QFileDialog>
#include <QGroupBox>
#include <QHeaderView>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QTextStream>
#include <algorithm>

namespace gmide {

namespace {

// Authentic Delphi TValueListEditor cell renderer matching GMS 1.4 User-Defined Macros:
//   - Light #DDDDDD cells with crisp #F0F0F0 gridlines and black text
//   - Focused/selected cell turns pure #FFFFFF with tight #0078D7 blue text selection highlight
class ValueListCellDelegate : public QStyledItemDelegate {
public:
    explicit ValueListCellDelegate(QObject* parent = nullptr) : QStyledItemDelegate(parent) {}

    void paint(QPainter* painter,
               const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);

        painter->save();
        const bool selected = (opt.state & QStyle::State_Selected);
        painter->fillRect(opt.rect, selected ? QColor(255, 255, 255) : QColor(221, 221, 221));

        painter->setFont(SkinManager::uiFont());
        painter->setPen(QColor(0, 0, 0));
        painter->drawText(opt.rect.adjusted(2, 0, -2, 0), Qt::AlignVCenter | Qt::AlignLeft, opt.text);
        painter->restore();
    }

    QWidget* createEditor(QWidget* parent,
                          const QStyleOptionViewItem& /*option*/,
                          const QModelIndex& /*index*/) const override {
        auto* ed = new QLineEdit(parent);
        ed->setFont(SkinManager::uiFont());
        ed->setStyleSheet(QStringLiteral(
            "QLineEdit { background-color: #FFFFFF; color: #000000; border: none; padding: 0px 2px; "
            "selection-background-color: #0078D7; selection-color: #FFFFFF; }"));
        return ed;
    }
};

} // namespace

// ============================================================================
// Exact 1:1 GMS 1.4 / GM 8.1 TConstantForm (417x444 client)
// ============================================================================
MacrosEditorDialog::MacrosEditorDialog(const QVector<MacroEntry>& macros,
                                       ProjectDialect dialect,
                                       QWidget* parent,
                                       const QString& scopeTitle)
    : VclDialog(parent, VclTitleBar::AllButtons, true) {
    const bool isGms = (dialect == ProjectDialect::GMS14);
    if (isGms && !scopeTitle.isEmpty()) {
        setWindowTitle(tr("User-Defined Macros: %1").arg(scopeTitle));
    } else {
        setWindowTitle(isGms ? tr("User-Defined Macros") : tr("Constants"));
    }

    const bool dark = SkinManager::instance().isDarkSkin();
    const int padW = dark ? 8 : 0;
    const int padH = dark ? 34 : 0;
    setMinimumSize(417 + padW, 300 + padH);
    resize(417 + padW, 444 + padH);

    auto* body = contentWidget();
    auto& skin = SkinManager::instance();

    m_groupBox = new QGroupBox(body);

    m_table = new QTableWidget(macros.size(), 2, m_groupBox);
    m_table->setHorizontalHeaderLabels({tr("Name"), tr("Value")});
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setDefaultSectionSize(19);
    m_table->verticalHeader()->setMinimumSectionSize(19);
    m_table->horizontalHeader()->setFixedHeight(19);
    m_table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_table->horizontalHeader()->setHighlightSections(false);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setColumnWidth(0, 111);
    m_table->setSelectionBehavior(QAbstractItemView::SelectItems);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::CurrentChanged |
                             QAbstractItemView::SelectedClicked |
                             QAbstractItemView::DoubleClicked |
                             QAbstractItemView::EditKeyPressed |
                             QAbstractItemView::AnyKeyPressed);
    m_table->setShowGrid(true);
    m_table->setItemDelegate(new ValueListCellDelegate(m_table));
    m_table->setStyleSheet(QStringLiteral(
        "QTableWidget {"
        "  background-color: #DDDDDD;"
        "  color: #000000;"
        "  gridline-color: #F0F0F0;"
        "  border: 1px solid #ACA899;"
        "  outline: none;"
        "}"
        "QTableWidget::viewport {"
        "  background-color: #DDDDDD;"
        "}"
        "QHeaderView::section {"
        "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #DDDDDD, stop:1 #FDFDFD);"
        "  color: #000000;"
        "  border: none;"
        "  border-right: 1px solid #C0C0C0;"
        "  border-bottom: 1px solid #C0C0C0;"
        "  padding: 0px 3px;"
        "}"));

    for (int i = 0; i < macros.size(); ++i) {
        m_table->setItem(i, 0, new QTableWidgetItem(macros[i].name));
        m_table->setItem(i, 1, new QTableWidgetItem(macros[i].value));
    }
    if (macros.size() > 0) {
        m_table->setCurrentCell(0, 0);
    }

    auto mkBtn = [&](const QString& glyph, const QString& cap) {
        auto* b = new QPushButton(skin.dfmGlyph(glyph), cap, m_groupBox);
        b->setIconSize(QSize(16, 16));
        return b;
    };

    m_btnInsert = mkBtn(QStringLiteral("TConstantForm_ConstantForm_TGroupBox_GroupBox7_TBitBtn_InsertConstantBtn_Glyph_Data.png"), tr("&Insert"));
    m_btnAdd    = mkBtn(QStringLiteral("TConstantForm_ConstantForm_TGroupBox_GroupBox7_TBitBtn_AddConstantBtn_Glyph_Data.png"),    tr("&Add"));
    m_btnDelete = mkBtn(QStringLiteral("TConstantForm_ConstantForm_TGroupBox_GroupBox7_TBitBtn_DeleteConstantBtn_Glyph_Data.png"), tr("&Delete"));
    m_btnClear  = mkBtn(QStringLiteral("TConstantForm_ConstantForm_TGroupBox_GroupBox7_TBitBtn_ClearConstantBtn_Glyph_Data.png"),  tr("&Clear"));
    m_btnUp     = mkBtn(QStringLiteral("TConstantForm_ConstantForm_TGroupBox_GroupBox7_TBitBtn_UpConstantBtn_Glyph_Data.png"),     tr("&Up"));
    m_btnDown   = mkBtn(QStringLiteral("TConstantForm_ConstantForm_TGroupBox_GroupBox7_TBitBtn_DownConstantBtn_Glyph_Data.png"),   tr("Do&wn"));
    m_btnSort   = new QPushButton(
        skin.isDarkSkin()
            ? skin.toolbarIcon(82)
            : skin.dfmGlyph(QStringLiteral("TConstantForm_ConstantForm_TGroupBox_GroupBox7_TBitBtn_SortConstantBtn_Glyph_Data.png")),
        tr("&Sort"), m_groupBox);
    m_btnSort->setIconSize(QSize(16, 16));
    m_btnLoad   = mkBtn(QStringLiteral("TConstantForm_ConstantForm_TGroupBox_GroupBox7_TBitBtn_LoadBtn_Glyph_Data.png"),           tr("&Load"));
    m_btnSave   = mkBtn(QStringLiteral("TConstantForm_ConstantForm_TGroupBox_GroupBox7_TBitBtn_SaveBtn_Glyph_Data.png"),           tr("Sa&ve"));

    // Bottom OK (green checkmark) & Cancel (authentic TConstantForm red X glyph)
    m_okBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TConstantForm_ConstantForm_TBitBtn_OKBtn_Glyph_Data.png")),
        tr("&OK"), body);
    m_okBtn->setIconSize(QSize(16, 16));
    m_okBtn->setDefault(true);

    m_cancelBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TConstantForm_ConstantForm_TBitBtn_CancelButton_Glyph_Data.png"), false),
        tr("&Cancel"), body);
    m_cancelBtn->setIconSize(QSize(16, 16));

    connect(m_btnAdd, &QPushButton::clicked, this, &MacrosEditorDialog::onAddRow);
    connect(m_btnInsert, &QPushButton::clicked, this, &MacrosEditorDialog::onInsertRow);
    connect(m_btnDelete, &QPushButton::clicked, this, &MacrosEditorDialog::onDeleteRow);
    connect(m_btnClear, &QPushButton::clicked, this, &MacrosEditorDialog::onClearRows);
    connect(m_btnUp, &QPushButton::clicked, this, &MacrosEditorDialog::onMoveUp);
    connect(m_btnDown, &QPushButton::clicked, this, &MacrosEditorDialog::onMoveDown);
    connect(m_btnSort, &QPushButton::clicked, this, &MacrosEditorDialog::onSortRows);
    connect(m_btnLoad, &QPushButton::clicked, this, &MacrosEditorDialog::onLoadFromFile);
    connect(m_btnSave, &QPushButton::clicked, this, &MacrosEditorDialog::onSaveToFile);
    connect(m_okBtn, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    updateLayoutGeometry();
}

void MacrosEditorDialog::resizeEvent(QResizeEvent* event) {
    VclDialog::resizeEvent(event);
    updateLayoutGeometry();
}

void MacrosEditorDialog::updateLayoutGeometry() {
    auto* body = contentWidget();
    if (!body || !m_groupBox) return;

    const int w = qMax(417, body->width());
    const int h = qMax(300, body->height());

    // Exact TConstantForm.json anchors (default 417x444 -> GroupBox7 8,8,401,396)
    const int gw = w - 16;
    const int gh = h - 48;
    m_groupBox->setGeometry(8, 8, gw, gh);

    m_table->setGeometry(8, 12, gw - 16, gh - 88);

    const int y1 = gh - 68;
    const int y2 = gh - 37;
    m_btnInsert->setGeometry(8,   y1, 65, 25);
    m_btnDelete->setGeometry(88,  y1, 65, 25);
    m_btnUp->setGeometry    (168, y1, 65, 25);
    m_btnSort->setGeometry  (248, y1, 65, 25);
    m_btnLoad->setGeometry  (328, y1, 65, 25);

    m_btnAdd->setGeometry   (8,   y2, 65, 25);
    m_btnClear->setGeometry (88,  y2, 65, 25);
    m_btnDown->setGeometry  (168, y2, 65, 25);
    m_btnSave->setGeometry  (328, y2, 65, 25);

    const int okY = h - 34;
    m_okBtn->setGeometry(16, okY, 83, 25);
    m_cancelBtn->setGeometry(w - 99, okY, 83, 25);
}

QVector<MacroEntry> MacrosEditorDialog::resultMacros() const {
    QVector<MacroEntry> out;
    out.reserve(m_table->rowCount());
    for (int r = 0; r < m_table->rowCount(); ++r) {
        const QString name = m_table->item(r, 0) ? m_table->item(r, 0)->text().trimmed() : QString();
        const QString val = m_table->item(r, 1) ? m_table->item(r, 1)->text() : QString();
        if (!name.isEmpty()) {
            out.append({name, val});
        }
    }
    return out;
}

void MacrosEditorDialog::onAddRow() {
    const int r = m_table->rowCount();
    m_table->insertRow(r);
    m_table->setItem(r, 0, new QTableWidgetItem(QString()));
    m_table->setItem(r, 1, new QTableWidgetItem(QString()));
    m_table->setCurrentCell(r, 0);
    m_table->editItem(m_table->item(r, 0));
}

void MacrosEditorDialog::onInsertRow() {
    int r = m_table->currentRow();
    if (r < 0) r = 0;
    m_table->insertRow(r);
    m_table->setItem(r, 0, new QTableWidgetItem(QString()));
    m_table->setItem(r, 1, new QTableWidgetItem(QString()));
    m_table->setCurrentCell(r, 0);
    m_table->editItem(m_table->item(r, 0));
}

void MacrosEditorDialog::onDeleteRow() {
    const int r = m_table->currentRow();
    if (r >= 0) m_table->removeRow(r);
}

void MacrosEditorDialog::onClearRows() {
    if (m_table->rowCount() == 0) return;
    if (VclMessageBox::question(this, tr("Confirm"), tr("Clear all entries?")) == QMessageBox::Yes) {
        m_table->setRowCount(0);
    }
}

void MacrosEditorDialog::onMoveUp() {
    const int r = m_table->currentRow();
    if (r <= 0) return;
    const int col = qMax(0, m_table->currentColumn());
    for (int c = 0; c < 2; ++c) {
        const QString a = m_table->item(r - 1, c) ? m_table->item(r - 1, c)->text() : QString();
        const QString b = m_table->item(r, c) ? m_table->item(r, c)->text() : QString();
        m_table->setItem(r - 1, c, new QTableWidgetItem(b));
        m_table->setItem(r, c, new QTableWidgetItem(a));
    }
    m_table->setCurrentCell(r - 1, col);
}

void MacrosEditorDialog::onMoveDown() {
    const int r = m_table->currentRow();
    if (r < 0 || r + 1 >= m_table->rowCount()) return;
    const int col = qMax(0, m_table->currentColumn());
    for (int c = 0; c < 2; ++c) {
        const QString a = m_table->item(r + 1, c) ? m_table->item(r + 1, c)->text() : QString();
        const QString b = m_table->item(r, c) ? m_table->item(r, c)->text() : QString();
        m_table->setItem(r + 1, c, new QTableWidgetItem(b));
        m_table->setItem(r, c, new QTableWidgetItem(a));
    }
    m_table->setCurrentCell(r + 1, col);
}

void MacrosEditorDialog::onSortRows() {
    QVector<MacroEntry> list = resultMacros();
    std::sort(list.begin(), list.end(), [](const MacroEntry& a, const MacroEntry& b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    m_table->setRowCount(list.size());
    for (int i = 0; i < list.size(); ++i) {
        m_table->setItem(i, 0, new QTableWidgetItem(list[i].name));
        m_table->setItem(i, 1, new QTableWidgetItem(list[i].value));
    }
}

void MacrosEditorDialog::onLoadFromFile() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Load Macros"), QString(), tr("Text Files (*.txt);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return;
    QTextStream ts(&f);
    while (!ts.atEnd()) {
        const QString line = ts.readLine();
        const int eq = line.indexOf(QLatin1Char('='));
        if (eq > 0) {
            const int r = m_table->rowCount();
            m_table->insertRow(r);
            m_table->setItem(r, 0, new QTableWidgetItem(line.left(eq).trimmed()));
            m_table->setItem(r, 1, new QTableWidgetItem(line.mid(eq + 1)));
        }
    }
}

void MacrosEditorDialog::onSaveToFile() {
    const QString path = QFileDialog::getSaveFileName(this, tr("Save Macros"), QStringLiteral("macros.txt"), tr("Text Files (*.txt);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return;
    QTextStream ts(&f);
    for (const auto& m : resultMacros()) {
        ts << m.name << '=' << m.value << '\n';
    }
}

} // namespace gmide

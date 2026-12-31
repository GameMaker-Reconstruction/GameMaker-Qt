#include "ui/editors/TriggerEditorDialog.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"
#include "ui/code/CodeEditorWidget.h"
#include "ui/editors/CodeActionEditorForm.h"

#include <QFile>
#include <QFileDialog>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QTextStream>
#include <QVBoxLayout>

namespace gmide {

TriggerEditorDialog::TriggerEditorDialog(const Project& project,
                                         const AppSettings& settings,
                                         const QString& initialTriggerName,
                                         QWidget* parent)
    : QDialog(parent), m_project(project), m_settings(settings), m_working(project.triggers) {
    setWindowTitle(tr("Triggers"));
    setWindowIcon(SkinManager::instance().appIcon());

    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    // Exact GM 8.1 TTriggerForm.json ClientWidth=581, ClientHeight=418 (+ VCLSkin chrome)
    resize(581 + (dark ? 8 : 0), 418 + (dark ? 34 : 0));
    setMinimumSize(581 + (dark ? 8 : 0), 418 + (dark ? 34 : 0));

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_titleBar = new VclTitleBar(this, VclTitleBar::CloseOnly, false, this);
    outer->addWidget(m_titleBar, 0);

    auto* body = new QWidget(this);
    auto* lay = new QHBoxLayout(body);
    lay->setContentsMargins(8, 8, 8, 8);
    lay->setSpacing(12);

    // --- Left column (exact 161px width matching TTriggerForm.json) ---
    auto* leftCol = new QWidget(body);
    leftCol->setFixedWidth(161);
    auto* lLay = new QVBoxLayout(leftCol);
    lLay->setContentsMargins(0, 0, 0, 0);
    lLay->setSpacing(0);

    m_triggerList = new QListWidget(leftCol);
    lLay->addWidget(m_triggerList, 1);

    auto* leftBtns = new QWidget(leftCol);
    leftBtns->setFixedSize(161, 147);
    auto* addBtn   = new QPushButton(skin.dfmGlyph(QStringLiteral("TTriggerForm_TriggerForm_TBitBtn_AddBtn_Glyph_Data.png")),    tr("&Add"),    leftBtns); addBtn->setGeometry(0, 6, 73, 25);
    auto* delBtn   = new QPushButton(skin.dfmGlyph(QStringLiteral("TTriggerForm_TriggerForm_TBitBtn_DeleteBtn_Glyph_Data.png")), tr("&Delete"), leftBtns); delBtn->setGeometry(88, 6, 73, 25);
    auto* loadBtn  = new QPushButton(skin.dfmGlyph(QStringLiteral("TTriggerForm_TriggerForm_TBitBtn_LoadBtn_Glyph_Data.png")),   tr("&Load"),   leftBtns); loadBtn->setGeometry(0, 45, 73, 25);
    auto* saveBtn  = new QPushButton(skin.dfmGlyph(QStringLiteral("TTriggerForm_TriggerForm_TBitBtn_SaveBtn_Glyph_Data.png")),   tr("&Save"),   leftBtns); saveBtn->setGeometry(88, 45, 73, 25);
    auto* clearBtn = new QPushButton(skin.dfmGlyph(QStringLiteral("TTriggerForm_TriggerForm_TBitBtn_ClearBtn_Glyph_Data.png")),  tr("&Clear"),  leftBtns); clearBtn->setGeometry(0, 82, 73, 25);
    auto* okBtn    = new QPushButton(skin.dfmGlyph(QStringLiteral("TTriggerForm_TriggerForm_TBitBtn_OKBtn_Glyph_Data.png")),     tr("&OK"),     leftBtns); okBtn->setGeometry(44, 120, 75, 25);
    lLay->addWidget(leftBtns, 0);
    lay->addWidget(leftCol, 0);

    // --- Right TriggerGroup (exact TTriggerForm.json 389x402 proportions) ---
    auto* grp = new QGroupBox(body);
    auto* gLay = new QVBoxLayout(grp);
    gLay->setContentsMargins(14, 12, 14, 10);
    gLay->setSpacing(4);

    auto* nameLbl = new QLabel(tr("&Name:"), grp);
    m_nameEdit = new QLineEdit(grp);
    m_nameEdit->setFixedSize(169, 21);
    nameLbl->setBuddy(m_nameEdit);
    gLay->addWidget(nameLbl);
    gLay->addWidget(m_nameEdit);
    gLay->addSpacing(4);

    auto* condLbl = new QLabel(tr("&Condition:"), grp);
    m_conditionEdit = new CodeEditorWidget(grp);
    m_conditionEdit->configure(settings, project.dialect, CodeLanguage::Gml, &project);
    condLbl->setBuddy(m_conditionEdit);
    gLay->addWidget(condLbl);
    gLay->addWidget(m_conditionEdit, 1);

    auto* codeBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TTriggerForm_TriggerForm_TGroupBox_TriggerGroup_TBitBtn_CodeEditorBtn_Glyph_Data.png")),
        tr("&Use code editor"), grp);
    codeBtn->setFixedSize(121, 25);
    gLay->addWidget(codeBtn, 0, Qt::AlignRight);

    gLay->addWidget(new QLabel(tr("Moment of checking:"), grp));
    auto* momRow = new QHBoxLayout();
    momRow->setSpacing(14);
    m_momentBegin = new QRadioButton(tr("&Begin of step"), grp);
    m_momentMiddle = new QRadioButton(tr("&Middle of step"), grp);
    m_momentEnd = new QRadioButton(tr("&End of step"), grp);
    momRow->addWidget(m_momentBegin);
    momRow->addWidget(m_momentMiddle);
    momRow->addWidget(m_momentEnd);
    momRow->addStretch(1);
    gLay->addLayout(momRow);
    gLay->addSpacing(4);

    auto* constLbl = new QLabel(tr("Co&nstant name:"), grp);
    m_constNameEdit = new QLineEdit(grp);
    m_constNameEdit->setFixedSize(169, 21);
    constLbl->setBuddy(m_constNameEdit);
    gLay->addWidget(constLbl);
    gLay->addWidget(m_constNameEdit);

    lay->addWidget(grp, 1);
    outer->addWidget(body, 1);

    connect(m_triggerList, &QListWidget::currentRowChanged, this, &TriggerEditorDialog::onSelectionChanged);
    connect(addBtn, &QPushButton::clicked, this, &TriggerEditorDialog::onAddTrigger);
    connect(delBtn, &QPushButton::clicked, this, &TriggerEditorDialog::onDeleteTrigger);
    connect(clearBtn, &QPushButton::clicked, this, &TriggerEditorDialog::onClearTriggers);
    connect(loadBtn, &QPushButton::clicked, this, &TriggerEditorDialog::onLoadTriggers);
    connect(saveBtn, &QPushButton::clicked, this, &TriggerEditorDialog::onSaveTriggers);
    connect(codeBtn, &QPushButton::clicked, this, &TriggerEditorDialog::onOpenCodeEditor);
    connect(okBtn, &QPushButton::clicked, this, &TriggerEditorDialog::onAccept);

    connect(m_nameEdit, &QLineEdit::textEdited, this, [this](const QString& txt) {
        if (!m_updating && m_currentRow >= 0 && m_currentRow < m_triggerList->count()) {
            m_triggerList->item(m_currentRow)->setText(txt);
        }
    });

    int initialRow = 0;
    refreshList(-1);
    if (!initialTriggerName.isEmpty()) {
        for (int i = 0; i < m_triggerList->count(); ++i) {
            if (m_triggerList->item(i)->text() == initialTriggerName) {
                initialRow = i;
                break;
            }
        }
    }
    if (m_triggerList->count() > 0) {
        m_triggerList->setCurrentRow(initialRow);
    }

    m_borderCtrl = new VclWindowBorderController(this, m_titleBar, true, this);
    m_borderCtrl->applyCurrentSkin();
}

void TriggerEditorDialog::saveCurrentToWorking() {
    if (m_currentRow < 0 || m_currentRow >= m_rowToSlot.size()) return;
    if (auto* t = m_working.atSlot(m_rowToSlot[m_currentRow])) {
        t->name = m_nameEdit->text().trimmed();
        t->condition = m_conditionEdit->toPlainText();
        m_working.rebuildNameIndex();
        t->constantName = m_constNameEdit->text().trimmed();
        // GM8 momentKind: 0=Middle/Step, 1=Begin Step, 2=End Step
        if (m_momentBegin->isChecked()) t->momentKind = 1;
        else if (m_momentEnd->isChecked()) t->momentKind = 2;
        else t->momentKind = 0;
    }
}

void TriggerEditorDialog::refreshList(int selectRow) {
    m_updating = true;
    m_triggerList->clear();
    m_rowToSlot.clear();
    for (int i = 0; i < m_working.slotCount(); ++i) {
        if (const auto* t = m_working.atSlot(i)) {
            m_rowToSlot.append(i);
            m_triggerList->addItem(t->name);
        }
    }
    m_updating = false;

    const bool hasAny = !m_rowToSlot.isEmpty();
    m_nameEdit->setEnabled(hasAny);
    m_conditionEdit->setEnabled(hasAny);
    m_constNameEdit->setEnabled(hasAny);
    m_momentBegin->setEnabled(hasAny);
    m_momentMiddle->setEnabled(hasAny);
    m_momentEnd->setEnabled(hasAny);

    if (!hasAny) {
        m_currentRow = -1;
        m_nameEdit->clear();
        m_conditionEdit->clear();
        m_constNameEdit->clear();
        return;
    }
    if (selectRow >= 0) {
        const int target = qBound(0, selectRow, m_triggerList->count() - 1);
        m_triggerList->setCurrentRow(target);
        onSelectionChanged(target);
    }
}

void TriggerEditorDialog::onSelectionChanged(int row) {
    if (m_updating) return;
    saveCurrentToWorking();
    m_currentRow = row;
    if (row < 0 || row >= m_rowToSlot.size()) return;
    if (const auto* t = m_working.atSlot(m_rowToSlot[row])) {
        m_updating = true;
        m_nameEdit->setText(t->name);
        m_conditionEdit->setPlainText(stripSingleTrailingNewline(t->condition));
        m_constNameEdit->setText(t->constantName);
        m_momentBegin->setChecked(t->momentKind == 1);
        m_momentMiddle->setChecked(t->momentKind == 0);
        m_momentEnd->setChecked(t->momentKind == 2);
        m_updating = false;
    }
}

void TriggerEditorDialog::onAddTrigger() {
    saveCurrentToWorking();
    TriggerResource t;
    t.name = QStringLiteral("trigger_%1").arg(m_working.activeCount());
    t.constantName = t.name.toUpper();
    t.momentKind = 0;
    m_working.append(std::move(t));
    refreshList(m_rowToSlot.size());
}

void TriggerEditorDialog::onDeleteTrigger() {
    if (m_currentRow < 0 || m_currentRow >= m_rowToSlot.size()) return;
    m_working.clearSlot(m_rowToSlot[m_currentRow]);
    const int next = m_currentRow;
    m_currentRow = -1;
    refreshList(next);
}

void TriggerEditorDialog::onClearTriggers() {
    if (m_rowToSlot.isEmpty()) return;
    if (VclMessageBox::question(this, tr("Clear Triggers"), tr("Delete all triggers?")) != QMessageBox::Yes) return;
    m_working.clear();
    m_currentRow = -1;
    refreshList(-1);
}

void TriggerEditorDialog::onLoadTriggers() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Load Triggers"), QString(), tr("Trigger Files (*.gmtrg *.txt);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return;
    saveCurrentToWorking();
    QTextStream ts(&f);
    while (!ts.atEnd()) {
        const QString line = ts.readLine();
        const QStringList parts = line.split(QLatin1Char('\t'));
        if (parts.size() >= 4) {
            TriggerResource trRes;
            trRes.name = parts[0];
            trRes.constantName = parts[1];
            trRes.momentKind = parts[2].toInt();
            trRes.condition = parts[3];
            m_working.append(std::move(trRes));
        }
    }
    refreshList(0);
}

void TriggerEditorDialog::onSaveTriggers() {
    saveCurrentToWorking();
    const QString path = QFileDialog::getSaveFileName(this, tr("Save Triggers"), QStringLiteral("triggers.txt"), tr("Text Files (*.txt);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return;
    QTextStream ts(&f);
    for (int i = 0; i < m_working.slotCount(); ++i) {
        if (const auto* t = m_working.atSlot(i)) {
            QString cond = t->condition;
            cond.replace(QLatin1Char('\n'), QLatin1Char(' '));
            ts << t->name << '\t' << t->constantName << '\t' << t->momentKind << '\t' << cond << '\n';
        }
    }
}

void TriggerEditorDialog::onOpenCodeEditor() {
    if (m_currentRow < 0) return;
    QString code = m_conditionEdit->toPlainText();
    QString who;
    if (CodeActionEditorForm::editModal(tr("Trigger Condition: %1").arg(m_nameEdit->text()),
                                        code, who, false, &m_project, m_settings, this)) {
        m_conditionEdit->setPlainText(stripSingleTrailingNewline(code));
    }
}

void TriggerEditorDialog::onAccept() {
    saveCurrentToWorking();
    accept();
}

void TriggerEditorDialog::paintEvent(QPaintEvent* event) {
    QDialog::paintEvent(event);
    if (m_borderCtrl) {
        QPainter p(this);
        m_borderCtrl->paintBorders(p);
    }
}

} // namespace gmide

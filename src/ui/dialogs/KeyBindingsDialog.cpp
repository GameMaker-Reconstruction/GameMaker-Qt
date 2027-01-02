#include "ui/dialogs/KeyBindingsDialog.h"
#include "skin/SkinManager.h"

#include <QAbstractItemView>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTabWidget>
#include <QVBoxLayout>

namespace gmide {

namespace {

// Exact 1:1 recreation of GMS 1.4 CustomKeyBindForm (362x96 client)
class CustomKeyBindDialog : public VclDialog {
public:
    explicit CustomKeyBindDialog(QWidget* parent = nullptr)
        : VclDialog(parent, VclTitleBar::CloseOnly, false) {
        setWindowTitle(tr("Press Custom Key Combination"));
        setProperty("gm_disableBareMnemonics", true);
        setClientFixedSize(362, 96);

        auto* body = contentWidget();
        auto* lay = new QVBoxLayout(body);
        lay->setContentsMargins(12, 12, 12, 10);
        lay->setSpacing(6);

        m_mainLabel = new QLabel(tr("Press Custom Key Combination"), body);
        m_mainLabel->setAlignment(Qt::AlignCenter);
        lay->addWidget(m_mainLabel, 1);

        auto* bottom = new QHBoxLayout();
        auto* hint = new QLabel(tr("Press any key or combo (e.g. Ctrl+Shift+S)"), body);
        hint->setStyleSheet(QStringLiteral("font-size: 10px; opacity: 0.8;"));
        auto* cancelBtn = new QPushButton(tr("Cancel"), body);
        cancelBtn->setFixedSize(68, 22);
        cancelBtn->setFocusPolicy(Qt::NoFocus);
        connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
        bottom->addWidget(hint, 1);
        bottom->addWidget(cancelBtn);
        lay->addLayout(bottom);

        setFocusPolicy(Qt::StrongFocus);
        setFocus();
    }

    QString capturedKeyString() const { return m_keyString; }
    int capturedVkWord() const { return m_vkWord; }

protected:
    bool event(QEvent* e) override {
        if (e->type() == QEvent::ShortcutOverride) {
            e->accept();
            return true;
        }
        if (e->type() == QEvent::KeyPress) {
            auto* ke = static_cast<QKeyEvent*>(e);
            if (!ke->isAutoRepeat()) {
                handleKeyPress(ke);
            }
            ke->accept();
            return true;
        }
        if (e->type() == QEvent::KeyRelease) {
            auto* ke = static_cast<QKeyEvent*>(e);
            updateModifierPreview(ke->modifiers());
            return true;
        }
        return VclDialog::event(e);
    }

private:
    void updateModifierPreview(Qt::KeyboardModifiers mods) {
        QStringList parts;
        if (mods & Qt::ControlModifier) parts.append(QStringLiteral("Ctrl"));
        if (mods & Qt::AltModifier)     parts.append(QStringLiteral("Alt"));
        if (mods & Qt::ShiftModifier)   parts.append(QStringLiteral("Shift"));
        if (parts.isEmpty()) {
            m_mainLabel->setText(tr("Press Custom Key Combination"));
        } else {
            m_mainLabel->setText(parts.join(QLatin1Char('+')) + QStringLiteral("+..."));
        }
    }

    void handleKeyPress(QKeyEvent* ke) {
        const int k = ke->key();
        if (k == Qt::Key_Control || k == Qt::Key_Shift ||
            k == Qt::Key_Alt || k == Qt::Key_Meta || k == Qt::Key_AltGr) {
            updateModifierPreview(ke->modifiers());
            return;
        }
        int vk = 0;
        const QString formatted = KeyBindingsManager::formatGmsKeyFromEvent(k, ke->modifiers(), &vk);
        if (formatted.isEmpty()) {
            return;
        }
        m_keyString = formatted;
        m_vkWord = vk;
        accept();
    }

    QLabel* m_mainLabel = nullptr;
    QString m_keyString;
    int m_vkWord = 0;
};

} // namespace

// ============================================================================
// KeyBindingsDialog (Exact GMS 1.4 TKeyBinds: 691x516 client, resizable)
// ============================================================================
KeyBindingsDialog::KeyBindingsDialog(QWidget* parent)
    : VclDialog(parent, VclTitleBar::AllButtons, true),
      m_working(KeyBindingsManager::instance().sections()) {
    setWindowTitle(tr("GameMaker:Studio Key Bindings"));
    setProperty("gm_disableBareMnemonics", true);
    resize(691, 546);
    setMinimumSize(360, 395);

    auto* body = contentWidget();
    auto* root = new QVBoxLayout(body);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(8);

    m_tabs = new QTabWidget(body);
    m_tabs->setUsesScrollButtons(true);
    root->addWidget(m_tabs, 1);

    auto* btnRow = new QHBoxLayout();
    btnRow->setSpacing(6);

    auto* importBtn = new QPushButton(tr("Import"), body);
    auto* exportBtn = new QPushButton(tr("Export"), body);
    auto* defaultsBtn = new QPushButton(tr("Defaults"), body);
    auto* okBtn = new QPushButton(tr("Ok"), body);
    auto* cancelBtn = new QPushButton(tr("Cancel"), body);

    for (auto* b : {importBtn, exportBtn, defaultsBtn, okBtn, cancelBtn}) {
        b->setFixedSize(75, 25);
    }

    btnRow->addWidget(importBtn);
    btnRow->addWidget(exportBtn);
    btnRow->addWidget(defaultsBtn);
    btnRow->addStretch(1);
    btnRow->addWidget(okBtn);
    btnRow->addWidget(cancelBtn);
    root->addLayout(btnRow);

    connect(importBtn, &QPushButton::clicked, this, &KeyBindingsDialog::onImportClicked);
    connect(exportBtn, &QPushButton::clicked, this, &KeyBindingsDialog::onExportClicked);
    connect(defaultsBtn, &QPushButton::clicked, this, &KeyBindingsDialog::onDefaultsClicked);
    connect(okBtn, &QPushButton::clicked, this, &KeyBindingsDialog::onOkClicked);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    rebuildTabs(0);
}

void KeyBindingsDialog::rebuildTabs(int selectTabIndex) {
    m_tabs->clear();
    m_tables.clear();
    m_tables.reserve(m_working.size());

    for (int s = 0; s < m_working.size(); ++s) {
        QTableWidget* table = createSectionTable(s);
        m_tables.append(table);
        const QString title = m_working[s].displayName.isEmpty()
                                  ? KeyBindingsManager::displayNameForForm(m_working[s].formId)
                                  : m_working[s].displayName;
        m_tabs->addTab(table, title);
    }

    if (selectTabIndex >= 0 && selectTabIndex < m_tabs->count()) {
        m_tabs->setCurrentIndex(selectTabIndex);
    }
}

QTableWidget* KeyBindingsDialog::createSectionTable(int sectionIdx) {
    const auto& sec = m_working[sectionIdx];
    auto* table = new QTableWidget(sec.entries.size(), 3, m_tabs);
    table->setProperty("sectionIdx", sectionIdx);
    table->setHorizontalHeaderLabels({tr("Shortcut"), tr("Key"), tr("Anchor")});
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(22);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    table->horizontalHeader()->setHighlightSections(false);
    table->horizontalHeader()->setStretchLastSection(false);
    table->setColumnWidth(0, 195);
    table->setColumnWidth(1, 195);
    table->setColumnWidth(2, 130);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setSelectionBehavior(QAbstractItemView::SelectItems);
    table->setContextMenuPolicy(Qt::CustomContextMenu);
    table->setShowGrid(true);
    table->setWordWrap(false);

    // Classic GMS 1.4 TStringGrid visual look (matching dark/light skins cleanly)
    const bool dark = SkinManager::instance().isDarkSkin();
    if (dark) {
        table->setStyleSheet(QStringLiteral(
            "QTableWidget { background-color: #FFFFFF; gridline-color: #FFFFFF; border: 1px solid #303030; color: #000000; }"
            "QTableWidget::item { padding-left: 3px; padding-right: 3px; }"
            "QTableWidget::item:selected { background-color: #D6D6D6; color: #000000; border: 1px dotted #000000; }"
            "QHeaderView::section { background-color: #7A7A7A; color: #000000; border: 1px solid #FFFFFF; "
            "  border-top: 0px; border-left: 0px; padding-left: 4px; height: 22px; font-weight: normal; }"));
    } else {
        table->setStyleSheet(QStringLiteral(
            "QTableWidget { background-color: #FFFFFF; gridline-color: #D0D0D0; border: 1px solid #7F9DB9; color: #000000; }"
            "QTableWidget::item { padding-left: 3px; padding-right: 3px; }"
            "QTableWidget::item:selected { background-color: #E5F1FB; color: #000000; border: 1px dotted #000000; }"
            "QHeaderView::section { background-color: #D4D0C8; color: #000000; border: 1px solid #FFFFFF; "
            "  border-right-color: #808080; border-bottom-color: #808080; padding-left: 4px; height: 22px; font-weight: normal; }"));
    }

    for (int r = 0; r < sec.entries.size(); ++r) {
        for (int c = 0; c < 3; ++c) {
            table->setItem(r, c, new QTableWidgetItem());
        }
        refreshRowDisplay(table, sectionIdx, r);
    }

    table->installEventFilter(this);

    auto headerHasEditableAnchor = [](const KeyBindingEntry& e) {
        if (!e.isHeader) return false;
        if (!e.anchor.trimmed().isEmpty()) return true;
        if (e.name.startsWith(QStringLiteral("Tab"))) return true;
        return false;
    };

    connect(table, &QTableWidget::customContextMenuRequested, this, [this, table, sectionIdx, headerHasEditableAnchor](const QPoint& pos) {
        QTableWidgetItem* it = table->itemAt(pos);
        if (!it) return;
        const int r = it->row();
        const int c = it->column();
        if (r < 0 || r >= m_working[sectionIdx].entries.size()) return;
        const auto& e = m_working[sectionIdx].entries[r];
        if (e.isHeader && !(c == 2 && headerHasEditableAnchor(e))) return;
        table->setCurrentCell(r, c);
        if (c == 1 && !e.isHeader && e.type == 0) {
            showKeyPopupMenu(table, sectionIdx, r, table->viewport()->mapToGlobal(pos));
        } else if (c == 2 && !e.caption.trimmed().isEmpty()) {
            showAnchorPopupMenu(table, sectionIdx, r, table->viewport()->mapToGlobal(pos));
        }
    });

    connect(table, &QTableWidget::cellDoubleClicked, this, [this, table, sectionIdx, headerHasEditableAnchor](int r, int c) {
        if (r < 0 || r >= m_working[sectionIdx].entries.size()) return;
        const auto& e = m_working[sectionIdx].entries[r];
        if (e.isHeader && !(c == 2 && headerHasEditableAnchor(e))) return;
        if (c == 1 && !e.isHeader && e.type == 0) {
            promptCustomKey(table, sectionIdx, r);
        } else if (c == 2 && !e.caption.trimmed().isEmpty()) {
            const QRect rect = table->visualItemRect(table->item(r, c));
            showAnchorPopupMenu(table, sectionIdx, r, table->viewport()->mapToGlobal(rect.bottomLeft()));
        }
    });

    return table;
}

void KeyBindingsDialog::refreshRowDisplay(QTableWidget* table, int sectionIdx, int row) {
    if (!table || sectionIdx < 0 || sectionIdx >= m_working.size()) return;
    if (row < 0 || row >= m_working[sectionIdx].entries.size()) return;

    const auto& e = m_working[sectionIdx].entries[row];
    const bool dark = SkinManager::instance().isDarkSkin();

    const QColor headerBg = dark ? QColor(122, 122, 122) : QColor(172, 172, 172);
    const QColor disabledBg = dark ? QColor(122, 122, 122) : QColor(196, 196, 196);
    const QColor labelBg = dark ? QColor(214, 214, 214) : QColor(236, 233, 216);
    const QColor cellBg = dark ? QColor(214, 214, 214) : QColor(255, 255, 255);
    const QColor textFg = QColor(0, 0, 0);

    QTableWidgetItem* c0 = table->item(row, 0);
    QTableWidgetItem* c1 = table->item(row, 1);
    QTableWidgetItem* c2 = table->item(row, 2);
    if (!c0 || !c1 || !c2) return;

    c0->setText(e.caption.trimmed());
    c1->setText(e.isHeader ? QString() : e.keyString.trimmed());
    c2->setText(e.isHeader ? QString() : e.anchor.trimmed());

    c0->setForeground(textFg);
    c1->setForeground(textFg);
    c2->setForeground(textFg);

    if (e.isHeader) {
        const bool hdrAnchorEditable = !e.anchor.trimmed().isEmpty() || e.name.startsWith(QStringLiteral("Tab"));
        c0->setBackground(headerBg);
        c1->setBackground(headerBg);
        c2->setText(hdrAnchorEditable ? e.anchor.trimmed() : QString());
        c2->setBackground(hdrAnchorEditable ? cellBg : headerBg);
        c0->setFlags(Qt::ItemIsEnabled);
        c1->setFlags(Qt::ItemIsEnabled);
        c2->setFlags(hdrAnchorEditable ? (Qt::ItemIsEnabled | Qt::ItemIsSelectable) : Qt::ItemIsEnabled);
        return;
    }

    c0->setBackground(labelBg);
    c0->setFlags(Qt::ItemIsEnabled);

    const bool keyEditable = (e.type == 0);
    c1->setBackground(keyEditable ? cellBg : disabledBg);
    c1->setFlags(keyEditable ? (Qt::ItemIsEnabled | Qt::ItemIsSelectable) : Qt::ItemIsEnabled);
    c1->setToolTip(keyEditable ? tr("Double-click for custom key, right-click for menu, Delete to clear")
                               : tr("Shortcut key not applicable for this control (use Anchor)"));

    const bool anchorEditable = !e.caption.trimmed().isEmpty();
    c2->setBackground(anchorEditable ? cellBg : disabledBg);
    c2->setFlags(anchorEditable ? (Qt::ItemIsEnabled | Qt::ItemIsSelectable) : Qt::ItemIsEnabled);
    c2->setToolTip(anchorEditable ? tr("Double-click or right-click to choose Anchor letter, or press letter directly")
                                  : QString());
}

void KeyBindingsDialog::setEntryKey(QTableWidget* table, int sectionIdx, int row,
                                    const QString& keyStr, int vkWord) {
    if (sectionIdx < 0 || sectionIdx >= m_working.size()) return;
    if (row < 0 || row >= m_working[sectionIdx].entries.size()) return;
    auto& e = m_working[sectionIdx].entries[row];
    e.keyString = keyStr;
    e.keyWord = vkWord;
    refreshRowDisplay(table, sectionIdx, row);
}

void KeyBindingsDialog::setEntryAnchor(QTableWidget* table, int sectionIdx, int row, const QString& anchor) {
    if (sectionIdx < 0 || sectionIdx >= m_working.size()) return;
    if (row < 0 || row >= m_working[sectionIdx].entries.size()) return;
    m_working[sectionIdx].entries[row].anchor = anchor;
    refreshRowDisplay(table, sectionIdx, row);
}

void KeyBindingsDialog::promptCustomKey(QTableWidget* table, int sectionIdx, int row) {
    CustomKeyBindDialog dlg(this);
    if (dlg.exec() == QDialog::Accepted && !dlg.capturedKeyString().isEmpty()) {
        setEntryKey(table, sectionIdx, row, dlg.capturedKeyString(), dlg.capturedVkWord());
    }
}

void KeyBindingsDialog::showKeyPopupMenu(QTableWidget* table, int sectionIdx, int row, const QPoint& globalPos) {
    QMenu menu(this);

    auto addBind = [&](QMenu* target, const QString& label, const QString& keyStr, int vk) {
        QAction* act = target->addAction(label);
        connect(act, &QAction::triggered, this, [this, table, sectionIdx, row, keyStr, vk]() {
            setEntryKey(table, sectionIdx, row, keyStr, vk);
        });
    };

    QAction* customAct = menu.addAction(tr("Custom Keys..."));
    connect(customAct, &QAction::triggered, this, [this, table, sectionIdx, row]() {
        promptCustomKey(table, sectionIdx, row);
    });
    QAction* clearAct = menu.addAction(tr("Clear Key"));
    connect(clearAct, &QAction::triggered, this, [this, table, sectionIdx, row]() {
        setEntryKey(table, sectionIdx, row, QString(), 0);
    });
    menu.addSeparator();

    // Function Keys (F1..F12)
    QMenu* fnMenu = menu.addMenu(tr("Function Keys"));
    for (int f = 1; f <= 12; ++f) {
        const QString ks = QStringLiteral("F%1").arg(f);
        addBind(fnMenu, ks, ks, 0x6F + f);
    }

    // Special Keys (no modifier)
    struct SpecialDef { const char* tok; int vk; };
    static constexpr SpecialDef kSpecials[] = {
        {"Ins", 0x2D}, {"Del", 0x2E}, {"BkSp", 0x08}, {"Enter", 0x0D},
        {"PgUp", 0x21}, {"PgDn", 0x22}, {"Home", 0x24}, {"End", 0x23}, {"Esc", 0x1B},
    };
    QMenu* spMenu = menu.addMenu(tr("Special Keys"));
    for (const auto& sp : kSpecials) {
        const QString tok = QString::fromLatin1(sp.tok);
        addBind(spMenu, tok, tok, sp.vk);
    }

    // Modifier combo submenus (matching exact GMS 1.4 KeyMenu categories)
    const QStringList modPrefixes = {
        QStringLiteral("Ctrl"),
        QStringLiteral("Ctrl+Shift"),
        QStringLiteral("Ctrl+Alt"),
        QStringLiteral("Alt"),
        QStringLiteral("Alt+Shift"),
        QStringLiteral("Shift"),
        QStringLiteral("Ctrl+Alt+Shift"),
    };
    for (const QString& pref : modPrefixes) {
        QMenu* sub = menu.addMenu(pref);
        for (char c = 'A'; c <= 'Z'; ++c) {
            const QString ks = pref + QLatin1Char('+') + QChar(c);
            addBind(sub, ks, ks, static_cast<int>(c));
        }
        sub->addSeparator();
        for (char d = '0'; d <= '9'; ++d) {
            const QString ks = pref + QLatin1Char('+') + QChar(d);
            addBind(sub, ks, ks, static_cast<int>(d));
        }
        sub->addSeparator();
        for (const auto& sp : kSpecials) {
            const QString ks = pref + QLatin1Char('+') + QString::fromLatin1(sp.tok);
            addBind(sub, ks, ks, sp.vk);
        }
    }

    menu.exec(globalPos);
}

void KeyBindingsDialog::showAnchorPopupMenu(QTableWidget* table, int sectionIdx, int row, const QPoint& globalPos) {
    const QString cap = m_working[sectionIdx].entries[row].caption;
    QMenu menu(this);

    QStringList seen;
    for (const QChar ch : cap) {
        if (ch.isSpace() || !ch.isLetterOrNumber()) continue;
        const QString s(ch);
        if (!seen.contains(s, Qt::CaseSensitive)) {
            seen.append(s);
            QAction* act = menu.addAction(s);
            connect(act, &QAction::triggered, this, [this, table, sectionIdx, row, s]() {
                setEntryAnchor(table, sectionIdx, row, s);
            });
        }
    }
    if (!seen.isEmpty()) {
        menu.addSeparator();
    }
    QAction* clearAct = menu.addAction(tr("Clear Key"));
    connect(clearAct, &QAction::triggered, this, [this, table, sectionIdx, row]() {
        setEntryAnchor(table, sectionIdx, row, QString());
    });

    menu.exec(globalPos);
}

bool KeyBindingsDialog::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::KeyPress) {
        if (auto* table = qobject_cast<QTableWidget*>(watched)) {
            auto* ke = static_cast<QKeyEvent*>(event);
            const int sectionIdx = table->property("sectionIdx").toInt();
            const int r = table->currentRow();
            const int c = table->currentColumn();
            if (sectionIdx >= 0 && sectionIdx < m_working.size() &&
                r >= 0 && r < m_working[sectionIdx].entries.size()) {
                const auto& e = m_working[sectionIdx].entries[r];
                const bool hdrAnchorOk = e.isHeader && (!e.anchor.trimmed().isEmpty() || e.name.startsWith(QStringLiteral("Tab")));
                if (!e.isHeader || (c == 2 && hdrAnchorOk)) {
                    if (ke->key() == Qt::Key_Delete || ke->key() == Qt::Key_Backspace) {
                        if (c == 1 && !e.isHeader && e.type == 0) {
                            setEntryKey(table, sectionIdx, r, QString(), 0);
                            return true;
                        }
                        if (c == 2 && !e.caption.trimmed().isEmpty()) {
                            setEntryAnchor(table, sectionIdx, r, QString());
                            return true;
                        }
                    } else if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
                        if (c == 1 && !e.isHeader && e.type == 0) {
                            promptCustomKey(table, sectionIdx, r);
                            return true;
                        }
                        if (c == 2 && !e.caption.trimmed().isEmpty()) {
                            const QRect rect = table->visualItemRect(table->item(r, c));
                            showAnchorPopupMenu(table, sectionIdx, r, table->viewport()->mapToGlobal(rect.bottomLeft()));
                            return true;
                        }
                    } else if (c == 2 && !e.caption.trimmed().isEmpty() &&
                               (ke->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) == Qt::NoModifier) {
                        // Direct single-letter typing on an Anchor cell assigns it if present in Caption
                        const QString txt = ke->text();
                        if (txt.size() == 1 && txt[0].isLetterOrNumber()) {
                            const int idx = e.caption.indexOf(txt[0], 0, Qt::CaseInsensitive);
                            if (idx >= 0) {
                                setEntryAnchor(table, sectionIdx, r, QString(e.caption[idx]));
                                return true;
                            }
                        }
                    }
                }
            }
        }
    }
    return VclDialog::eventFilter(watched, event);
}

void KeyBindingsDialog::onImportClicked() {
    const QString path = QFileDialog::getOpenFileName(
        this,
        tr("Import Key Bindings"),
        QString(),
        tr("Keybindings Config (*.xml);;All Files (*.*)"));
    if (path.isEmpty()) return;

    QVector<KeyBindingSection> imported;
    QString err;
    if (!KeyBindingsManager::loadXmlFile(path, imported, &err)) {
        VclMessageBox::warning(this, tr("Import Key Bindings"), err);
        return;
    }

    const int curTab = m_tabs ? m_tabs->currentIndex() : 0;
    if (m_working.isEmpty()) {
        m_working = imported;
    } else {
        KeyBindingsManager::mergeOverrides(m_working, imported);
    }
    rebuildTabs(curTab);
}

void KeyBindingsDialog::onExportClicked() {
    const QString path = QFileDialog::getSaveFileName(
        this,
        tr("Export Key Bindings"),
        QStringLiteral("KeyBindings.xml"),
        tr("Keybindings Config (*.xml);;All Files (*.*)"));
    if (path.isEmpty()) return;

    QString err;
    if (!KeyBindingsManager::saveXmlFile(path, m_working, &err)) {
        VclMessageBox::warning(this, tr("Export Key Bindings"), err);
    }
}

void KeyBindingsDialog::onDefaultsClicked() {
    const auto reply = VclMessageBox::question(
        this,
        tr("Key Bindings"),
        tr("Are you sure you want to reset all key bindings to their default bindings?"),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);
    if (reply != QMessageBox::Yes) return;

    const int curTab = m_tabs ? m_tabs->currentIndex() : 0;
    m_working = KeyBindingsManager::instance().defaultSections();
    rebuildTabs(curTab);
}

void KeyBindingsDialog::onOkClicked() {
    QString err;
    if (!KeyBindingsManager::instance().applyAndSave(m_working, &err)) {
        VclMessageBox::warning(this, tr("Key Bindings"), err);
    }
    accept();
}

} // namespace gmide

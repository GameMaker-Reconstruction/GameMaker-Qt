#include "ui/dialogs/ConfigManagerDialog.h"
#include "skin/VclWindowFrame.h"
#include "ui/editors/ImageProcessing.h"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>

namespace gmide {

// ============================================================================
// Exact 1:1 TMaker_ConfigCreate (361x202 client)
// ============================================================================
ConfigCreateDialog::ConfigCreateDialog(const QStringList& existingConfigs, QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false) {
    setWindowTitle(tr("Create Configuration"));
    setClientFixedSize(361, 202);
    auto* body = contentWidget();

    auto* lblName = new QLabel(tr("New Configuration Name:"), body);
    lblName->setGeometry(10, 33, 126, 15);
    lblName->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    auto* nameEdit = new QLineEdit(body);
    nameEdit->setGeometry(139, 30, 206, 19);

    auto* lblFrom = new QLabel(tr("Create Config From: "), body);
    lblFrom->setGeometry(34, 83, 102, 15);
    lblFrom->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    auto* fromCombo = new QComboBox(body);
    fromCombo->setGeometry(139, 80, 206, 21);
    for (const QString& c : existingConfigs) fromCombo->addItem(c);
    if (fromCombo->count() == 0) fromCombo->addItem(QStringLiteral("Default"));

    auto* cancelBtn = new QPushButton(tr("Cancel"), body);
    cancelBtn->setGeometry(182, 162, 75, 25);
    auto* okBtn = new QPushButton(tr("OK"), body);
    okBtn->setGeometry(270, 162, 75, 25);
    okBtn->setDefault(true);

    connect(okBtn, &QPushButton::clicked, this, [this, nameEdit, fromCombo, existingConfigs]() {
        const QString nm = nameEdit->text().trimmed();
        if (nm.isEmpty()) {
            VclMessageBox::warning(this, tr("Create Configuration"), tr("Please enter a configuration name."));
            return;
        }
        for (const QString& ex : existingConfigs) {
            if (ex.compare(nm, Qt::CaseInsensitive) == 0) {
                VclMessageBox::warning(this, tr("Create Configuration"),
                                     tr("A configuration named '%1' already exists.").arg(nm));
                return;
            }
        }
        m_name = nm;
        m_source = fromCombo->currentText();
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
}

// ============================================================================
// Exact 1:1 TMaker_ConfigManager (302x355 client)
// ============================================================================
ConfigManagerDialog::ConfigManagerDialog(const QVector<GmsConfig>& configs,
                                         const QString& activeConfigName,
                                         QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false),
      m_configs(configs),
      m_activeName(activeConfigName) {
    setWindowTitle(tr("Manage Configurations"));
    setClientFixedSize(302, 355);
    auto* body = contentWidget();

    if (m_configs.isEmpty()) {
        GmsConfig def;
        def.name = QStringLiteral("Default");
        m_configs.append(def);
    }

    m_list = new QListWidget(body);
    m_list->setGeometry(16, 16, 234, 250);
    m_list->setToolTip(tr("List of Configurations"));

    auto* upBtn = new QPushButton(QStringLiteral("+"), body);
    upBtn->setGeometry(256, 16, 38, 39);
    upBtn->setToolTip(tr("Move selected configuration up"));

    auto* downBtn = new QPushButton(QStringLiteral("-"), body);
    downBtn->setGeometry(256, 94, 38, 39);
    downBtn->setToolTip(tr("Move selected configuration down"));

    auto* addBtn = new QPushButton(tr("Add"), body);
    addBtn->setGeometry(16, 272, 46, 25);
    addBtn->setToolTip(tr("Add new configuration"));

    auto* delBtn = new QPushButton(tr("Del"), body);
    delBtn->setGeometry(106, 272, 46, 25);
    delBtn->setToolTip(tr("Remove selected configuration"));

    auto* renBtn = new QPushButton(tr("Rename"), body);
    renBtn->setGeometry(193, 272, 57, 25);
    renBtn->setToolTip(tr("Rename selected configuration"));

    auto* okBtn = new QPushButton(tr("OK"), body);
    okBtn->setGeometry(96, 316, 75, 25);
    okBtn->setToolTip(tr("Save and Close"));
    okBtn->setDefault(true);

    auto updateBtnStates = [this, upBtn, downBtn, delBtn, renBtn]() {
        const int r = m_list->currentRow();
        const bool isDefault = (r <= 0 || (r < m_configs.size() &&
                                           m_configs[r].name.compare(QStringLiteral("Default"), Qt::CaseInsensitive) == 0));
        delBtn->setEnabled(r >= 0 && !isDefault);
        renBtn->setEnabled(r >= 0 && !isDefault);
        upBtn->setEnabled(r > 1);
        downBtn->setEnabled(r > 0 && r < m_configs.size() - 1);
    };
    connect(m_list, &QListWidget::currentRowChanged, this, [updateBtnStates](int) { updateBtnStates(); });

    connect(addBtn, &QPushButton::clicked, this, [this, updateBtnStates]() {
        QStringList names;
        for (const auto& c : m_configs) names.append(c.name);
        ConfigCreateDialog dlg(names, this);
        if (dlg.exec() == QDialog::Accepted) {
            GmsConfig copy;
            for (const auto& c : m_configs) {
                if (c.name == dlg.sourceConfigName()) {
                    copy = c;
                    break;
                }
            }
            copy.name = dlg.configName();
            m_configs.append(copy);
            rebuildList(m_configs.size() - 1);
            updateBtnStates();
        }
    });

    connect(delBtn, &QPushButton::clicked, this, [this, updateBtnStates]() {
        const int r = m_list->currentRow();
        if (r <= 0 || r >= m_configs.size()) return;
        const QString nm = m_configs[r].name;
        if (VclMessageBox::question(this, tr("Delete Configuration"),
                                  tr("Delete configuration '%1'?").arg(nm)) != QMessageBox::Yes) {
            return;
        }
        m_configs.removeAt(r);
        if (m_activeName == nm) m_activeName = m_configs.first().name;
        rebuildList(qMin(r, m_configs.size() - 1));
        updateBtnStates();
    });

    connect(renBtn, &QPushButton::clicked, this, [this, updateBtnStates]() {
        const int r = m_list->currentRow();
        if (r <= 0 || r >= m_configs.size()) return;
        VclTextPromptDialog dlg(tr("Rename Configuration"), tr("New Configuration Name:"), this);
        if (dlg.exec() == QDialog::Accepted) {
            const QString nm = dlg.text().trimmed();
            if (nm.isEmpty()) return;
            for (int i = 0; i < m_configs.size(); ++i) {
                if (i != r && m_configs[i].name.compare(nm, Qt::CaseInsensitive) == 0) {
                    VclMessageBox::warning(this, tr("Rename Configuration"),
                                         tr("A configuration named '%1' already exists.").arg(nm));
                    return;
                }
            }
            if (m_activeName == m_configs[r].name) m_activeName = nm;
            m_configs[r].name = nm;
            rebuildList(r);
            updateBtnStates();
        }
    });

    connect(upBtn, &QPushButton::clicked, this, [this, updateBtnStates]() {
        const int r = m_list->currentRow();
        if (r > 1 && r < m_configs.size()) {
            m_configs.swapItemsAt(r, r - 1);
            rebuildList(r - 1);
            updateBtnStates();
        }
    });
    connect(downBtn, &QPushButton::clicked, this, [this, updateBtnStates]() {
        const int r = m_list->currentRow();
        if (r > 0 && r < m_configs.size() - 1) {
            m_configs.swapItemsAt(r, r + 1);
            rebuildList(r + 1);
            updateBtnStates();
        }
    });

    connect(okBtn, &QPushButton::clicked, this, [this]() {
        const int r = m_list->currentRow();
        if (r >= 0 && r < m_configs.size()) {
            m_activeName = m_configs[r].name;
        }
        accept();
    });

    int initRow = 0;
    for (int i = 0; i < m_configs.size(); ++i) {
        if (m_configs[i].name == m_activeName) {
            initRow = i;
            break;
        }
    }
    rebuildList(initRow);
    updateBtnStates();
}

void ConfigManagerDialog::rebuildList(int selectRow) {
    m_list->clear();
    for (const auto& c : m_configs) m_list->addItem(c.name);
    if (selectRow >= 0 && selectRow < m_list->count()) {
        m_list->setCurrentRow(selectRow);
    }
}

} // namespace gmide

#include "ui/editors/ExtensionEditorForm.h"
#include "core/Gm8ExtensionManager.h"
#include "skin/VclWindowFrame.h"
#include "skin/SkinManager.h"
#include "ui/editors/ImageProcessing.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace gmide {

namespace {

const QPair<QString, qint64> kExtPlatforms[] = {
    {QStringLiteral("Windows"), 1LL << 6},
    {QStringLiteral("Windows (YYC)"), 1LL << 20},
    {QStringLiteral("Mac OS X"), 1LL << 1},
    {QStringLiteral("Ubuntu (Linux)"), 1LL << 7},
    {QStringLiteral("HTML5"), 1LL << 5},
    {QStringLiteral("Android"), 1LL << 3},
    {QStringLiteral("iOS"), 1LL << 2},
    {QStringLiteral("Windows Phone 8"), 1LL << 8},
    {QStringLiteral("Windows 8 (JS)"), 1LL << 9},
    {QStringLiteral("Windows 8 (Native)"), 1LL << 12},
    {QStringLiteral("Windows UWP"), 1LL << 21},
    {QStringLiteral("PlayStation 4"), 1LL << 14},
    {QStringLiteral("Xbox One"), 1LL << 15},
};

void populateTargetChecklist(QListWidget* list, qint64 mask) {
    list->clear();
    for (const auto& entry : kExtPlatforms) {
        auto* item = new QListWidgetItem(entry.first, list);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        const bool checked = (mask < 0) || ((mask & entry.second) != 0);
        item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
        item->setData(Qt::UserRole, QVariant::fromValue(entry.second));
    }
}

qint64 readTargetChecklist(const QListWidget* list) {
    qint64 mask = 0;
    for (int i = 0; i < list->count(); ++i) {
        if (list->item(i)->checkState() == Qt::Checked) {
            mask |= list->item(i)->data(Qt::UserRole).toLongLong();
        }
    }
    return mask;
}

} // namespace

// ============================================================================
// Exact 1:1 TExtensionConstantProperties (626x127 client)
// ============================================================================
ExtensionConstantDialog::ExtensionConstantDialog(const ExtensionConstant& initial, QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false),
      m_const(initial) {
    setWindowTitle(tr("Edit Extension Macros"));
    setClientFixedSize(626, 127);
    auto* body = contentWidget();

    (new QLabel(tr("Name:"), body))->setGeometry(9, 24, 34, 13);
    auto* nameEdit = new QLineEdit(m_const.name, body);
    nameEdit->setGeometry(46, 21, 555, 19);

    (new QLabel(tr("Value:"), body))->setGeometry(9, 56, 34, 13);
    auto* valEdit = new QLineEdit(m_const.value, body);
    valEdit->setGeometry(46, 53, 555, 19);

    auto* hiddenChk = new QCheckBox(tr("Hidden"), body);
    hiddenChk->setGeometry(8, 94, 97, 17);
    hiddenChk->setChecked(m_const.hidden);

    auto* okBtn = new QPushButton(tr("OK"), body);
    okBtn->setGeometry(438, 94, 75, 25);
    okBtn->setDefault(true);
    auto* cancelBtn = new QPushButton(tr("Cancel"), body);
    cancelBtn->setGeometry(527, 94, 75, 25);

    connect(okBtn, &QPushButton::clicked, this, [this, nameEdit, valEdit, hiddenChk]() {
        const QString nm = nameEdit->text().trimmed();
        if (nm.isEmpty()) {
            VclMessageBox::warning(this, tr("Edit Extension Macros"), tr("Macro name cannot be empty."));
            return;
        }
        m_const.name = nm;
        m_const.value = valEdit->text();
        m_const.hidden = hiddenChk->isChecked();
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
}

// ============================================================================
// Exact 1:1 TExtensionFunctionProperties (643x309 client)
// ============================================================================
ExtensionFunctionDialog::ExtensionFunctionDialog(const ExtensionFunction& initial, QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false),
      m_func(initial) {
    setWindowTitle(tr("Edit Extension Function Properties"));
    setClientFixedSize(643, 309);
    auto* body = contentWidget();

    (new QLabel(tr("Name"), body))->setGeometry(17, 16, 40, 15);
    auto* nameEdit = new QLineEdit(m_func.name, body);
    nameEdit->setGeometry(60, 13, 229, 21);

    (new QLabel(tr("External Name"), body))->setGeometry(304, 16, 74, 15);
    auto* extEdit = new QLineEdit(m_func.externalName, body);
    extEdit->setGeometry(380, 13, 247, 21);

    (new QLabel(tr("Help"), body))->setGeometry(16, 43, 38, 15);
    auto* helpEdit = new QLineEdit(m_func.help, body);
    helpEdit->setGeometry(60, 40, 567, 21);

    (new QLabel(tr("Return Type"), body))->setGeometry(178, 70, 64, 15);
    auto* retCombo = new QComboBox(body);
    retCombo->setGeometry(248, 67, 145, 21);
    retCombo->addItems({QStringLiteral("string"), QStringLiteral("double")});
    retCombo->setCurrentIndex(m_func.returnType == 1 ? 0 : 1);

    (new QLabel(tr("Type"), body))->setGeometry(424, 70, 44, 15);
    auto* typeCombo = new QComboBox(body);
    typeCombo->setGeometry(482, 67, 145, 21);
    typeCombo->addItems({QStringLiteral("STDCALL"), QStringLiteral("CDECL"), QStringLiteral("GML"), QStringLiteral("JS")});
    if (m_func.kind == 11) typeCombo->setCurrentIndex(1);
    else if (m_func.kind == 2) typeCombo->setCurrentIndex(2);
    else if (m_func.kind == 5) typeCombo->setCurrentIndex(3);
    else typeCombo->setCurrentIndex(0);

    auto* argTable = new QTableWidget(0, 2, body);
    argTable->setGeometry(17, 109, 611, 153);
    argTable->setHorizontalHeaderLabels({tr("Argument"), tr("Type")});
    argTable->horizontalHeader()->setStretchLastSection(true);
    argTable->setColumnWidth(0, 180);
    argTable->verticalHeader()->setVisible(false);
    argTable->setSelectionBehavior(QAbstractItemView::SelectRows);

    auto addArgRow = [argTable](int argType) {
        const int r = argTable->rowCount();
        argTable->insertRow(r);
        auto* kItem = new QTableWidgetItem(QStringLiteral("arg%1").arg(r));
        kItem->setFlags(kItem->flags() & ~Qt::ItemIsEditable);
        argTable->setItem(r, 0, kItem);
        auto* cb = new QComboBox(argTable);
        cb->addItems({QStringLiteral("string"), QStringLiteral("double")});
        cb->setCurrentIndex(argType == 1 ? 0 : 1);
        argTable->setCellWidget(r, 1, cb);
    };
    for (int t : m_func.argTypes) addArgRow(t);

    auto* addBtn = new QPushButton(QStringLiteral("+"), body);
    addBtn->setGeometry(17, 268, 22, 25);
    auto* remBtn = new QPushButton(QStringLiteral("-"), body);
    remBtn->setGeometry(43, 268, 22, 25);

    auto* varArgChk = new QCheckBox(tr("Variable Length Arguments"), body);
    varArgChk->setGeometry(91, 272, 175, 17);
    varArgChk->setChecked(m_func.argCount < 0);
    argTable->setEnabled(m_func.argCount >= 0);

    connect(varArgChk, &QCheckBox::toggled, argTable, [argTable, addBtn, remBtn](bool varArg) {
        argTable->setEnabled(!varArg);
        addBtn->setEnabled(!varArg);
        remBtn->setEnabled(!varArg);
    });
    connect(addBtn, &QPushButton::clicked, this, [addArgRow]() { addArgRow(2); });
    connect(remBtn, &QPushButton::clicked, this, [argTable]() {
        const int r = argTable->currentRow();
        if (r >= 0) argTable->removeRow(r);
        else if (argTable->rowCount() > 0) argTable->removeRow(argTable->rowCount() - 1);
        for (int i = 0; i < argTable->rowCount(); ++i) {
            if (auto* it = argTable->item(i, 0)) it->setText(QStringLiteral("arg%1").arg(i));
        }
    });

    auto* okBtn = new QPushButton(tr("OK"), body);
    okBtn->setGeometry(440, 268, 75, 25);
    okBtn->setDefault(true);
    auto* cancelBtn = new QPushButton(tr("Cancel"), body);
    cancelBtn->setGeometry(552, 268, 75, 25);

    connect(okBtn, &QPushButton::clicked, this, [this, nameEdit, extEdit, helpEdit, retCombo, typeCombo, argTable, varArgChk]() {
        const QString nm = nameEdit->text().trimmed();
        if (nm.isEmpty()) {
            VclMessageBox::warning(this, tr("Edit Extension Function"), tr("Function name cannot be empty."));
            return;
        }
        m_func.name = nm;
        m_func.externalName = extEdit->text().trimmed().isEmpty() ? nm : extEdit->text().trimmed();
        m_func.help = helpEdit->text();
        m_func.returnType = (retCombo->currentIndex() == 0) ? 1 : 2;
        const int kMap[] = {12, 11, 2, 5};
        m_func.kind = kMap[qBound(0, typeCombo->currentIndex(), 3)];
        m_func.argTypes.clear();
        if (varArgChk->isChecked()) {
            m_func.argCount = -1;
        } else {
            for (int i = 0; i < argTable->rowCount(); ++i) {
                auto* cb = qobject_cast<QComboBox*>(argTable->cellWidget(i, 1));
                m_func.argTypes.append((cb && cb->currentIndex() == 0) ? 1 : 2);
            }
            m_func.argCount = m_func.argTypes.size();
        }
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
}

// ============================================================================
// Exact 1:1 TExtensionFileProperties (790x389 client)
// ============================================================================
ExtensionFileDialog::ExtensionFileDialog(const ExtensionFile& initial,
                                         const QString& activeConfigName,
                                         QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false),
      m_file(initial),
      m_activeConfig(activeConfigName.isEmpty() ? QStringLiteral("Default") : activeConfigName) {
    setWindowTitle(tr("Edit Extension File Properties"));
    setClientFixedSize(790, 389);
    auto* body = contentWidget();

    (new QLabel(tr("Name :"), body))->setGeometry(43, 16, 40, 15);
    auto* nameEdit = new QLineEdit(m_file.filename, body);
    nameEdit->setGeometry(88, 13, 694, 21);

    (new QLabel(tr("Init Function:"), body))->setGeometry(12, 50, 72, 15);
    auto* initCombo = new QComboBox(body);
    initCombo->setGeometry(88, 47, 694, 21);
    initCombo->addItem(QString());

    (new QLabel(tr("Final Function:"), body))->setGeometry(7, 81, 76, 15);
    auto* finalCombo = new QComboBox(body);
    finalCombo->setGeometry(88, 78, 694, 21);
    finalCombo->addItem(QString());

    for (const auto& fn : m_file.functions) {
        initCombo->addItem(fn.name);
        finalCombo->addItem(fn.name);
    }
    if (!m_file.initFunction.isEmpty() && initCombo->findText(m_file.initFunction) < 0) {
        initCombo->addItem(m_file.initFunction);
    }
    if (!m_file.finalFunction.isEmpty() && finalCombo->findText(m_file.finalFunction) < 0) {
        finalCombo->addItem(m_file.finalFunction);
    }
    initCombo->setCurrentText(m_file.initFunction);
    finalCombo->setCurrentText(m_file.finalFunction);

    (new QLabel(tr("Proxy Files:"), body))->setGeometry(21, 110, 62, 15);
    auto* addProxy = new QPushButton(QStringLiteral("+"), body);
    addProxy->setGeometry(29, 129, 22, 25);
    auto* remProxy = new QPushButton(QStringLiteral("-"), body);
    remProxy->setGeometry(56, 129, 22, 25);

    auto* proxyTable = new QTableWidget(0, 2, body);
    proxyTable->setGeometry(88, 110, 694, 149);
    proxyTable->setHorizontalHeaderLabels({tr("Proxy File"), tr("Target Mask")});
    proxyTable->horizontalHeader()->setStretchLastSection(true);
    proxyTable->setColumnWidth(0, 440);
    proxyTable->verticalHeader()->setVisible(false);

    for (const auto& pf : m_file.proxyFiles) {
        const int r = proxyTable->rowCount();
        proxyTable->insertRow(r);
        proxyTable->setItem(r, 0, new QTableWidgetItem(pf.name));
        proxyTable->setItem(r, 1, new QTableWidgetItem(QString::number(pf.targetMask)));
    }
    connect(addProxy, &QPushButton::clicked, this, [this, proxyTable]() {
        const QString p = QFileDialog::getOpenFileName(this, tr("Select Proxy File"));
        if (!p.isEmpty()) {
            const int r = proxyTable->rowCount();
            proxyTable->insertRow(r);
            proxyTable->setItem(r, 0, new QTableWidgetItem(QFileInfo(p).fileName()));
            proxyTable->setItem(r, 1, new QTableWidgetItem(QStringLiteral("-1")));
        }
    });
    connect(remProxy, &QPushButton::clicked, this, [proxyTable]() {
        const int r = proxyTable->currentRow();
        if (r >= 0) proxyTable->removeRow(r);
    });

    (new QLabel(tr("Copies To :"), body))->setGeometry(24, 274, 60, 15);
    auto* targetsList = new QListWidget(body);
    targetsList->setGeometry(89, 275, 498, 106);
    const qint64 curMask = m_file.configCopyToMask.value(m_activeConfig, -1);
    populateTargetChecklist(targetsList, curMask);

    auto* uncompChk = new QCheckBox(tr("Uncompress as zip file"), body);
    uncompChk->setGeometry(598, 273, 184, 17);
    uncompChk->setChecked(m_file.uncompress);

    auto* okBtn = new QPushButton(tr("OK"), body);
    okBtn->setGeometry(598, 356, 91, 25);
    okBtn->setDefault(true);
    auto* cancelBtn = new QPushButton(tr("Cancel"), body);
    cancelBtn->setGeometry(695, 356, 87, 25);

    connect(okBtn, &QPushButton::clicked, this, [this, nameEdit, initCombo, finalCombo, proxyTable, targetsList, uncompChk]() {
        m_file.filename = nameEdit->text().trimmed();
        m_file.initFunction = initCombo->currentText().trimmed();
        m_file.finalFunction = finalCombo->currentText().trimmed();
        m_file.uncompress = uncompChk->isChecked();
        m_file.configCopyToMask.insert(m_activeConfig, readTargetChecklist(targetsList));
        m_file.proxyFiles.clear();
        for (int r = 0; r < proxyTable->rowCount(); ++r) {
            const QString nm = proxyTable->item(r, 0) ? proxyTable->item(r, 0)->text().trimmed() : QString();
            const qint64 mask = proxyTable->item(r, 1) ? proxyTable->item(r, 1)->text().toLongLong() : -1;
            if (!nm.isEmpty()) m_file.proxyFiles.append({nm, mask});
        }
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
}

// ============================================================================
// Exact 1:1 TExtensionPackageProperties (666x442 client)
// ============================================================================
ExtensionEditorForm::ExtensionEditorForm(const QString& resourceKey,
                                         const ExtensionResource& initialExt,
                                         const Project* project,
                                         QWidget* parent)
    : ResourceEditorWindow(resourceKey, parent),
      m_project(project),
      m_originalName(initialExt.name),
      m_activeConfig((project && !project->activeConfigName.isEmpty()) ? project->activeConfigName : QStringLiteral("Default")),
      m_ext(initialExt) {
    setWindowTitle(tr("Edit Extension Package Properties: %1").arg(m_ext.name));
    setFixedSize(666, 442);

    auto* tabs = new QTabWidget(this);
    tabs->setGeometry(8, 2, 650, 400);

    auto* tabGen = new QWidget();
    buildGeneralTab(tabGen);
    tabs->addTab(tabGen, tr("General"));

    auto* tabFiles = new QWidget();
    buildFilesTab(tabFiles);
    tabs->addTab(tabFiles, tr("Files && Functions"));

    auto* tabIos = new QWidget();
    buildIosTab(tabIos);
    tabs->addTab(tabIos, tr("iOS"));

    auto* tabAndroid = new QWidget();
    buildAndroidTab(tabAndroid);
    tabs->addTab(tabAndroid, tr("Android"));

    auto* tabExport = new QWidget();
    buildExportTab(tabExport);
    tabs->addTab(tabExport, tr("Export Resources"));

    auto* okBtn = new QPushButton(tr("OK"), this);
    okBtn->setGeometry(8, 409, 75, 25);
    okBtn->setDefault(true);
    auto* cancelBtn = new QPushButton(tr("Cancel"), this);
    cancelBtn->setGeometry(583, 409, 75, 25);

    connect(okBtn, &QPushButton::clicked, this, &ResourceEditorWindow::acceptAndClose);
    connect(cancelBtn, &QPushButton::clicked, this, [this]() {
        setSkipClosePrompt(true);
        close();
    });

    setDirty(false);
}

void ExtensionEditorForm::buildGeneralTab(QWidget* page) {
    auto* hdr = new QLabel(tr("Edit your extension"), page);
    hdr->setGeometry(14, 9, 150, 15);
    hdr->setFont(SkinManager::uiFont(true));

    (new QLabel(tr("Name :"), page))->setGeometry(32, 55, 38, 15);
    m_nameEdit = new QLineEdit(m_ext.name, page);
    m_nameEdit->setGeometry(74, 51, 265, 21);

    (new QLabel(tr("Version :"), page))->setGeometry(24, 83, 46, 15);
    const QStringList vParts = m_ext.version.split(QLatin1Char('.'));
    m_verMajor = new QLineEdit(vParts.value(0, QStringLiteral("1")), page);
    m_verMajor->setGeometry(74, 79, 57, 21);
    m_verMinor = new QLineEdit(vParts.value(1, QStringLiteral("0")), page);
    m_verMinor->setGeometry(137, 79, 57, 21);
    m_verRev = new QLineEdit(vParts.value(2, QStringLiteral("0")), page);
    m_verRev->setGeometry(200, 79, 65, 21);

    (new QLabel(tr("Package ID:"), page))->setGeometry(8, 109, 64, 15);
    m_pkgIdEdit = new QLineEdit(m_ext.packageId, page);
    m_pkgIdEdit->setGeometry(74, 106, 265, 21);

    auto* grp = new QGroupBox(page);
    grp->setGeometry(6, 140, 632, 228);
    (new QLabel(tr("Select the platforms that your extension targets."), grp))->setGeometry(18, 12, 300, 15);
    m_targetsList = new QListWidget(grp);
    m_targetsList->setGeometry(18, 32, 596, 184);
    const qint64 mask = m_ext.configCopyToMask.value(m_activeConfig, -1);
    populateTargetChecklist(m_targetsList, mask);

    auto mark = [this]() { setDirty(true); };
    connect(m_nameEdit, &QLineEdit::textEdited, this, mark);
    connect(m_verMajor, &QLineEdit::textEdited, this, mark);
    connect(m_verMinor, &QLineEdit::textEdited, this, mark);
    connect(m_verRev, &QLineEdit::textEdited, this, mark);
    connect(m_pkgIdEdit, &QLineEdit::textEdited, this, mark);
    connect(m_targetsList, &QListWidget::itemChanged, this, mark);
}

void ExtensionEditorForm::buildFilesTab(QWidget* page) {
    m_filesTree = new QTreeWidget(page);
    m_filesTree->setGeometry(8, 8, 496, 356);
    m_filesTree->setHeaderLabels({tr("File / Function / Macro"), tr("Details")});
    m_filesTree->setColumnWidth(0, 240);

    auto makeBtn = [&](int y, const QString& label) {
        auto* b = new QPushButton(label, page);
        b->setGeometry(512, y, 124, 25);
        return b;
    };
    auto* addFileBtn = makeBtn(8, tr("Add File..."));
    auto* editItemBtn = makeBtn(38, tr("Edit Properties..."));
    auto* remItemBtn = makeBtn(68, tr("Remove Selected"));
    auto* addFuncBtn = makeBtn(114, tr("Add Function..."));
    auto* addConstBtn = makeBtn(144, tr("Add Macro..."));

    auto editCurrent = [this]() {
        QTreeWidgetItem* item = m_filesTree->currentItem();
        if (!item) return;
        const int kind = item->data(0, Qt::UserRole).toInt(); // 1=file, 2=func, 3=const
        const int fi = item->data(0, Qt::UserRole + 1).toInt();
        const int ci = item->data(0, Qt::UserRole + 2).toInt();
        if (fi < 0 || fi >= m_ext.files.size()) return;
        if (kind == 1) {
            ExtensionFileDialog dlg(m_ext.files[fi], m_activeConfig, this);
            if (dlg.exec() == QDialog::Accepted) {
                m_ext.files[fi] = dlg.resultFile();
                setDirty(true);
                rebuildFilesTree();
            }
        } else if (kind == 2 && ci >= 0 && ci < m_ext.files[fi].functions.size()) {
            ExtensionFunctionDialog dlg(m_ext.files[fi].functions[ci], this);
            if (dlg.exec() == QDialog::Accepted) {
                m_ext.files[fi].functions[ci] = dlg.resultFunction();
                setDirty(true);
                rebuildFilesTree();
            }
        } else if (kind == 3 && ci >= 0 && ci < m_ext.files[fi].constants.size()) {
            ExtensionConstantDialog dlg(m_ext.files[fi].constants[ci], this);
            if (dlg.exec() == QDialog::Accepted) {
                m_ext.files[fi].constants[ci] = dlg.resultConstant();
                setDirty(true);
                rebuildFilesTree();
            }
        }
    };

    connect(m_filesTree, &QTreeWidget::itemDoubleClicked, this, [editCurrent](QTreeWidgetItem*, int) { editCurrent(); });
    connect(editItemBtn, &QPushButton::clicked, this, editCurrent);

    connect(addFileBtn, &QPushButton::clicked, this, [this]() {
        const QString p = QFileDialog::getOpenFileName(
            this, tr("Add Extension File"), {},
            tr("Extension Files (*.dll *.gml *.js *.dylib *.so *.jar *.h *.m *.mm *.cpp *.zip);;All Files (*.*)"));
        if (p.isEmpty()) return;
        ExtensionFile ef;
        ef.filename = QFileInfo(p).fileName();
        ef.origName = QStringLiteral("extensions\\") + ef.filename;
        const QString ext = QFileInfo(p).suffix().toLower();
        if (ext == QStringLiteral("gml")) ef.kind = 2;
        else if (ext == QStringLiteral("js")) ef.kind = 5;
        else if (ext == QStringLiteral("dll") || ext == QStringLiteral("dylib") || ext == QStringLiteral("so")) ef.kind = 1;
        else ef.kind = 4;
        ef.configCopyToMask.insert(m_activeConfig, -1);
        m_ext.files.append(ef);
        setDirty(true);
        rebuildFilesTree();
    });

    connect(addFuncBtn, &QPushButton::clicked, this, [this]() {
        int fi = 0;
        if (auto* it = m_filesTree->currentItem()) fi = it->data(0, Qt::UserRole + 1).toInt();
        if (fi < 0 || fi >= m_ext.files.size()) {
            VclMessageBox::information(this, tr("Add Function"), tr("Add an extension file first."));
            return;
        }
        ExtensionFunction fn;
        fn.name = QStringLiteral("ext_func");
        fn.externalName = fn.name;
        ExtensionFunctionDialog dlg(fn, this);
        if (dlg.exec() == QDialog::Accepted) {
            m_ext.files[fi].functions.append(dlg.resultFunction());
            setDirty(true);
            rebuildFilesTree();
        }
    });

    connect(addConstBtn, &QPushButton::clicked, this, [this]() {
        int fi = 0;
        if (auto* it = m_filesTree->currentItem()) fi = it->data(0, Qt::UserRole + 1).toInt();
        if (fi < 0 || fi >= m_ext.files.size()) {
            VclMessageBox::information(this, tr("Add Macro"), tr("Add an extension file first."));
            return;
        }
        ExtensionConstant c;
        ExtensionConstantDialog dlg(c, this);
        if (dlg.exec() == QDialog::Accepted) {
            m_ext.files[fi].constants.append(dlg.resultConstant());
            setDirty(true);
            rebuildFilesTree();
        }
    });

    connect(remItemBtn, &QPushButton::clicked, this, [this]() {
        QTreeWidgetItem* item = m_filesTree->currentItem();
        if (!item) return;
        const int kind = item->data(0, Qt::UserRole).toInt();
        const int fi = item->data(0, Qt::UserRole + 1).toInt();
        const int ci = item->data(0, Qt::UserRole + 2).toInt();
        if (fi < 0 || fi >= m_ext.files.size()) return;
        if (kind == 1) m_ext.files.removeAt(fi);
        else if (kind == 2 && ci >= 0 && ci < m_ext.files[fi].functions.size()) m_ext.files[fi].functions.removeAt(ci);
        else if (kind == 3 && ci >= 0 && ci < m_ext.files[fi].constants.size()) m_ext.files[fi].constants.removeAt(ci);
        setDirty(true);
        rebuildFilesTree();
    });

    rebuildFilesTree();
}

void ExtensionEditorForm::rebuildFilesTree() {
    m_filesTree->clear();
    auto& skin = SkinManager::instance();
    for (int fi = 0; fi < m_ext.files.size(); ++fi) {
        const auto& ef = m_ext.files[fi];
        auto* fNode = new QTreeWidgetItem(m_filesTree, {ef.filename, tr("%1 func(s), %2 macro(s)").arg(ef.functions.size()).arg(ef.constants.size())});
        int fileIcon = 24;
        if (ef.kind == 1) fileIcon = 22;
        else if (ef.kind == 2) fileIcon = 23;
        else if (ef.kind == 3) fileIcon = 26;
        else if (ef.kind == 5) fileIcon = 25;
        fNode->setIcon(0, skin.resourceTreeIcon(fileIcon));
        fNode->setData(0, Qt::UserRole, 1);
        fNode->setData(0, Qt::UserRole + 1, fi);
        fNode->setData(0, Qt::UserRole + 2, -1);

        for (int i = 0; i < ef.functions.size(); ++i) {
            const auto& fn = ef.functions[i];
            auto* node = new QTreeWidgetItem(fNode, {fn.name, fn.help.isEmpty() ? fn.externalName : fn.help});
            node->setIcon(0, skin.resourceTreeIcon(28));
            node->setData(0, Qt::UserRole, 2);
            node->setData(0, Qt::UserRole + 1, fi);
            node->setData(0, Qt::UserRole + 2, i);
        }
        for (int i = 0; i < ef.constants.size(); ++i) {
            const auto& c = ef.constants[i];
            auto* node = new QTreeWidgetItem(fNode, {c.name, QStringLiteral("= %1").arg(c.value)});
            node->setIcon(0, skin.resourceTreeIcon(29));
            node->setData(0, Qt::UserRole, 3);
            node->setData(0, Qt::UserRole + 1, fi);
            node->setData(0, Qt::UserRole + 2, i);
        }
        fNode->setExpanded(true);
    }
}

void ExtensionEditorForm::buildIosTab(QWidget* page) {
    auto& skin = SkinManager::instance();
    auto* hdr = new QLabel(tr("iOS Setup"), page);
    hdr->setGeometry(14, 9, 100, 15);
    hdr->setFont(SkinManager::uiFont(true));

    (new QLabel(tr("Compiler Flags"), page))->setGeometry(12, 49, 72, 15);
    m_macCompilerFlags = new QLineEdit(m_ext.macCompilerFlags, page);
    m_macCompilerFlags->setGeometry(86, 46, 260, 21);

    (new QLabel(tr("LinkerFlags"), page))->setGeometry(14, 76, 68, 15);
    m_macLinkerFlags = new QLineEdit(m_ext.macLinkerFlags, page);
    m_macLinkerFlags->setGeometry(86, 73, 260, 21);

    (new QLabel(tr("ClassName"), page))->setGeometry(14, 103, 68, 15);
    m_iosClassName = new QLineEdit(m_ext.className, page);
    m_iosClassName->setGeometry(86, 100, 260, 21);

    (new QLabel(tr("Inject to Info.plist"), page))->setGeometry(359, 13, 120, 15);
    m_iosPlistInject = new QPlainTextEdit(m_ext.iosPlistInject, page);
    m_iosPlistInject->setGeometry(355, 32, 268, 92);

    auto* g1 = new QGroupBox(tr("System Frameworks (Check for weak reference)"), page);
    g1->setGeometry(24, 150, 286, 212);
    m_iosSysFrameworks = new QListWidget(g1);
    m_iosSysFrameworks->setGeometry(14, 22, 258, 142);
    for (const QString& fw : m_ext.iosSystemFrameworks) {
        auto* it = new QListWidgetItem(fw, m_iosSysFrameworks);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(Qt::Unchecked);
    }
    auto* add1 = new QPushButton(tr("Add"), g1);
    add1->setGeometry(14, 174, 75, 25);
    add1->setIcon(skin.dfmGlyph(QStringLiteral(
        "TExtensionPackageProperties_ExtensionPackageProperties_TPageControl_PageControl1_TTabSheet_TabSheet2_TGroupBox_GroupBox1_TBitBtn_BitBtn1_Glyph_Data.png")));
    auto* rem1 = new QPushButton(tr("Remove"), g1);
    rem1->setGeometry(197, 174, 75, 25);
    rem1->setIcon(skin.dfmGlyph(QStringLiteral(
        "TExtensionPackageProperties_ExtensionPackageProperties_TPageControl_PageControl1_TTabSheet_TabSheet2_TGroupBox_GroupBox1_TBitBtn_BitBtn2_Glyph_Data.png")));

    connect(add1, &QPushButton::clicked, this, [this]() {
        VclTextPromptDialog dlg(tr("Add System Framework"), tr("Framework name (e.g. CoreGraphics.framework):"), this);
        if (dlg.exec() == QDialog::Accepted && !dlg.text().trimmed().isEmpty()) {
            auto* it = new QListWidgetItem(dlg.text().trimmed(), m_iosSysFrameworks);
            it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
            it->setCheckState(Qt::Unchecked);
            setDirty(true);
        }
    });
    connect(rem1, &QPushButton::clicked, this, [this]() {
        delete m_iosSysFrameworks->takeItem(m_iosSysFrameworks->currentRow());
        setDirty(true);
    });

    auto* g2 = new QGroupBox(tr("3rd Party Frameworks + Bundles (Check for weak ref)"), page);
    g2->setGeometry(332, 150, 290, 212);
    m_ios3rdFrameworks = new QListWidget(g2);
    m_ios3rdFrameworks->setGeometry(14, 22, 262, 142);
    for (const QString& fw : m_ext.iosThirdPartyFrameworks) {
        auto* it = new QListWidgetItem(fw, m_ios3rdFrameworks);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(Qt::Unchecked);
    }
    auto* add2 = new QPushButton(tr("Add"), g2);
    add2->setGeometry(14, 174, 75, 25);
    add2->setIcon(skin.dfmGlyph(QStringLiteral(
        "TExtensionPackageProperties_ExtensionPackageProperties_TPageControl_PageControl1_TTabSheet_TabSheet2_TGroupBox_GroupBox2_TBitBtn_BitBtn3_Glyph_Data.png")));
    auto* rem2 = new QPushButton(tr("Remove"), g2);
    rem2->setGeometry(201, 174, 75, 25);
    rem2->setIcon(skin.dfmGlyph(QStringLiteral(
        "TExtensionPackageProperties_ExtensionPackageProperties_TPageControl_PageControl1_TTabSheet_TabSheet2_TGroupBox_GroupBox2_TBitBtn_BitBtn4_Glyph_Data.png")));

    connect(add2, &QPushButton::clicked, this, [this]() {
        VclTextPromptDialog dlg(tr("Add 3rd Party Framework"), tr("Framework / bundle name:"), this);
        if (dlg.exec() == QDialog::Accepted && !dlg.text().trimmed().isEmpty()) {
            auto* it = new QListWidgetItem(dlg.text().trimmed(), m_ios3rdFrameworks);
            it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
            it->setCheckState(Qt::Unchecked);
            setDirty(true);
        }
    });
    connect(rem2, &QPushButton::clicked, this, [this]() {
        delete m_ios3rdFrameworks->takeItem(m_ios3rdFrameworks->currentRow());
        setDirty(true);
    });
}

void ExtensionEditorForm::buildAndroidTab(QWidget* page) {
    auto& skin = SkinManager::instance();
    auto* hdr = new QLabel(tr("Android Setup"), page);
    hdr->setGeometry(14, 9, 120, 15);
    hdr->setFont(SkinManager::uiFont(true));

    (new QLabel(tr("ClassName"), page))->setGeometry(14, 38, 60, 15);
    m_androidClassName = new QLineEdit(m_ext.androidClassName, page);
    m_androidClassName->setGeometry(74, 35, 217, 21);

    auto* gPerm = new QGroupBox(tr("Android Permissions"), page);
    gPerm->setGeometry(16, 78, 276, 152);
    m_androidPermissions = new QListWidget(gPerm);
    m_androidPermissions->setGeometry(6, 18, 264, 92);
    for (const QString& perm : m_ext.androidPermissions) m_androidPermissions->addItem(perm);

    auto* addP = new QPushButton(tr("Add"), gPerm);
    addP->setGeometry(14, 118, 75, 25);
    addP->setIcon(skin.dfmGlyph(QStringLiteral(
        "TExtensionPackageProperties_ExtensionPackageProperties_TPageControl_PageControl1_TTabSheet_TabSheet3_TGroupBox_GroupBox3_TBitBtn_BitBtn5_Glyph_Data.png")));
    auto* remP = new QPushButton(tr("Remove"), gPerm);
    remP->setGeometry(184, 118, 75, 25);
    remP->setIcon(skin.dfmGlyph(QStringLiteral(
        "TExtensionPackageProperties_ExtensionPackageProperties_TPageControl_PageControl1_TTabSheet_TabSheet3_TGroupBox_GroupBox3_TBitBtn_BitBtn6_Glyph_Data.png")));

    connect(addP, &QPushButton::clicked, this, [this]() {
        VclTextPromptDialog dlg(tr("Add Android Permission"), tr("Permission (e.g. android.permission.INTERNET):"), this);
        if (dlg.exec() == QDialog::Accepted && !dlg.text().trimmed().isEmpty()) {
            m_androidPermissions->addItem(dlg.text().trimmed());
            setDirty(true);
        }
    });
    connect(remP, &QPushButton::clicked, this, [this]() {
        delete m_androidPermissions->takeItem(m_androidPermissions->currentRow());
        setDirty(true);
    });

    auto* gGrad = new QGroupBox(tr("Inject to Gradle dependencies"), page);
    gGrad->setGeometry(16, 238, 276, 128);
    m_gradleInject = new QPlainTextEdit(m_ext.gradleInject, gGrad);
    m_gradleInject->setGeometry(6, 18, 264, 102);

    auto* gMan = new QGroupBox(tr("Inject to AndroidManifest.xml"), page);
    gMan->setGeometry(300, 10, 336, 356);
    (new QLabel(tr("Manifest Level"), gMan))->setGeometry(10, 18, 120, 14);
    m_androidManifestInject = new QPlainTextEdit(m_ext.androidManifestInject, gMan);
    m_androidManifestInject->setGeometry(6, 34, 324, 88);
    (new QLabel(tr("Application Level"), gMan))->setGeometry(10, 128, 120, 14);
    m_androidAppInject = new QPlainTextEdit(m_ext.androidInject, gMan);
    m_androidAppInject->setGeometry(6, 144, 324, 88);
    (new QLabel(tr("RunnerActivity Level"), gMan))->setGeometry(10, 238, 140, 14);
    m_androidActivityInject = new QPlainTextEdit(m_ext.androidActivityInject, gMan);
    m_androidActivityInject->setGeometry(6, 254, 324, 92);
}

void ExtensionEditorForm::buildExportTab(QWidget* page) {
    (new QLabel(tr("Add Resources"), page))->setGeometry(14, 9, 120, 14);
    (new QLabel(tr("Select resources from your project and add them to your asset package:"), page))->setGeometry(14, 24, 420, 14);
    (new QLabel(tr("Project:"), page))->setGeometry(8, 42, 60, 14);
    (new QLabel(tr("Extension:"), page))->setGeometry(414, 42, 80, 14);

    m_projResTree = new QTreeWidget(page);
    m_projResTree->setGeometry(8, 58, 224, 306);
    m_projResTree->setHeaderHidden(true);

    m_extResList = new QListWidget(page);
    m_extResList->setGeometry(414, 58, 224, 306);

    auto* moveBtn = new QPushButton(QStringLiteral("--->"), page);
    moveBtn->setGeometry(282, 112, 75, 25);
    auto* addAllBtn = new QPushButton(tr("Add All"), page);
    addAllBtn->setGeometry(282, 168, 75, 25);
    auto* remBtn = new QPushButton(tr("Remove"), page);
    remBtn->setGeometry(282, 224, 75, 25);

    connect(moveBtn, &QPushButton::clicked, this, [this]() {
        if (auto* it = m_projResTree->currentItem(); it && it->parent()) {
            const QString tag = it->data(0, Qt::UserRole).toString();
            if (!tag.isEmpty() && !m_ext.includedResources.contains(tag)) {
                m_ext.includedResources.append(tag);
                m_extResList->addItem(tag);
                setDirty(true);
            }
        }
    });
    connect(addAllBtn, &QPushButton::clicked, this, [this]() {
        for (int i = 0; i < m_projResTree->topLevelItemCount(); ++i) {
            auto* root = m_projResTree->topLevelItem(i);
            for (int j = 0; j < root->childCount(); ++j) {
                const QString tag = root->child(j)->data(0, Qt::UserRole).toString();
                if (!tag.isEmpty() && !m_ext.includedResources.contains(tag)) {
                    m_ext.includedResources.append(tag);
                    m_extResList->addItem(tag);
                }
            }
        }
        setDirty(true);
    });
    connect(remBtn, &QPushButton::clicked, this, [this]() {
        const int r = m_extResList->currentRow();
        if (r >= 0 && r < m_ext.includedResources.size()) {
            m_ext.includedResources.removeAt(r);
            delete m_extResList->takeItem(r);
            setDirty(true);
        }
    });

    rebuildExportTrees();
}

void ExtensionEditorForm::rebuildExportTrees() {
    m_projResTree->clear();
    if (m_project) {
        auto addGroup = [&](const QString& title, const QString& prefix, const QStringList& names) {
            if (names.isEmpty()) return;
            auto* g = new QTreeWidgetItem(m_projResTree, {title});
            for (const QString& nm : names) {
                auto* ch = new QTreeWidgetItem(g, {nm});
                ch->setData(0, Qt::UserRole, prefix + QLatin1Char('\\') + nm);
            }
            g->setExpanded(true);
        };
        addGroup(tr("Sprites"), QStringLiteral("Sprites"), m_project->sprites.activeNames());
        addGroup(tr("Sounds"), QStringLiteral("Sounds"), m_project->sounds.activeNames());
        addGroup(tr("Backgrounds"), QStringLiteral("Backgrounds"), m_project->backgrounds.activeNames());
        addGroup(tr("Scripts"), QStringLiteral("Scripts"), m_project->scripts.activeNames());
        addGroup(tr("Objects"), QStringLiteral("Objects"), m_project->objects.activeNames());
        addGroup(tr("Rooms"), QStringLiteral("Rooms"), m_project->rooms.activeNames());
    }
    m_extResList->clear();
    for (const QString& r : m_ext.includedResources) m_extResList->addItem(r);
}

bool ExtensionEditorForm::validateAndCommit() {
    const QString nm = m_nameEdit->text().trimmed();
    if (nm.isEmpty()) {
        VclMessageBox::warning(this, tr("Extension Properties"), tr("Extension name cannot be empty."));
        return false;
    }
    m_ext.name = nm;
    m_ext.version = QStringLiteral("%1.%2.%3")
                        .arg(m_verMajor->text().trimmed().isEmpty() ? QStringLiteral("1") : m_verMajor->text().trimmed(),
                             m_verMinor->text().trimmed().isEmpty() ? QStringLiteral("0") : m_verMinor->text().trimmed(),
                             m_verRev->text().trimmed().isEmpty() ? QStringLiteral("0") : m_verRev->text().trimmed());
    m_ext.packageId = m_pkgIdEdit->text().trimmed();
    m_ext.configCopyToMask.insert(m_activeConfig, readTargetChecklist(m_targetsList));

    m_ext.macCompilerFlags = m_macCompilerFlags->text();
    m_ext.macLinkerFlags = m_macLinkerFlags->text();
    m_ext.className = m_iosClassName->text();
    m_ext.iosPlistInject = m_iosPlistInject->toPlainText();
    m_ext.iosSystemFrameworks.clear();
    for (int i = 0; i < m_iosSysFrameworks->count(); ++i) m_ext.iosSystemFrameworks.append(m_iosSysFrameworks->item(i)->text());
    m_ext.iosThirdPartyFrameworks.clear();
    for (int i = 0; i < m_ios3rdFrameworks->count(); ++i) m_ext.iosThirdPartyFrameworks.append(m_ios3rdFrameworks->item(i)->text());

    m_ext.androidClassName = m_androidClassName->text();
    m_ext.androidPermissions.clear();
    for (int i = 0; i < m_androidPermissions->count(); ++i) m_ext.androidPermissions.append(m_androidPermissions->item(i)->text());
    m_ext.androidManifestInject = m_androidManifestInject->toPlainText();
    m_ext.androidInject = m_androidAppInject->toPlainText();
    m_ext.androidActivityInject = m_androidActivityInject->toPlainText();
    m_ext.gradleInject = m_gradleInject->toPlainText();

    // Clear rawXml so GmxBackend serializes all edited structured fields
    m_ext.rawXml.clear();

    const QString prevName = m_originalName;
    emit extensionCommitted(prevName, m_ext);
    m_originalName = m_ext.name;
    return true;
}

void ExtensionEditorForm::applyLiveEditsTo(Project& snapshot) const {
    for (auto& dst : snapshot.gmsExtensions) {
        if (dst.name == m_originalName) {
            ExtensionResource live = m_ext;
            const QString nm = m_nameEdit->text().trimmed();
            if (!nm.isEmpty()) live.name = nm;
            live.version = QStringLiteral("%1.%2.%3")
                               .arg(m_verMajor->text().trimmed().isEmpty() ? QStringLiteral("1") : m_verMajor->text().trimmed(),
                                    m_verMinor->text().trimmed().isEmpty() ? QStringLiteral("0") : m_verMinor->text().trimmed(),
                                    m_verRev->text().trimmed().isEmpty() ? QStringLiteral("0") : m_verRev->text().trimmed());
            live.packageId = m_pkgIdEdit->text().trimmed();
            live.configCopyToMask.insert(m_activeConfig, readTargetChecklist(m_targetsList));
            live.macCompilerFlags = m_macCompilerFlags->text();
            live.macLinkerFlags = m_macLinkerFlags->text();
            live.className = m_iosClassName->text();
            live.iosPlistInject = m_iosPlistInject->toPlainText();
            live.iosSystemFrameworks.clear();
            for (int i = 0; i < m_iosSysFrameworks->count(); ++i) live.iosSystemFrameworks.append(m_iosSysFrameworks->item(i)->text());
            live.iosThirdPartyFrameworks.clear();
            for (int i = 0; i < m_ios3rdFrameworks->count(); ++i) live.iosThirdPartyFrameworks.append(m_ios3rdFrameworks->item(i)->text());
            live.androidClassName = m_androidClassName->text();
            live.androidPermissions.clear();
            for (int i = 0; i < m_androidPermissions->count(); ++i) live.androidPermissions.append(m_androidPermissions->item(i)->text());
            live.androidManifestInject = m_androidManifestInject->toPlainText();
            live.androidInject = m_androidAppInject->toPlainText();
            live.androidActivityInject = m_androidActivityInject->toPlainText();
            live.gradleInject = m_gradleInject->toPlainText();
            live.rawXml.clear();
            dst = std::move(live);
            break;
        }
    }
}

void ExtensionEditorForm::onProjectResourceRenamed(ResourceCategory cat,
                                                   const QString& oldName,
                                                   const QString& newName) {
    if (cat == ResourceCategory::Extensions && oldName == m_originalName) {
        const bool matchesOrig = (m_nameEdit->text().trimmed() == m_originalName);
        m_originalName = newName;
        m_ext.name = newName;
        if (matchesOrig) {
            const bool wasDirty = isDirty();
            m_nameEdit->blockSignals(true);
            m_nameEdit->setText(newName);
            m_nameEdit->blockSignals(false);
            setDirty(wasDirty);
        }
        setWindowTitle(tr("Edit Extension Package Properties: %1").arg(newName));
        setResourceKey(QStringLiteral("res:%1:%2").arg(static_cast<int>(ResourceCategory::Extensions)).arg(newName));
    }
}

bool ExtensionEditorForm::onProjectResourceDeleted(ResourceCategory cat, const QString& name) {
    return (cat == ResourceCategory::Extensions && name == m_originalName);
}

namespace {

void showGm8ExtensionHelpDialog(const Gm8ExtensionPackage& pkg, QWidget* parent) {
    const QString helpPath = Gm8ExtensionManager::resolveHelpFilePath(pkg);
    if (!helpPath.isEmpty() && QFileInfo::exists(helpPath)) {
        if (QDesktopServices::openUrl(QUrl::fromLocalFile(helpPath))) {
            return;
        }
    }

    // Inline API reference fallback when no external help file is shipped with the extension
    VclDialog dlg(parent, VclTitleBar::CloseOnly, true);
    dlg.setWindowTitle(QObject::tr("Extension Help: %1").arg(pkg.name));
    dlg.resize(520, 400);

    auto* lay = new QVBoxLayout(dlg.contentWidget());
    lay->setContentsMargins(8, 8, 8, 8);
    lay->setSpacing(6);

    auto* text = new QPlainTextEdit(&dlg);
    text->setReadOnly(true);
    text->setFont(QFont(QStringLiteral("Consolas"), 9));

    QString doc;
    doc += QStringLiteral("Package: %1").arg(pkg.name);
    if (!pkg.version.isEmpty()) doc += QStringLiteral("  v%1").arg(pkg.version);
    doc += QLatin1Char('\n');
    if (!pkg.author.isEmpty()) doc += QStringLiteral("Author:  %1\n").arg(pkg.author);
    if (!pkg.date.isEmpty()) doc += QStringLiteral("Date:    %1\n").arg(pkg.date);
    if (!pkg.license.isEmpty()) doc += QStringLiteral("License: %1\n").arg(pkg.license);
    if (!pkg.uses.isEmpty()) doc += QStringLiteral("Uses:    %1\n").arg(pkg.uses.join(QStringLiteral(", ")));
    if (!pkg.info.isEmpty()) doc += QStringLiteral("\n%1\n").arg(pkg.info.trimmed());

    int totalFuncs = 0;
    int totalConsts = 0;
    for (const auto& f : pkg.files) {
        totalFuncs += f.functions.size();
        totalConsts += f.constants.size();
    }
    doc += QStringLiteral("\n=== Files (%1) | Functions (%2) | Constants (%3) ===\n")
               .arg(pkg.files.size())
               .arg(totalFuncs)
               .arg(totalConsts);

    for (const auto& f : pkg.files) {
        doc += QStringLiteral("\n[%1]\n").arg(f.filename);
        for (const auto& fn : f.functions) {
            if (fn.hidden) continue;
            const QString sig = fn.helpLine.trimmed().isEmpty()
                                    ? QStringLiteral("%1(...)").arg(fn.name)
                                    : fn.helpLine.trimmed();
            doc += QStringLiteral("  func   %1\n").arg(sig);
        }
        for (const auto& c : f.constants) {
            if (c.hidden) continue;
            doc += QStringLiteral("  const  %1 = %2\n").arg(c.name, c.value);
        }
    }
    text->setPlainText(doc);
    lay->addWidget(text, 1);

    auto* closeBtn = new QPushButton(QObject::tr("Close"), &dlg);
    closeBtn->setFixedSize(84, 25);
    QObject::connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    lay->addWidget(closeBtn, 0, Qt::AlignRight);
    dlg.exec();
}

} // namespace

// ============================================================================
// Exact 1:1 TExtInstallForm (281x281 client) - Install / Import GM 8.x Extensions
// ============================================================================
Gm8ExtensionInstallDialog::Gm8ExtensionInstallDialog(QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false) {
    setWindowTitle(tr("Installing Extension Packages"));
    setClientFixedSize(281, 281);
    auto* body = contentWidget();
    auto& skin = SkinManager::instance();

    auto* lbl = new QLabel(tr("Installed packages:"), body);
    lbl->setGeometry(8, 8, 160, 13);
    lbl->setFont(SkinManager::uiFont(true));

    m_extList = new QListWidget(body);
    m_extList->setGeometry(11, 24, 161, 249);
    m_extList->setToolTip(tr("Packages installed in %1")
                              .arg(QDir::toNativeSeparators(Gm8ExtensionManager::ideExtensionsDir())));

    auto* installBtn = new QPushButton(tr("Install"), body);
    installBtn->setGeometry(183, 24, 90, 25);
    installBtn->setToolTip(tr("Install .gex or .ged+.dat extension packages into the IDE extensions directory"));
    installBtn->setIcon(skin.dfmGlyph(QStringLiteral("TExtInstallForm_ExtInstallForm_TBitBtn_InstallBtn_Glyph_Data.png")));

    auto* uninstallBtn = new QPushButton(tr("Uninstall"), body);
    uninstallBtn->setGeometry(183, 64, 90, 25);
    uninstallBtn->setToolTip(tr("Uninstall the selected extension package from the IDE extensions directory"));
    uninstallBtn->setIcon(skin.dfmGlyph(QStringLiteral("TExtInstallForm_ExtInstallForm_TBitBtn_UninstallBtn_Glyph_Data.png")));

    auto* importDirBtn = new QPushButton(tr("Import Dir"), body);
    importDirBtn->setGeometry(183, 128, 90, 25);
    importDirBtn->setToolTip(tr("Batch import all .gex and .ged+.dat packages from a folder"));
    importDirBtn->setIcon(skin.dfmGlyph(QStringLiteral("TExtInstallForm_ExtInstallForm_TBitBtn_FindMoreBtn_Glyph_Data.png")));

    auto* helpBtn = new QPushButton(tr("Help"), body);
    helpBtn->setGeometry(183, 208, 90, 25);
    helpBtn->setToolTip(tr("Display the help file or function list for the selected package"));
    helpBtn->setIcon(skin.dfmGlyph(QStringLiteral("TExtInstallForm_ExtInstallForm_TBitBtn_HelpBtn_Glyph_Data.png")));

    auto* okBtn = new QPushButton(tr("OK"), body);
    okBtn->setGeometry(184, 247, 89, 25);
    okBtn->setToolTip(tr("Close the form"));
    okBtn->setIcon(skin.dfmGlyph(QStringLiteral("TExtInstallForm_ExtInstallForm_TBitBtn_OKBtn_Glyph_Data.png")));
    okBtn->setDefault(true);

    connect(installBtn, &QPushButton::clicked, this, &Gm8ExtensionInstallDialog::onInstallPackages);
    connect(uninstallBtn, &QPushButton::clicked, this, &Gm8ExtensionInstallDialog::onUninstallSelected);
    connect(importDirBtn, &QPushButton::clicked, this, &Gm8ExtensionInstallDialog::onImportDirectory);
    connect(helpBtn, &QPushButton::clicked, this, &Gm8ExtensionInstallDialog::onShowHelp);
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);

    refreshInstalledList();
}

void Gm8ExtensionInstallDialog::refreshInstalledList(const QString& selectName) {
    m_extList->clear();
    const QVector<Gm8ExtensionPackage> installed = Gm8ExtensionManager::listAvailablePackages();
    int selectRow = -1;
    for (int i = 0; i < installed.size(); ++i) {
        m_extList->addItem(installed[i].name);
        if (!selectName.isEmpty() && installed[i].name.compare(selectName, Qt::CaseInsensitive) == 0) {
            selectRow = i;
        }
    }
    if (selectRow >= 0) {
        m_extList->setCurrentRow(selectRow);
    } else if (m_extList->count() > 0) {
        m_extList->setCurrentRow(0);
    }
}

void Gm8ExtensionInstallDialog::onInstallPackages() {
    const QStringList paths = QFileDialog::getOpenFileNames(
        this,
        tr("Install Extension Packages"),
        {},
        tr("GameMaker Extension Packages (*.gex *.ged);;GEX Installers (*.gex);;Extension Definitions (*.ged);;All Files (*.*)"));
    if (paths.isEmpty()) return;

    QString lastInstalled;
    QStringList errors;
    int installedCount = 0;

    for (const QString& p : paths) {
        QString name;
        QString err;
        const bool isGex = p.endsWith(QStringLiteral(".gex"), Qt::CaseInsensitive);
        bool ok = false;
        if (isGex) {
            ok = Gm8ExtensionManager::installGexFile(p, &name, &err, true);
        } else {
            ok = Gm8ExtensionManager::installGedFile(p, &name, &err, true);
        }
        if (ok) {
            ++installedCount;
            lastInstalled = name;
            m_modified = true;
        } else {
            errors.append(QStringLiteral("%1: %2").arg(QFileInfo(p).fileName(), err));
        }
    }

    refreshInstalledList(lastInstalled);
    if (!errors.isEmpty()) {
        VclMessageBox::warning(this, tr("Install Extension Packages"),
                               tr("Installed %1 package(s), with %2 error(s):\n\n%3")
                                   .arg(installedCount)
                                   .arg(errors.size())
                                   .arg(errors.join(QLatin1Char('\n'))));
    }
}

void Gm8ExtensionInstallDialog::onImportDirectory() {
    const QString dir = QFileDialog::getExistingDirectory(
        this,
        tr("Select Folder Containing .gex or .ged/.dat Extensions"));
    if (dir.isEmpty()) return;

    QStringList imported;
    QStringList errors;
    const int count = Gm8ExtensionManager::importFromDirectory(dir, &imported, &errors, true);
    if (count > 0) {
        m_modified = true;
        refreshInstalledList(imported.last());
    }
    if (count == 0 && errors.isEmpty()) {
        VclMessageBox::information(this, tr("Import Extension Directory"),
                                   tr("No .gex or .ged+.dat extension packages were found in:\n%1")
                                       .arg(QDir::toNativeSeparators(dir)));
    } else if (!errors.isEmpty()) {
        VclMessageBox::warning(this, tr("Import Extension Directory"),
                               tr("Imported %1 package(s) into '%2'.\n\nSkipped / failed (%3):\n%4")
                                   .arg(count)
                                   .arg(QDir::toNativeSeparators(Gm8ExtensionManager::ideExtensionsDir()))
                                   .arg(errors.size())
                                   .arg(errors.mid(0, 12).join(QLatin1Char('\n'))));
    } else {
        VclMessageBox::information(this, tr("Import Extension Directory"),
                                   tr("Successfully imported %1 extension package(s) into:\n%2")
                                       .arg(count)
                                       .arg(QDir::toNativeSeparators(Gm8ExtensionManager::ideExtensionsDir())));
    }
}

void Gm8ExtensionInstallDialog::onUninstallSelected() {
    auto* item = m_extList->currentItem();
    if (!item) return;
    const QString pkgName = item->text();
    const auto ans = VclMessageBox::question(
        this,
        tr("Uninstall Extension Package"),
        tr("Uninstall extension package '%1' from the IDE extensions folder?").arg(pkgName));
    if (ans != QMessageBox::Yes) return;

    QString err;
    if (!Gm8ExtensionManager::uninstallPackage(pkgName, &err)) {
        VclMessageBox::warning(this, tr("Uninstall Extension Package"), err);
        return;
    }
    m_modified = true;
    refreshInstalledList();
}

void Gm8ExtensionInstallDialog::onShowHelp() {
    auto* item = m_extList->currentItem();
    if (!item) return;
    Gm8ExtensionPackage pkg;
    if (Gm8ExtensionManager::findPackage(item->text(), {}, {}, pkg)) {
        showGm8ExtensionHelpDialog(pkg, this);
    }
}

// ============================================================================
// Exact 1:1 TExtensionForm (402x473 client) - GM 8.0 / 8.1 / 8.2 Extension Packages
// ============================================================================
Gm8ExtensionPackagesDialog::Gm8ExtensionPackagesDialog(const QStringList& activePackages,
                                                       const QString& projectFilePath,
                                                       QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false),
      m_projectFilePath(projectFilePath),
      m_active(activePackages) {
    setWindowTitle(tr("Extension Packages"));
    setClientFixedSize(402, 473);
    auto* body = contentWidget();
    auto& skin = SkinManager::instance();

    (new QLabel(tr("Active packages:"), body))->setGeometry(8, 8, 120, 13);
    (new QLabel(tr("Available packages:"), body))->setGeometry(232, 8, 120, 13);

    m_usedList = new QListWidget(body);
    m_usedList->setGeometry(8, 25, 161, 241);
    m_availList = new QListWidget(body);
    m_availList->setGeometry(232, 24, 161, 241);

    auto* addBtn = new QPushButton(body);
    addBtn->setGeometry(176, 32, 49, 33);
    addBtn->setToolTip(tr("Add the selected package to the Used list"));
    addBtn->setIcon(skin.dfmGlyph(QStringLiteral("TExtensionForm_ExtensionForm_TBitBtn_ExtAddBtn_Glyph_Data.png")));

    auto* remBtn = new QPushButton(body);
    remBtn->setGeometry(176, 74, 49, 33);
    remBtn->setToolTip(tr("Remove the selected package from the Used list"));
    remBtn->setIcon(skin.dfmGlyph(QStringLiteral("TExtensionForm_ExtensionForm_TBitBtn_ExtRemoveBtn_Glyph_Data.png")));

    auto* infoGrp = new QGroupBox(tr(" Information "), body);
    infoGrp->setGeometry(8, 272, 385, 161);
    (new QLabel(tr("Author:"), infoGrp))->setGeometry(24, 16, 57, 13);
    m_authorLbl = new QLabel(infoGrp);
    m_authorLbl->setGeometry(88, 16, 289, 13);
    (new QLabel(tr("Version:"), infoGrp))->setGeometry(24, 32, 57, 13);
    m_versionLbl = new QLabel(infoGrp);
    m_versionLbl->setGeometry(88, 32, 289, 13);
    (new QLabel(tr("Date:"), infoGrp))->setGeometry(24, 48, 57, 13);
    m_dateLbl = new QLabel(infoGrp);
    m_dateLbl->setGeometry(88, 48, 289, 13);
    (new QLabel(tr("License:"), infoGrp))->setGeometry(24, 64, 57, 13);
    m_licenseLbl = new QLabel(infoGrp);
    m_licenseLbl->setGeometry(88, 64, 289, 13);
    (new QLabel(tr("Description:"), infoGrp))->setGeometry(9, 83, 73, 13);
    m_descLbl = new QLabel(infoGrp);
    m_descLbl->setGeometry(88, 83, 289, 70);
    m_descLbl->setWordWrap(true);
    m_descLbl->setAlignment(Qt::AlignTop | Qt::AlignLeft);

    auto* okBtn = new QPushButton(tr("OK"), body);
    okBtn->setGeometry(8, 440, 97, 25);
    okBtn->setIcon(skin.dfmGlyph(QStringLiteral("TExtensionForm_ExtensionForm_TBitBtn_OKBtn_Glyph_Data.png")));
    okBtn->setDefault(true);

    auto* helpBtn = new QPushButton(tr("Help"), body);
    helpBtn->setGeometry(151, 440, 98, 25);
    helpBtn->setIcon(skin.dfmGlyph(QStringLiteral("TExtensionForm_ExtensionForm_TBitBtn_HelpBtn_Glyph_Data.png")));

    auto* instBtn = new QPushButton(tr("Install"), body);
    instBtn->setGeometry(296, 440, 97, 25);
    instBtn->setIcon(skin.dfmGlyph(QStringLiteral("TExtensionForm_ExtensionForm_TBitBtn_InstallBtn_Glyph_Data.png")));

    connect(addBtn, &QPushButton::clicked, this, &Gm8ExtensionPackagesDialog::onAddSelected);
    connect(remBtn, &QPushButton::clicked, this, &Gm8ExtensionPackagesDialog::onRemoveSelected);
    connect(m_availList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem*) { onAddSelected(); });
    connect(m_usedList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem*) { onRemoveSelected(); });

    connect(m_usedList, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) {
        if (!it) return;
        m_availList->clearSelection();
        showPackageInfo(it->data(Qt::UserRole).toString());
    });
    connect(m_availList, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) {
        if (!it) return;
        m_usedList->clearSelection();
        showPackageInfo(it->data(Qt::UserRole).toString());
    });
    connect(m_usedList, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* cur, QListWidgetItem*) {
        if (cur) showPackageInfo(cur->data(Qt::UserRole).toString());
    });
    connect(m_availList, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* cur, QListWidgetItem*) {
        if (cur) showPackageInfo(cur->data(Qt::UserRole).toString());
    });

    connect(instBtn, &QPushButton::clicked, this, [this]() {
        Gm8ExtensionInstallDialog dlg(this);
        dlg.exec();
        reloadRepository();
        refreshLists(m_selectedPkgName);
    });
    connect(helpBtn, &QPushButton::clicked, this, &Gm8ExtensionPackagesDialog::onShowHelp);
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);

    reloadRepository();
    refreshLists();
}

void Gm8ExtensionPackagesDialog::reloadRepository() {
    m_catalog.clear();
    const QVector<Gm8ExtensionPackage> pkgs = Gm8ExtensionManager::listAvailablePackages(m_projectFilePath);
    for (const auto& pkg : pkgs) {
        m_catalog.insert(pkg.name.toLower(), pkg);
    }

    QSet<QString> activeLower;
    for (const QString& a : m_active) {
        activeLower.insert(a.trimmed().toLower());
    }

    m_available.clear();
    for (const auto& pkg : pkgs) {
        if (!activeLower.contains(pkg.name.toLower())) {
            m_available.append(pkg.name);
        }
    }
    std::sort(m_active.begin(), m_active.end(), [](const QString& a, const QString& b) {
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });
    std::sort(m_available.begin(), m_available.end(), [](const QString& a, const QString& b) {
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });
}

void Gm8ExtensionPackagesDialog::refreshLists(const QString& selectName) {
    m_usedList->blockSignals(true);
    m_availList->blockSignals(true);
    m_usedList->clear();
    m_availList->clear();

    QListWidgetItem* selUsed = nullptr;
    for (const QString& name : m_active) {
        const bool installed = m_catalog.contains(name.toLower());
        auto* it = new QListWidgetItem(installed ? name : tr("%1 [missing]").arg(name), m_usedList);
        it->setData(Qt::UserRole, name);
        if (!installed) {
            it->setForeground(QColor(0xD0, 0x55, 0x45));
        }
        if (!selectName.isEmpty() && name.compare(selectName, Qt::CaseInsensitive) == 0) {
            selUsed = it;
        }
    }

    QListWidgetItem* selAvail = nullptr;
    for (const QString& name : m_available) {
        auto* it = new QListWidgetItem(name, m_availList);
        it->setData(Qt::UserRole, name);
        if (!selectName.isEmpty() && name.compare(selectName, Qt::CaseInsensitive) == 0) {
            selAvail = it;
        }
    }

    m_usedList->blockSignals(false);
    m_availList->blockSignals(false);

    if (selUsed) {
        m_usedList->setCurrentItem(selUsed);
        showPackageInfo(selUsed->data(Qt::UserRole).toString());
    } else if (selAvail) {
        m_availList->setCurrentItem(selAvail);
        showPackageInfo(selAvail->data(Qt::UserRole).toString());
    } else if (m_usedList->count() > 0) {
        m_usedList->setCurrentRow(0);
        showPackageInfo(m_usedList->item(0)->data(Qt::UserRole).toString());
    } else if (m_availList->count() > 0) {
        m_availList->setCurrentRow(0);
        showPackageInfo(m_availList->item(0)->data(Qt::UserRole).toString());
    } else {
        showPackageInfo({});
    }
}

void Gm8ExtensionPackagesDialog::onAddSelected() {
    auto* cur = m_availList->currentItem();
    if (!cur) return;
    const QString name = cur->data(Qt::UserRole).toString();
    m_available.removeAll(name);
    if (!m_active.contains(name, Qt::CaseInsensitive)) {
        m_active.append(name);
    }
    std::sort(m_active.begin(), m_active.end(), [](const QString& a, const QString& b) {
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });
    refreshLists(name);
}

void Gm8ExtensionPackagesDialog::onRemoveSelected() {
    auto* cur = m_usedList->currentItem();
    if (!cur) return;
    const QString name = cur->data(Qt::UserRole).toString();
    m_active.removeAll(name);
    if (m_catalog.contains(name.toLower()) && !m_available.contains(name, Qt::CaseInsensitive)) {
        m_available.append(name);
        std::sort(m_available.begin(), m_available.end(), [](const QString& a, const QString& b) {
            return a.compare(b, Qt::CaseInsensitive) < 0;
        });
    }
    refreshLists(name);
}

void Gm8ExtensionPackagesDialog::onShowHelp() {
    if (m_selectedPkgName.isEmpty()) return;
    const auto it = m_catalog.constFind(m_selectedPkgName.toLower());
    if (it != m_catalog.constEnd()) {
        showGm8ExtensionHelpDialog(it.value(), this);
    } else {
        VclMessageBox::information(
            this,
            tr("Extension Package Not Installed"),
            tr("Extension package '%1' is not installed in:\n%2\n\nClick Install to import its .gex or .ged+.dat package.")
                .arg(m_selectedPkgName, QDir::toNativeSeparators(Gm8ExtensionManager::ideExtensionsDir())));
    }
}

void Gm8ExtensionPackagesDialog::showPackageInfo(const QString& pkgName) {
    m_selectedPkgName = pkgName;
    if (pkgName.isEmpty()) {
        m_authorLbl->clear();
        m_versionLbl->clear();
        m_dateLbl->clear();
        m_licenseLbl->clear();
        m_descLbl->setText(tr("No extensions installed yet.\nClick Install to import .gex or .ged+.dat packages into:\n%1")
                               .arg(QDir::toNativeSeparators(Gm8ExtensionManager::ideExtensionsDir())));
        return;
    }

    const auto it = m_catalog.constFind(pkgName.toLower());
    if (it == m_catalog.constEnd()) {
        m_authorLbl->setText(tr("<not installed>"));
        m_versionLbl->setText(QStringLiteral("-"));
        m_dateLbl->setText(QStringLiteral("-"));
        m_licenseLbl->setText(QStringLiteral("-"));
        m_descLbl->setText(tr("Package '%1' is referenced by this project but not found in '%2'. Click Install to import it.")
                               .arg(pkgName, QDir::toNativeSeparators(Gm8ExtensionManager::ideExtensionsDir())));
        return;
    }

    const Gm8ExtensionPackage& pkg = it.value();
    m_authorLbl->setText(pkg.author.isEmpty() ? QStringLiteral("-") : pkg.author);
    m_versionLbl->setText(pkg.version.isEmpty() ? QStringLiteral("-") : pkg.version);
    m_dateLbl->setText(pkg.date.isEmpty() ? QStringLiteral("-") : pkg.date);
    m_licenseLbl->setText(pkg.license.isEmpty() ? QStringLiteral("-") : pkg.license);

    if (!pkg.info.trimmed().isEmpty()) {
        m_descLbl->setText(pkg.info.trimmed());
    } else {
        int fns = 0;
        int cs = 0;
        for (const auto& f : pkg.files) {
            fns += f.functions.size();
            cs += f.constants.size();
        }
        m_descLbl->setText(tr("%1 file(s), %2 function(s), %3 constant(s).").arg(pkg.files.size()).arg(fns).arg(cs));
    }
}

} // namespace gmide

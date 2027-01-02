#include "ui/editors/IncludedFileEditorForm.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"

#include <QCheckBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

namespace gmide {

namespace {

struct TargetMaskEntry {
    const char* name;
    qint64 bit;
};

// Exact GMS 1.4 CopyToMask platform bits
constexpr TargetMaskEntry kGmsTargetPlatforms[] = {
    {"Windows",                 1LL << 6},
    {"Windows (YYC)",           1LL << 20},
    {"Mac OS X",                1LL << 1},
    {"Ubuntu (Linux)",          1LL << 7},
    {"HTML5",                   1LL << 5},
    {"Android",                 1LL << 3},
    {"iOS",                     1LL << 2},
    {"Windows Phone 8",         1LL << 11},
    {"Tizen",                   1LL << 10},
    {"Windows 8 (JS)",          1LL << 8},
    {"Windows 8 (Native)",      1LL << 9},
    {"PlayStation 4",           1LL << 18},
    {"PlayStation Vita",        1LL << 14},
    {"PlayStation 3",           1LL << 13},
    {"Xbox One",                1LL << 19},
};

} // namespace

IncludedFileEditorDialog::IncludedFileEditorDialog(const IncludedFileResource& file,
                                                   ProjectDialect dialect,
                                                   const QString& activeConfig,
                                                   QWidget* parent)
    : QDialog(parent), m_working(file), m_dialect(dialect), m_activeConfig(activeConfig) {
    const bool isGms = (dialect == ProjectDialect::GMS14);
    setWindowTitle(tr("Included File Properties"));
    setWindowIcon(SkinManager::instance().appIcon());
    resize(isGms ? 276 : 298, isGms ? 512 : 396);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_titleBar = new VclTitleBar(this, VclTitleBar::CloseOnly, false, this);
    outer->addWidget(m_titleBar, 0);

    auto* body = new QWidget(this);
    auto* lay = new QVBoxLayout(body);
    lay->setContentsMargins(8, 8, 8, 8);
    lay->setSpacing(6);

    auto* nameRow = new QHBoxLayout();
    auto* nameLbl = new QLabel(tr("File &Name:"), body);
    m_nameEdit = new QLineEdit(file.name, body);
    m_nameEdit->setFixedHeight(20);
    nameLbl->setBuddy(m_nameEdit);
    nameRow->addWidget(nameLbl);
    nameRow->addWidget(m_nameEdit, 1);
    lay->addLayout(nameRow);

    m_origLabel = new QLabel(tr("Original File: %1").arg(file.origName.isEmpty() ? tr("(none)") : file.origName), body);
    m_origLabel->setWordWrap(true);
    lay->addWidget(m_origLabel);

    auto& skin = SkinManager::instance();
    auto* loadRow = new QHBoxLayout();
    m_sizeLabel = new QLabel(tr("Size: %1 bytes").arg(file.data.isEmpty() ? file.size : static_cast<quint32>(file.data.size())), body);
    auto* loadBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TDataFileForm_DataFileForm_TBitBtn_LoadFileBtn_Glyph_Data.png")),
        tr("&Load"), body);
    loadBtn->setFixedSize(105, 25);
    connect(loadBtn, &QPushButton::clicked, this, &IncludedFileEditorDialog::onLoadFile);
    if (isGms) {
        loadRow->addWidget(m_sizeLabel, 1);
        loadRow->addWidget(loadBtn);
    } else {
        loadRow->addWidget(loadBtn);
        loadRow->addWidget(m_sizeLabel, 1);
    }
    lay->addLayout(loadRow);

    if (isGms) {
        // Exact GMS TDataFileForm Copies To checklist
        auto* copyRow = new QHBoxLayout();
        copyRow->addWidget(new QLabel(tr("Copies To :"), body));
        auto* allBtn = new QPushButton(tr("All"), body);
        allBtn->setFixedSize(72, 24);
        auto* noneBtn = new QPushButton(tr("None"), body);
        noneBtn->setFixedSize(72, 24);
        copyRow->addWidget(allBtn);
        copyRow->addWidget(noneBtn);
        lay->addLayout(copyRow);

        m_targetList = new QListWidget(body);
        const qint64 mask = file.configCopyToMask.value(activeConfig, -1LL);
        for (const auto& t : kGmsTargetPlatforms) {
            auto* it = new QListWidgetItem(QString::fromLatin1(t.name), m_targetList);
            it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
            it->setData(Qt::UserRole, QVariant::fromValue<qint64>(t.bit));
            const bool checked = (mask == -1LL) || ((mask & t.bit) != 0);
            it->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
        }
        lay->addWidget(m_targetList, 1);

        connect(allBtn, &QPushButton::clicked, this, [this]() {
            for (int i = 0; i < m_targetList->count(); ++i) m_targetList->item(i)->setCheckState(Qt::Checked);
        });
        connect(noneBtn, &QPushButton::clicked, this, [this]() {
            for (int i = 0; i < m_targetList->count(); ++i) m_targetList->item(i)->setCheckState(Qt::Unchecked);
        });
    } else {
        // Exact GM 8.1 TDataFileForm export options
        m_storeCheck = new QCheckBox(tr("&Store in the editable file"), body);
        m_storeCheck->setChecked(file.store);
        m_freeCheck = new QCheckBox(tr("Fr&ee memory after export"), body);
        m_freeCheck->setChecked(file.freeData);
        m_overwriteCheck = new QCheckBox(tr("O&verwrite the file if it exists"), body);
        m_overwriteCheck->setChecked(file.overwrite);
        m_removeEndCheck = new QCheckBox(tr("&Remove at game end"), body);
        m_removeEndCheck->setChecked(file.removeEnd);

        lay->addWidget(m_storeCheck);
        lay->addWidget(m_freeCheck);
        lay->addWidget(m_overwriteCheck);
        lay->addWidget(m_removeEndCheck);

        auto* expGrp = new QGroupBox(tr(" Export "), body);
        auto* eLay = new QVBoxLayout(expGrp);
        eLay->setContentsMargins(8, 8, 8, 8);
        eLay->setSpacing(3);
        m_expNone = new QRadioButton(tr("&Don't export automatically"), expGrp);
        m_expTemp = new QRadioButton(tr("Export to the &temporary folder"), expGrp);
        m_expGame = new QRadioButton(tr("Export to the folder containing the &game"), expGrp);
        m_expFolder = new QRadioButton(tr("Export to the following &folder:"), expGrp);
        m_exportFolderEdit = new QLineEdit(file.exportDir, expGrp);
        m_exportFolderEdit->setFixedHeight(20);

        m_expNone->setChecked(file.exportAction == 0);
        m_expTemp->setChecked(file.exportAction == 1);
        m_expGame->setChecked(file.exportAction == 2);
        m_expFolder->setChecked(file.exportAction == 3);

        eLay->addWidget(m_expNone);
        eLay->addWidget(m_expTemp);
        eLay->addWidget(m_expGame);
        eLay->addWidget(m_expFolder);
        eLay->addWidget(m_exportFolderEdit);
        lay->addWidget(expGrp);
        lay->addStretch(1);
    }

    auto* btnRow = new QHBoxLayout();
    auto* okBtn = new QPushButton(skin.toolbarIcon(18), tr("&OK"), body);
    okBtn->setFixedSize(75, 25);
    auto* cancelBtn = new QPushButton(skin.toolbarIcon(65), tr("&Cancel"), body);
    cancelBtn->setFixedSize(75, 25);
    btnRow->addWidget(okBtn);
    btnRow->addStretch(1);
    btnRow->addWidget(cancelBtn);
    lay->addLayout(btnRow);

    outer->addWidget(body, 1);

    connect(okBtn, &QPushButton::clicked, this, &IncludedFileEditorDialog::onAccept);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    m_borderCtrl = new VclWindowBorderController(this, m_titleBar, false, this);
    m_borderCtrl->applyCurrentSkin();
}

void IncludedFileEditorDialog::onLoadFile() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Select Included File"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return;
    const bool wasPlaceholder = m_working.data.isEmpty() &&
                                m_nameEdit->text().trimmed().startsWith(QStringLiteral("datafile"));
    m_working.data = f.readAll();
    m_working.size = static_cast<quint32>(m_working.data.size());
    m_working.exists = true;

    // Preserve any existing relative group subfolder, never store an absolute host path in filePath
    QString existingDir;
    if (!m_working.filePath.isEmpty()) {
        QString fp = m_working.filePath;
        fp.replace(QLatin1Char('\\'), QLatin1Char('/'));
        if (!QFileInfo(fp).isAbsolute() && !(fp.size() >= 2 && fp[1] == QLatin1Char(':'))) {
            const int slash = fp.lastIndexOf(QLatin1Char('/'));
            if (slash > 0) existingDir = fp.left(slash);
        }
    }

    const QString fn = QFileInfo(path).fileName();
    m_working.origName = fn;
    m_working.filePath = existingDir.isEmpty() ? fn : (existingDir + QLatin1Char('/') + fn);
    if (m_nameEdit->text().trimmed().isEmpty() || wasPlaceholder) {
        m_nameEdit->setText(fn);
    }
    m_origLabel->setText(tr("Original File: %1").arg(fn));
    m_sizeLabel->setText(tr("Size: %1 bytes").arg(m_working.size));
}

void IncludedFileEditorDialog::onAccept() {
    const QString name = m_nameEdit->text().trimmed();
    if (name.isEmpty()) {
        VclMessageBox::warning(this, tr("Included File"), tr("File name cannot be empty."));
        return;
    }
    QString existingDir;
    if (!m_working.filePath.isEmpty()) {
        QString fp = m_working.filePath;
        fp.replace(QLatin1Char('\\'), QLatin1Char('/'));
        if (!QFileInfo(fp).isAbsolute() && !(fp.size() >= 2 && fp[1] == QLatin1Char(':'))) {
            const int slash = fp.lastIndexOf(QLatin1Char('/'));
            if (slash > 0) existingDir = fp.left(slash);
        }
    }
    const QString bareName = QFileInfo(name).fileName();
    m_working.name = name;
    m_working.origName = bareName.isEmpty() ? name : bareName;
    m_working.filePath = existingDir.isEmpty()
                             ? m_working.origName
                             : (existingDir + QLatin1Char('/') + m_working.origName);

    if (m_dialect == ProjectDialect::GMS14 && m_targetList) {
        qint64 mask = 0;
        bool allChecked = true;
        for (int i = 0; i < m_targetList->count(); ++i) {
            if (m_targetList->item(i)->checkState() == Qt::Checked) {
                mask |= m_targetList->item(i)->data(Qt::UserRole).toLongLong();
            } else {
                allChecked = false;
            }
        }
        m_working.configCopyToMask.insert(m_activeConfig.isEmpty() ? QStringLiteral("Default") : m_activeConfig,
                                          allChecked ? -1LL : mask);
    } else if (m_storeCheck) {
        m_working.store = m_storeCheck->isChecked();
        m_working.freeData = m_freeCheck->isChecked();
        m_working.overwrite = m_overwriteCheck->isChecked();
        m_working.removeEnd = m_removeEndCheck->isChecked();
        if (m_expNone->isChecked()) m_working.exportAction = 0;
        else if (m_expTemp->isChecked()) m_working.exportAction = 1;
        else if (m_expFolder->isChecked()) m_working.exportAction = 3;
        else m_working.exportAction = 2;
        m_working.exportDir = m_exportFolderEdit->text();
    }
    accept();
}

void IncludedFileEditorDialog::paintEvent(QPaintEvent* event) {
    QDialog::paintEvent(event);
    if (m_borderCtrl) {
        QPainter p(this);
        m_borderCtrl->paintBorders(p);
    }
}

// ============================================================================
// IncludedFilesManagerDialog (GM 8.x TDataForm)
// ============================================================================
IncludedFilesManagerDialog::IncludedFilesManagerDialog(const QVector<IncludedFileResource>& files,
                                                       ProjectDialect dialect,
                                                       const QString& activeConfig,
                                                       QWidget* parent)
    : QDialog(parent), m_working(files), m_dialect(dialect), m_activeConfig(activeConfig) {
    setWindowTitle(tr("Included Files"));
    setWindowIcon(SkinManager::instance().appIcon());
    resize(340, 340);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_titleBar = new VclTitleBar(this, VclTitleBar::CloseOnly, false, this);
    outer->addWidget(m_titleBar, 0);

    auto* body = new QWidget(this);
    auto* lay = new QVBoxLayout(body);
    lay->setContentsMargins(8, 8, 8, 8);
    lay->setSpacing(8);

    auto* grp = new QGroupBox(tr(" Included Files "), body);
    auto* gLay = new QHBoxLayout(grp);
    gLay->setContentsMargins(8, 10, 8, 8);
    gLay->setSpacing(8);

    m_list = new QListWidget(grp);
    gLay->addWidget(m_list, 1);

    auto& skin = SkinManager::instance();
    auto* bCol = new QVBoxLayout();
    bCol->setSpacing(6);
    auto* addBtn = new QPushButton(skin.dfmGlyph(QStringLiteral("TDataForm_DataForm_TGroupBox_GroupBox9_TBitBtn_IncludeAddBtn_Glyph_Data.png")),    tr("&Add"),    grp);
    auto* chgBtn = new QPushButton(skin.dfmGlyph(QStringLiteral("TDataForm_DataForm_TGroupBox_GroupBox9_TBitBtn_IncludeChangeBtn_Glyph_Data.png")), tr("&Change"), grp);
    auto* delBtn = new QPushButton(skin.dfmGlyph(QStringLiteral("TDataForm_DataForm_TGroupBox_GroupBox9_TBitBtn_IncludeDeleteBtn_Glyph_Data.png")), tr("&Delete"), grp);
    auto* clrBtn = new QPushButton(skin.dfmGlyph(QStringLiteral("TDataForm_DataForm_TGroupBox_GroupBox9_TBitBtn_IncludeClearBtn_Glyph_Data.png")),  tr("C&lear"),  grp);
    for (auto* b : {addBtn, chgBtn, delBtn, clrBtn}) {
        b->setFixedSize(78, 25);
        bCol->addWidget(b);
    }
    bCol->addStretch(1);
    gLay->addLayout(bCol);
    lay->addWidget(grp, 1);

    auto* okBtn = new QPushButton(skin.toolbarIcon(18), tr("&OK"), body);
    okBtn->setFixedSize(80, 25);
    lay->addWidget(okBtn, 0, Qt::AlignCenter);

    outer->addWidget(body, 1);

    connect(addBtn, &QPushButton::clicked, this, &IncludedFilesManagerDialog::onAddFile);
    connect(chgBtn, &QPushButton::clicked, this, &IncludedFilesManagerDialog::onChangeFile);
    connect(delBtn, &QPushButton::clicked, this, &IncludedFilesManagerDialog::onDeleteFile);
    connect(clrBtn, &QPushButton::clicked, this, &IncludedFilesManagerDialog::onClearFiles);
    connect(m_list, &QListWidget::itemDoubleClicked, this, &IncludedFilesManagerDialog::onChangeFile);
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);

    refreshList();

    m_borderCtrl = new VclWindowBorderController(this, m_titleBar, false, this);
    m_borderCtrl->applyCurrentSkin();
}

void IncludedFilesManagerDialog::refreshList() {
    m_list->clear();
    for (const auto& f : m_working) {
        m_list->addItem(QStringLiteral("%1 (%2 bytes)").arg(f.name).arg(f.data.isEmpty() ? f.size : static_cast<quint32>(f.data.size())));
    }
}

void IncludedFilesManagerDialog::onAddFile() {
    IncludedFileResource fresh;
    IncludedFileEditorDialog dlg(fresh, m_dialect, m_activeConfig, this);
    if (dlg.exec() == QDialog::Accepted) {
        m_working.append(dlg.resultFile());
        refreshList();
    }
}

void IncludedFilesManagerDialog::onChangeFile() {
    const int r = m_list->currentRow();
    if (r < 0 || r >= m_working.size()) return;
    IncludedFileEditorDialog dlg(m_working[r], m_dialect, m_activeConfig, this);
    if (dlg.exec() == QDialog::Accepted) {
        m_working[r] = dlg.resultFile();
        refreshList();
    }
}

void IncludedFilesManagerDialog::onDeleteFile() {
    const int r = m_list->currentRow();
    if (r < 0 || r >= m_working.size()) return;
    m_working.removeAt(r);
    refreshList();
}

void IncludedFilesManagerDialog::onClearFiles() {
    if (m_working.isEmpty()) return;
    if (VclMessageBox::question(this, tr("Clear"), tr("Remove all included files?")) == QMessageBox::Yes) {
        m_working.clear();
        refreshList();
    }
}

void IncludedFilesManagerDialog::paintEvent(QPaintEvent* event) {
    QDialog::paintEvent(event);
    if (m_borderCtrl) {
        QPainter p(this);
        m_borderCtrl->paintBorders(p);
    }
}

} // namespace gmide

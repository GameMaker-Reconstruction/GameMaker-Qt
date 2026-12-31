#include "ui/editors/FontEditorForm.h"
#include "formats/FontAtlasBaker.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFontDatabase>
#include <QGroupBox>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSet>
#include <QVBoxLayout>
#include <algorithm>

namespace gmide {

// ============================================================================
// Exact 1:1 TFontRange Dialog (313x259 client)
// ============================================================================
FontRangeDialog::FontRangeDialog(const Project* project, QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false), m_project(project) {
    setWindowTitle(tr("Font Range"));
    setWindowIcon(SkinManager::instance().appIcon());

    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    const QString flatEdit = dark
        ? QStringLiteral("QLineEdit { background-color: #212121; color: #FFFFFF; border: 1px solid #303030; padding: 0px 3px; }")
        : QStringLiteral("QLineEdit { padding: 0px 2px; }");

    auto* body = contentWidget();
    body->setFixedSize(313, 259);

    auto* fromGrp = new QGroupBox(tr(" From Range "), body);
    fromGrp->setGeometry(14, 4, 191, 102);

    m_firstEdit = new QLineEdit(QStringLiteral("32"), fromGrp);
    m_firstEdit->setGeometry(16, 26, 55, 19);
    m_firstEdit->setValidator(new QIntValidator(0, 65535, m_firstEdit));
    m_firstEdit->setStyleSheet(flatEdit);

    auto* tillLbl = new QLabel(tr("till"), fromGrp);
    tillLbl->setAlignment(Qt::AlignCenter);
    tillLbl->setGeometry(74, 28, 34, 15);

    m_lastEdit = new QLineEdit(QStringLiteral("127"), fromGrp);
    m_lastEdit->setGeometry(112, 26, 56, 19);
    m_lastEdit->setValidator(new QIntValidator(0, 65535, m_lastEdit));
    m_lastEdit->setStyleSheet(flatEdit);

    auto* normBtn   = new QPushButton(tr("Normal"),  fromGrp); normBtn->setGeometry(16, 52, 55, 19);
    auto* asciiBtn  = new QPushButton(tr("ASCII"),   fromGrp); asciiBtn->setGeometry(112, 52, 56, 19);
    auto* digitsBtn = new QPushButton(tr("Digits"),  fromGrp); digitsBtn->setGeometry(16, 75, 55, 19);
    auto* letterBtn = new QPushButton(tr("Letters"), fromGrp); letterBtn->setGeometry(112, 75, 56, 19);

    auto* fromCodeBtn = new QPushButton(tr("From Code"), body);
    fromCodeBtn->setGeometry(219, 10, 86, 22);
    auto* fromFileBtn = new QPushButton(tr("From File"), body);
    fromFileBtn->setGeometry(219, 38, 86, 22);

    m_rangeText = new QPlainTextEdit(body);
    m_rangeText->setGeometry(8, 112, 297, 108);

    auto* okBtn = new QPushButton(tr("OK"), body);
    okBtn->setGeometry(130, 226, 75, 25);
    okBtn->setDefault(true);
    auto* cancelBtn = new QPushButton(tr("Cancel"), body);
    cancelBtn->setGeometry(230, 226, 75, 25);

    connect(normBtn,   &QPushButton::clicked, this, [this]() { setRangeValues(32, 127); });
    connect(asciiBtn,  &QPushButton::clicked, this, [this]() { setRangeValues(0, 255); });
    connect(digitsBtn, &QPushButton::clicked, this, [this]() { setRangeValues(48, 57); });
    connect(letterBtn, &QPushButton::clicked, this, [this]() { setRangeValues(65, 122); });
    connect(m_firstEdit, &QLineEdit::textEdited, this, &FontRangeDialog::rebuildPreviewFromRange);
    connect(m_lastEdit,  &QLineEdit::textEdited, this, &FontRangeDialog::rebuildPreviewFromRange);

    connect(fromCodeBtn, &QPushButton::clicked, this, [this]() {
        if (!m_project) return;
        QString allText;
        for (int i = 0; i < m_project->scripts.slotCount(); ++i) {
            if (const auto* sc = m_project->scripts.atSlot(i)) allText += sc->code;
        }
        for (int i = 0; i < m_project->objects.slotCount(); ++i) {
            if (const auto* ob = m_project->objects.atSlot(i)) {
                for (const auto& ev : ob->events) {
                    for (const auto& a : ev.actions) {
                        for (const auto& arg : a.arguments) allText += arg.value;
                    }
                }
            }
        }
        collectCharactersIntoRanges(allText);
    });

    connect(fromFileBtn, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(this, tr("Read Characters from File"), QString(), tr("Text Files (*.txt *.ini *.json *.csv);;All Files (*.*)"));
        if (path.isEmpty()) return;
        QFile f(path);
        if (f.open(QIODevice::ReadOnly)) {
            collectCharactersIntoRanges(QString::fromUtf8(f.readAll()));
        }
    });

    connect(okBtn, &QPushButton::clicked, this, [this]() {
        if (m_ranges.isEmpty()) {
            const int a = qBound(0, m_firstEdit->text().toInt(), 65535);
            const int b = qBound(a, m_lastEdit->text().toInt(), 65535);
            m_ranges.append({a, b});
        }
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    applyCurrentSkin();
    setFixedSize(sizeHint());
    setRangeValues(32, 127);
}

void FontRangeDialog::setRangeValues(int first, int last) {
    m_syncing = true;
    m_firstEdit->setText(QString::number(first));
    m_lastEdit->setText(QString::number(last));
    m_syncing = false;
    rebuildPreviewFromRange();
}

void FontRangeDialog::rebuildPreviewFromRange() {
    if (m_syncing) return;
    const int a = qBound(0, m_firstEdit->text().toInt(), 65535);
    const int b = qBound(a, m_lastEdit->text().toInt(), 65535);
    m_ranges = {{a, b}};
    QString s;
    const int cap = qMin(b, a + 1024);
    s.reserve(cap - a + 1);
    for (int c = a; c <= cap; ++c) {
        if (c >= 32 && c != 127) s.append(QChar(c));
    }
    m_rangeText->setPlainText(s);
}

void FontRangeDialog::collectCharactersIntoRanges(const QString& text) {
    QVector<int> codes;
    QSet<int> seen;
    for (const QChar ch : text) {
        const int u = ch.unicode();
        if (u >= 32 && !seen.contains(u)) {
            seen.insert(u);
            codes.append(u);
        }
    }
    if (codes.isEmpty()) return;
    std::sort(codes.begin(), codes.end());
    m_ranges.clear();
    int start = codes.first(), prev = start;
    for (int i = 1; i < codes.size(); ++i) {
        if (codes[i] == prev + 1) {
            prev = codes[i];
        } else {
            m_ranges.append({start, prev});
            start = prev = codes[i];
        }
    }
    m_ranges.append({start, prev});
    m_syncing = true;
    m_firstEdit->setText(QString::number(codes.first()));
    m_lastEdit->setText(QString::number(codes.last()));
    QString s;
    for (int u : codes) s.append(QChar(u));
    m_rangeText->setPlainText(s);
    m_syncing = false;
}

// ============================================================================
// Exact 1:1 Font Properties Editor (TFontForm: 828x339 GMS / 653x304 GM8)
// ============================================================================
FontEditorForm::FontEditorForm(const QString& resourceKey,
                               const FontResource& font,
                               const Project* project,
                               const AppSettings& settings,
                               QWidget* parent)
    : ResourceEditorWindow(resourceKey, parent),
      m_originalName(font.name),
      m_working(font),
      m_project(project),
      m_settings(settings),
      m_isGms(!project || project->dialect == ProjectDialect::GMS14) {
    setWindowTitle(tr("Font Properties: %1").arg(font.name));
    if (m_working.ranges.isEmpty()) {
        m_working.ranges.append({32, 127});
    }

    if (m_isGms) {
        buildGmsLayout();
    } else {
        buildGm8Layout();
    }

    refreshRangeList();
    refreshFontPreview();
}

void FontEditorForm::buildGmsLayout() {
    // Exact GMS 1.4 TFontForm.json (828x339 client)
    setFixedSize(828, 339);
    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    const QString flatEdit = dark
        ? QStringLiteral("QLineEdit { background-color: #212121; color: #FFFFFF; border: 1px solid #303030; padding: 0px 3px; }")
        : QStringLiteral("QLineEdit { padding: 0px 2px; }");

    auto* nameLbl = new QLabel(tr("&Name"), this);
    nameLbl->setGeometry(39, 10, 35, 15);
    m_nameEdit = new QLineEdit(m_working.name, this);
    m_nameEdit->setGeometry(78, 8, 136, 19);
    m_nameEdit->setStyleSheet(flatEdit);
    nameLbl->setBuddy(m_nameEdit);

    auto* fontLbl = new QLabel(tr("&Font"), this);
    fontLbl->setGeometry(39, 35, 35, 15);
    m_fontCombo = new QComboBox(this);
    m_fontCombo->addItems(QFontDatabase::families());
    const int fi = m_fontCombo->findText(m_working.fontName, Qt::MatchFixedString);
    if (fi >= 0) m_fontCombo->setCurrentIndex(fi);
    m_fontCombo->setGeometry(78, 33, 136, 21);
    fontLbl->setBuddy(m_fontCombo);

    // Style GroupBox (exact 6, 92, 220, 121)
    auto* styleGrp = new QGroupBox(tr(" Style "), this);
    styleGrp->setGeometry(6, 92, 220, 121);

    auto* aaLbl = new QLabel(tr("&Anti-Aliasing"), styleGrp);
    aaLbl->setGeometry(4, 28, 66, 15);
    m_aaCombo = new QComboBox(styleGrp);
    m_aaCombo->addItems({tr("off"), QStringLiteral("1"), QStringLiteral("2"), QStringLiteral("3")});
    m_aaCombo->setCurrentIndex(qBound(0, m_working.aa, 3));
    m_aaCombo->setGeometry(72, 25, 136, 21);
    aaLbl->setBuddy(m_aaCombo);

    auto* szLbl = new QLabel(tr("&Size"), styleGrp);
    szLbl->setGeometry(41, 65, 28, 15);
    m_sizeEdit = new QLineEdit(QString::number(m_working.size), styleGrp);
    m_sizeEdit->setGeometry(72, 63, 136, 19);
    m_sizeEdit->setValidator(new QIntValidator(1, 499, m_sizeEdit));
    m_sizeEdit->setStyleSheet(flatEdit);
    szLbl->setBuddy(m_sizeEdit);

    m_hqCheck = new QCheckBox(tr("&High Quality"), styleGrp);
    m_hqCheck->setChecked(m_working.renderHq);
    m_hqCheck->setGeometry(6, 88, 86, 17);

    m_boldCheck = new QCheckBox(tr("&Bold"), styleGrp);
    m_boldCheck->setChecked(m_working.bold);
    m_boldCheck->setGeometry(98, 88, 48, 17);

    m_italicCheck = new QCheckBox(tr("&Italic"), styleGrp);
    m_italicCheck->setChecked(m_working.italic);
    m_italicCheck->setGeometry(156, 88, 52, 17);

    m_includeTtfCheck = new QCheckBox(tr("Include in Asset &Package"), this);
    m_includeTtfCheck->setChecked(m_working.includeTtf);
    m_includeTtfCheck->setGeometry(46, 235, 174, 17);

    auto* tgLbl = new QLabel(tr("&Texture Group"), this);
    tgLbl->setGeometry(10, 282, 78, 15);
    m_texGroupCombo = new QComboBox(this);
    m_texGroupCombo->addItems({QStringLiteral("Default")});
    m_texGroupCombo->setCurrentIndex(m_working.texGroups.isEmpty() ? 0 : qBound(0, m_working.texGroups.first(), 0));
    m_texGroupCombo->setGeometry(92, 279, 122, 21);
    tgLbl->setBuddy(m_texGroupCombo);

    // Right: UserTextBox (232, 8, 585, 141), Range ListBox1 (232, 155, 169, 145), ExamplePanel (407, 155, 410, 145)
    m_userTextBox = new QPlainTextEdit(this);
    m_userTextBox->setPlainText(QStringLiteral("The quick brown fox jumps over the lazy dog.\n0123456789"));
    m_userTextBox->setGeometry(232, 8, 585, 141);

    m_rangeList = new QListWidget(this);
    m_rangeList->setGeometry(232, 155, 169, 145);

    auto* addBtn = new QPushButton(tr("&+"), this);
    addBtn->setGeometry(232, 303, 25, 25);
    addBtn->setToolTip(tr("Add a font range"));

    auto* remBtn = new QPushButton(tr("&-"), this);
    remBtn->setGeometry(263, 303, 25, 25);
    remBtn->setToolTip(tr("Remove selected font range"));

    auto* clrBtn = new QPushButton(tr("&Clear all"), this);
    clrBtn->setGeometry(334, 303, 67, 25);

    m_examplePanel = new QPlainTextEdit(this);
    m_examplePanel->setReadOnly(true);
    m_examplePanel->setGeometry(407, 155, 410, 145);

    auto* okBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TFontForm_FontForm_TBitBtn_OKBtn_Glyph_Data.png")),
        tr("&OK"), this);
    okBtn->setGeometry(707, 306, 110, 25);

    // Wire signals
    connect(m_nameEdit, &QLineEdit::textEdited, this, [this]() { setDirty(true); });
    connect(m_fontCombo, &QComboBox::currentTextChanged, this, [this](const QString& f) {
        m_working.fontName = f; setDirty(true); refreshFontPreview();
    });
    connect(m_sizeEdit, &QLineEdit::textEdited, this, [this](const QString& s) {
        m_working.size = qBound(1, s.toInt(), 499); setDirty(true); refreshFontPreview();
    });
    connect(m_aaCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        m_working.aa = idx; setDirty(true); refreshFontPreview();
    });
    connect(m_hqCheck, &QCheckBox::toggled, this, [this](bool on) { m_working.renderHq = on; setDirty(true); });
    connect(m_boldCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_working.bold = on; setDirty(true); refreshFontPreview();
    });
    connect(m_italicCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_working.italic = on; setDirty(true); refreshFontPreview();
    });
    connect(m_includeTtfCheck, &QCheckBox::toggled, this, [this](bool on) { m_working.includeTtf = on; setDirty(true); });
    connect(addBtn, &QPushButton::clicked, this, &FontEditorForm::onAddRange);
    connect(remBtn, &QPushButton::clicked, this, &FontEditorForm::onRemoveRange);
    connect(clrBtn, &QPushButton::clicked, this, &FontEditorForm::onClearRanges);
    connect(okBtn,  &QPushButton::clicked, this, &ResourceEditorWindow::acceptAndClose);
}

void FontEditorForm::buildGm8Layout() {
    // Exact GM 8.1 TFontForm.json (653x304 client)
    setFixedSize(653, 304);
    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    const QString flatEdit = dark
        ? QStringLiteral("QLineEdit { background-color: #212121; color: #FFFFFF; border: 1px solid #303030; padding: 0px 3px; }")
        : QStringLiteral("QLineEdit { padding: 0px 2px; }");

    auto* nameLbl = new QLabel(tr("&Name:"), this);
    nameLbl->setGeometry(8, 10, 36, 15);
    m_nameEdit = new QLineEdit(m_working.name, this);
    m_nameEdit->setGeometry(48, 8, 154, 19);
    m_nameEdit->setStyleSheet(flatEdit);
    nameLbl->setBuddy(m_nameEdit);

    auto* fontLbl = new QLabel(tr("Font:"), this);
    fontLbl->setGeometry(6, 49, 28, 15);
    m_fontCombo = new QComboBox(this);
    m_fontCombo->addItems(QFontDatabase::families());
    const int fi = m_fontCombo->findText(m_working.fontName, Qt::MatchFixedString);
    if (fi >= 0) m_fontCombo->setCurrentIndex(fi);
    m_fontCombo->setGeometry(36, 47, 166, 21);

    auto* szLbl = new QLabel(tr("Size:"), this);
    szLbl->setGeometry(6, 82, 28, 15);
    m_sizeEdit = new QLineEdit(QString::number(m_working.size), this);
    m_sizeEdit->setGeometry(36, 80, 166, 19);
    m_sizeEdit->setValidator(new QIntValidator(1, 499, m_sizeEdit));
    m_sizeEdit->setStyleSheet(flatEdit);

    m_boldCheck = new QCheckBox(tr("Bold"), this);
    m_boldCheck->setChecked(m_working.bold);
    m_boldCheck->setGeometry(53, 112, 56, 17);
    m_italicCheck = new QCheckBox(tr("Italic"), this);
    m_italicCheck->setChecked(m_working.italic);
    m_italicCheck->setGeometry(114, 112, 56, 17);

    m_aaCombo = new QComboBox(this);
    m_aaCombo->addItems({tr("off"), QStringLiteral("1"), QStringLiteral("2"), QStringLiteral("3")});
    m_aaCombo->setCurrentIndex(qBound(0, m_working.aa, 3));
    m_aaCombo->setGeometry(33, 134, 93, 21);
    auto* aaLbl = new QLabel(tr("Anti-Aliasing"), this);
    aaLbl->setGeometry(132, 137, 68, 15);

    // Character Range GroupBox (exact 8, 161, 194, 105)
    auto* rngGrp = new QGroupBox(tr(" Character Range "), this);
    rngGrp->setGeometry(8, 161, 194, 105);
    m_gm8FirstEdit = new QLineEdit(QString::number(m_working.ranges.first().start), rngGrp);
    m_gm8FirstEdit->setGeometry(16, 24, 55, 19);
    m_gm8FirstEdit->setValidator(new QIntValidator(0, 65535, m_gm8FirstEdit));
    m_gm8FirstEdit->setStyleSheet(flatEdit);

    auto* tillLbl = new QLabel(tr("till"), rngGrp);
    tillLbl->setAlignment(Qt::AlignCenter);
    tillLbl->setGeometry(74, 26, 42, 15);

    m_gm8LastEdit = new QLineEdit(QString::number(m_working.ranges.first().end), rngGrp);
    m_gm8LastEdit->setGeometry(121, 24, 56, 19);
    m_gm8LastEdit->setValidator(new QIntValidator(0, 65535, m_gm8LastEdit));
    m_gm8LastEdit->setStyleSheet(flatEdit);

    auto* normBtn = new QPushButton(tr("Normal"),  rngGrp); normBtn->setGeometry(16, 50, 55, 21);
    auto* allBtn  = new QPushButton(tr("All"),     rngGrp); allBtn->setGeometry(121, 50, 56, 21);
    auto* digBtn  = new QPushButton(tr("Digits"),  rngGrp); digBtn->setGeometry(16, 74, 55, 21);
    auto* letBtn  = new QPushButton(tr("Letters"), rngGrp); letBtn->setGeometry(121, 74, 56, 21);

    auto setGm8Rng = [this](int a, int b) {
        m_working.ranges = {{a, b}};
        m_gm8FirstEdit->setText(QString::number(a));
        m_gm8LastEdit->setText(QString::number(b));
        setDirty(true);
        refreshFontPreview();
    };
    connect(normBtn, &QPushButton::clicked, this, [=]() { setGm8Rng(32, 127); });
    connect(allBtn,  &QPushButton::clicked, this, [=]() { setGm8Rng(0, 255); });
    connect(digBtn,  &QPushButton::clicked, this, [=]() { setGm8Rng(48, 57); });
    connect(letBtn,  &QPushButton::clicked, this, [=]() { setGm8Rng(65, 122); });
    auto syncGm8Edits = [this]() {
        const int a = qBound(0, m_gm8FirstEdit->text().toInt(), 65535);
        const int b = qBound(a, m_gm8LastEdit->text().toInt(), 65535);
        m_working.ranges = {{a, b}};
        setDirty(true);
        refreshFontPreview();
    };
    connect(m_gm8FirstEdit, &QLineEdit::textEdited, this, syncGm8Edits);
    connect(m_gm8LastEdit,  &QLineEdit::textEdited, this, syncGm8Edits);

    auto* csLbl = new QLabel(tr("Character Set"), this);
    csLbl->setGeometry(8, 274, 72, 15);
    m_gm8CharsetCombo = new QComboBox(this);
    m_gm8CharsetCombo->addItems({
        QStringLiteral("ANSI_CHARSET"), QStringLiteral("DEFAULT_CHARSET"), QStringLiteral("EASTEUROPE_CHARSET"),
        QStringLiteral("RUSSIAN_CHARSET"), QStringLiteral("SYMBOL_CHARSET"), QStringLiteral("SHIFTJIS_CHARSET"),
        QStringLiteral("HANGEUL_CHARSET"), QStringLiteral("GB2312_CHARSET"), QStringLiteral("CHINESEBIG5_CHARSET")
    });
    m_gm8CharsetCombo->setCurrentIndex(1);
    m_gm8CharsetCombo->setGeometry(85, 271, 169, 21);

    m_userTextBox = new QPlainTextEdit(this);
    m_userTextBox->setPlainText(QStringLiteral("The quick brown fox jumps over the lazy dog.\n0123456789"));
    m_userTextBox->setGeometry(208, 8, 433, 113);

    m_examplePanel = new QPlainTextEdit(this);
    m_examplePanel->setReadOnly(true);
    m_examplePanel->setGeometry(208, 127, 433, 114);

    auto* okBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TFontForm_FontForm_TBitBtn_OKBtn_Glyph_Data.png")),
        tr("&OK"), this);
    okBtn->setGeometry(528, 271, 113, 25);

    connect(m_nameEdit, &QLineEdit::textEdited, this, [this]() { setDirty(true); });
    connect(m_fontCombo, &QComboBox::currentTextChanged, this, [this](const QString& f) {
        m_working.fontName = f; setDirty(true); refreshFontPreview();
    });
    connect(m_sizeEdit, &QLineEdit::textEdited, this, [this](const QString& s) {
        m_working.size = qBound(1, s.toInt(), 499); setDirty(true); refreshFontPreview();
    });
    connect(m_aaCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        m_working.aa = idx; setDirty(true); refreshFontPreview();
    });
    connect(m_boldCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_working.bold = on; setDirty(true); refreshFontPreview();
    });
    connect(m_italicCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_working.italic = on; setDirty(true); refreshFontPreview();
    });
    connect(okBtn, &QPushButton::clicked, this, &ResourceEditorWindow::acceptAndClose);
}

void FontEditorForm::refreshRangeList() {
    if (!m_rangeList) return;
    m_rangeList->clear();
    for (const auto& r : m_working.ranges) {
        m_rangeList->addItem(QStringLiteral("%1 to %2").arg(r.start).arg(r.end));
    }
    if (m_rangeList->count() > 0) m_rangeList->setCurrentRow(0);
}

void FontEditorForm::refreshFontPreview() {
    QFont f(m_working.fontName, qBound(6, m_working.size, 72));
    f.setBold(m_working.bold);
    f.setItalic(m_working.italic);
    if (m_working.aa == 0) {
        f.setStyleStrategy(QFont::NoAntialias);
    }
    if (m_userTextBox) m_userTextBox->setFont(f);
    if (m_examplePanel) {
        m_examplePanel->setFont(f);
        QString chars;
        int total = 0;
        for (const auto& r : m_working.ranges) {
            for (int c = qMax(32, r.start); c <= r.end && total < 1024; ++c) {
                if (c == 127) continue;
                chars.append(QChar(c));
                ++total;
            }
        }
        m_examplePanel->setPlainText(chars);
    }
}

void FontEditorForm::onAddRange() {
    FontRangeDialog dlg(m_project, this);
    if (dlg.exec() == QDialog::Accepted) {
        for (const auto& r : dlg.resultRanges()) {
            m_working.ranges.append(r);
        }
        setDirty(true);
        refreshRangeList();
        refreshFontPreview();
    }
}

void FontEditorForm::onRemoveRange() {
    if (!m_rangeList) return;
    const int r = m_rangeList->currentRow();
    if (r >= 0 && r < m_working.ranges.size()) {
        m_working.ranges.removeAt(r);
        setDirty(true);
        refreshRangeList();
        refreshFontPreview();
    }
}

void FontEditorForm::onClearRanges() {
    if (m_working.ranges.isEmpty()) return;
    m_working.ranges.clear();
    setDirty(true);
    refreshRangeList();
    refreshFontPreview();
}

bool FontEditorForm::validateAndCommit() {
    const QString newName = m_nameEdit->text().trimmed();
    if (newName.isEmpty()) {
        VclMessageBox::warning(this, tr("Font Properties"), tr("Font name cannot be empty."));
        return false;
    }
    if (newName != m_originalName && m_project && m_project->resourceNameExists(newName)) {
        VclMessageBox::warning(this, tr("Font Properties"),
                             tr("A resource named '%1' already exists.").arg(newName));
        return false;
    }
    m_working.name = newName;
    if (m_working.ranges.isEmpty()) {
        m_working.ranges.append({32, 127});
    }
    m_working.atlasDirty = true;
    FontAtlasBaker::bake(m_working);
    const QString prevName = m_originalName;
    emit fontCommitted(prevName, m_working);
    m_originalName = newName;
    return true;
}

void FontEditorForm::applyLiveEditsTo(Project& snapshot) const {
    QString targetName = m_originalName;
    const QString cand = m_nameEdit->text().trimmed();
    if (!cand.isEmpty() && cand != m_originalName && !snapshot.resourceNameExists(cand)) {
        if (snapshot.renameResource(ResourceCategory::Fonts, m_originalName, cand)) {
            targetName = cand;
        }
    }
    if (auto* dst = snapshot.fonts.findByName(targetName)) {
        FontResource live = m_working;
        live.name = targetName;
        if (live.ranges.isEmpty()) {
            live.ranges.append({32, 127});
        }
        if (isDirty()) {
            live.atlasDirty = true;
        }
        *dst = std::move(live);
    }
}

void FontEditorForm::onProjectResourceRenamed(ResourceCategory cat,
                                              const QString& oldName,
                                              const QString& newName) {
    if (cat == ResourceCategory::Fonts && oldName == m_originalName) {
        const bool matchesOrig = (m_nameEdit->text().trimmed() == m_originalName);
        m_originalName = newName;
        m_working.name = newName;
        if (matchesOrig) {
            const bool wasDirty = isDirty();
            m_nameEdit->blockSignals(true);
            m_nameEdit->setText(newName);
            m_nameEdit->blockSignals(false);
            setDirty(wasDirty);
        }
        setWindowTitle(tr("Font Properties: %1").arg(newName));
        setResourceKey(QStringLiteral("res:%1:%2").arg(static_cast<int>(ResourceCategory::Fonts)).arg(newName));
    }
}

bool FontEditorForm::onProjectResourceDeleted(ResourceCategory cat, const QString& name) {
    return (cat == ResourceCategory::Fonts && name == m_originalName);
}

} // namespace gmide

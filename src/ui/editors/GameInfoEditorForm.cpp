#include "ui/editors/GameInfoEditorForm.h"
#include "skin/ColPalette.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QDialog>
#include <QFile>
#include <QFileDialog>
#include <QFontComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QPushButton>
#include <QSpinBox>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextEdit>
#include <QTextList>
#include <QToolBar>
#include <QVBoxLayout>

namespace gmide {

namespace {

// 1:1 GM 8.1 THelpOptionsForm ("Game Information Options", 314x329)
class HelpOptionsDialog : public QDialog {
public:
    HelpOptionsDialog(GameInfoResource& info, QWidget* parent = nullptr) : QDialog(parent), m_info(info) {
        setWindowTitle(tr("Game Information Options"));
        setWindowIcon(SkinManager::instance().appIcon());
        resize(326, 356);

        auto* outer = new QVBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        outer->setSpacing(0);

        m_titleBar = new VclTitleBar(this, VclTitleBar::CloseOnly, false, this);
        outer->addWidget(m_titleBar, 0);

        auto* body = new QWidget(this);
        auto* lay = new QVBoxLayout(body);
        lay->setContentsMargins(10, 10, 10, 10);
        lay->setSpacing(8);

        m_sepCheck = new QCheckBox(tr("&Show help in a separate window"), body);
        m_sepCheck->setChecked(info.newWindow);
        lay->addWidget(m_sepCheck);

        m_panel = new QWidget(body);
        auto* pLay = new QVBoxLayout(m_panel);
        pLay->setContentsMargins(12, 4, 0, 4);
        pLay->setSpacing(6);

        auto* capRow = new QHBoxLayout();
        auto* capLbl = new QLabel(tr("&Window Caption:"), m_panel);
        m_capEdit = new QLineEdit(info.caption, m_panel);
        capLbl->setBuddy(m_capEdit);
        capRow->addWidget(capLbl);
        capRow->addWidget(m_capEdit, 1);
        pLay->addLayout(capRow);

        auto* posGrp = new QGroupBox(tr(" Position "), m_panel);
        auto* pg = new QGridLayout(posGrp);
        auto* lLbl = new QLabel(tr("&Left:"), posGrp);
        m_leftSpin = new QSpinBox(posGrp); m_leftSpin->setRange(-1, 9999); m_leftSpin->setValue(info.left);
        lLbl->setBuddy(m_leftSpin);
        pg->addWidget(lLbl, 0, 0); pg->addWidget(m_leftSpin, 0, 1);

        auto* wLbl = new QLabel(tr("W&idth:"), posGrp);
        m_wSpin = new QSpinBox(posGrp); m_wSpin->setRange(100, 9999); m_wSpin->setValue(info.width);
        wLbl->setBuddy(m_wSpin);
        pg->addWidget(wLbl, 0, 2); pg->addWidget(m_wSpin, 0, 3);

        auto* tLbl = new QLabel(tr("&Top:"), posGrp);
        m_topSpin = new QSpinBox(posGrp); m_topSpin->setRange(-1, 9999); m_topSpin->setValue(info.top);
        tLbl->setBuddy(m_topSpin);
        pg->addWidget(tLbl, 1, 0); pg->addWidget(m_topSpin, 1, 1);

        auto* hLbl = new QLabel(tr("&Height:"), posGrp);
        m_hSpin = new QSpinBox(posGrp); m_hSpin->setRange(80, 9999); m_hSpin->setValue(info.height);
        hLbl->setBuddy(m_hSpin);
        pg->addWidget(hLbl, 1, 2); pg->addWidget(m_hSpin, 1, 3);
        pLay->addWidget(posGrp);

        m_borderCheck = new QCheckBox(tr("Show the window &border and caption"), m_panel);
        m_borderCheck->setChecked(info.border);
        m_sizeCheck = new QCheckBox(tr("&Allow the player to resize the window"), m_panel);
        m_sizeCheck->setChecked(info.resizable);
        m_topCheck = new QCheckBox(tr("Sta&y always on top"), m_panel);
        m_topCheck->setChecked(info.onTop);
        m_freezeCheck = new QCheckBox(tr("St&op the game while showing help"), m_panel);
        m_freezeCheck->setChecked(info.freezeGame);

        pLay->addWidget(m_borderCheck);
        pLay->addWidget(m_sizeCheck);
        pLay->addWidget(m_topCheck);
        pLay->addWidget(m_freezeCheck);
        m_panel->setEnabled(info.newWindow);
        lay->addWidget(m_panel, 1);

        connect(m_sepCheck, &QCheckBox::toggled, m_panel, &QWidget::setEnabled);

        auto& skin = SkinManager::instance();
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

        connect(okBtn, &QPushButton::clicked, this, [this]() {
            m_info.newWindow = m_sepCheck->isChecked();
            m_info.caption = m_capEdit->text();
            m_info.left = m_leftSpin->value();
            m_info.top = m_topSpin->value();
            m_info.width = m_wSpin->value();
            m_info.height = m_hSpin->value();
            m_info.border = m_borderCheck->isChecked();
            m_info.resizable = m_sizeCheck->isChecked();
            m_info.onTop = m_topCheck->isChecked();
            m_info.freezeGame = m_freezeCheck->isChecked();
            accept();
        });
        connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

        m_borderCtrl = new VclWindowBorderController(this, m_titleBar, false, this);
        m_borderCtrl->applyCurrentSkin();
    }

protected:
    void paintEvent(QPaintEvent* event) override {
        QDialog::paintEvent(event);
        if (m_borderCtrl) {
            QPainter p(this);
            m_borderCtrl->paintBorders(p);
        }
    }

private:
    GameInfoResource& m_info;
    VclTitleBar* m_titleBar = nullptr;
    VclWindowBorderController* m_borderCtrl = nullptr;
    QCheckBox* m_sepCheck = nullptr;
    QWidget* m_panel = nullptr;
    QLineEdit* m_capEdit = nullptr;
    QSpinBox* m_leftSpin = nullptr;
    QSpinBox* m_topSpin = nullptr;
    QSpinBox* m_wSpin = nullptr;
    QSpinBox* m_hSpin = nullptr;
    QCheckBox* m_borderCheck = nullptr;
    QCheckBox* m_sizeCheck = nullptr;
    QCheckBox* m_topCheck = nullptr;
    QCheckBox* m_freezeCheck = nullptr;
};

// Lightweight RTF parser sufficient for GameMaker Game Information RTF documents
void parseRtfIntoDocument(const QString& rtf, QTextEdit* editor) {
    editor->clear();
    if (!rtf.trimmed().startsWith(QStringLiteral("{\\rtf"))) {
        editor->setPlainText(rtf);
        return;
    }

    QMap<int, QString> fontTable;
    QVector<QColor> colorTable;
    colorTable.append(QColor(0, 0, 0));

    struct RtfState {
        QString fontFamily = QStringLiteral("Arial");
        double fontSize = 10.0;
        bool bold = false;
        bool italic = false;
        bool underline = false;
        QColor color = QColor(0, 0, 0);
        Qt::Alignment align = Qt::AlignLeft;
        bool skipGroup = false;
    };

    QVector<RtfState> stack;
    stack.append(RtfState{});

    QTextCursor cur(editor->document());
    auto makeFmt = [&](const RtfState& st) {
        QTextCharFormat f;
        f.setFontFamilies({st.fontFamily});
        f.setFontPointSize(st.fontSize);
        f.setFontWeight(st.bold ? QFont::Bold : QFont::Normal);
        f.setFontItalic(st.italic);
        f.setFontUnderline(st.underline);
        f.setForeground(st.color);
        return f;
    };

    // Quick pre-scan for \fonttbl and \colortbl
    {
        const int ftIdx = rtf.indexOf(QStringLiteral("{\\fonttbl"));
        if (ftIdx >= 0) {
            int depth = 0, end = ftIdx;
            for (; end < rtf.size(); ++end) {
                if (rtf[end] == QLatin1Char('{')) ++depth;
                else if (rtf[end] == QLatin1Char('}') && --depth == 0) break;
            }
            const QString ft = rtf.mid(ftIdx, end - ftIdx);
            int p = 0;
            while ((p = ft.indexOf(QStringLiteral("\\f"), p)) >= 0) {
                p += 2;
                int numEnd = p;
                while (numEnd < ft.size() && ft[numEnd].isDigit()) ++numEnd;
                if (numEnd > p) {
                    const int fnum = ft.mid(p, numEnd - p).toInt();
                    const int semi = ft.indexOf(QLatin1Char(';'), numEnd);
                    if (semi > numEnd) {
                        QString chunk = ft.mid(numEnd, semi - numEnd);
                        const int sp = chunk.lastIndexOf(QLatin1Char(' '));
                        if (sp >= 0) chunk = chunk.mid(sp + 1);
                        fontTable.insert(fnum, chunk.trimmed());
                    }
                }
            }
        }
        const int ctIdx = rtf.indexOf(QStringLiteral("{\\colortbl"));
        if (ctIdx >= 0) {
            const int end = rtf.indexOf(QLatin1Char('}'), ctIdx);
            if (end > ctIdx) {
                const QString ct = rtf.mid(ctIdx + 10, end - ctIdx - 10);
                const QStringList entries = ct.split(QLatin1Char(';'));
                colorTable.clear();
                for (const QString& e : entries) {
                    int r = 0, g = 0, b = 0;
                    auto grab = [&](const QString& k) {
                        const int i = e.indexOf(k);
                        if (i < 0) return 0;
                        int p = i + k.size(), q = p;
                        while (q < e.size() && e[q].isDigit()) ++q;
                        return e.mid(p, q - p).toInt();
                    };
                    if (e.contains(QStringLiteral("\\red"))) {
                        r = grab(QStringLiteral("\\red"));
                        g = grab(QStringLiteral("\\green"));
                        b = grab(QStringLiteral("\\blue"));
                        colorTable.append(QColor(r, g, b));
                    } else {
                        colorTable.append(QColor(0, 0, 0));
                    }
                }
            }
        }
    }

    bool firstBlock = true;
    int i = 0;
    const int n = rtf.size();
    while (i < n) {
        const QChar c = rtf[i];
        if (c == QLatin1Char('{')) {
            stack.append(stack.last());
            ++i;
            continue;
        }
        if (c == QLatin1Char('}')) {
            if (stack.size() > 1) stack.removeLast();
            ++i;
            continue;
        }
        if (c.unicode() < 0x20) {
            ++i;
            continue;
        }
        if (c == QLatin1Char('\\')) {
            ++i;
            if (i >= n) break;
            const QChar nc = rtf[i];
            if (nc == QLatin1Char('\\') || nc == QLatin1Char('{') || nc == QLatin1Char('}')) {
                if (!stack.last().skipGroup) {
                    cur.insertText(QString(nc), makeFmt(stack.last()));
                }
                ++i;
                continue;
            }
            if (nc == QLatin1Char('\'')) {
                if (i + 2 < n) {
                    const int byteVal = rtf.mid(i + 1, 2).toInt(nullptr, 16);
                    if (!stack.last().skipGroup) {
                        cur.insertText(QString(QLatin1Char(static_cast<char>(byteVal))), makeFmt(stack.last()));
                    }
                    i += 3;
                } else {
                    ++i;
                }
                continue;
            }
            if (nc == QLatin1Char('*')) {
                stack.last().skipGroup = true;
                ++i;
                continue;
            }
            int wStart = i;
            while (i < n && rtf[i].isLetter()) ++i;
            const QString word = rtf.mid(wStart, i - wStart);
            bool hasParam = false;
            int param = 0;
            if (i < n && (rtf[i] == QLatin1Char('-') || rtf[i].isDigit())) {
                hasParam = true;
                int pStart = i;
                if (rtf[i] == QLatin1Char('-')) ++i;
                while (i < n && rtf[i].isDigit()) ++i;
                param = rtf.mid(pStart, i - pStart).toInt();
            }
            if (i < n && rtf[i] == QLatin1Char(' ')) ++i;

            auto& st = stack.last();
            if (word == QStringLiteral("fonttbl") || word == QStringLiteral("colortbl") ||
                word == QStringLiteral("stylesheet") || word == QStringLiteral("info") ||
                word == QStringLiteral("generator")) {
                st.skipGroup = true;
                continue;
            }
            if (st.skipGroup) continue;

            if (word == QStringLiteral("b")) st.bold = !hasParam || param != 0;
            else if (word == QStringLiteral("i")) st.italic = !hasParam || param != 0;
            else if (word == QStringLiteral("ul")) st.underline = !hasParam || param != 0;
            else if (word == QStringLiteral("ulnone")) st.underline = false;
            else if (word == QStringLiteral("fs") && hasParam) st.fontSize = qMax(6.0, param / 2.0);
            else if (word == QStringLiteral("f") && hasParam && fontTable.contains(param)) st.fontFamily = fontTable.value(param);
            else if (word == QStringLiteral("cf") && hasParam && param >= 0 && param < colorTable.size()) st.color = colorTable[param];
            else if (word == QStringLiteral("ql")) st.align = Qt::AlignLeft;
            else if (word == QStringLiteral("qc")) st.align = Qt::AlignHCenter;
            else if (word == QStringLiteral("qr")) st.align = Qt::AlignRight;
            else if (word == QStringLiteral("pard")) {
                st.align = Qt::AlignLeft;
                if (!firstBlock) {
                    QTextBlockFormat bf;
                    bf.setAlignment(st.align);
                    cur.setBlockFormat(bf);
                }
            } else if (word == QStringLiteral("par") || word == QStringLiteral("line")) {
                cur.insertBlock();
                firstBlock = false;
                QTextBlockFormat bf;
                bf.setAlignment(st.align);
                cur.setBlockFormat(bf);
            } else if (word == QStringLiteral("tab")) {
                cur.insertText(QStringLiteral("\t"), makeFmt(st));
            } else if (word == QStringLiteral("u") && hasParam) {
                const quint16 cp = static_cast<quint16>(param < 0 ? param + 65536 : param);
                cur.insertText(QString(QChar(cp)), makeFmt(st));
                if (i < n && rtf[i] == QLatin1Char('?')) ++i;
            }
            continue;
        }

        if (!stack.last().skipGroup) {
            if (firstBlock) {
                QTextBlockFormat bf;
                bf.setAlignment(stack.last().align);
                cur.setBlockFormat(bf);
                firstBlock = false;
            }
            cur.insertText(QString(c), makeFmt(stack.last()));
        }
        ++i;
    }
}

QString serializeDocumentToRtf(const QTextDocument* doc) {
    QStringList fonts = {QStringLiteral("Arial")};
    QVector<QColor> colors = {QColor(0, 0, 0)};

    auto fontId = [&](const QString& fam) {
        const QString f = fam.isEmpty() ? QStringLiteral("Arial") : fam;
        int idx = fonts.indexOf(f);
        if (idx < 0) { idx = fonts.size(); fonts.append(f); }
        return idx;
    };
    auto colorId = [&](const QColor& c) {
        int idx = colors.indexOf(c);
        if (idx < 0) { idx = colors.size(); colors.append(c); }
        return idx + 1; // RTF \colortbl index 0 is auto
    };

    // Pass 1: collect tables & emit body
    QString body;
    for (QTextBlock blk = doc->begin(); blk.isValid(); blk = blk.next()) {
        const Qt::Alignment al = blk.blockFormat().alignment();
        body += QStringLiteral("\\pard");
        if (al & Qt::AlignHCenter) body += QStringLiteral("\\qc");
        else if (al & Qt::AlignRight) body += QStringLiteral("\\qr");

        for (auto it = blk.begin(); !it.atEnd(); ++it) {
            const QTextFragment frag = it.fragment();
            if (!frag.isValid()) continue;
            const QTextCharFormat cf = frag.charFormat();
            const QString fam = cf.fontFamilies().toStringList().isEmpty()
                                    ? QStringLiteral("Arial")
                                    : cf.fontFamilies().toStringList().first();
            const int fid = fontId(fam);
            const int halfPts = qRound((cf.fontPointSize() > 0 ? cf.fontPointSize() : 10.0) * 2.0);
            const int cid = colorId(cf.foreground().color());

            body += QStringLiteral("{\\f%1\\fs%2\\cf%3").arg(fid).arg(halfPts).arg(cid);
            if (cf.fontWeight() >= QFont::Bold) body += QStringLiteral("\\b");
            if (cf.fontItalic()) body += QStringLiteral("\\i");
            if (cf.fontUnderline()) body += QStringLiteral("\\ul");
            body += QLatin1Char(' ');

            const QString txt = frag.text();
            for (QChar ch : txt) {
                if (ch == QLatin1Char('\\') || ch == QLatin1Char('{') || ch == QLatin1Char('}')) {
                    body += QLatin1Char('\\');
                    body += ch;
                } else if (ch == QLatin1Char('\t')) {
                    body += QStringLiteral("\\tab ");
                } else if (ch.unicode() < 128) {
                    body += ch;
                } else {
                    body += QStringLiteral("\\u%1?").arg(static_cast<int>(static_cast<qint16>(ch.unicode())));
                }
            }
            body += QLatin1Char('}');
        }
        body += QStringLiteral("\\par\r\n");
    }

    QString out = QStringLiteral("{\\rtf1\\ansi\\deff0{\\fonttbl");
    for (int i = 0; i < fonts.size(); ++i) {
        out += QStringLiteral("{\\f%1\\fnil %2;}").arg(i).arg(fonts[i]);
    }
    out += QStringLiteral("}\r\n{\\colortbl;");
    for (const QColor& c : colors) {
        out += QStringLiteral("\\red%1\\green%2\\blue%3;").arg(c.red()).arg(c.green()).arg(c.blue());
    }
    out += QStringLiteral("}\r\n\\viewkind4\\uc1\r\n");
    out += body;
    out += QStringLiteral("}\r\n");
    return out;
}

} // namespace

GameInfoEditorForm::GameInfoEditorForm(const QString& resourceKey,
                                       const GameInfoResource& info,
                                       ProjectDialect dialect,
                                       QWidget* parent)
    : ResourceEditorWindow(resourceKey, parent), m_working(info), m_dialect(dialect) {
    setWindowTitle(tr("Game Information"));
    resize(691, 420); // Exact THelpForm.json 691x402

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto& skin = SkinManager::instance();

    // --- MenuBar (exact THelpForm.json File / Edit / Format) ---
    auto* menuBar = new QMenuBar(this);
    QMenu* fileMenu = menuBar->addMenu(tr("&File"));
    fileMenu->addAction(tr("&Load from a file..."), this, &GameInfoEditorForm::onLoadRtf);
    fileMenu->addAction(tr("&Save to a file..."), this, &GameInfoEditorForm::onSaveRtf);
    if (dialect != ProjectDialect::GMS14) {
        fileMenu->addSeparator();
        fileMenu->addAction(tr("Window &Options..."), this, &GameInfoEditorForm::onWindowOptions);
    }
    fileMenu->addSeparator();
    fileMenu->addAction(tr("&Close saving changes"), this, &ResourceEditorWindow::acceptAndClose);

    QMenu* editMenu = menuBar->addMenu(tr("&Edit"));
    QMenu* fmtMenu = menuBar->addMenu(tr("F&ormat"));
    root->addWidget(menuBar, 0);

    // --- Formatting ToolBar (exact THelpForm.json button order & ImageIndex) ---
    auto* tb = new QToolBar(this);
    tb->setMovable(false);
    tb->setIconSize(QSize(16, 16));
    tb->setFixedHeight(28);

    QAction* actOk = tb->addAction(skin.toolbarIcon(18), tr("OK"));
    connect(actOk, &QAction::triggered, this, &ResourceEditorWindow::acceptAndClose);
    tb->addSeparator();

    QAction* actCut = tb->addAction(skin.toolbarIcon(5), tr("Cut"));
    QAction* actCopy = tb->addAction(skin.toolbarIcon(6), tr("Copy"));
    QAction* actPaste = tb->addAction(skin.toolbarIcon(7), tr("Paste"));
    tb->addSeparator();

    m_fontCombo = new QFontComboBox(tb);
    m_fontCombo->setFixedSize(145, 21);
    m_fontCombo->setEditable(false);
    tb->addWidget(m_fontCombo);

    m_sizeSpin = new QSpinBox(tb);
    m_sizeSpin->setRange(6, 72);
    m_sizeSpin->setValue(10);
    m_sizeSpin->setFixedSize(56, 21);
    tb->addWidget(m_sizeSpin);
    tb->addSeparator();

    m_actBold = tb->addAction(skin.toolbarIcon(28), tr("Bold"));
    m_actBold->setCheckable(true);
    m_actItalic = tb->addAction(skin.toolbarIcon(29), tr("Italic"));
    m_actItalic->setCheckable(true);
    m_actUnderline = tb->addAction(skin.toolbarIcon(30), tr("Underline"));
    m_actUnderline->setCheckable(true);
    tb->addSeparator();

    QAction* actColor = tb->addAction(skin.toolbarIcon(35), tr("Text Color"));
    QAction* actBgColor = tb->addAction(skin.toolbarIcon(36), tr("Background Color"));
    tb->addSeparator();

    m_actLeft = tb->addAction(skin.toolbarIcon(31), tr("Align Left"));
    m_actLeft->setCheckable(true);
    m_actCenter = tb->addAction(skin.toolbarIcon(32), tr("Align Center"));
    m_actCenter->setCheckable(true);
    m_actRight = tb->addAction(skin.toolbarIcon(33), tr("Align Right"));
    m_actRight->setCheckable(true);
    tb->addSeparator();

    m_actBullets = tb->addAction(skin.toolbarIcon(34), tr("Bullets"));
    m_actBullets->setCheckable(true);

    if (dialect != ProjectDialect::GMS14) {
        tb->addSeparator();
        QAction* actOpts = tb->addAction(skin.toolbarIcon(39), tr("Options..."));
        actOpts->setToolTip(tr("Game Information Window Options"));
        connect(actOpts, &QAction::triggered, this, &GameInfoEditorForm::onWindowOptions);
    }

    root->addWidget(tb, 0);

    // --- Rich Text Editor ---
    m_editor = new QTextEdit(this);
    m_editor->setAcceptRichText(true);
    root->addWidget(m_editor, 1);

    // Populate Edit / Format menus
    editMenu->addAction(tr("&Undo"), m_editor, &QTextEdit::undo);
    editMenu->addSeparator();
    editMenu->addAction(actCut);
    editMenu->addAction(actCopy);
    editMenu->addAction(actPaste);
    editMenu->addSeparator();
    editMenu->addAction(tr("Select &All"), m_editor, &QTextEdit::selectAll);

    fmtMenu->addAction(m_actBold);
    fmtMenu->addAction(m_actItalic);
    fmtMenu->addAction(m_actUnderline);
    fmtMenu->addSeparator();
    fmtMenu->addAction(actColor);
    fmtMenu->addAction(actBgColor);
    fmtMenu->addSeparator();
    fmtMenu->addAction(m_actLeft);
    fmtMenu->addAction(m_actCenter);
    fmtMenu->addAction(m_actRight);
    fmtMenu->addSeparator();
    fmtMenu->addAction(m_actBullets);

    connect(actCut, &QAction::triggered, m_editor, &QTextEdit::cut);
    connect(actCopy, &QAction::triggered, m_editor, &QTextEdit::copy);
    connect(actPaste, &QAction::triggered, m_editor, &QTextEdit::paste);

    connect(m_fontCombo, &QFontComboBox::currentFontChanged, this, [this](const QFont& f) {
        QTextCharFormat fmt;
        fmt.setFontFamilies({f.family()});
        m_editor->mergeCurrentCharFormat(fmt);
        setDirty(true);
    });
    connect(m_sizeSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int pt) {
        QTextCharFormat fmt;
        fmt.setFontPointSize(pt);
        m_editor->mergeCurrentCharFormat(fmt);
        setDirty(true);
    });
    connect(m_actBold, &QAction::triggered, this, [this](bool on) {
        QTextCharFormat fmt;
        fmt.setFontWeight(on ? QFont::Bold : QFont::Normal);
        m_editor->mergeCurrentCharFormat(fmt);
        setDirty(true);
    });
    connect(m_actItalic, &QAction::triggered, this, [this](bool on) {
        QTextCharFormat fmt;
        fmt.setFontItalic(on);
        m_editor->mergeCurrentCharFormat(fmt);
        setDirty(true);
    });
    connect(m_actUnderline, &QAction::triggered, this, [this](bool on) {
        QTextCharFormat fmt;
        fmt.setFontUnderline(on);
        m_editor->mergeCurrentCharFormat(fmt);
        setDirty(true);
    });
    connect(actColor, &QAction::triggered, this, &GameInfoEditorForm::onPickTextColor);
    connect(actBgColor, &QAction::triggered, this, &GameInfoEditorForm::onPickBackColor);
    connect(m_actLeft, &QAction::triggered, this, [this]() { m_editor->setAlignment(Qt::AlignLeft); setDirty(true); });
    connect(m_actCenter, &QAction::triggered, this, [this]() { m_editor->setAlignment(Qt::AlignHCenter); setDirty(true); });
    connect(m_actRight, &QAction::triggered, this, [this]() { m_editor->setAlignment(Qt::AlignRight); setDirty(true); });
    connect(m_actBullets, &QAction::triggered, this, [this](bool on) {
        QTextCursor tc = m_editor->textCursor();
        if (on) {
            tc.createList(QTextListFormat::ListDisc);
        } else if (auto* list = tc.currentList()) {
            list->remove(tc.block());
        }
        setDirty(true);
    });

    applyEditorBackgroundColor();
    loadRtfIntoEditor(info.rtfText);

    connect(m_editor, &QTextEdit::cursorPositionChanged, this, &GameInfoEditorForm::onSyncToolbarState);
    connect(m_editor, &QTextEdit::textChanged, this, [this]() { setDirty(true); });
    onSyncToolbarState();
}

void GameInfoEditorForm::applyEditorBackgroundColor() {
    const QColor bg = ColPalette::fromDelphiColorRef(m_working.bgColor);
    m_editor->setStyleSheet(QStringLiteral("QTextEdit { background-color: %1; color: #000000; }").arg(bg.name()));
}

void GameInfoEditorForm::loadRtfIntoEditor(const QString& rtf) {
    parseRtfIntoDocument(rtf, m_editor);
}

QString GameInfoEditorForm::exportEditorToRtf() const {
    return serializeDocumentToRtf(m_editor->document());
}

void GameInfoEditorForm::onLoadRtf() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Load Game Information"), QString(),
                                                      tr("Rich Text Files (*.rtf);;Text Files (*.txt);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (f.open(QIODevice::ReadOnly)) {
        loadRtfIntoEditor(QString::fromUtf8(f.readAll()));
        setDirty(true);
    }
}

void GameInfoEditorForm::onSaveRtf() {
    const QString path = QFileDialog::getSaveFileName(this, tr("Save Game Information"), QStringLiteral("help.rtf"),
                                                      tr("Rich Text Files (*.rtf);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(exportEditorToRtf().toUtf8());
    }
}

void GameInfoEditorForm::onPickTextColor() {
    const QColor c = QColorDialog::getColor(m_editor->textColor(), this, tr("Text Color"));
    if (c.isValid()) {
        m_editor->setTextColor(c);
        setDirty(true);
    }
}

void GameInfoEditorForm::onPickBackColor() {
    const QColor cur = ColPalette::fromDelphiColorRef(m_working.bgColor);
    const QColor c = QColorDialog::getColor(cur, this, tr("Background Color"));
    if (c.isValid()) {
        m_working.bgColor = ColPalette::toDelphiColorRef(c);
        applyEditorBackgroundColor();
        setDirty(true);
    }
}

void GameInfoEditorForm::onWindowOptions() {
    HelpOptionsDialog dlg(m_working, this);
    if (dlg.exec() == QDialog::Accepted) {
        setDirty(true);
    }
}

void GameInfoEditorForm::onSyncToolbarState() {
    const QTextCharFormat cf = m_editor->currentCharFormat();
    m_actBold->setChecked(cf.fontWeight() >= QFont::Bold);
    m_actItalic->setChecked(cf.fontItalic());
    m_actUnderline->setChecked(cf.fontUnderline());
    m_sizeSpin->blockSignals(true);
    m_sizeSpin->setValue(cf.fontPointSize() > 0 ? qRound(cf.fontPointSize()) : 10);
    m_sizeSpin->blockSignals(false);

    const Qt::Alignment al = m_editor->alignment();
    m_actLeft->setChecked(al & Qt::AlignLeft);
    m_actCenter->setChecked(al & Qt::AlignHCenter);
    m_actRight->setChecked(al & Qt::AlignRight);
    m_actBullets->setChecked(m_editor->textCursor().currentList() != nullptr);
}

bool GameInfoEditorForm::validateAndCommit() {
    m_working.rtfText = exportEditorToRtf();
    emit gameInfoCommitted(m_working);
    return true;
}

void GameInfoEditorForm::applyLiveEditsTo(Project& snapshot) const {
    if (!isDirty()) return;
    GameInfoResource live = m_working;
    live.rtfText = exportEditorToRtf();
    snapshot.gameInfo = std::move(live);
}

} // namespace gmide

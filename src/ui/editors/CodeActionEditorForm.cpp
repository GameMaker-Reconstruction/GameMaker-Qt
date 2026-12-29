#include "ui/editors/CodeActionEditorForm.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"
#include "ui/code/CodeEditorWidget.h"
#include "ui/code/GmlDictionary.h"

#include <QCloseEvent>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QRadioButton>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

namespace gmide {

CodeActionEditorForm::CodeActionEditorForm(const QString& title,
                                           const QString& initialCode,
                                           const QString& initialWhoName,
                                           bool showAppliesTo,
                                           const Project* project,
                                           const AppSettings& settings,
                                           QWidget* parent)
    : QDialog(parent),
      m_project(project),
      m_settings(settings),
      m_showAppliesTo(showAppliesTo) {
    setWindowTitle(title);
    setWindowIcon(SkinManager::instance().appIcon());
    resize(825, 420); // Exact TCodeForm.json ClientWidth x height

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_titleBar = new VclTitleBar(this, VclTitleBar::AllButtons, false, this);
    outer->addWidget(m_titleBar, 0);

    auto& skin = SkinManager::instance();

    // --- Top Toolbar + WhoPanel (exact TCodeForm.json) ---
    auto* topRow = new QWidget(this);
    auto* topLay = new QHBoxLayout(topRow);
    topLay->setContentsMargins(0, 0, 4, 0);
    topLay->setSpacing(4);

    m_toolBar = new QToolBar(topRow);
    m_toolBar->setMovable(false);
    m_toolBar->setIconSize(QSize(16, 16));
    m_toolBar->setFixedHeight(28);

    QAction* actOk = m_toolBar->addAction(skin.toolbarIcon(18), tr("OK"));
    actOk->setToolTip(tr("OK, Save changes"));
    connect(actOk, &QAction::triggered, this, &CodeActionEditorForm::onAcceptAndClose);
    m_toolBar->addSeparator();

    QAction* actLoad = m_toolBar->addAction(skin.toolbarIcon(1), tr("Load"));
    connect(actLoad, &QAction::triggered, this, &CodeActionEditorForm::onLoadFromFile);
    QAction* actSave = m_toolBar->addAction(skin.toolbarIcon(2), tr("Save"));
    connect(actSave, &QAction::triggered, this, &CodeActionEditorForm::onSaveToFile);
    m_toolBar->addSeparator();

    QAction* actUndo = m_toolBar->addAction(skin.toolbarIcon(4), tr("Undo"));
    QAction* actRedo = m_toolBar->addAction(skin.toolbarIcon(60), tr("Redo"));
    m_toolBar->addSeparator();

    QAction* actCut = m_toolBar->addAction(skin.toolbarIcon(5), tr("Cut"));
    QAction* actCopy = m_toolBar->addAction(skin.toolbarIcon(6), tr("Copy"));
    QAction* actPaste = m_toolBar->addAction(skin.toolbarIcon(7), tr("Paste"));
    m_toolBar->addSeparator();

    m_actFind = m_toolBar->addAction(skin.toolbarIcon(40), tr("Find"));
    m_actFind->setCheckable(true);
    connect(m_actFind, &QAction::triggered, this, &CodeActionEditorForm::onToggleFindPanel);
    m_toolBar->addSeparator();

    QAction* actCheck = m_toolBar->addAction(skin.toolbarIcon(17), tr("Check"));
    connect(actCheck, &QAction::triggered, this, &CodeActionEditorForm::onCheckSyntax);

    m_actComplete = m_toolBar->addAction(skin.toolbarIcon(50), tr("Code Completion"));
    m_actComplete->setCheckable(true);
    m_actComplete->setChecked(settings.showAutoCompletion);

    topLay->addWidget(m_toolBar, 0);

    if (m_showAppliesTo) {
        auto* whoPanel = new QWidget(topRow);
        auto* whoLay = new QHBoxLayout(whoPanel);
        whoLay->setContentsMargins(6, 0, 4, 0);
        whoLay->setSpacing(5);
        whoLay->addWidget(new QLabel(tr("Applies To:"), whoPanel));

        m_whoSelf = new QRadioButton(tr("Self"), whoPanel);
        m_whoOther = new QRadioButton(tr("Other"), whoPanel);
        m_whoObject = new QRadioButton(tr("Object:"), whoPanel);
        m_whoNameEdit = new QLineEdit(whoPanel);
        m_whoNameEdit->setFixedSize(96, 20);
        m_whoNameEdit->setReadOnly(true);
        m_whoMenuBtn = new QToolButton(whoPanel);
        m_whoMenuBtn->setFixedSize(20, 20);
        m_whoMenuBtn->setIconSize(QSize(16, 16));
        m_whoMenuBtn->setIcon(skin.resourcePickerIcon());
        m_whoMenuBtn->setAutoRaise(true);
        m_whoMenuBtn->setToolTip(tr("Choose Object"));

        whoLay->addWidget(m_whoSelf);
        whoLay->addWidget(m_whoOther);
        whoLay->addWidget(m_whoObject);
        whoLay->addWidget(m_whoNameEdit);
        whoLay->addWidget(m_whoMenuBtn);

        if (initialWhoName.isEmpty() || initialWhoName == QStringLiteral("self")) {
            m_whoSelf->setChecked(true);
        } else if (initialWhoName == QStringLiteral("other")) {
            m_whoOther->setChecked(true);
        } else {
            m_whoObject->setChecked(true);
            m_whoNameEdit->setText(initialWhoName);
        }

        connect(m_whoMenuBtn, &QToolButton::clicked, this, &CodeActionEditorForm::onChooseObjectPopup);
        connect(m_whoSelf, &QRadioButton::toggled, this, [this]() { m_dirty = true; });
        connect(m_whoOther, &QRadioButton::toggled, this, [this]() { m_dirty = true; });
        connect(m_whoObject, &QRadioButton::toggled, this, [this]() { m_dirty = true; });

        topLay->addWidget(whoPanel, 0);
    }
    topLay->addStretch(1);
    outer->addWidget(topRow, 0);

    // --- CodeEditor + SearchPanel ---
    auto* body = new QWidget(this);
    auto* bodyLay = new QHBoxLayout(body);
    bodyLay->setContentsMargins(0, 0, 0, 0);
    bodyLay->setSpacing(0);

    m_editor = new CodeEditorWidget(body);
    m_editor->configure(settings, project ? project->dialect : ProjectDialect::GMS14, CodeLanguage::Gml, project);
    m_editor->setPlainText(initialCode);
    bodyLay->addWidget(m_editor, 1);

    m_searchPanel = new CodeSearchPanel(false, QString(), body);
    m_searchPanel->setVisible(false);
    bodyLay->addWidget(m_searchPanel, 0);

    outer->addWidget(body, 1);

    // --- Status Bar ---
    auto* statusBar = new QWidget(this);
    statusBar->setFixedHeight(20);
    auto* statusLay = new QHBoxLayout(statusBar);
    statusLay->setContentsMargins(6, 1, 6, 1);
    statusLay->setSpacing(12);
    m_posLabel = new QLabel(tr("Line: 1   Col: 1"), statusBar);
    m_posLabel->setMinimumWidth(110);
    m_calltipLabel = new QLabel(statusBar);
    m_calltipLabel->setTextFormat(Qt::RichText);
    statusLay->addWidget(m_posLabel, 0);
    statusLay->addWidget(m_calltipLabel, 1);
    outer->addWidget(statusBar, 0);

    connect(actUndo, &QAction::triggered, m_editor, &QPlainTextEdit::undo);
    connect(actRedo, &QAction::triggered, m_editor, &QPlainTextEdit::redo);
    connect(actCut, &QAction::triggered, m_editor, &QPlainTextEdit::cut);
    connect(actCopy, &QAction::triggered, m_editor, &QPlainTextEdit::copy);
    connect(actPaste, &QAction::triggered, m_editor, &QPlainTextEdit::paste);
    connect(m_actComplete, &QAction::toggled, m_editor, &CodeEditorWidget::setAutoCompletionEnabled);

    connect(m_editor, &CodeEditorWidget::findShortcutRequested, this, [this]() {
        m_actFind->setChecked(true);
        m_searchPanel->setVisible(true);
        m_searchPanel->focusFindBox(m_editor->textCursor().selectedText());
    });
    connect(m_editor, &QPlainTextEdit::cursorPositionChanged, this, &CodeActionEditorForm::onUpdateCursorStatus);
    connect(m_editor, &CodeEditorWidget::calltipChanged, this, &CodeActionEditorForm::onCalltipChanged);
    connect(m_editor, &QPlainTextEdit::textChanged, this, [this]() { m_dirty = true; });

    connect(m_searchPanel, &CodeSearchPanel::searchPatternChanged, m_editor, &CodeEditorWidget::setSearchHighlight);
    connect(m_searchPanel, &CodeSearchPanel::findRequested, this, [this](int mode) {
        m_editor->findOccurrence(m_searchPanel->findText(), m_searchPanel->caseSensitive(), m_searchPanel->wholeWord(), mode);
    });
    connect(m_searchPanel, &CodeSearchPanel::replaceRequested, this, [this](int mode) {
        m_editor->replaceOccurrence(m_searchPanel->findText(), m_searchPanel->replaceText(),
                                    m_searchPanel->caseSensitive(), m_searchPanel->wholeWord(), mode);
    });
    connect(m_searchPanel, &CodeSearchPanel::replaceAllRequested, this, [this]() {
        m_editor->replaceAllOccurrences(m_searchPanel->findText(), m_searchPanel->replaceText(),
                                        m_searchPanel->caseSensitive(), m_searchPanel->wholeWord());
    });

    m_borderCtrl = new VclWindowBorderController(this, m_titleBar, true, this);
    m_borderCtrl->applyCurrentSkin();
    m_dirty = false;
}

QString CodeActionEditorForm::resultCode() const {
    return m_editor->toPlainText();
}

QString CodeActionEditorForm::resultWhoName() const {
    if (!m_showAppliesTo) {
        return QStringLiteral("self");
    }
    if (m_whoOther && m_whoOther->isChecked()) {
        return QStringLiteral("other");
    }
    if (m_whoObject && m_whoObject->isChecked() && !m_whoNameEdit->text().trimmed().isEmpty()) {
        return m_whoNameEdit->text().trimmed();
    }
    return QStringLiteral("self");
}

void CodeActionEditorForm::onAcceptAndClose() {
    m_accepted = true;
    m_dirty = false;
    accept();
}

void CodeActionEditorForm::onChooseObjectPopup() {
    QMenu menu(this);
    if (m_project) {
        const QStringList names = m_project->objects.activeNames();
        if (names.isEmpty()) {
            menu.addAction(tr("<no objects>"))->setEnabled(false);
        } else {
            for (const QString& objName : names) {
                QAction* a = menu.addAction(objName);
                connect(a, &QAction::triggered, this, [this, objName]() {
                    m_whoObject->setChecked(true);
                    m_whoNameEdit->setText(objName);
                    m_dirty = true;
                });
            }
        }
    }
    menu.exec(m_whoMenuBtn->mapToGlobal(QPoint(0, m_whoMenuBtn->height())));
}

void CodeActionEditorForm::onLoadFromFile() {
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Load Code"), QString(), tr("GML / Text Files (*.gml *.txt);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (f.open(QIODevice::ReadOnly)) {
        m_editor->setPlainText(QString::fromUtf8(f.readAll()));
        m_dirty = true;
    }
}

void CodeActionEditorForm::onSaveToFile() {
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Save Code"), QStringLiteral("code.gml"), tr("GML Files (*.gml);;Text Files (*.txt);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(m_editor->toPlainText().toUtf8());
    }
}

void CodeActionEditorForm::onCheckSyntax() {
    const auto errs = GmlDictionary::checkSyntax(m_editor->toPlainText());
    if (errs.isEmpty()) {
        VclMessageBox::information(this, tr("Syntax Check"), tr("No syntax errors found."));
        return;
    }
    const auto& first = errs.first();
    QTextCursor tc(m_editor->document()->findBlockByNumber(qMax(0, first.line - 1)));
    tc.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, qMax(0, first.column - 1));
    m_editor->setTextCursor(tc);
    m_editor->setFocus();
    VclMessageBox::warning(this, tr("Syntax Error"),
                         tr("Line %1, Col %2: %3").arg(first.line).arg(first.column).arg(first.message));
}

void CodeActionEditorForm::onToggleFindPanel() {
    const bool show = m_actFind->isChecked();
    m_searchPanel->setVisible(show);
    if (show) {
        m_searchPanel->focusFindBox(m_editor->textCursor().selectedText());
    } else {
        m_editor->setSearchHighlight(QString(), false, false);
    }
}

void CodeActionEditorForm::onUpdateCursorStatus() {
    const QTextCursor tc = m_editor->textCursor();
    m_posLabel->setText(tr("Line: %1   Col: %2").arg(tc.blockNumber() + 1).arg(tc.positionInBlock() + 1));
}

void CodeActionEditorForm::onCalltipChanged(const QString& signature, int activeArg) {
    if (signature.isEmpty()) {
        m_calltipLabel->clear();
        return;
    }
    const int pOpen = signature.indexOf(QLatin1Char('('));
    const int pClose = signature.lastIndexOf(QLatin1Char(')'));
    if (pOpen < 0 || pClose <= pOpen) {
        m_calltipLabel->setText(signature.toHtmlEscaped());
        return;
    }
    const QString fnName = signature.left(pOpen).toHtmlEscaped();
    const QStringList args = signature.mid(pOpen + 1, pClose - pOpen - 1).split(QLatin1Char(','));
    QStringList formatted;
    for (int i = 0; i < args.size(); ++i) {
        const QString esc = args[i].trimmed().toHtmlEscaped();
        formatted.append(i == activeArg ? QStringLiteral("<b>%1</b>").arg(esc) : esc);
    }
    m_calltipLabel->setText(QStringLiteral("%1(%2)").arg(fnName, formatted.join(QStringLiteral(", "))));
}

void CodeActionEditorForm::paintEvent(QPaintEvent* event) {
    QDialog::paintEvent(event);
    if (m_borderCtrl) {
        QPainter p(this);
        m_borderCtrl->paintBorders(p);
    }
}

void CodeActionEditorForm::closeEvent(QCloseEvent* event) {
    if (m_accepted || !m_dirty || m_settings.noPromptClosingCodeEditor) {
        QDialog::closeEvent(event);
        return;
    }
    const auto reply = VclMessageBox::question(
        this,
        tr("Save Changes"),
        tr("Close '%1' without saving changes?\n\nYes = Save changes, No = Discard changes, Cancel = Stay open.")
            .arg(windowTitle()),
        QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel,
        QMessageBox::Yes);
    if (reply == QMessageBox::Yes) {
        m_accepted = true;
        m_dirty = false;
        accept();
    } else if (reply == QMessageBox::No) {
        reject();
    } else {
        event->ignore();
    }
}

} // namespace gmide

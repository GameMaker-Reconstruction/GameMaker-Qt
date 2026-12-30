#include "ui/editors/ScriptEditorForm.h"
#include "skin/VclWindowFrame.h"
#include "skin/SkinManager.h"
#include "ui/code/CodeEditorWidget.h"
#include "ui/code/GmlDictionary.h"

#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QTextCursor>
#include <QToolBar>
#include <QVBoxLayout>

namespace gmide {

ScriptEditorForm::ScriptEditorForm(const QString& resourceKey,
                                   const ScriptResource& script,
                                   const Project* project,
                                   const AppSettings& settings,
                                   QWidget* parent)
    : ResourceEditorWindow(resourceKey, parent),
      m_originalName(script.name),
      m_working(script),
      m_project(project),
      m_settings(settings) {
    setWindowTitle(tr("Script Properties: %1").arg(script.name));
    resize(780, 440);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto& skin = SkinManager::instance();

    // --- Toolbar (exact TScriptForm.json button order & ImageIndex) ---
    m_toolBar = new QToolBar(this);
    m_toolBar->setMovable(false);
    m_toolBar->setIconSize(QSize(16, 16));
    m_toolBar->setFixedHeight(28);

    QAction* actOk = m_toolBar->addAction(skin.toolbarIcon(18), tr("OK"));
    actOk->setToolTip(tr("OK, Save changes"));
    connect(actOk, &QAction::triggered, this, &ResourceEditorWindow::acceptAndClose);
    m_toolBar->addSeparator();

    QAction* actLoad = m_toolBar->addAction(skin.toolbarIcon(1), tr("Load"));
    actLoad->setToolTip(tr("Load the code from a text file"));
    connect(actLoad, &QAction::triggered, this, &ScriptEditorForm::onLoadFromFile);

    QAction* actSave = m_toolBar->addAction(skin.toolbarIcon(2), tr("Save"));
    actSave->setToolTip(tr("Save the code to a text file"));
    connect(actSave, &QAction::triggered, this, &ScriptEditorForm::onSaveToFile);
    m_toolBar->addSeparator();

    QAction* actUndo = m_toolBar->addAction(skin.toolbarIcon(4), tr("Undo"));
    actUndo->setToolTip(tr("Undo the last change"));
    QAction* actRedo = m_toolBar->addAction(skin.toolbarIcon(60), tr("Redo"));
    actRedo->setToolTip(tr("Redo the last undo"));
    m_toolBar->addSeparator();

    QAction* actCut = m_toolBar->addAction(skin.toolbarIcon(5), tr("Cut"));
    QAction* actCopy = m_toolBar->addAction(skin.toolbarIcon(6), tr("Copy"));
    QAction* actPaste = m_toolBar->addAction(skin.toolbarIcon(7), tr("Paste"));
    m_toolBar->addSeparator();

    m_actFind = m_toolBar->addAction(skin.toolbarIcon(40), tr("Find"));
    m_actFind->setCheckable(true);
    m_actFind->setToolTip(tr("Show the find and replace panel"));
    connect(m_actFind, &QAction::triggered, this, &ScriptEditorForm::onToggleFindPanel);
    m_toolBar->addSeparator();

    QAction* actCheck = m_toolBar->addAction(skin.toolbarIcon(17), tr("Check"));
    actCheck->setToolTip(tr("Check the script for syntax errors"));
    connect(actCheck, &QAction::triggered, this, &ScriptEditorForm::onCheckSyntax);

    m_actComplete = m_toolBar->addAction(skin.toolbarIcon(50), tr("Code Completion"));
    m_actComplete->setCheckable(true);
    m_actComplete->setChecked(settings.showAutoCompletion);
    m_actComplete->setToolTip(tr("Enable code completion help"));

    auto* nameHost = new QWidget(m_toolBar);
    nameHost->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    auto* nameLay = new QHBoxLayout(nameHost);
    nameLay->setContentsMargins(8, 0, 4, 0);
    nameLay->setSpacing(5);
    auto* nameLbl = new QLabel(tr("&Name:"), nameHost);
    m_nameEdit = new QLineEdit(script.name, nameHost);
    m_nameEdit->setFixedSize(211, 20);
    m_nameEdit->setToolTip(tr("The name of the script"));
    nameLbl->setBuddy(m_nameEdit);
    nameLay->addWidget(nameLbl);
    nameLay->addWidget(m_nameEdit);
    m_toolBar->addWidget(nameHost);

    root->addWidget(m_toolBar, 0);

    // --- Editor + Collapsible Right-Side SearchPanel ---
    auto* body = new QWidget(this);
    auto* bodyLay = new QHBoxLayout(body);
    bodyLay->setContentsMargins(0, 0, 0, 0);
    bodyLay->setSpacing(0);

    m_editor = new CodeEditorWidget(body);
    m_editor->configure(settings, project ? project->dialect : ProjectDialect::GMS14, CodeLanguage::Gml, project);
    m_editor->setPlainText(script.code);
    bodyLay->addWidget(m_editor, 1);

    m_searchPanel = new CodeSearchPanel(false, QString(), body);
    m_searchPanel->setVisible(false);
    bodyLay->addWidget(m_searchPanel, 0);

    root->addWidget(body, 1);

    // --- Bottom Status Bar (Line/Col + Calltip) ---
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
    root->addWidget(statusBar, 0);

    // Wire toolbar <-> editor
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
    connect(m_editor, &QPlainTextEdit::cursorPositionChanged, this, &ScriptEditorForm::onUpdateCursorStatus);
    connect(m_editor, &CodeEditorWidget::calltipChanged, this, &ScriptEditorForm::onCalltipChanged);
    connect(m_editor, &QPlainTextEdit::textChanged, this, [this]() { setDirty(true); });
    connect(m_nameEdit, &QLineEdit::textEdited, this, [this]() { setDirty(true); });

    // Wire SearchPanel <-> Editor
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

    connect(&SkinManager::instance(), &SkinManager::skinChanged, this, [this]() {
        m_editor->applyPaletteAndFont(SkinManager::instance().codePalette(), m_settings);
    });
}

void ScriptEditorForm::applySkinAndSettings(const AppSettings& settings) {
    m_settings = settings;
    m_editor->applyPaletteAndFont(SkinManager::instance().codePalette(), settings);
}

bool ScriptEditorForm::validateAndCommit() {
    const QString newName = m_nameEdit->text().trimmed();
    if (newName.isEmpty()) {
        VclMessageBox::warning(this, tr("Script Properties"), tr("Script name cannot be empty."));
        m_nameEdit->setFocus();
        return false;
    }
    if (m_project && newName != m_originalName && m_project->resourceNameExists(newName)) {
        VclMessageBox::warning(this, tr("Script Properties"),
                             tr("A resource named '%1' already exists.").arg(newName));
        m_nameEdit->setFocus();
        return false;
    }
    m_working.name = newName;
    m_working.code = m_editor->toPlainText();
    emit scriptCommitted(m_originalName, m_working);
    m_originalName = newName;
    return true;
}

void ScriptEditorForm::applyLiveEditsTo(Project& snapshot) const {
    QString targetName = m_originalName;
    const QString cand = m_nameEdit->text().trimmed();
    if (!cand.isEmpty() && cand != m_originalName && !snapshot.resourceNameExists(cand)) {
        if (snapshot.renameResource(ResourceCategory::Scripts, m_originalName, cand)) {
            targetName = cand;
        }
    }
    if (auto* dst = snapshot.scripts.findByName(targetName)) {
        ScriptResource live = m_working;
        live.name = targetName;
        live.code = m_editor->toPlainText();
        *dst = std::move(live);
    }
}

void ScriptEditorForm::onLoadFromFile() {
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Load Script"), QString(),
        tr("GML / Text Files (*.gml *.txt);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (f.open(QIODevice::ReadOnly)) {
        m_editor->setPlainText(QString::fromUtf8(f.readAll()));
        setDirty(true);
    }
}

void ScriptEditorForm::onSaveToFile() {
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Save Script"), m_nameEdit->text().trimmed() + QStringLiteral(".gml"),
        tr("GML Files (*.gml);;Text Files (*.txt);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(m_editor->toPlainText().toUtf8());
    }
}

void ScriptEditorForm::onCheckSyntax() {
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

void ScriptEditorForm::onToggleFindPanel() {
    const bool show = m_actFind->isChecked();
    m_searchPanel->setVisible(show);
    if (show) {
        m_searchPanel->focusFindBox(m_editor->textCursor().selectedText());
    } else {
        m_editor->setSearchHighlight(QString(), false, false);
    }
}

void ScriptEditorForm::onUpdateCursorStatus() {
    const QTextCursor tc = m_editor->textCursor();
    m_posLabel->setText(tr("Line: %1   Col: %2").arg(tc.blockNumber() + 1).arg(tc.positionInBlock() + 1));
}

void ScriptEditorForm::onCalltipChanged(const QString& signature, int activeArg) {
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
        if (i == activeArg) {
            formatted.append(QStringLiteral("<b>%1</b>").arg(esc));
        } else {
            formatted.append(esc);
        }
    }
    m_calltipLabel->setText(QStringLiteral("%1(%2)").arg(fnName, formatted.join(QStringLiteral(", "))));
}

void ScriptEditorForm::onProjectResourceRenamed(ResourceCategory cat,
                                                const QString& oldName,
                                                const QString& newName) {
    if (cat == ResourceCategory::Scripts && oldName == m_originalName) {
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
        setWindowTitle(tr("Script Properties: %1").arg(newName));
        setResourceKey(QStringLiteral("res:%1:%2").arg(static_cast<int>(ResourceCategory::Scripts)).arg(newName));
    }
}

bool ScriptEditorForm::onProjectResourceDeleted(ResourceCategory cat, const QString& name) {
    return (cat == ResourceCategory::Scripts && name == m_originalName);
}

} // namespace gmide

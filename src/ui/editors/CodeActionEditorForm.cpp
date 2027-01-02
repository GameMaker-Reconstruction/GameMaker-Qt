#include "ui/editors/CodeActionEditorForm.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"
#include "ui/code/CodeEditorWidget.h"
#include "ui/code/GmlDictionary.h"
#include "ui/editors/DnDActionWidgets.h"

#include <QCloseEvent>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QRadioButton>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

namespace gmide {

CodeActionEditorForm::CodeActionEditorForm(const QString& resourceKey,
                                           const QString& title,
                                           const QString& initialCode,
                                           const QString& initialWhoName,
                                           bool showAppliesTo,
                                           const Project* project,
                                           const AppSettings& settings,
                                           CommitCallback onCommit,
                                           LiveOverlayCallback onLiveOverlay,
                                           QWidget* parent)
    : ResourceEditorWindow(resourceKey, parent),
      m_project(project),
      m_settings(settings),
      m_showAppliesTo(showAppliesTo),
      m_onCommit(std::move(onCommit)),
      m_onLiveOverlay(std::move(onLiveOverlay)) {
    setIsCodeEditor(true);
    setSkipClosePrompt(settings.noPromptClosingCodeEditor);
    setWindowTitle(title);
    resize(825, 420); // Exact TCodeForm.json ClientWidth x height

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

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
    connect(actOk, &QAction::triggered, this, &ResourceEditorWindow::acceptAndClose);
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

    m_actCheck = m_toolBar->addAction(skin.toolbarIcon(17), tr("Syntax Check"));
    m_actCheck->setCheckable(true);
    m_actCheck->setChecked(settings.checkCodeWhileTyping);
    m_actCheck->setToolTip(tr("Toggle real-time syntax checking"));
    connect(m_actCheck, &QAction::toggled, this, &CodeActionEditorForm::onToggleSyntaxCheck);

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

        auto syncWhoPickerVisibility = [this]() {
            const bool show = m_whoObject && m_whoObject->isChecked();
            if (m_whoNameEdit) m_whoNameEdit->setVisible(show);
            if (m_whoMenuBtn) m_whoMenuBtn->setVisible(show);
        };
        syncWhoPickerVisibility();

        connect(m_whoMenuBtn, &QToolButton::clicked, this, &CodeActionEditorForm::onChooseObjectPopup);
        connect(m_whoSelf, &QRadioButton::toggled, this, [this](bool on) { if (on) setDirty(true); });
        connect(m_whoOther, &QRadioButton::toggled, this, [this](bool on) { if (on) setDirty(true); });
        connect(m_whoObject, &QRadioButton::toggled, this, [this, syncWhoPickerVisibility](bool on) {
            syncWhoPickerVisibility();
            if (on) setDirty(true);
        });

        topLay->addWidget(whoPanel, 0);
    }
    topLay->addStretch(1);
    outer->addWidget(topRow, 0);

    // --- Tab Strip (exact GMS 1.4 single "action" tab) ---
    const bool isGms = (!project || project->dialect == ProjectDialect::GMS14);
    m_tabBar = new CodeEditorTabBar(this);
    m_tabBar->setClosableTabs(false);
    m_tabBar->setShowAddTab(false);
    m_tabBar->addTab(QStringLiteral("action"));
    m_tabBar->setCurrentIndex(0);
    m_tabBar->setVisible(isGms);
    outer->addWidget(m_tabBar, 0);

    // --- CodeEditor + SearchPanel ---
    auto* body = new QWidget(this);
    auto* bodyLay = new QHBoxLayout(body);
    bodyLay->setContentsMargins(0, 0, 0, 0);
    bodyLay->setSpacing(0);

    m_editor = new CodeEditorWidget(body);
    m_editor->setResourceName(title);
    m_editor->configure(settings, project ? project->dialect : ProjectDialect::GMS14, CodeLanguage::Gml, project);
    bool hadTrailingNl = false;
    const QString displayCode = stripSingleTrailingNewline(initialCode, &hadTrailingNl);
    m_preserveTrailingNewline = hadTrailingNl || initialCode.isEmpty();
    m_editor->setPlainText(displayCode);
    bodyLay->addWidget(m_editor, 1);

    m_searchPanel = new CodeSearchPanel(false, QString(), body);
    m_searchPanel->setVisible(false);
    bodyLay->addWidget(m_searchPanel, 0);

    outer->addWidget(body, 1);

    // --- Real-Time Syntax Error Bar (1:1 GMS 1.4, hidden when no syntax errors) ---
    m_errorBar = new CodeErrorBar(this);
    outer->addWidget(m_errorBar, 0);

    // --- Status Bar (1:1 GMS 1.4: Line/Total: Col | INS | Modified | Font pt | Calltip) ---
    auto* statusBar = new QWidget(this);
    statusBar->setFixedHeight(20);
    auto* statusLay = new QHBoxLayout(statusBar);
    statusLay->setContentsMargins(6, 1, 6, 1);
    statusLay->setSpacing(10);
    m_posLabel = new QLabel(tr("1/1:  1"), statusBar);
    m_posLabel->setMinimumWidth(72);
    m_insLabel = new QLabel(tr("INS"), statusBar);
    m_insLabel->setMinimumWidth(32);
    m_modifiedLabel = new QLabel(statusBar);
    m_modifiedLabel->setMinimumWidth(56);
    m_fontPtLabel = new QLabel(QStringLiteral("%1 pt").arg(qMax(6, settings.codeFontSize)), statusBar);
    m_fontPtLabel->setMinimumWidth(42);
    m_calltipLabel = new QLabel(statusBar);
    m_calltipLabel->setTextFormat(Qt::RichText);
    statusLay->addWidget(m_posLabel, 0);
    statusLay->addWidget(m_insLabel, 0);
    statusLay->addWidget(m_modifiedLabel, 0);
    statusLay->addWidget(m_fontPtLabel, 0);
    statusLay->addWidget(m_calltipLabel, 1);
    outer->addWidget(statusBar, 0);

    connect(this, &ResourceEditorWindow::dirtyChanged, this, [this](bool dirty) {
        if (m_modifiedLabel) {
            m_modifiedLabel->setText(dirty ? tr("Modified") : QString());
        }
    });
    connect(m_editor, &CodeEditorWidget::syntaxErrorsChanged, m_errorBar, &CodeErrorBar::setErrors);
    connect(m_errorBar, &CodeErrorBar::errorClicked, m_editor, &CodeEditorWidget::jumpToLineColumn);

    connect(actUndo, &QAction::triggered, m_editor, &CodeEditorWidget::performUndo);
    connect(actRedo, &QAction::triggered, m_editor, &CodeEditorWidget::performRedo);
    actUndo->setEnabled(m_editor->document()->isUndoAvailable());
    actRedo->setEnabled(m_editor->document()->isRedoAvailable());
    connect(m_editor, &QPlainTextEdit::undoAvailable, actUndo, &QAction::setEnabled);
    connect(m_editor, &QPlainTextEdit::redoAvailable, actRedo, &QAction::setEnabled);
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
    connect(m_editor, &QPlainTextEdit::blockCountChanged, this, [this](int) { onUpdateCursorStatus(); });
    connect(m_editor, &CodeEditorWidget::overwriteModeChanged, this, [this](bool ovr) {
        if (m_insLabel) m_insLabel->setText(ovr ? tr("OVR") : tr("INS"));
    });
    connect(m_editor, &CodeEditorWidget::calltipChanged, this, &CodeActionEditorForm::onCalltipChanged);
    connect(m_editor, &CodeEditorWidget::openResourceRequested, this, &CodeActionEditorForm::openResourceRequested);
    connect(m_editor, &QPlainTextEdit::textChanged, this, [this]() { setDirty(true); });
    connect(&SkinManager::instance(), &SkinManager::skinChanged, this, [this]() {
        m_editor->applyPaletteAndFont(SkinManager::instance().codePalette(), m_settings);
        if (m_tabBar) m_tabBar->update();
        if (m_errorBar) m_errorBar->update();
    });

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

    setDirty(false);
    if (m_settings.checkCodeWhileTyping && !initialCode.trimmed().isEmpty()) {
        m_editor->runSyntaxCheckNow();
        m_errorBar->setErrors(m_editor->syntaxErrors());
    }
    onUpdateCursorStatus();
}

QString CodeActionEditorForm::resultCode() const {
    return restoreSingleTrailingNewline(m_editor->toPlainText(), m_preserveTrailingNewline);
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

void CodeActionEditorForm::applySkinAndSettings(const AppSettings& settings) {
    m_settings = settings;
    setSkipClosePrompt(settings.noPromptClosingCodeEditor);
    if (m_actCheck) {
        m_actCheck->blockSignals(true);
        m_actCheck->setChecked(settings.checkCodeWhileTyping);
        m_actCheck->blockSignals(false);
    }
    m_editor->applyPaletteAndFont(SkinManager::instance().codePalette(), settings);
    if (m_fontPtLabel) {
        m_fontPtLabel->setText(QStringLiteral("%1 pt").arg(qMax(6, settings.codeFontSize)));
    }
    if (m_tabBar) m_tabBar->update();
    if (m_errorBar) {
        m_errorBar->setErrors(m_editor->syntaxErrors());
        m_errorBar->update();
    }
}

void CodeActionEditorForm::applyLiveEditsTo(Project& snapshot) const {
    if (m_onLiveOverlay) {
        m_onLiveOverlay(snapshot, resultCode(), resultWhoName());
    }
}

void CodeActionEditorForm::onProjectResourceRenamed(ResourceCategory cat,
                                                    const QString& oldName,
                                                    const QString& newName) {
    if (m_ownerTrackedName && cat == m_ownerCategory &&
        (*m_ownerTrackedName == oldName || *m_ownerTrackedName == newName)) {
        *m_ownerTrackedName = newName;
        QString t = windowTitle();
        const QString eventPrefix = QStringLiteral("Event: ") + oldName + QLatin1Char('_');
        if (t.startsWith(eventPrefix)) {
            t.replace(7, oldName.size(), newName);
            setWindowTitle(t);
        } else if (t.endsWith(oldName)) {
            t.chop(oldName.size());
            t.append(newName);
            setWindowTitle(t);
        }
        // Keep resourceKey aligned so re-clicking the action focuses this existing window
        const QString key = resourceKey();
        const QString oldToken = QLatin1Char(':') + oldName + QLatin1Char(':');
        const QString newToken = QLatin1Char(':') + newName + QLatin1Char(':');
        if (key.contains(oldToken)) {
            QString updatedKey = key;
            updatedKey.replace(updatedKey.indexOf(oldToken), oldToken.size(), newToken);
            setResourceKey(updatedKey);
        }
    }
    if (cat == ResourceCategory::Objects && m_showAppliesTo && m_whoNameEdit &&
        m_whoNameEdit->text() == oldName) {
        m_whoNameEdit->setText(newName);
    }
}

bool CodeActionEditorForm::onProjectResourceDeleted(ResourceCategory cat, const QString& name) {
    if (m_ownerTrackedName && cat == m_ownerCategory && *m_ownerTrackedName == name) {
        return true; // Owner resource deleted -> force-close child code window
    }
    if (cat == ResourceCategory::Objects && m_showAppliesTo && m_whoNameEdit &&
        m_whoNameEdit->text() == name) {
        m_whoNameEdit->clear();
        if (m_whoSelf) {
            m_whoSelf->blockSignals(true);
            m_whoSelf->setChecked(true);
            m_whoSelf->blockSignals(false);
        }
        m_whoNameEdit->setVisible(false);
        if (m_whoMenuBtn) m_whoMenuBtn->setVisible(false);
    }
    return false;
}

bool CodeActionEditorForm::validateAndCommit() {
    if (m_onCommit) {
        m_onCommit(resultCode(), resultWhoName());
    }
    return true;
}

bool CodeActionEditorForm::editModal(const QString& title,
                                     QString& inOutCode,
                                     QString& inOutWhoName,
                                     bool showAppliesTo,
                                     const Project* project,
                                     const AppSettings& settings,
                                     QWidget* parent) {
    class ModalCodeDialog : public VclDialog {
    public:
        explicit ModalCodeDialog(QWidget* p) : VclDialog(p, VclTitleBar::AllButtons, true) {}
        CodeActionEditorForm* form = nullptr;
        bool committedOk = false;
    protected:
        void closeEvent(QCloseEvent* ev) override {
            if (!committedOk && form && form->isDirty()) {
                if (!form->close()) {
                    ev->ignore();
                    return;
                }
            }
            VclDialog::closeEvent(ev);
        }
    };

    ModalCodeDialog dlg(parent);
    dlg.setWindowTitle(title);
    dlg.resize(833, 454);

    auto* lay = new QVBoxLayout(dlg.contentWidget());
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    bool accepted = false;
    QString finalCode = inOutCode;
    QString finalWho = inOutWhoName;

    auto* form = new CodeActionEditorForm(
        QStringLiteral("modal:code"),
        title,
        inOutCode,
        inOutWhoName,
        showAppliesTo,
        project,
        settings,
        [&](const QString& code, const QString& who) {
            finalCode = code;
            finalWho = who;
            accepted = true;
            dlg.committedOk = true;
        },
        {},
        dlg.contentWidget());
    form->setAttribute(Qt::WA_DeleteOnClose, false);
    dlg.form = form;
    lay->addWidget(form, 1);

    QObject::connect(form, &ResourceEditorWindow::committed, &dlg, &QDialog::accept);
    QObject::connect(form, &ResourceEditorWindow::editorClosed, &dlg, [&dlg]() {
        if (!dlg.committedOk) {
            dlg.reject();
        }
    });

    dlg.exec();
    if (accepted) {
        inOutCode = finalCode;
        inOutWhoName = finalWho;
        return true;
    }
    return false;
}

void CodeActionEditorForm::onChooseObjectPopup() {
    QMenu menu(this);
    populateResourcePickerMenu(&menu, m_project, ResourceCategory::Objects, false, QString(),
        [this](const QString& objName) {
            m_whoObject->setChecked(true);
            m_whoNameEdit->setText(objName);
            setDirty(true);
        });
    menu.exec(m_whoMenuBtn->mapToGlobal(QPoint(0, m_whoMenuBtn->height())));
}

void CodeActionEditorForm::onLoadFromFile() {
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Load Code"), QString(), tr("GML / Text Files (*.gml *.txt);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (f.open(QIODevice::ReadOnly)) {
        const QString raw = QString::fromUtf8(f.readAll());
        bool hadTrailingNl = false;
        m_editor->setPlainText(stripSingleTrailingNewline(raw, &hadTrailingNl));
        m_preserveTrailingNewline = hadTrailingNl || raw.isEmpty();
        setDirty(true);
    }
}

void CodeActionEditorForm::onSaveToFile() {
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Save Code"), QStringLiteral("code.gml"), tr("GML Files (*.gml);;Text Files (*.txt);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(resultCode().toUtf8());
    }
}

void CodeActionEditorForm::onToggleSyntaxCheck(bool enabled) {
    if (m_editor) {
        m_editor->setSyntaxCheckEnabled(enabled);
    }
    if (m_errorBar) {
        m_errorBar->setErrors((enabled && m_editor) ? m_editor->syntaxErrors() : QVector<GmlSyntaxError>{});
    }
}

void CodeActionEditorForm::onProjectResourceUpdated(ResourceCategory cat, const QString&) {
    if (m_editor &&
        (cat == ResourceCategory::Extensions || cat == ResourceCategory::Macros ||
         cat == ResourceCategory::Scripts || cat == ResourceCategory::Objects ||
         cat == ResourceCategory::Timelines || cat == ResourceCategory::Rooms)) {
        m_editor->refreshProjectSymbols();
    }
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
    const int line = tc.blockNumber() + 1;
    const int total = qMax(1, m_editor->blockCount());
    const int col = tc.positionInBlock() + 1;
    m_posLabel->setText(QStringLiteral("%1/%2:  %3").arg(line).arg(total).arg(col));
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

} // namespace gmide

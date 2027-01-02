#include "ui/editors/ScriptEditorForm.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"
#include "ui/code/CodeEditorWidget.h"
#include "ui/code/GmlDictionary.h"
#include "ui/dialogs/KeyBindingsRuntime.h"

#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QSet>
#include <QStackedWidget>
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
      m_settings(settings),
      m_isGms(!project || project->dialect == ProjectDialect::GMS14) {
    setIsCodeEditor(true);
    setSkipClosePrompt(settings.noPromptClosingCodeEditor);
    setWindowTitle(tr("Script: %1").arg(script.name));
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

    m_actUndo = m_toolBar->addAction(skin.toolbarIcon(4), tr("Undo"));
    m_actUndo->setToolTip(tr("Undo the last change"));
    m_actUndo->setEnabled(false);
    m_actRedo = m_toolBar->addAction(skin.toolbarIcon(60), tr("Redo"));
    m_actRedo->setToolTip(tr("Redo the last undo"));
    m_actRedo->setEnabled(false);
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

    m_actCheck = m_toolBar->addAction(skin.toolbarIcon(17), tr("Syntax Check"));
    m_actCheck->setCheckable(true);
    m_actCheck->setChecked(settings.checkCodeWhileTyping);
    m_actCheck->setToolTip(tr("Toggle real-time syntax checking"));
    connect(m_actCheck, &QAction::toggled, this, &ScriptEditorForm::onToggleSyntaxCheck);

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

    // --- Tab Strip (GMS 1.4 multi-script `#define` tabs + blank add-tab stub) ---
    m_tabBar = new CodeEditorTabBar(this);
    m_tabBar->setClosableTabs(true);
    m_tabBar->setShowAddTab(true);
    m_tabBar->setVisible(m_isGms);
    root->addWidget(m_tabBar, 0);

    // --- Stacked Editors + Collapsible Right-Side SearchPanel ---
    auto* body = new QWidget(this);
    auto* bodyLay = new QHBoxLayout(body);
    bodyLay->setContentsMargins(0, 0, 0, 0);
    bodyLay->setSpacing(0);

    m_editorStack = new QStackedWidget(body);
    bodyLay->addWidget(m_editorStack, 1);

    m_searchPanel = new CodeSearchPanel(m_isGms, tr("Search in all tabs"), body);
    m_searchPanel->setVisible(false);
    bodyLay->addWidget(m_searchPanel, 0);

    root->addWidget(body, 1);

    // --- Real-Time Syntax Error Bar (1:1 GMS 1.4, hidden when no syntax errors) ---
    m_errorBar = new CodeErrorBar(this);
    root->addWidget(m_errorBar, 0);

    // --- Bottom Status Bar (1:1 GMS 1.4: Line/Total: Col | INS | Modified | Font pt | Calltip) ---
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
    root->addWidget(statusBar, 0);

    connect(this, &ResourceEditorWindow::dirtyChanged, this, [this](bool dirty) {
        if (m_modifiedLabel) {
            m_modifiedLabel->setText(dirty ? tr("Modified") : QString());
        }
    });
    connect(m_errorBar, &CodeErrorBar::errorClicked, this, [this](int line, int col) {
        if (auto* ed = currentEditor()) {
            ed->jumpToLineColumn(line, col);
        }
    });

    // Populate initial tab(s) from script.code
    rebuildTabsFromCode(script.name, script.code);

    // Wire toolbar <-> active editor
    connect(m_actUndo, &QAction::triggered, this, [this]() { if (auto* e = currentEditor()) e->performUndo(); });
    connect(m_actRedo, &QAction::triggered, this, [this]() { if (auto* e = currentEditor()) e->performRedo(); });
    updateUndoRedoEnabled();
    connect(actCut, &QAction::triggered, this, [this]() { if (auto* e = currentEditor()) e->cut(); });
    connect(actCopy, &QAction::triggered, this, [this]() { if (auto* e = currentEditor()) e->copy(); });
    connect(actPaste, &QAction::triggered, this, [this]() { if (auto* e = currentEditor()) e->paste(); });
    connect(m_actComplete, &QAction::toggled, this, [this](bool on) {
        for (const auto& t : m_tabs) {
            if (t.editor) t.editor->setAutoCompletionEnabled(on);
        }
    });

    connect(m_tabBar, &CodeEditorTabBar::currentChanged, this, &ScriptEditorForm::onCurrentTabChanged);
    connect(m_tabBar, &CodeEditorTabBar::addTabRequested, this, &ScriptEditorForm::onAddSubScriptTab);
    connect(m_tabBar, &CodeEditorTabBar::tabCloseRequested, this, &ScriptEditorForm::onCloseSubScriptTab);

    connect(m_nameEdit, &QLineEdit::textChanged, this, [this](const QString& text) {
        if (m_syncingTab) return;
        const int idx = activeTabIndex();
        if (idx >= 0 && idx < m_tabs.size()) {
            m_tabs[idx].name = text;
            m_tabBar->setTabText(idx, text);
            if (idx == 0) {
                const QString trimmed = text.trimmed();
                setWindowTitle(tr("Script: %1").arg(trimmed.isEmpty() ? m_originalName : trimmed));
            }
        }
        setDirty(true);
    });

    // Wire SearchPanel <-> Active or All Tabs
    connect(m_searchPanel, &CodeSearchPanel::searchPatternChanged, this,
            [this](const QString& q, bool cs, bool ww) {
                for (const auto& t : m_tabs) {
                    if (t.editor) t.editor->setSearchHighlight(q, cs, ww);
                }
            });
    connect(m_searchPanel, &CodeSearchPanel::findRequested, this, [this](int mode) {
        const QString q = m_searchPanel->findText();
        const bool cs = m_searchPanel->caseSensitive();
        const bool ww = m_searchPanel->wholeWord();
        if (!m_searchPanel->searchInAllTabs() || m_tabs.size() <= 1) {
            if (auto* e = currentEditor()) e->findOccurrence(q, cs, ww, mode);
            return;
        }
        const int startIdx = qMax(0, activeTabIndex());
        if (m_tabs[startIdx].editor->findOccurrence(q, cs, ww, mode)) {
            return;
        }
        const int step = (mode == 1 || mode == 3) ? -1 : 1;
        for (int off = 1; off < m_tabs.size(); ++off) {
            const int ti = (startIdx + off * step + m_tabs.size()) % m_tabs.size();
            const int edgeMode = (step < 0) ? 3 : 2;
            if (m_tabs[ti].editor->findOccurrence(q, cs, ww, edgeMode)) {
                m_tabBar->setCurrentIndex(ti);
                return;
            }
        }
    });
    connect(m_searchPanel, &CodeSearchPanel::replaceRequested, this, [this](int mode) {
        const QString q = m_searchPanel->findText();
        const QString r = m_searchPanel->replaceText();
        const bool cs = m_searchPanel->caseSensitive();
        const bool ww = m_searchPanel->wholeWord();
        if (auto* e = currentEditor()) {
            if (e->replaceOccurrence(q, r, cs, ww, mode)) {
                return;
            }
        }
        if (m_searchPanel->replaceInAllTabs() && m_tabs.size() > 1) {
            const int startIdx = qMax(0, activeTabIndex());
            const int step = (mode == 1 || mode == 3) ? -1 : 1;
            for (int off = 1; off < m_tabs.size(); ++off) {
                const int ti = (startIdx + off * step + m_tabs.size()) % m_tabs.size();
                if (m_tabs[ti].editor->replaceOccurrence(q, r, cs, ww, (step < 0) ? 3 : 2)) {
                    m_tabBar->setCurrentIndex(ti);
                    return;
                }
            }
        }
    });
    connect(m_searchPanel, &CodeSearchPanel::replaceAllRequested, this, [this]() {
        const QString q = m_searchPanel->findText();
        const QString r = m_searchPanel->replaceText();
        const bool cs = m_searchPanel->caseSensitive();
        const bool ww = m_searchPanel->wholeWord();
        if (m_searchPanel->replaceInAllTabs()) {
            for (const auto& t : m_tabs) {
                if (t.editor) t.editor->replaceAllOccurrences(q, r, cs, ww);
            }
        } else if (auto* e = currentEditor()) {
            e->replaceAllOccurrences(q, r, cs, ww);
        }
    });

    connect(&SkinManager::instance(), &SkinManager::skinChanged, this, [this]() {
        for (const auto& t : m_tabs) {
            if (t.editor) t.editor->applyPaletteAndFont(SkinManager::instance().codePalette(), m_settings);
        }
        m_tabBar->update();
        if (m_errorBar) m_errorBar->update();
    });

    setDirty(false);
    onUpdateCursorStatus();
    KeyBindingsRuntime::instance().autoBindFormAnchors(QStringLiteral("ScriptForm"), this);
}

CodeEditorWidget* ScriptEditorForm::createTabEditor(const QString& initialCode) {
    auto* ed = new CodeEditorWidget(m_editorStack);
    ed->configure(m_settings, m_project ? m_project->dialect : ProjectDialect::GMS14, CodeLanguage::Gml, m_project);
    ed->setAutoCompletionEnabled(m_actComplete ? m_actComplete->isChecked() : m_settings.showAutoCompletion);
    ed->setSyntaxCheckEnabled(m_actCheck ? m_actCheck->isChecked() : m_settings.checkCodeWhileTyping);
    ed->setPlainText(initialCode);

    connect(ed, &CodeEditorWidget::findShortcutRequested, this, [this, ed]() {
        m_actFind->setChecked(true);
        m_searchPanel->setVisible(true);
        m_searchPanel->focusFindBox(ed->textCursor().selectedText());
    });
    connect(ed, &QPlainTextEdit::cursorPositionChanged, this, [this, ed]() {
        if (ed == currentEditor()) onUpdateCursorStatus();
    });
    connect(ed, &QPlainTextEdit::blockCountChanged, this, [this, ed](int) {
        if (ed == currentEditor()) onUpdateCursorStatus();
    });
    connect(ed, &CodeEditorWidget::overwriteModeChanged, this, [this, ed](bool ovr) {
        if (ed == currentEditor() && m_insLabel) {
            m_insLabel->setText(ovr ? tr("OVR") : tr("INS"));
        }
    });
    connect(ed, &CodeEditorWidget::calltipChanged, this, [this, ed](const QString& sig, int arg) {
        if (ed == currentEditor()) onCalltipChanged(sig, arg);
    });
    connect(ed, &CodeEditorWidget::syntaxErrorsChanged, this, [this, ed](const QVector<GmlSyntaxError>& errs) {
        if (ed == currentEditor() && m_errorBar) {
            m_errorBar->setErrors(errs);
        }
    });
    connect(ed, &CodeEditorWidget::openResourceRequested, this, &ScriptEditorForm::openResourceRequested);
    connect(ed, &QPlainTextEdit::textChanged, this, [this]() {
        if (!m_syncingTab) setDirty(true);
    });
    connect(ed, &QPlainTextEdit::undoAvailable, this, [this, ed](bool) {
        if (ed == currentEditor()) updateUndoRedoEnabled();
    });
    connect(ed, &QPlainTextEdit::redoAvailable, this, [this, ed](bool) {
        if (ed == currentEditor()) updateUndoRedoEnabled();
    });

    return ed;
}

void ScriptEditorForm::rebuildTabsFromCode(const QString& primaryName, const QString& rawCode) {
    m_syncingTab = true;
    m_tabBar->clearTabs();
    while (m_editorStack->count() > 0) {
        QWidget* w = m_editorStack->widget(0);
        m_editorStack->removeWidget(w);
        delete w;
    }
    m_tabs.clear();

    bool hadTrailingNl = false;
    QVector<ScriptTabSection> sections;
    if (m_isGms) {
        (void)stripSingleTrailingNewline(rawCode, &hadTrailingNl);
        sections = splitScriptDefineTabs(primaryName, rawCode);
    } else {
        sections.append({primaryName, stripSingleTrailingNewline(rawCode, &hadTrailingNl)});
    }
    m_preserveTrailingNewline = hadTrailingNl || rawCode.isEmpty();

    for (const auto& sec : sections) {
        CodeEditorWidget* ed = createTabEditor(sec.code);
        ed->setResourceName(sec.name);
        m_editorStack->addWidget(ed);
        m_tabs.append({sec.name, ed});
        m_tabBar->addTab(sec.name);
    }

    if (!m_tabs.isEmpty()) {
        m_tabBar->setCurrentIndex(0);
        m_editorStack->setCurrentIndex(0);
        m_nameEdit->setText(m_tabs[0].name);
    }
    m_syncingTab = false;
    if (m_errorBar) {
        const bool checkOn = m_actCheck ? m_actCheck->isChecked() : m_settings.checkCodeWhileTyping;
        if (checkOn && !m_tabs.isEmpty() && m_tabs[0].editor) {
            m_tabs[0].editor->runSyntaxCheckNow();
            m_errorBar->setErrors(m_tabs[0].editor->syntaxErrors());
        } else {
            m_errorBar->setErrors({});
        }
    }
    onUpdateCursorStatus();
    updateUndoRedoEnabled();
}

void ScriptEditorForm::updateUndoRedoEnabled() {
    auto* ed = currentEditor();
    if (m_actUndo) m_actUndo->setEnabled(ed && ed->document() && ed->document()->isUndoAvailable());
    if (m_actRedo) m_actRedo->setEnabled(ed && ed->document() && ed->document()->isRedoAvailable());
}

int ScriptEditorForm::activeTabIndex() const {
    if (m_tabs.isEmpty()) return -1;
    const int idx = m_isGms ? m_tabBar->currentIndex() : m_editorStack->currentIndex();
    return qBound(0, idx, m_tabs.size() - 1);
}

QString ScriptEditorForm::tabName(int index) const {
    return (index >= 0 && index < m_tabs.size()) ? m_tabs[index].name : QString();
}

CodeEditorWidget* ScriptEditorForm::tabEditor(int index) const {
    return (index >= 0 && index < m_tabs.size()) ? m_tabs[index].editor : nullptr;
}

bool ScriptEditorForm::selectTabByName(const QString& tabName) {
    if (tabName.isEmpty()) return false;
    for (int i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs[i].name.trimmed() == tabName) {
            if (m_isGms && m_tabBar) {
                if (m_tabBar->currentIndex() != i) {
                    m_tabBar->setCurrentIndex(i);
                } else {
                    onCurrentTabChanged(i);
                }
            } else {
                onCurrentTabChanged(i);
            }
            return true;
        }
    }
    return false;
}

void ScriptEditorForm::jumpToSubScriptLine(const QString& subName, int line1Based, int column1Based) {
    if (!subName.isEmpty()) {
        selectTabByName(subName);
    }
    if (auto* ed = currentEditor(); ed && line1Based > 0) {
        ed->jumpToLineColumn(line1Based, qMax(1, column1Based));
    }
}

CodeEditorWidget* ScriptEditorForm::currentEditor() const {
    const int idx = activeTabIndex();
    return (idx >= 0 && idx < m_tabs.size()) ? m_tabs[idx].editor : nullptr;
}

QString ScriptEditorForm::composeCombinedCode() const {
    QVector<ScriptTabSection> sections;
    sections.reserve(m_tabs.size());
    for (const auto& t : m_tabs) {
        sections.append({t.name.trimmed(), t.editor ? t.editor->toPlainText() : QString()});
    }
    return composeScriptDefineTabs(sections, m_preserveTrailingNewline);
}

bool ScriptEditorForm::tabNameUsedLocally(const QString& name, int ignoreIdx) const {
    for (int i = 0; i < m_tabs.size(); ++i) {
        if (i == ignoreIdx) continue;
        if (m_tabs[i].name.trimmed() == name) return true;
    }
    return false;
}

QString ScriptEditorForm::generateUniqueSubScriptName() const {
    QSet<QString> used;
    for (const auto& t : m_tabs) {
        used.insert(t.name.trimmed());
    }
    if (m_project) {
        for (int i = 0; i < m_project->scripts.slotCount(); ++i) {
            if (const auto* sc = m_project->scripts.atSlot(i)) {
                used.insert(sc->name);
                if (sc->code.contains(QStringLiteral("#define"))) {
                    for (const auto& sec : splitScriptDefineTabs(sc->name, sc->code)) {
                        used.insert(sec.name);
                    }
                }
            }
        }
    }
    for (int i = 0; i < 100000; ++i) {
        const QString cand = QStringLiteral("script%1").arg(i);
        if (!used.contains(cand) && (!m_project || !m_project->resourceNameExists(cand))) {
            return cand;
        }
    }
    return QStringLiteral("script_sub");
}

void ScriptEditorForm::onCurrentTabChanged(int index) {
    if (index < 0 || index >= m_tabs.size()) return;
    m_editorStack->setCurrentIndex(index);
    m_syncingTab = true;
    m_nameEdit->setText(m_tabs[index].name);
    m_syncingTab = false;
    if (auto* ed = m_tabs[index].editor) {
        if (m_insLabel) m_insLabel->setText(ed->overwriteMode() ? tr("OVR") : tr("INS"));
        if (m_errorBar) {
            if (ed->isSyntaxCheckEnabled()) {
                ed->runSyntaxCheckNow();
            }
            m_errorBar->setErrors(ed->syntaxErrors());
        }
        ed->setFocus();
    }
    if (m_calltipLabel) m_calltipLabel->clear();
    onUpdateCursorStatus();
    updateUndoRedoEnabled();
}

void ScriptEditorForm::onAddSubScriptTab() {
    if (!m_isGms) return;
    const QString newSubName = generateUniqueSubScriptName();
    m_syncingTab = true;
    CodeEditorWidget* ed = createTabEditor(QString());
    m_editorStack->addWidget(ed);
    m_tabs.append({newSubName, ed});
    const int newIdx = m_tabBar->addTab(newSubName);
    m_syncingTab = false;

    m_tabBar->setCurrentIndex(newIdx);
    onCurrentTabChanged(newIdx);
    setDirty(true);
}

void ScriptEditorForm::onCloseSubScriptTab(int index) {
    if (!m_isGms || m_tabs.size() <= 1 || index < 0 || index >= m_tabs.size()) {
        return;
    }
    const QString subName = m_tabs[index].name.trimmed();
    const bool hasContent = m_tabs[index].editor && !m_tabs[index].editor->toPlainText().trimmed().isEmpty();
    if (hasContent) {
        const auto reply = VclMessageBox::question(
            this,
            tr("Delete Sub-Script"),
            tr("Are you sure you want to delete sub-script '%1'?").arg(subName),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No);
        if (reply != QMessageBox::Yes) {
            return;
        }
    }

    m_syncingTab = true;
    CodeEditorWidget* ed = m_tabs[index].editor;
    m_tabs.removeAt(index);
    m_editorStack->removeWidget(ed);
    delete ed;
    m_tabBar->removeTab(index);
    const int nextIdx = qBound(0, m_tabBar->currentIndex(), m_tabs.size() - 1);
    m_editorStack->setCurrentIndex(nextIdx);
    m_nameEdit->setText(m_tabs[nextIdx].name);
    if (index == 0) {
        const QString pName = m_tabs[0].name.trimmed();
        setWindowTitle(tr("Script: %1").arg(pName.isEmpty() ? m_originalName : pName));
    }
    m_syncingTab = false;

    if (m_errorBar) {
        auto* curEd = currentEditor();
        m_errorBar->setErrors(curEd ? curEd->syntaxErrors() : QVector<GmlSyntaxError>{});
    }
    setDirty(true);
    onUpdateCursorStatus();
    updateUndoRedoEnabled();
}

void ScriptEditorForm::applySkinAndSettings(const AppSettings& settings) {
    m_settings = settings;
    setSkipClosePrompt(settings.noPromptClosingCodeEditor);
    if (m_actCheck) {
        m_actCheck->blockSignals(true);
        m_actCheck->setChecked(settings.checkCodeWhileTyping);
        m_actCheck->blockSignals(false);
    }
    for (const auto& t : m_tabs) {
        if (t.editor) {
            t.editor->applyPaletteAndFont(SkinManager::instance().codePalette(), settings);
        }
    }
    if (m_fontPtLabel) {
        m_fontPtLabel->setText(QStringLiteral("%1 pt").arg(qMax(6, settings.codeFontSize)));
    }
    m_tabBar->update();
    if (m_errorBar) {
        auto* curEd = currentEditor();
        m_errorBar->setErrors(curEd ? curEd->syntaxErrors() : QVector<GmlSyntaxError>{});
        m_errorBar->update();
    }
}

bool ScriptEditorForm::validateAndCommit() {
    if (m_tabs.isEmpty()) {
        return true;
    }

    // Collect names originally owned by this script so renaming/reordering sub-scripts doesn't self-collide
    QSet<QString> ownedOldNames;
    ownedOldNames.insert(m_originalName);
    if (m_isGms) {
        for (const auto& sec : splitScriptDefineTabs(m_originalName, m_working.code)) {
            ownedOldNames.insert(sec.name);
        }
    }

    QSet<QString> seenNames;
    for (int i = 0; i < m_tabs.size(); ++i) {
        const QString nm = m_tabs[i].name.trimmed();
        if (nm.isEmpty()) {
            m_tabBar->setCurrentIndex(i);
            VclMessageBox::warning(this, tr("Script Properties"), tr("Script name cannot be empty."));
            m_nameEdit->setFocus();
            return false;
        }
        if (seenNames.contains(nm)) {
            m_tabBar->setCurrentIndex(i);
            VclMessageBox::warning(this, tr("Script Properties"),
                                   tr("Duplicate sub-script name '%1' in this script.").arg(nm));
            m_nameEdit->setFocus();
            return false;
        }
        seenNames.insert(nm);
        if (m_project && !ownedOldNames.contains(nm) && m_project->resourceNameExists(nm)) {
            m_tabBar->setCurrentIndex(i);
            VclMessageBox::warning(this, tr("Script Properties"),
                                   tr("A resource named '%1' already exists.").arg(nm));
            m_nameEdit->setFocus();
            return false;
        }
    }

    const QString newPrimaryName = m_tabs[0].name.trimmed();
    m_working.name = newPrimaryName;
    m_working.code = composeCombinedCode();
    const QString prevName = m_originalName;
    emit scriptCommitted(prevName, m_working);
    m_originalName = newPrimaryName;
    return true;
}

void ScriptEditorForm::applyLiveEditsTo(Project& snapshot) const {
    if (m_tabs.isEmpty()) return;
    QString targetName = m_originalName;
    const QString cand = m_tabs[0].name.trimmed();
    if (!cand.isEmpty() && cand != m_originalName && !snapshot.resourceNameExists(cand)) {
        if (snapshot.renameResource(ResourceCategory::Scripts, m_originalName, cand)) {
            targetName = cand;
        }
    }
    if (auto* dst = snapshot.scripts.findByName(targetName)) {
        ScriptResource live = m_working;
        live.name = targetName;
        live.code = composeCombinedCode();
        *dst = std::move(live);
    }
}

void ScriptEditorForm::onLoadFromFile() {
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Load Script"), QString(),
        tr("GML / Text Files (*.gml *.txt);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return;
    const QString content = QString::fromUtf8(f.readAll());
    if (m_isGms && m_tabs.size() == 1 && content.contains(QStringLiteral("#define"))) {
        rebuildTabsFromCode(m_tabs[0].name.trimmed().isEmpty() ? m_originalName : m_tabs[0].name.trimmed(), content);
    } else if (auto* ed = currentEditor()) {
        bool hadTrailingNl = false;
        ed->setPlainText(stripSingleTrailingNewline(content, &hadTrailingNl));
        if (m_tabs.size() == 1) {
            m_preserveTrailingNewline = hadTrailingNl || content.isEmpty();
        }
    }
    setDirty(true);
}

void ScriptEditorForm::onSaveToFile() {
    const QString base = m_tabs.isEmpty() ? m_originalName : m_tabs[0].name.trimmed();
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Save Script"), (base.isEmpty() ? m_originalName : base) + QStringLiteral(".gml"),
        tr("GML Files (*.gml);;Text Files (*.txt);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(composeCombinedCode().toUtf8());
    }
}

void ScriptEditorForm::onToggleSyntaxCheck(bool enabled) {
    for (int i = 0; i < m_tabs.size(); ++i) {
        if (auto* ed = m_tabs[i].editor) {
            ed->setResourceName(m_tabs[i].name);
            ed->setSyntaxCheckEnabled(enabled);
        }
    }
    if (m_errorBar) {
        auto* curEd = currentEditor();
        m_errorBar->setErrors((enabled && curEd) ? curEd->syntaxErrors() : QVector<GmlSyntaxError>{});
    }
}

void ScriptEditorForm::onToggleFindPanel() {
    const bool show = m_actFind->isChecked();
    m_searchPanel->setVisible(show);
    if (show) {
        if (auto* ed = currentEditor()) {
            m_searchPanel->focusFindBox(ed->textCursor().selectedText());
        }
    } else {
        for (const auto& t : m_tabs) {
            if (t.editor) t.editor->setSearchHighlight(QString(), false, false);
        }
    }
}

void ScriptEditorForm::onUpdateCursorStatus() {
    auto* ed = currentEditor();
    if (!ed || !m_posLabel) return;
    const QTextCursor tc = ed->textCursor();
    const int line = tc.blockNumber() + 1;
    const int total = qMax(1, ed->blockCount());
    const int col = tc.positionInBlock() + 1;
    m_posLabel->setText(QStringLiteral("%1/%2:  %3").arg(line).arg(total).arg(col));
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
        const bool tab0MatchesOrig = (!m_tabs.isEmpty() && m_tabs[0].name.trimmed() == m_originalName);
        m_originalName = newName;
        m_working.name = newName;
        if (tab0MatchesOrig) {
            const bool wasDirty = isDirty();
            m_syncingTab = true;
            m_tabs[0].name = newName;
            m_tabBar->setTabText(0, newName);
            if (activeTabIndex() == 0) {
                m_nameEdit->setText(newName);
            }
            m_syncingTab = false;
            setDirty(wasDirty);
        }
        setWindowTitle(tr("Script: %1").arg(newName));
        setResourceKey(QStringLiteral("res:%1:%2").arg(static_cast<int>(ResourceCategory::Scripts)).arg(newName));
    }
}

void ScriptEditorForm::onProjectResourceUpdated(ResourceCategory cat, const QString&) {
    if (cat == ResourceCategory::Extensions || cat == ResourceCategory::Macros ||
        cat == ResourceCategory::Scripts || cat == ResourceCategory::Objects ||
        cat == ResourceCategory::Timelines || cat == ResourceCategory::Rooms) {
        for (const auto& tab : m_tabs) {
            if (tab.editor) tab.editor->refreshProjectSymbols();
        }
    }
}

bool ScriptEditorForm::onProjectResourceDeleted(ResourceCategory cat, const QString& name) {
    return (cat == ResourceCategory::Scripts && name == m_originalName);
}

} // namespace gmide

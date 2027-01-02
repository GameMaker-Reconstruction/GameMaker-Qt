#include "ui/editors/ShaderEditorForm.h"
#include "skin/VclWindowFrame.h"
#include "skin/SkinManager.h"
#include "ui/code/CodeEditorWidget.h"
#include "ui/dialogs/KeyBindingsRuntime.h"

#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QStackedWidget>
#include <QToolBar>
#include <QVBoxLayout>

namespace gmide {

ShaderEditorForm::ShaderEditorForm(const QString& resourceKey,
                                   const ShaderResource& shader,
                                   const Project* project,
                                   const AppSettings& settings,
                                   QWidget* parent)
    : ResourceEditorWindow(resourceKey, parent),
      m_originalName(shader.name),
      m_working(shader),
      m_project(project),
      m_settings(settings) {
    setWindowTitle(tr("Shader Properties: %1").arg(shader.name));
    resize(820, 480);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto& skin = SkinManager::instance();

    // --- Toolbar (exact TShaderForm.json) ---
    m_toolBar = new QToolBar(this);
    m_toolBar->setMovable(false);
    m_toolBar->setIconSize(QSize(16, 16));
    m_toolBar->setFixedHeight(28);

    QAction* actOk = m_toolBar->addAction(skin.toolbarIcon(18), tr("OK"));
    actOk->setToolTip(tr("OK, Save changes"));
    connect(actOk, &QAction::triggered, this, &ResourceEditorWindow::acceptAndClose);
    m_toolBar->addSeparator();

    QAction* actLoad = m_toolBar->addAction(skin.toolbarIcon(1), tr("Load"));
    connect(actLoad, &QAction::triggered, this, &ShaderEditorForm::onLoadFromFile);
    QAction* actSave = m_toolBar->addAction(skin.toolbarIcon(2), tr("Save"));
    connect(actSave, &QAction::triggered, this, &ShaderEditorForm::onSaveToFile);
    m_toolBar->addSeparator();

    m_actUndo = m_toolBar->addAction(skin.toolbarIcon(4), tr("Undo"));
    m_actUndo->setEnabled(false);
    m_actRedo = m_toolBar->addAction(skin.toolbarIcon(60), tr("Redo"));
    m_actRedo->setEnabled(false);
    m_toolBar->addSeparator();

    QAction* actCut = m_toolBar->addAction(skin.toolbarIcon(5), tr("Cut"));
    QAction* actCopy = m_toolBar->addAction(skin.toolbarIcon(6), tr("Copy"));
    QAction* actPaste = m_toolBar->addAction(skin.toolbarIcon(7), tr("Paste"));
    m_toolBar->addSeparator();

    m_actFind = m_toolBar->addAction(skin.toolbarIcon(40), tr("Find"));
    m_actFind->setCheckable(true);
    connect(m_actFind, &QAction::triggered, this, &ShaderEditorForm::onToggleFindPanel);
    m_toolBar->addSeparator();

    m_actComplete = m_toolBar->addAction(skin.toolbarIcon(50), tr("Code Completion"));
    m_actComplete->setCheckable(true);
    m_actComplete->setChecked(settings.showAutoCompletion);

    auto* metaHost = new QWidget(m_toolBar);
    metaHost->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    auto* metaLay = new QHBoxLayout(metaHost);
    metaLay->setContentsMargins(8, 0, 4, 0);
    metaLay->setSpacing(6);
    auto* nameLbl = new QLabel(tr("&Name:"), metaHost);
    m_nameEdit = new QLineEdit(shader.name, metaHost);
    m_nameEdit->setFixedSize(211, 20);
    nameLbl->setBuddy(m_nameEdit);
    metaLay->addWidget(nameLbl);
    metaLay->addWidget(m_nameEdit);

    metaLay->addSpacing(8);
    m_typeCombo = new QComboBox(metaHost);
    m_typeCombo->setFixedSize(145, 21);
    m_typeCombo->addItem(QStringLiteral("GLSL ES"), QStringLiteral("GLSLES"));
    m_typeCombo->addItem(QStringLiteral("GLSL"), QStringLiteral("GLSL"));
    m_typeCombo->addItem(QStringLiteral("HLSL 9"), QStringLiteral("HLSL9"));
    m_typeCombo->addItem(QStringLiteral("HLSL 11"), QStringLiteral("HLSL11"));
    const int tIdx = m_typeCombo->findData(shader.type);
    m_typeCombo->setCurrentIndex(tIdx >= 0 ? tIdx : 0);
    metaLay->addWidget(m_typeCombo);
    m_toolBar->addWidget(metaHost);

    root->addWidget(m_toolBar, 0);

    // --- Tab Strip (1:1 GMS 1.4 Vertex / Fragment tabs) ---
    m_tabBar = new CodeEditorTabBar(this);
    m_tabBar->setClosableTabs(false);
    m_tabBar->setShowAddTab(false);
    m_tabBar->addTab(tr("Vertex"));
    m_tabBar->addTab(tr("Fragment"));
    m_tabBar->setCurrentIndex(0);
    root->addWidget(m_tabBar, 0);

    // --- Vertex / Fragment Editors + SearchPanel ---
    auto* body = new QWidget(this);
    auto* bodyLay = new QHBoxLayout(body);
    bodyLay->setContentsMargins(0, 0, 0, 0);
    bodyLay->setSpacing(0);

    m_editorStack = new QStackedWidget(body);
    m_vertexEditor = new CodeEditorWidget(m_editorStack);
    m_fragmentEditor = new CodeEditorWidget(m_editorStack);

    const CodeLanguage lang = shader.type.startsWith(QStringLiteral("HLSL"), Qt::CaseInsensitive)
                                  ? CodeLanguage::ShaderHlsl
                                  : CodeLanguage::ShaderGlsl;
    m_vertexEditor->configure(settings, ProjectDialect::GMS14, lang, project);
    m_fragmentEditor->configure(settings, ProjectDialect::GMS14, lang, project);
    bool vertexHadNl = false;
    bool fragHadNl = false;
    m_vertexEditor->setPlainText(stripSingleTrailingNewline(shader.vertexCode, &vertexHadNl));
    m_fragmentEditor->setPlainText(stripSingleTrailingNewline(shader.fragmentCode, &fragHadNl));
    m_vertexPreserveTrailingNl = vertexHadNl || shader.vertexCode.isEmpty();
    m_fragmentPreserveTrailingNl = fragHadNl || shader.fragmentCode.isEmpty();

    m_editorStack->addWidget(m_vertexEditor);
    m_editorStack->addWidget(m_fragmentEditor);
    m_editorStack->setCurrentIndex(0);
    bodyLay->addWidget(m_editorStack, 1);

    m_searchPanel = new CodeSearchPanel(true, tr("Search in both tabs"), body);
    m_searchPanel->setVisible(false);
    bodyLay->addWidget(m_searchPanel, 0);

    root->addWidget(body, 1);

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
    statusLay->addWidget(m_posLabel, 0);
    statusLay->addWidget(m_insLabel, 0);
    statusLay->addWidget(m_modifiedLabel, 0);
    statusLay->addWidget(m_fontPtLabel, 0);
    statusLay->addStretch(1);
    root->addWidget(statusBar, 0);

    connect(this, &ResourceEditorWindow::dirtyChanged, this, [this](bool dirty) {
        if (m_modifiedLabel) {
            m_modifiedLabel->setText(dirty ? tr("Modified") : QString());
        }
    });

    connect(m_actUndo, &QAction::triggered, this, [this]() { if (auto* e = currentEditor()) e->performUndo(); });
    connect(m_actRedo, &QAction::triggered, this, [this]() { if (auto* e = currentEditor()) e->performRedo(); });
    connect(actCut, &QAction::triggered, this, [this]() { currentEditor()->cut(); });
    connect(actCopy, &QAction::triggered, this, [this]() { currentEditor()->copy(); });
    connect(actPaste, &QAction::triggered, this, [this]() { currentEditor()->paste(); });
    connect(m_actComplete, &QAction::toggled, this, [this](bool on) {
        m_vertexEditor->setAutoCompletionEnabled(on);
        m_fragmentEditor->setAutoCompletionEnabled(on);
    });
    connect(m_typeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &ShaderEditorForm::onShaderTypeChanged);

    auto wireEd = [this](CodeEditorWidget* ed) {
        connect(ed, &QPlainTextEdit::textChanged, this, [this]() { setDirty(true); });
        connect(ed, &QPlainTextEdit::undoAvailable, this, [this, ed](bool) {
            if (ed == currentEditor()) updateUndoRedoEnabled();
        });
        connect(ed, &QPlainTextEdit::redoAvailable, this, [this, ed](bool) {
            if (ed == currentEditor()) updateUndoRedoEnabled();
        });
        connect(ed, &QPlainTextEdit::cursorPositionChanged, this, &ShaderEditorForm::onUpdateCursorStatus);
        connect(ed, &QPlainTextEdit::blockCountChanged, this, [this](int) { onUpdateCursorStatus(); });
        connect(ed, &CodeEditorWidget::overwriteModeChanged, this, [this, ed](bool ovr) {
            if (ed == currentEditor() && m_insLabel) m_insLabel->setText(ovr ? tr("OVR") : tr("INS"));
        });
        connect(ed, &CodeEditorWidget::findShortcutRequested, this, [this, ed]() {
            m_actFind->setChecked(true);
            m_searchPanel->setVisible(true);
            m_searchPanel->focusFindBox(ed->textCursor().selectedText());
        });
    };
    wireEd(m_vertexEditor);
    wireEd(m_fragmentEditor);
    connect(m_nameEdit, &QLineEdit::textEdited, this, [this]() { setDirty(true); });
    connect(m_tabBar, &CodeEditorTabBar::currentChanged, this, [this](int idx) {
        m_editorStack->setCurrentIndex(idx);
        if (m_insLabel) m_insLabel->setText(currentEditor()->overwriteMode() ? tr("OVR") : tr("INS"));
        onUpdateCursorStatus();
        updateUndoRedoEnabled();
    });

    connect(m_searchPanel, &CodeSearchPanel::searchPatternChanged, this, [this](const QString& q, bool cs, bool ww) {
        m_vertexEditor->setSearchHighlight(q, cs, ww);
        m_fragmentEditor->setSearchHighlight(q, cs, ww);
    });
    connect(m_searchPanel, &CodeSearchPanel::findRequested, this, [this](int mode) {
        if (!currentEditor()->findOccurrence(m_searchPanel->findText(), m_searchPanel->caseSensitive(), m_searchPanel->wholeWord(), mode) &&
            m_searchPanel->searchInAllTabs()) {
            const int other = (m_tabBar->currentIndex() == 0) ? 1 : 0;
            m_tabBar->setCurrentIndex(other);
            currentEditor()->findOccurrence(m_searchPanel->findText(), m_searchPanel->caseSensitive(), m_searchPanel->wholeWord(), mode);
        }
    });
    connect(m_searchPanel, &CodeSearchPanel::replaceRequested, this, [this](int mode) {
        const QString q = m_searchPanel->findText();
        const QString r = m_searchPanel->replaceText();
        const bool cs = m_searchPanel->caseSensitive();
        const bool ww = m_searchPanel->wholeWord();
        if (currentEditor()->replaceOccurrence(q, r, cs, ww, mode)) {
            return;
        }
        if (m_searchPanel->replaceInAllTabs()) {
            const int other = (m_tabBar->currentIndex() == 0) ? 1 : 0;
            CodeEditorWidget* otherEd = (other == 0) ? m_vertexEditor : m_fragmentEditor;
            const int edgeMode = (mode == 1 || mode == 3) ? 3 : 2;
            if (otherEd && otherEd->replaceOccurrence(q, r, cs, ww, edgeMode)) {
                m_tabBar->setCurrentIndex(other);
            }
        }
    });
    connect(m_searchPanel, &CodeSearchPanel::replaceAllRequested, this, [this]() {
        if (m_searchPanel->replaceInAllTabs()) {
            m_vertexEditor->replaceAllOccurrences(m_searchPanel->findText(), m_searchPanel->replaceText(),
                                                  m_searchPanel->caseSensitive(), m_searchPanel->wholeWord());
            m_fragmentEditor->replaceAllOccurrences(m_searchPanel->findText(), m_searchPanel->replaceText(),
                                                    m_searchPanel->caseSensitive(), m_searchPanel->wholeWord());
        } else {
            currentEditor()->replaceAllOccurrences(m_searchPanel->findText(), m_searchPanel->replaceText(),
                                                   m_searchPanel->caseSensitive(), m_searchPanel->wholeWord());
        }
    });

    connect(&SkinManager::instance(), &SkinManager::skinChanged, this, [this]() {
        m_vertexEditor->applyPaletteAndFont(SkinManager::instance().codePalette(), m_settings);
        m_fragmentEditor->applyPaletteAndFont(SkinManager::instance().codePalette(), m_settings);
        if (m_tabBar) m_tabBar->update();
    });
    setDirty(false);
    onUpdateCursorStatus();
    updateUndoRedoEnabled();
    KeyBindingsRuntime::instance().autoBindFormAnchors(QStringLiteral("ShaderForm"), this);
}

void ShaderEditorForm::updateUndoRedoEnabled() {
    auto* ed = currentEditor();
    if (m_actUndo) m_actUndo->setEnabled(ed && ed->document() && ed->document()->isUndoAvailable());
    if (m_actRedo) m_actRedo->setEnabled(ed && ed->document() && ed->document()->isRedoAvailable());
}

CodeEditorWidget* ShaderEditorForm::currentEditor() const {
    return (m_tabBar && m_tabBar->currentIndex() == 1) ? m_fragmentEditor : m_vertexEditor;
}

void ShaderEditorForm::jumpToShaderLine(bool isFragment, int line1Based, int column1Based) {
    const int tabIdx = isFragment ? 1 : 0;
    if (m_tabBar) {
        m_tabBar->setCurrentIndex(tabIdx);
    }
    if (m_editorStack) {
        m_editorStack->setCurrentIndex(tabIdx);
    }
    if (auto* ed = currentEditor(); ed && line1Based > 0) {
        ed->jumpToLineColumn(line1Based, qMax(1, column1Based));
    }
}

void ShaderEditorForm::onShaderTypeChanged(int /*index*/) {
    const QString type = m_typeCombo->currentData().toString();
    const CodeLanguage lang = type.startsWith(QStringLiteral("HLSL"), Qt::CaseInsensitive)
                                  ? CodeLanguage::ShaderHlsl
                                  : CodeLanguage::ShaderGlsl;
    m_vertexEditor->configure(m_settings, ProjectDialect::GMS14, lang, m_project);
    m_fragmentEditor->configure(m_settings, ProjectDialect::GMS14, lang, m_project);
    setDirty(true);
}

bool ShaderEditorForm::validateAndCommit() {
    const QString newName = m_nameEdit->text().trimmed();
    if (newName.isEmpty()) {
        VclMessageBox::warning(this, tr("Shader Properties"), tr("Shader name cannot be empty."));
        m_nameEdit->setFocus();
        return false;
    }
    if (m_project && newName != m_originalName && m_project->resourceNameExists(newName)) {
        VclMessageBox::warning(this, tr("Shader Properties"),
                             tr("A resource named '%1' already exists.").arg(newName));
        m_nameEdit->setFocus();
        return false;
    }
    m_working.name = newName;
    m_working.type = m_typeCombo->currentData().toString();
    m_working.vertexCode = restoreSingleTrailingNewline(m_vertexEditor->toPlainText(), m_vertexPreserveTrailingNl);
    m_working.fragmentCode = restoreSingleTrailingNewline(m_fragmentEditor->toPlainText(), m_fragmentPreserveTrailingNl);
    const QString prevName = m_originalName;
    emit shaderCommitted(prevName, m_working);
    m_originalName = newName;
    return true;
}

void ShaderEditorForm::applyLiveEditsTo(Project& snapshot) const {
    QString targetName = m_originalName;
    const QString cand = m_nameEdit->text().trimmed();
    if (!cand.isEmpty() && cand != m_originalName && !snapshot.resourceNameExists(cand)) {
        if (snapshot.renameResource(ResourceCategory::Shaders, m_originalName, cand)) {
            targetName = cand;
        }
    }
    if (auto* dst = snapshot.shaders.findByName(targetName)) {
        ShaderResource live = m_working;
        live.name = targetName;
        live.type = m_typeCombo->currentData().toString();
        live.vertexCode = restoreSingleTrailingNewline(m_vertexEditor->toPlainText(), m_vertexPreserveTrailingNl);
        live.fragmentCode = restoreSingleTrailingNewline(m_fragmentEditor->toPlainText(), m_fragmentPreserveTrailingNl);
        *dst = std::move(live);
    }
}

void ShaderEditorForm::onLoadFromFile() {
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Load Shader Source"), QString(),
        tr("Shader / Text Files (*.vsh *.fsh *.glsl *.hlsl *.txt);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (f.open(QIODevice::ReadOnly)) {
        const QString raw = QString::fromUtf8(f.readAll());
        bool hadNl = false;
        currentEditor()->setPlainText(stripSingleTrailingNewline(raw, &hadNl));
        const bool preserve = hadNl || raw.isEmpty();
        if (m_tabBar && m_tabBar->currentIndex() == 1) {
            m_fragmentPreserveTrailingNl = preserve;
        } else {
            m_vertexPreserveTrailingNl = preserve;
        }
        setDirty(true);
    }
}

void ShaderEditorForm::onSaveToFile() {
    const bool isFrag = (m_tabBar && m_tabBar->currentIndex() == 1);
    const QString ext = isFrag ? QStringLiteral(".fsh") : QStringLiteral(".vsh");
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Save Shader Source"), m_nameEdit->text().trimmed() + ext,
        tr("Shader Files (*.vsh *.fsh *.glsl *.hlsl);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        const QString out = restoreSingleTrailingNewline(
            currentEditor()->toPlainText(),
            isFrag ? m_fragmentPreserveTrailingNl : m_vertexPreserveTrailingNl);
        f.write(out.toUtf8());
    }
}

void ShaderEditorForm::onToggleFindPanel() {
    const bool show = m_actFind->isChecked();
    m_searchPanel->setVisible(show);
    if (show) {
        m_searchPanel->focusFindBox(currentEditor()->textCursor().selectedText());
    } else {
        m_vertexEditor->setSearchHighlight(QString(), false, false);
        m_fragmentEditor->setSearchHighlight(QString(), false, false);
    }
}

void ShaderEditorForm::onUpdateCursorStatus() {
    auto* ed = currentEditor();
    if (!ed || !m_posLabel) return;
    const QTextCursor tc = ed->textCursor();
    const int line = tc.blockNumber() + 1;
    const int total = qMax(1, ed->blockCount());
    const int col = tc.positionInBlock() + 1;
    m_posLabel->setText(QStringLiteral("%1/%2:  %3").arg(line).arg(total).arg(col));
}

void ShaderEditorForm::onProjectResourceRenamed(ResourceCategory cat,
                                                const QString& oldName,
                                                const QString& newName) {
    if (cat == ResourceCategory::Shaders && oldName == m_originalName) {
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
        setWindowTitle(tr("Shader Properties: %1").arg(newName));
        setResourceKey(QStringLiteral("res:%1:%2").arg(static_cast<int>(ResourceCategory::Shaders)).arg(newName));
    }
}

bool ShaderEditorForm::onProjectResourceDeleted(ResourceCategory cat, const QString& name) {
    return (cat == ResourceCategory::Shaders && name == m_originalName);
}

} // namespace gmide

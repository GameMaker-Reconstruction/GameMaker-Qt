#include "ui/editors/ShaderEditorForm.h"
#include "skin/VclWindowFrame.h"
#include "skin/SkinManager.h"
#include "ui/code/CodeEditorWidget.h"

#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QTabWidget>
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

    QAction* actUndo = m_toolBar->addAction(skin.toolbarIcon(4), tr("Undo"));
    QAction* actRedo = m_toolBar->addAction(skin.toolbarIcon(60), tr("Redo"));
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

    // --- Vertex / Fragment Tabs + SearchPanel ---
    auto* body = new QWidget(this);
    auto* bodyLay = new QHBoxLayout(body);
    bodyLay->setContentsMargins(0, 0, 0, 0);
    bodyLay->setSpacing(0);

    m_tabs = new QTabWidget(body);
    m_vertexEditor = new CodeEditorWidget(m_tabs);
    m_fragmentEditor = new CodeEditorWidget(m_tabs);

    const CodeLanguage lang = shader.type.startsWith(QStringLiteral("HLSL"), Qt::CaseInsensitive)
                                  ? CodeLanguage::ShaderHlsl
                                  : CodeLanguage::ShaderGlsl;
    m_vertexEditor->configure(settings, ProjectDialect::GMS14, lang, project);
    m_fragmentEditor->configure(settings, ProjectDialect::GMS14, lang, project);
    m_vertexEditor->setPlainText(shader.vertexCode);
    m_fragmentEditor->setPlainText(shader.fragmentCode);

    m_tabs->addTab(m_vertexEditor, tr("Vertex"));
    m_tabs->addTab(m_fragmentEditor, tr("Fragment"));
    bodyLay->addWidget(m_tabs, 1);

    m_searchPanel = new CodeSearchPanel(true, tr("Search in both tabs"), body);
    m_searchPanel->setVisible(false);
    bodyLay->addWidget(m_searchPanel, 0);

    root->addWidget(body, 1);

    auto* statusBar = new QWidget(this);
    statusBar->setFixedHeight(20);
    auto* statusLay = new QHBoxLayout(statusBar);
    statusLay->setContentsMargins(6, 1, 6, 1);
    m_posLabel = new QLabel(tr("Line: 1   Col: 1"), statusBar);
    statusLay->addWidget(m_posLabel);
    statusLay->addStretch(1);
    root->addWidget(statusBar, 0);

    connect(actUndo, &QAction::triggered, this, [this]() { currentEditor()->undo(); });
    connect(actRedo, &QAction::triggered, this, [this]() { currentEditor()->redo(); });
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
        connect(ed, &QPlainTextEdit::cursorPositionChanged, this, &ShaderEditorForm::onUpdateCursorStatus);
        connect(ed, &CodeEditorWidget::findShortcutRequested, this, [this, ed]() {
            m_actFind->setChecked(true);
            m_searchPanel->setVisible(true);
            m_searchPanel->focusFindBox(ed->textCursor().selectedText());
        });
    };
    wireEd(m_vertexEditor);
    wireEd(m_fragmentEditor);
    connect(m_nameEdit, &QLineEdit::textEdited, this, [this]() { setDirty(true); });
    connect(m_tabs, &QTabWidget::currentChanged, this, &ShaderEditorForm::onUpdateCursorStatus);

    connect(m_searchPanel, &CodeSearchPanel::searchPatternChanged, this, [this](const QString& q, bool cs, bool ww) {
        m_vertexEditor->setSearchHighlight(q, cs, ww);
        m_fragmentEditor->setSearchHighlight(q, cs, ww);
    });
    connect(m_searchPanel, &CodeSearchPanel::findRequested, this, [this](int mode) {
        if (!currentEditor()->findOccurrence(m_searchPanel->findText(), m_searchPanel->caseSensitive(), m_searchPanel->wholeWord(), mode) &&
            m_searchPanel->searchInAllTabs()) {
            const int other = (m_tabs->currentIndex() == 0) ? 1 : 0;
            m_tabs->setCurrentIndex(other);
            currentEditor()->findOccurrence(m_searchPanel->findText(), m_searchPanel->caseSensitive(), m_searchPanel->wholeWord(), mode);
        }
    });
    connect(m_searchPanel, &CodeSearchPanel::replaceRequested, this, [this](int mode) {
        currentEditor()->replaceOccurrence(m_searchPanel->findText(), m_searchPanel->replaceText(),
                                           m_searchPanel->caseSensitive(), m_searchPanel->wholeWord(), mode);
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
    });
}

CodeEditorWidget* ShaderEditorForm::currentEditor() const {
    return (m_tabs->currentIndex() == 1) ? m_fragmentEditor : m_vertexEditor;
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
    m_working.vertexCode = m_vertexEditor->toPlainText();
    m_working.fragmentCode = m_fragmentEditor->toPlainText();
    emit shaderCommitted(m_originalName, m_working);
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
        live.vertexCode = m_vertexEditor->toPlainText();
        live.fragmentCode = m_fragmentEditor->toPlainText();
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
        currentEditor()->setPlainText(QString::fromUtf8(f.readAll()));
        setDirty(true);
    }
}

void ShaderEditorForm::onSaveToFile() {
    const QString ext = (m_tabs->currentIndex() == 1) ? QStringLiteral(".fsh") : QStringLiteral(".vsh");
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Save Shader Source"), m_nameEdit->text().trimmed() + ext,
        tr("Shader Files (*.vsh *.fsh *.glsl *.hlsl);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(currentEditor()->toPlainText().toUtf8());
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
    const QTextCursor tc = currentEditor()->textCursor();
    m_posLabel->setText(tr("Line: %1   Col: %2").arg(tc.blockNumber() + 1).arg(tc.positionInBlock() + 1));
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

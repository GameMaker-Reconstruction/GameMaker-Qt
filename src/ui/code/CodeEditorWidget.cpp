#include "ui/code/CodeEditorWidget.h"
#include "compiler/frontend/GmlParser.h"
#include "skin/SkinManager.h"
#include "ui/code/GmlDictionary.h"

#include <QAbstractItemView>
#include <QAbstractListModel>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QEnterEvent>
#include <QFocusEvent>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QPushButton>
#include <QRegion>
#include <QScreen>
#include <QScrollBar>
#include <QStyle>
#include <QStyleOptionTab>
#include <QStyledItemDelegate>
#include <QTextBlock>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <string_view>

namespace gmide {

namespace {

class LineNumberGutter : public QWidget {
public:
    explicit LineNumberGutter(CodeEditorWidget* editor) : QWidget(editor), m_editor(editor) {}
    QSize sizeHint() const override { return QSize(m_editor->lineNumberAreaWidth(), 0); }

protected:
    void paintEvent(QPaintEvent* event) override { m_editor->lineNumberAreaPaintEvent(event); }
    void mousePressEvent(QMouseEvent* event) override { m_editor->lineNumberAreaMousePress(event); }
    bool event(QEvent* ev) override {
        if (ev->type() == QEvent::ToolTip) {
            auto* he = static_cast<QHelpEvent*>(ev);
            const QString tip = m_editor->gutterToolTipAt(he->pos());
            if (!tip.isEmpty()) {
                QToolTip::showText(he->globalPos(), tip, this);
            } else {
                QToolTip::hideText();
                ev->ignore();
            }
            return true;
        }
        return QWidget::event(ev);
    }

private:
    CodeEditorWidget* m_editor = nullptr;
};

// Lightweight filtered list model for 1:1 GMS 1.4 completion popup (handles 6,000+ items in <0.2 ms)
class CompletionListModel : public QAbstractListModel {
public:
    explicit CompletionListModel(QObject* parent = nullptr) : QAbstractListModel(parent) {}

    void setAllItems(QVector<GmlCompletionItem> items) {
        beginResetModel();
        m_all = std::move(items);
        m_filtered.clear();
        m_filtered.reserve(m_all.size());
        for (int i = 0; i < m_all.size(); ++i) m_filtered.append(i);
        endResetModel();
    }

    int setFilterPrefix(const QString& prefix) {
        beginResetModel();
        m_filtered.clear();
        if (prefix.isEmpty()) {
            m_filtered.reserve(m_all.size());
            for (int i = 0; i < m_all.size(); ++i) m_filtered.append(i);
        } else {
            for (int i = 0; i < m_all.size(); ++i) {
                if (m_all[i].name.startsWith(prefix, Qt::CaseInsensitive)) {
                    m_filtered.append(i);
                }
            }
        }
        endResetModel();
        return m_filtered.size();
    }

    const GmlCompletionItem* itemAt(int row) const {
        if (row < 0 || row >= m_filtered.size()) return nullptr;
        return &m_all[m_filtered[row]];
    }

    const QVector<GmlCompletionItem>& allItems() const { return m_all; }

    int rowCount(const QModelIndex& parent = QModelIndex()) const override {
        return parent.isValid() ? 0 : m_filtered.size();
    }

    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override {
        if (!index.isValid() || index.row() < 0 || index.row() >= m_filtered.size()) return {};
        if (role == Qt::DisplayRole) {
            return m_all[m_filtered[index.row()]].name;
        }
        return {};
    }

private:
    QVector<GmlCompletionItem> m_all;
    QVector<int> m_filtered;
};

// Exact 1:1 GMS 1.4 TSynCompletionProposal row renderer:
//   - Selected background: classic Delphi clNavy (#000080) with all-white text
//   - Unselected dark background: #3A3A3A (#FFFFFF in light GM8 skin)
//   - Left col (~64px): kind label ("function" in warm orange #FFA858, etc.)
//   - Middle col: bold identifier name
//   - Right col: regular parameter list "(left,top,width,height,inside)"
class CompletionItemDelegate : public QStyledItemDelegate {
public:
    explicit CompletionItemDelegate(const CompletionListModel* model, QObject* parent = nullptr)
        : QStyledItemDelegate(parent), m_model(model) {}

    QSize sizeHint(const QStyleOptionViewItem& /*option*/, const QModelIndex& /*index*/) const override {
        return QSize(320, 17);
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const GmlCompletionItem* item = m_model ? m_model->itemAt(index.row()) : nullptr;
        if (!item) return;

        painter->save();
        const bool selected = (option.state & QStyle::State_Selected);
        const bool dark = SkinManager::instance().isDarkSkin();

        const QColor rowBg = selected
                                 ? QColor(0, 0, 128) // Exact GMS clNavy (#000080)
                                 : (dark ? SkinManager::instance().colors().windowFace : QColor(255, 255, 255));
        painter->fillRect(option.rect, rowBg);

        const QFont regularFont = SkinManager::uiFont(false);
        const QFont boldFont = SkinManager::uiFont(true);
        const QFontMetrics fmBold(boldFont);
        const QFontMetrics fmReg(regularFont);

        // 1. Left column: kind label ("function", "script", "variable", "constant", "macro", "keyword", resource)
        QColor kindColor;
        if (selected) {
            kindColor = Qt::white;
        } else if (dark) {
            switch (item->kind) {
            case CompletionKind::Function: kindColor = QColor(255, 168, 88); break;
            case CompletionKind::Script:   kindColor = QColor(255, 168, 88); break;
            case CompletionKind::Variable: kindColor = QColor(120, 184, 255); break;
            case CompletionKind::Constant: kindColor = QColor(255, 136, 136); break;
            case CompletionKind::Macro:    kindColor = QColor(255, 136, 136); break;
            case CompletionKind::Keyword:  kindColor = QColor(232, 208, 104); break;
            case CompletionKind::Resource: kindColor = QColor(136, 224, 136); break;
            }
        } else {
            switch (item->kind) {
            case CompletionKind::Function: kindColor = QColor(184, 90, 0); break;
            case CompletionKind::Script:   kindColor = QColor(184, 90, 0); break;
            case CompletionKind::Variable: kindColor = QColor(0, 80, 160); break;
            case CompletionKind::Constant: kindColor = QColor(160, 32, 32); break;
            case CompletionKind::Macro:    kindColor = QColor(160, 32, 32); break;
            case CompletionKind::Keyword:  kindColor = QColor(96, 80, 0); break;
            case CompletionKind::Resource: kindColor = QColor(0, 112, 32); break;
            }
        }

        constexpr int kKindLeft = 5;
        constexpr int kNameLeft = 72;
        const QRect kindRect(option.rect.x() + kKindLeft, option.rect.y(), kNameLeft - kKindLeft - 4, option.rect.height());
        painter->setFont(regularFont);
        painter->setPen(kindColor);
        painter->drawText(kindRect, Qt::AlignVCenter | Qt::AlignLeft, item->kindLabel);

        // 2. Middle column: bold identifier name
        const int nameX = option.rect.x() + kNameLeft;
        const int maxAvail = qMax(0, option.rect.right() - nameX - 4);
        const int nameW = fmBold.horizontalAdvance(item->name);
        const QColor nameColor = (selected || dark) ? Qt::white : Qt::black;
        painter->setFont(boldFont);
        painter->setPen(nameColor);
        if (item->params.isEmpty() || nameW >= maxAvail) {
            const QString elided = fmBold.elidedText(item->name, Qt::ElideRight, maxAvail);
            painter->drawText(QRect(nameX, option.rect.y(), maxAvail, option.rect.height()),
                              Qt::AlignVCenter | Qt::AlignLeft, elided);
        } else {
            painter->drawText(QRect(nameX, option.rect.y(), nameW + 2, option.rect.height()),
                              Qt::AlignVCenter | Qt::AlignLeft, item->name);
            // 3. Parameter signature immediately following name (regular weight)
            const int paramX = nameX + nameW + 3;
            const int paramAvail = qMax(0, option.rect.right() - paramX - 4);
            if (paramAvail > 8) {
                const QColor paramColor = selected ? Qt::white : (dark ? QColor(228, 228, 228) : QColor(80, 80, 80));
                painter->setFont(regularFont);
                painter->setPen(paramColor);
                const QString elidedParams = fmReg.elidedText(item->params, Qt::ElideRight, paramAvail);
                painter->drawText(QRect(paramX, option.rect.y(), paramAvail, option.rect.height()),
                                  Qt::AlignVCenter | Qt::AlignLeft, elidedParams);
            }
        }

        painter->restore();
    }

private:
    const CompletionListModel* m_model = nullptr;
};

} // namespace

// 1:1 GMS 1.4 TSynCompletionProposal floating popup (rounded corners, soft drop shadow,
// bright white top title strip, VCLSkin dark body + scrollbar, clNavy selection row).
class CodeCompletionPopup : public QWidget {
public:
    explicit CodeCompletionPopup(CodeEditorWidget* owner)
        : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus),
          m_owner(owner) {
        setAttribute(Qt::WA_TranslucentBackground, true);
        setAttribute(Qt::WA_ShowWithoutActivating, true);
        setFocusPolicy(Qt::NoFocus);

        m_model = new CompletionListModel(this);
        m_listView = new QListView(this);
        m_listView->setModel(m_model);
        m_listView->setItemDelegate(new CompletionItemDelegate(m_model, m_listView));
        m_listView->setFrameShape(QFrame::NoFrame);
        m_listView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_listView->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        m_listView->setSelectionMode(QAbstractItemView::SingleSelection);
        m_listView->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_listView->setUniformItemSizes(true);
        m_listView->setFocusPolicy(Qt::NoFocus);
        m_listView->verticalScrollBar()->setFocusPolicy(Qt::NoFocus);
        m_listView->setEditTriggers(QAbstractItemView::NoEditTriggers);

        QObject::connect(m_listView, &QListView::doubleClicked, this, [this](const QModelIndex& idx) {
            if (const auto* item = m_model->itemAt(idx.row())) {
                if (onAccepted) onAccepted(item->name);
                hide();
            }
        });

        applyCurrentSkin();
    }

    std::function<void(const QString&)> onAccepted;

    void setItems(QVector<GmlCompletionItem> items) {
        m_model->setAllItems(std::move(items));
    }

    const QVector<GmlCompletionItem>& allItems() const {
        return m_model->allItems();
    }

    int filterPrefix(const QString& prefix) {
        const int cnt = m_model->setFilterPrefix(prefix);
        if (cnt > 0) {
            m_listView->setCurrentIndex(m_model->index(0, 0));
            m_listView->scrollToTop();
        }
        return cnt;
    }

    QString currentCompletionName() const {
        const QModelIndex idx = m_listView->currentIndex();
        if (const auto* item = m_model->itemAt(idx.row())) {
            return item->name;
        }
        return {};
    }

    void moveSelection(int delta) {
        const int rows = m_model->rowCount();
        if (rows <= 0) return;
        const int cur = m_listView->currentIndex().isValid() ? m_listView->currentIndex().row() : 0;
        const int next = qBound(0, cur + delta, rows - 1);
        const QModelIndex nextIdx = m_model->index(next, 0);
        m_listView->setCurrentIndex(nextIdx);
        m_listView->scrollTo(nextIdx, QAbstractItemView::EnsureVisible);
    }

    void applyCurrentSkin() {
        const bool dark = SkinManager::instance().isDarkSkin();
        const QString bg = dark ? SkinManager::instance().colors().windowFace.name() : QStringLiteral("#FFFFFF");
        m_listView->setStyleSheet(QStringLiteral(
            "QListView { background-color: %1; border: none; outline: 0; }").arg(bg));
        m_listView->viewport()->update();
        update();
    }

    void showAtCursor(const QPoint& globalBottomLeft, const QPoint& globalTopLeft) {
        const int rows = m_model->rowCount();
        if (rows <= 0) {
            hide();
            return;
        }
        constexpr int kRowH = 17;
        constexpr int kHeaderH = 9;
        constexpr int kCardW = 384;
        const int listH = (rows <= 6) ? qMax(kRowH, rows * kRowH + 2) : 114; // ~6.7 rows matching GMS 1.4
        const int cardH = kHeaderH + 1 + listH + 2;

        const int totalW = kCardW + kShadowL + kShadowR;
        const int totalH = cardH + kShadowT + kShadowB;
        resize(totalW, totalH);

        const QRect card(kShadowL, kShadowT, kCardW, cardH);
        const QRect listRect(card.left() + 1, card.top() + kHeaderH + 1, card.width() - 2, listH);
        m_listView->setGeometry(listRect);

        // Clip bottom corners of QListView cleanly to match outer rounded card
        QPainterPath listClip;
        listClip.addRoundedRect(QRectF(0, -6, listRect.width(), listRect.height() + 6), 5.0, 5.0);
        m_listView->setMask(QRegion(listClip.toFillPolygon().toPolygon()));

        QPoint pos(globalBottomLeft.x() - kShadowL - 4, globalBottomLeft.y() - kShadowT + 2);
        if (QScreen* scr = QApplication::screenAt(globalBottomLeft)) {
            const QRect avail = scr->availableGeometry();
            if (pos.x() + totalW > avail.right()) {
                pos.setX(qMax(avail.left(), avail.right() - totalW));
            }
            if (pos.x() < avail.left()) {
                pos.setX(avail.left());
            }
            if (pos.y() + totalH > avail.bottom()) {
                pos.setY(qMax(avail.top(), globalTopLeft.y() - cardH - kShadowT - 2));
            }
        }
        move(pos);
        show();
        raise();
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const bool dark = SkinManager::instance().isDarkSkin();
        const QRectF card(kShadowL, kShadowT, width() - kShadowL - kShadowR, height() - kShadowT - kShadowB);

        // Soft multi-pass drop shadow (matches GMS 1.4 popup shadow)
        for (int i = 5; i >= 1; --i) {
            QPainterPath sp;
            sp.addRoundedRect(card.adjusted(-i * 0.7, -i * 0.3 + 2.0, i * 0.9, i * 1.1 + 2.0), 6.0 + i * 0.5, 6.0 + i * 0.5);
            p.fillPath(sp, QColor(0, 0, 0, 14 + (6 - i) * 7));
        }

        // Rounded outer card clipped
        QPainterPath cardPath;
        cardPath.addRoundedRect(card, 6.0, 6.0);
        p.save();
        p.setClipPath(cardPath);

        // Body fill
        const QColor bodyBg = dark ? SkinManager::instance().colors().windowFace : QColor(255, 255, 255);
        p.fillRect(card, bodyBg);

        // Iconic GMS 1.4 bright white/light-gray rounded top title strip (9px)
        const QRectF headerRect(card.left(), card.top(), card.width(), 9.0);
        QLinearGradient hg(headerRect.topLeft(), headerRect.bottomLeft());
        hg.setColorAt(0.0, QColor(255, 255, 255));
        hg.setColorAt(1.0, QColor(232, 232, 232));
        p.fillRect(headerRect, hg);

        // 1px separator right below white header strip
        p.setPen(dark ? QColor(30, 30, 30) : QColor(160, 160, 160));
        p.drawLine(QPointF(card.left(), card.top() + 9.0), QPointF(card.right(), card.top() + 9.0));
        p.restore();

        // Crisp subtle outer border around card
        p.setPen(QPen(dark ? QColor(36, 36, 36) : QColor(128, 128, 128), 1.0));
        p.drawPath(cardPath);
    }

private:
    static constexpr int kShadowL = 7;
    static constexpr int kShadowT = 4;
    static constexpr int kShadowR = 9;
    static constexpr int kShadowB = 10;

    CodeEditorWidget* m_owner = nullptr;
    CompletionListModel* m_model = nullptr;
    QListView* m_listView = nullptr;
};

namespace {
// keep namespace clean below
} // namespace

CodeEditorWidget::CodeEditorWidget(QWidget* parent) : QPlainTextEdit(parent) {
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setFrameShape(QFrame::StyledPanel);
    document()->setDocumentMargin(2.0);

    m_gutter = new LineNumberGutter(this);
    m_highlighter = new GmlHighlighter(document());

    m_completionPopup = new CodeCompletionPopup(this);
    m_completionPopup->onAccepted = [this](const QString& text) {
        insertCompletion(text);
    };

    m_syntaxTimer = new QTimer(this);
    m_syntaxTimer->setSingleShot(true);
    connect(m_syntaxTimer, &QTimer::timeout, this, &CodeEditorWidget::runSyntaxCheckNow);

    connect(this, &QPlainTextEdit::blockCountChanged, this, &CodeEditorWidget::updateLineNumberAreaWidth);
    connect(this, &QPlainTextEdit::updateRequest, this, &CodeEditorWidget::updateLineNumberArea);
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &CodeEditorWidget::updateExtraSelections);
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &CodeEditorWidget::updateCalltip);
    connect(this, &QPlainTextEdit::textChanged, this, &CodeEditorWidget::updateCalltip);
    connect(this, &QPlainTextEdit::textChanged, this, &CodeEditorWidget::scheduleSyntaxCheck);

    updateLineNumberAreaWidth(0);
}

void CodeEditorWidget::configure(const AppSettings& settings,
                                 ProjectDialect dialect,
                                 CodeLanguage language,
                                 const Project* project) {
    m_settings = settings;
    m_dialect = dialect;
    m_language = language;
    m_project = project;
    m_autoCompleteEnabled = settings.showAutoCompletion;

    GmlDictionary::instance().ensureLoaded();
    m_highlighter->setDialect(dialect);
    m_highlighter->setLanguage(language);
    m_highlighter->setProjectSymbols(project);

    if (language == CodeLanguage::Gml) {
        m_completionPopup->setItems(GmlDictionary::instance().completionItems(dialect, project));
    } else {
        const QString shType = (language == CodeLanguage::ShaderHlsl)
                                   ? QStringLiteral("HLSL")
                                   : QStringLiteral("GLSL");
        m_completionPopup->setItems(GmlDictionary::instance().shaderCompletionItems(shType));
    }

    applyPaletteAndFont(SkinManager::instance().codePalette(), settings);
}

void CodeEditorWidget::applyPaletteAndFont(const ColPalette& palette, const AppSettings& settings) {
    m_palette = palette;
    m_settings = settings;

    QFont f(settings.codeFontFamily.isEmpty() ? QStringLiteral("Courier New") : settings.codeFontFamily,
            qMax(6, settings.codeFontSize));
    f.setStyleHint(QFont::Monospace);
    setFont(f);
    setTabStopDistance(QFontMetricsF(f).horizontalAdvance(QLatin1Char(' ')) * qMax(1, settings.indentAmount));

    QPalette pal = this->palette();
    pal.setColor(QPalette::Base, m_palette.colors[ColPalette::Background]);
    pal.setColor(QPalette::Text, m_palette.colors[ColPalette::NormalText]);
    pal.setColor(QPalette::Highlight, m_palette.colors[ColPalette::Selection]);
    pal.setColor(QPalette::HighlightedText, m_palette.colors[ColPalette::NormalText]);
    setPalette(pal);

    // Override global QSS input background so exact .col Background color is honored
    setStyleSheet(QStringLiteral(
        "QPlainTextEdit { background-color: %1; color: %2; selection-background-color: %3; }")
                      .arg(m_palette.colors[ColPalette::Background].name(),
                           m_palette.colors[ColPalette::NormalText].name(),
                           m_palette.colors[ColPalette::Selection].name()));

    m_highlighter->setPalette(m_palette, settings.boldKeywords, settings.useColorCoding);
    m_gutter->setVisible(settings.showLineNumbers);
    if (m_completionPopup) {
        m_completionPopup->applyCurrentSkin();
    }
    if (!settings.checkCodeWhileTyping || m_language != CodeLanguage::Gml) {
        if (m_syntaxTimer) m_syntaxTimer->stop();
        clearSyntaxErrors();
    } else if (!toPlainText().trimmed().isEmpty()) {
        scheduleSyntaxCheck();
    }
    updateLineNumberAreaWidth(0);
    updateExtraSelections();
}

void CodeEditorWidget::setAutoCompletionEnabled(bool enabled) {
    m_autoCompleteEnabled = enabled;
    if (!enabled && m_completionPopup && m_completionPopup->isVisible()) {
        m_completionPopup->hide();
    }
}

QWidget* CodeEditorWidget::completionPopupWidget() const {
    return m_completionPopup;
}

void CodeEditorWidget::showCompletionPopup(bool forceShowAll) {
    if (!m_completionPopup) return;
    const QString prefix = wordUnderCursor();
    if (!forceShowAll && prefix.size() < 2) {
        m_completionPopup->hide();
        return;
    }
    if (m_completionPopup->filterPrefix(prefix) <= 0) {
        m_completionPopup->hide();
        return;
    }
    // Anchor popup directly beneath the start of the current word (exact GMS 1.4 placement)
    QTextCursor anchorCur = textCursor();
    if (!prefix.isEmpty()) {
        anchorCur.movePosition(QTextCursor::Left, QTextCursor::MoveAnchor, prefix.size());
    }
    const QRect cr = cursorRect(anchorCur);
    const QPoint gBottom = viewport()->mapToGlobal(cr.bottomLeft());
    const QPoint gTop = viewport()->mapToGlobal(cr.topLeft());
    m_completionPopup->showAtCursor(gBottom, gTop);
}

void CodeEditorWidget::setShowLineNumbers(bool show) {
    if (m_settings.showLineNumbers == show) {
        return;
    }
    m_settings.showLineNumbers = show;
    m_gutter->setVisible(show);
    updateLineNumberAreaWidth(0);
}

void CodeEditorWidget::scheduleSyntaxCheck() {
    if (m_language != CodeLanguage::Gml || !m_settings.checkCodeWhileTyping) {
        if (m_syntaxTimer) m_syntaxTimer->stop();
        return;
    }
    const int delayMs = qBound(100, m_settings.syntaxCheckDelayMs, 10000);
    m_syntaxTimer->start(delayMs);
}

void CodeEditorWidget::clearSyntaxErrors() {
    if (m_syntaxErrors.isEmpty() && m_errorLines.isEmpty()) {
        return;
    }
    m_syntaxErrors.clear();
    m_errorLines.clear();
    if (m_gutter) m_gutter->update();
    emit syntaxErrorsChanged(m_syntaxErrors);
}

void CodeEditorWidget::runSyntaxCheckNow() {
    if (m_syntaxTimer) {
        m_syntaxTimer->stop();
    }
    if (m_language != CodeLanguage::Gml) {
        clearSyntaxErrors();
        return;
    }

    const QString text = toPlainText();
    if (text.trimmed().isEmpty()) {
        clearSyntaxErrors();
        return;
    }

    compiler::CompileSymbolTable symbols;
    if (m_project) {
        for (const auto& m : m_project->macros) {
            if (!m.name.isEmpty()) {
                symbols.macros[m.name.toStdString()] = m.value.toStdString();
            }
        }
        for (const auto& cfg : m_project->gmsConfigs) {
            if (cfg.name == m_project->activeConfigName) {
                for (const auto& m : cfg.configMacros) {
                    if (!m.name.isEmpty()) {
                        symbols.macros[m.name.toStdString()] = m.value.toStdString();
                    }
                }
                break;
            }
        }
        for (const auto& ext : m_project->gmsExtensions) {
            for (const auto& ef : ext.files) {
                for (const auto& c : ef.constants) {
                    if (!c.name.isEmpty()) {
                        symbols.macros[c.name.toStdString()] = c.value.toStdString();
                    }
                }
            }
        }
    }

    const QByteArray utf8 = text.toUtf8();
    compiler::GmlProgram prog;
    QVector<compiler::CompileDiagnostic> diags;
    compiler::GmlParser::parse(
        std::string_view(utf8.constData(), static_cast<size_t>(utf8.size())),
        m_resourceName,
        symbols,
        prog,
        diags);

    const int maxLine = qMax(1, blockCount());
    QVector<GmlSyntaxError> nextErrors;
    QHash<int, QString> nextErrorLines;
    nextErrors.reserve(diags.size());

    for (const auto& d : diags) {
        if (d.severity != compiler::DiagnosticSeverity::Error) continue;
        GmlSyntaxError err;
        err.line = qBound(1, d.line, maxLine);
        err.column = qMax(1, d.column);
        err.message = d.message;
        if (!nextErrors.isEmpty() && nextErrors.last() == err) continue;
        nextErrors.append(err);

        const QString formatted = QStringLiteral("ERROR at line %1 pos %2: %3")
                                      .arg(err.line)
                                      .arg(err.column)
                                      .arg(err.message);
        auto it = nextErrorLines.find(err.line);
        if (it == nextErrorLines.end()) {
            nextErrorLines.insert(err.line, formatted);
        } else {
            it.value().append(QLatin1Char('\n') + formatted);
        }
    }

    const bool changed = (nextErrors != m_syntaxErrors);
    m_syntaxErrors = std::move(nextErrors);
    m_errorLines = std::move(nextErrorLines);
    if (m_gutter) m_gutter->update();
    if (changed) {
        emit syntaxErrorsChanged(m_syntaxErrors);
    }
}

void CodeEditorWidget::jumpToLineColumn(int line1Based, int column1Based) {
    const int blkIdx = qBound(0, line1Based - 1, qMax(0, blockCount() - 1));
    const QTextBlock blk = document()->findBlockByNumber(blkIdx);
    if (!blk.isValid()) return;
    const int maxCol = qMax(0, blk.text().size());
    const int col = qBound(0, column1Based - 1, maxCol);
    QTextCursor tc(blk);
    tc.setPosition(blk.position() + col);
    setTextCursor(tc);
    centerCursor();
    setFocus();
}

QString CodeEditorWidget::gutterToolTipAt(const QPoint& pos) const {
    if (m_errorLines.isEmpty()) return {};
    const QTextCursor tc = cursorForPosition(QPoint(0, pos.y()));
    const int lineNum = tc.blockNumber() + 1;
    return m_errorLines.value(lineNum);
}

void CodeEditorWidget::toggleBreakpointAtLine(int line1Based) {
    if (m_breakpoints.contains(line1Based)) {
        m_breakpoints.remove(line1Based);
    } else {
        m_breakpoints.insert(line1Based);
    }
    m_gutter->update();
}

void CodeEditorWidget::clearAllBreakpoints() {
    m_breakpoints.clear();
    m_gutter->update();
}

void CodeEditorWidget::clearAllBookmarks() {
    m_bookmarks.clear();
    m_gutter->update();
}

int CodeEditorWidget::lineNumberAreaWidth() const {
    if (!m_settings.showLineNumbers) {
        return 0;
    }
    int digits = 2;
    int maxNum = qMax(1, blockCount());
    while (maxNum >= 100) {
        maxNum /= 10;
        ++digits;
    }
    const int charW = fontMetrics().horizontalAdvance(QLatin1Char('9'));
    return 18 + charW * qMax(digits, 3);
}

void CodeEditorWidget::updateLineNumberAreaWidth(int /*newBlockCount*/) {
    setViewportMargins(lineNumberAreaWidth(), 0, 0, 0);
}

void CodeEditorWidget::updateLineNumberArea(const QRect& rect, int dy) {
    if (dy != 0) {
        m_gutter->scroll(0, dy);
    } else {
        m_gutter->update(0, rect.y(), m_gutter->width(), rect.height());
    }
    if (rect.contains(viewport()->rect())) {
        updateLineNumberAreaWidth(0);
    }
}

void CodeEditorWidget::resizeEvent(QResizeEvent* event) {
    QPlainTextEdit::resizeEvent(event);
    const QRect cr = contentsRect();
    m_gutter->setGeometry(QRect(cr.left(), cr.top(), lineNumberAreaWidth(), cr.height()));
}

void CodeEditorWidget::lineNumberAreaPaintEvent(QPaintEvent* event) {
    QPainter p(m_gutter);
    p.fillRect(event->rect(), m_palette.colors[ColPalette::LineNumbersBg]);
    p.setPen(m_palette.colors[ColPalette::LineNumbersText].darker(140));
    p.drawLine(m_gutter->width() - 1, event->rect().top(), m_gutter->width() - 1, event->rect().bottom());

    QTextBlock block = firstVisibleBlock();
    int blockNumber = block.blockNumber();
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + qRound(blockBoundingRect(block).height());
    const int lineH = fontMetrics().height();

    p.setFont(font());
    while (block.isValid() && top <= event->rect().bottom()) {
        if (block.isVisible() && bottom >= event->rect().top()) {
            const int lineNum = blockNumber + 1;
            const bool hasError = m_errorLines.contains(lineNum);
            if (hasError) {
                // Exact GMS 1.4 solid vivid red error marker behind the line number
                p.fillRect(0, top, m_gutter->width() - 1, lineH, QColor(255, 0, 0));
            }
            if (m_breakpoints.contains(lineNum)) {
                p.setBrush(QColor(220, 48, 48));
                p.setPen(hasError ? QColor(255, 255, 255) : QColor(120, 16, 16));
                const int d = qMin(10, lineH - 4);
                p.drawEllipse(3, top + (lineH - d) / 2, d, d);
            }
            p.setPen(hasError ? QColor(255, 255, 255) : m_palette.colors[ColPalette::LineNumbersText]);
            p.drawText(0, top, m_gutter->width() - 5, lineH, Qt::AlignRight | Qt::AlignVCenter,
                       QString::number(lineNum));
        }
        block = block.next();
        top = bottom;
        bottom = top + qRound(blockBoundingRect(block).height());
        ++blockNumber;
    }
}

void CodeEditorWidget::lineNumberAreaMousePress(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        return;
    }
    const QTextCursor tc = cursorForPosition(QPoint(0, event->position().toPoint().y()));
    toggleBreakpointAtLine(tc.blockNumber() + 1);
}

int CodeEditorWidget::findMatchingBracket(int pos) const {
    const QString text = toPlainText();
    if (pos < 0 || pos >= text.size()) {
        return -1;
    }
    const QChar c = text[pos];
    QChar openCh, closeCh;
    int dir = 0;
    if (c == QLatin1Char('(')) { openCh = c; closeCh = QLatin1Char(')'); dir = 1; }
    else if (c == QLatin1Char('{')) { openCh = c; closeCh = QLatin1Char('}'); dir = 1; }
    else if (c == QLatin1Char('[')) { openCh = c; closeCh = QLatin1Char(']'); dir = 1; }
    else if (c == QLatin1Char(')')) { closeCh = c; openCh = QLatin1Char('('); dir = -1; }
    else if (c == QLatin1Char('}')) { closeCh = c; openCh = QLatin1Char('{'); dir = -1; }
    else if (c == QLatin1Char(']')) { closeCh = c; openCh = QLatin1Char('['); dir = -1; }
    else return -1;

    int depth = 0;
    for (int i = pos; i >= 0 && i < text.size(); i += dir) {
        if (text[i] == openCh) depth += (dir == 1 ? 1 : -1);
        else if (text[i] == closeCh) depth += (dir == 1 ? -1 : 1);
        if (depth == 0) {
            return i;
        }
    }
    return -1;
}

void CodeEditorWidget::updateExtraSelections() {
    QList<QTextEdit::ExtraSelection> extras;

    // 1. Active line highlight
    if (!isReadOnly()) {
        QTextEdit::ExtraSelection lineSel;
        lineSel.format.setBackground(m_palette.colors[ColPalette::CurrentLine]);
        lineSel.format.setProperty(QTextFormat::FullWidthSelection, true);
        lineSel.cursor = textCursor();
        lineSel.cursor.clearSelection();
        extras.append(lineSel);
    }

    // 2. Find-all match highlights
    if (!m_findHighlightQuery.isEmpty() && m_settings.showFindStrings) {
        const auto flags = makeFindFlags(m_findCaseSensitive, m_findWholeWord, false);
        QTextCursor cur(document());
        int safety = 0;
        while (safety++ < 2000) {
            cur = document()->find(m_findHighlightQuery, cur, flags);
            if (cur.isNull()) break;
            QTextEdit::ExtraSelection s;
            s.cursor = cur;
            s.format.setBackground(m_palette.colors[ColPalette::FindHighlight]);
            extras.append(s);
        }
    }

    // 3. Matching brackets highlight
    if (m_settings.showMatchingBrackets) {
        const int pos = textCursor().position();
        int bPos = pos;
        int match = findMatchingBracket(bPos);
        if (match < 0 && pos > 0) {
            bPos = pos - 1;
            match = findMatchingBracket(bPos);
        }
        if (match >= 0) {
            auto addBr = [&](int idx) {
                QTextEdit::ExtraSelection s;
                QTextCursor c = textCursor();
                c.setPosition(idx);
                c.setPosition(idx + 1, QTextCursor::KeepAnchor);
                s.cursor = c;
                s.format.setBackground(m_palette.colors[ColPalette::MatchedBracket]);
                s.format.setFontWeight(QFont::Bold);
                extras.append(s);
            };
            addBr(bPos);
            addBr(match);
        }
    }

    setExtraSelections(extras);
}

void CodeEditorWidget::updateCalltip() {
    if (m_language != CodeLanguage::Gml || !m_settings.showFunctionArgHelp) {
        emit calltipChanged(QString(), -1);
        return;
    }

    const QTextCursor tc = textCursor();
    const QString lineText = tc.block().text();
    const int col = tc.positionInBlock();

    // Scan backwards from cursor to find enclosing '(' and argument index
    int depth = 0;
    int argIdx = 0;
    int openParen = -1;
    for (int i = col - 1; i >= 0; --i) {
        const QChar c = lineText[i];
        if (c == QLatin1Char(')')) {
            ++depth;
        } else if (c == QLatin1Char('(')) {
            if (depth == 0) {
                openParen = i;
                break;
            }
            --depth;
        } else if (c == QLatin1Char(',') && depth == 0) {
            ++argIdx;
        }
    }

    if (openParen > 0) {
        int end = openParen - 1;
        while (end >= 0 && lineText[end].isSpace()) --end;
        int start = end;
        while (start >= 0 && (lineText[start].isLetterOrNumber() || lineText[start] == QLatin1Char('_'))) {
            --start;
        }
        const QString fn = lineText.mid(start + 1, end - start);
        QString sig = GmlDictionary::instance().functionSignature(m_dialect, fn);
        if (sig.isEmpty() && m_completionPopup) {
            for (const auto& item : m_completionPopup->allItems()) {
                if ((item.kind == CompletionKind::Script || item.kind == CompletionKind::Function) &&
                    !item.params.isEmpty() && item.name.compare(fn, Qt::CaseInsensitive) == 0) {
                    sig = item.name + item.params;
                    break;
                }
            }
        }
        if (!sig.isEmpty()) {
            emit calltipChanged(sig, argIdx);
            return;
        }
    }
    emit calltipChanged(QString(), -1);
}

QString CodeEditorWidget::wordUnderCursor() const {
    QTextCursor tc = textCursor();
    const QString line = tc.block().text();
    int col = tc.positionInBlock();
    int start = col;
    while (start > 0 && (line[start - 1].isLetterOrNumber() || line[start - 1] == QLatin1Char('_'))) {
        --start;
    }
    return line.mid(start, col - start);
}

void CodeEditorWidget::insertCompletion(const QString& completion) {
    QTextCursor tc = textCursor();
    const QString prefix = wordUnderCursor();
    tc.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, prefix.size());
    tc.insertText(completion);
    setTextCursor(tc);
}

void CodeEditorWidget::showSnippetsPopup() {
    GmlDictionary::instance().ensureLoaded();
    const auto& snips = GmlDictionary::instance().snippets();
    if (snips.isEmpty()) {
        return;
    }
    QMenu menu(this);
    for (const auto& sn : snips) {
        QAction* act = menu.addAction(sn.title);
        connect(act, &QAction::triggered, this, [this, sn]() {
            QTextCursor tc = textCursor();
            const QString lineText = tc.block().text();
            QString baseIndent;
            for (QChar ch : lineText) {
                if (ch == QLatin1Char(' ') || ch == QLatin1Char('\t')) baseIndent += ch;
                else break;
            }
            QString expanded = sn.rawTemplate;
            expanded.replace(QLatin1Char('#'), QLatin1Char('\n') + baseIndent);
            const int p1 = expanded.indexOf(QLatin1Char('|'));
            const int p2 = (p1 >= 0) ? expanded.indexOf(QLatin1Char('|'), p1 + 1) : -1;
            const int insertStart = tc.position();
            if (p1 >= 0 && p2 > p1) {
                const QString clean = expanded.left(p1) + expanded.mid(p1 + 1, p2 - p1 - 1) + expanded.mid(p2 + 1);
                tc.insertText(clean);
                tc.setPosition(insertStart + p1);
                tc.setPosition(insertStart + p2 - 1, QTextCursor::KeepAnchor);
                setTextCursor(tc);
            } else {
                tc.insertText(expanded);
                setTextCursor(tc);
            }
        });
    }
    const QRect cr = cursorRect();
    menu.exec(viewport()->mapToGlobal(cr.bottomLeft()));
}

void CodeEditorWidget::commentSelection() {
    QTextCursor tc = textCursor();
    const int startBlock = document()->findBlock(tc.selectionStart()).blockNumber();
    const int endBlock = document()->findBlock(tc.selectionEnd()).blockNumber();
    tc.beginEditBlock();
    for (int b = startBlock; b <= endBlock; ++b) {
        QTextCursor lineCur(document()->findBlockByNumber(b));
        lineCur.insertText(QStringLiteral("//"));
    }
    tc.endEditBlock();
}

void CodeEditorWidget::uncommentSelection() {
    QTextCursor tc = textCursor();
    const int startBlock = document()->findBlock(tc.selectionStart()).blockNumber();
    const int endBlock = document()->findBlock(tc.selectionEnd()).blockNumber();
    tc.beginEditBlock();
    for (int b = startBlock; b <= endBlock; ++b) {
        QTextBlock blk = document()->findBlockByNumber(b);
        const QString t = blk.text();
        int idx = 0;
        while (idx < t.size() && t[idx].isSpace()) ++idx;
        if (t.mid(idx, 2) == QStringLiteral("//")) {
            QTextCursor lineCur(blk);
            lineCur.setPosition(blk.position() + idx);
            lineCur.setPosition(blk.position() + idx + 2, QTextCursor::KeepAnchor);
            lineCur.removeSelectedText();
        }
    }
    tc.endEditBlock();
}

void CodeEditorWidget::focusOutEvent(QFocusEvent* event) {
    if (m_completionPopup && m_completionPopup->isVisible() &&
        !m_completionPopup->isAncestorOf(QApplication::focusWidget())) {
        m_completionPopup->hide();
    }
    QPlainTextEdit::focusOutEvent(event);
}

void CodeEditorWidget::hideEvent(QHideEvent* event) {
    if (m_completionPopup && m_completionPopup->isVisible()) {
        m_completionPopup->hide();
    }
    QPlainTextEdit::hideEvent(event);
}

void CodeEditorWidget::mousePressEvent(QMouseEvent* event) {
    if (m_completionPopup && m_completionPopup->isVisible()) {
        m_completionPopup->hide();
    }
    QPlainTextEdit::mousePressEvent(event);
}

void CodeEditorWidget::wheelEvent(QWheelEvent* event) {
    if (m_completionPopup && m_completionPopup->isVisible()) {
        m_completionPopup->hide();
    }
    QPlainTextEdit::wheelEvent(event);
}

void CodeEditorWidget::keyPressEvent(QKeyEvent* event) {
    if (m_completionPopup && m_completionPopup->isVisible()) {
        switch (event->key()) {
        case Qt::Key_Down:
            m_completionPopup->moveSelection(1);
            return;
        case Qt::Key_Up:
            m_completionPopup->moveSelection(-1);
            return;
        case Qt::Key_PageDown:
            m_completionPopup->moveSelection(6);
            return;
        case Qt::Key_PageUp:
            m_completionPopup->moveSelection(-6);
            return;
        case Qt::Key_Enter:
        case Qt::Key_Return:
        case Qt::Key_Tab: {
            const QString picked = m_completionPopup->currentCompletionName();
            m_completionPopup->hide();
            if (!picked.isEmpty()) {
                insertCompletion(picked);
            }
            return;
        }
        case Qt::Key_Escape:
            m_completionPopup->hide();
            return;
        default:
            break;
        }
    }

    if (event->key() == Qt::Key_Insert && event->modifiers() == Qt::NoModifier) {
        setOverwriteMode(!overwriteMode());
        emit overwriteModeChanged(overwriteMode());
        return;
    }

    if (event->key() == Qt::Key_F2 && m_settings.showSnippetsWithF2 && m_language == CodeLanguage::Gml) {
        showSnippetsPopup();
        return;
    }

    if (event->matches(QKeySequence::Find)) {
        emit findShortcutRequested();
        return;
    }

    if (event->modifiers() == Qt::ControlModifier && event->key() == Qt::Key_Space) {
        showCompletionPopup(true);
        return;
    }

    // Smart Tab -> spaces
    if (event->key() == Qt::Key_Tab && m_settings.smartTabs) {
        QTextCursor tc = textCursor();
        if (tc.hasSelection()) {
            const int sb = document()->findBlock(tc.selectionStart()).blockNumber();
            const int eb = document()->findBlock(tc.selectionEnd()).blockNumber();
            tc.beginEditBlock();
            for (int b = sb; b <= eb; ++b) {
                QTextCursor lc(document()->findBlockByNumber(b));
                lc.insertText(QString(qMax(1, m_settings.indentAmount), QLatin1Char(' ')));
            }
            tc.endEditBlock();
        } else {
            insertPlainText(QString(qMax(1, m_settings.indentAmount), QLatin1Char(' ')));
        }
        return;
    }

    if (event->key() == Qt::Key_Backtab) {
        QTextCursor tc = textCursor();
        const int sb = document()->findBlock(tc.selectionStart()).blockNumber();
        const int eb = document()->findBlock(tc.selectionEnd()).blockNumber();
        tc.beginEditBlock();
        for (int b = sb; b <= eb; ++b) {
            QTextBlock blk = document()->findBlockByNumber(b);
            const QString t = blk.text();
            int rm = 0;
            while (rm < m_settings.indentAmount && rm < t.size() && t[rm] == QLatin1Char(' ')) ++rm;
            if (rm == 0 && !t.isEmpty() && t[0] == QLatin1Char('\t')) rm = 1;
            if (rm > 0) {
                QTextCursor lc(blk);
                lc.setPosition(blk.position() + rm, QTextCursor::KeepAnchor);
                lc.removeSelectedText();
            }
        }
        tc.endEditBlock();
        return;
    }

    // Auto-indent on Enter
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && m_settings.autoIndent) {
        const QString line = textCursor().block().text();
        QString indent;
        for (QChar ch : line) {
            if (ch == QLatin1Char(' ') || ch == QLatin1Char('\t')) indent += ch;
            else break;
        }
        const QString trimmed = line.trimmed();
        if (trimmed.endsWith(QLatin1Char('{'))) {
            indent += QString(qMax(1, m_settings.indentAmount), QLatin1Char(' '));
        }
        QPlainTextEdit::keyPressEvent(event);
        insertPlainText(indent);
        return;
    }

    QPlainTextEdit::keyPressEvent(event);

    // Live autocomplete trigger after typing identifier characters (or Backspace while popup is open)
    if (!m_autoCompleteEnabled || !m_completionPopup) {
        return;
    }
    const bool wasVisible = m_completionPopup->isVisible();
    const bool isBackspace = (event->key() == Qt::Key_Backspace);
    const bool isIdentChar = !event->text().isEmpty() &&
                             (event->text().back().isLetterOrNumber() || event->text().back() == QLatin1Char('_'));
    if (!isIdentChar && !(isBackspace && wasVisible)) {
        if (wasVisible) m_completionPopup->hide();
        return;
    }
    showCompletionPopup(false);
}

QTextDocument::FindFlags CodeEditorWidget::makeFindFlags(bool caseSensitive, bool wholeWord, bool backward) const {
    QTextDocument::FindFlags flags;
    if (caseSensitive) flags |= QTextDocument::FindCaseSensitively;
    if (wholeWord) flags |= QTextDocument::FindWholeWords;
    if (backward) flags |= QTextDocument::FindBackward;
    return flags;
}

bool CodeEditorWidget::findOccurrence(const QString& query, bool caseSensitive, bool wholeWord, int mode) {
    if (query.isEmpty()) return false;
    setSearchHighlight(query, caseSensitive, wholeWord);

    QTextCursor start = textCursor();
    bool backward = false;
    if (mode == 1) { // Previous
        backward = true;
    } else if (mode == 2) { // First
        start.movePosition(QTextCursor::Start);
    } else if (mode == 3) { // Last
        start.movePosition(QTextCursor::End);
        backward = true;
    }

    QTextCursor found = document()->find(query, start, makeFindFlags(caseSensitive, wholeWord, backward));
    if (found.isNull() && (mode == 0 || mode == 1)) {
        // Wrap around
        start.movePosition(backward ? QTextCursor::End : QTextCursor::Start);
        found = document()->find(query, start, makeFindFlags(caseSensitive, wholeWord, backward));
    }
    if (!found.isNull()) {
        setTextCursor(found);
        ensureCursorVisible();
        return true;
    }
    return false;
}

bool CodeEditorWidget::replaceOccurrence(const QString& query,
                                         const QString& replacement,
                                         bool caseSensitive,
                                         bool wholeWord,
                                         int mode) {
    if (query.isEmpty()) return false;
    QTextCursor tc = textCursor();
    const Qt::CaseSensitivity cs = caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
    if (tc.hasSelection() && QString::compare(tc.selectedText(), query, cs) == 0 && (mode == 0 || mode == 1)) {
        tc.insertText(replacement);
        setTextCursor(tc);
        findOccurrence(query, caseSensitive, wholeWord, mode);
        return true;
    }
    if (findOccurrence(query, caseSensitive, wholeWord, mode)) {
        QTextCursor found = textCursor();
        found.insertText(replacement);
        setTextCursor(found);
        return true;
    }
    return false;
}

int CodeEditorWidget::replaceAllOccurrences(const QString& query,
                                            const QString& replacement,
                                            bool caseSensitive,
                                            bool wholeWord) {
    if (query.isEmpty()) return 0;
    const auto flags = makeFindFlags(caseSensitive, wholeWord, false);
    QTextCursor cur(document());
    cur.beginEditBlock();
    int count = 0;
    while (true) {
        cur = document()->find(query, cur, flags);
        if (cur.isNull()) break;
        cur.insertText(replacement);
        ++count;
    }
    cur.endEditBlock();
    updateExtraSelections();
    return count;
}

void CodeEditorWidget::setSearchHighlight(const QString& query, bool caseSensitive, bool wholeWord) {
    m_findHighlightQuery = query;
    m_findCaseSensitive = caseSensitive;
    m_findWholeWord = wholeWord;
    updateExtraSelections();
}

// ============================================================================
// CodeSearchPanel (1:1 GMS 185px right-side SearchPanel)
// ============================================================================
CodeSearchPanel::CodeSearchPanel(bool showAllTabsOption, const QString& allTabsLabel, QWidget* parent)
    : QWidget(parent) {
    setFixedWidth(185);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(5, 6, 5, 6);
    root->setSpacing(8);

    // --- Find GroupBox ---
    auto* findGrp = new QGroupBox(tr(" Find "), this);
    auto* findLay = new QVBoxLayout(findGrp);
    findLay->setContentsMargins(6, 10, 6, 6);
    findLay->setSpacing(5);

    m_findBox = new QComboBox(findGrp);
    m_findBox->setEditable(true);
    m_findBox->setFixedHeight(21);
    findLay->addWidget(m_findBox);

    m_caseCheck = new QCheckBox(tr("Case sensitive"), findGrp);
    m_wholeCheck = new QCheckBox(tr("Whole word only"), findGrp);
    findLay->addWidget(m_caseCheck);
    findLay->addWidget(m_wholeCheck);

    if (showAllTabsOption) {
        m_findAllTabsCheck = new QCheckBox(
            allTabsLabel.isEmpty() ? tr("Search in all tabs") : allTabsLabel, findGrp);
        findLay->addWidget(m_findAllTabsCheck);
    }

    auto& skin = SkinManager::instance();
    auto* row1 = new QHBoxLayout();
    row1->setSpacing(4);
    auto* btnPrev = new QPushButton(skin.dfmGlyph(QStringLiteral("TCodeForm_CodeForm_TPanel_SearchPanel_TGroupBox_GroupBox1_TBitBtn_FindPreviousBtn_Glyph_Data.png")), tr("Previous"), findGrp);
    auto* btnNext = new QPushButton(skin.dfmGlyph(QStringLiteral("TCodeForm_CodeForm_TPanel_SearchPanel_TGroupBox_GroupBox1_TBitBtn_FindNextBtn_Glyph_Data.png")),     tr("Next"),     findGrp);
    btnPrev->setFixedHeight(24);
    btnNext->setFixedHeight(24);
    row1->addWidget(btnPrev);
    row1->addWidget(btnNext);
    findLay->addLayout(row1);

    auto* row2 = new QHBoxLayout();
    row2->setSpacing(4);
    auto* btnFirst = new QPushButton(skin.dfmGlyph(QStringLiteral("TCodeForm_CodeForm_TPanel_SearchPanel_TGroupBox_GroupBox1_TBitBtn_FindFirstBtn_Glyph_Data.png")), tr("First"), findGrp);
    auto* btnLast  = new QPushButton(skin.dfmGlyph(QStringLiteral("TCodeForm_CodeForm_TPanel_SearchPanel_TGroupBox_GroupBox1_TBitBtn_FindLastBtn_Glyph_Data.png")),  tr("Last"),  findGrp);
    btnFirst->setFixedHeight(24);
    btnLast->setFixedHeight(24);
    row2->addWidget(btnFirst);
    row2->addWidget(btnLast);
    findLay->addLayout(row2);

    root->addWidget(findGrp);

    // --- Replace GroupBox ---
    auto* repGrp = new QGroupBox(tr(" Replace "), this);
    auto* repLay = new QVBoxLayout(repGrp);
    repLay->setContentsMargins(6, 10, 6, 6);
    repLay->setSpacing(5);

    m_replaceBox = new QComboBox(repGrp);
    m_replaceBox->setEditable(true);
    m_replaceBox->setFixedHeight(21);
    repLay->addWidget(m_replaceBox);

    auto* rrow1 = new QHBoxLayout();
    rrow1->setSpacing(4);
    auto* btnRepPrev = new QPushButton(skin.dfmGlyph(QStringLiteral("TCodeForm_CodeForm_TPanel_SearchPanel_TGroupBox_GroupBox2_TBitBtn_ReplacePreviousBtn_Glyph_Data.png")), tr("Previous"), repGrp);
    auto* btnRepNext = new QPushButton(skin.dfmGlyph(QStringLiteral("TCodeForm_CodeForm_TPanel_SearchPanel_TGroupBox_GroupBox2_TBitBtn_ReplaceNextBtn_Glyph_Data.png")),     tr("Next"),     repGrp);
    btnRepPrev->setFixedHeight(24);
    btnRepNext->setFixedHeight(24);
    rrow1->addWidget(btnRepPrev);
    rrow1->addWidget(btnRepNext);
    repLay->addLayout(rrow1);

    auto* rrow2 = new QHBoxLayout();
    rrow2->setSpacing(4);
    auto* btnRepFirst = new QPushButton(skin.dfmGlyph(QStringLiteral("TCodeForm_CodeForm_TPanel_SearchPanel_TGroupBox_GroupBox2_TBitBtn_ReplaceFirstBtn_Glyph_Data.png")), tr("First"), repGrp);
    auto* btnRepLast  = new QPushButton(skin.dfmGlyph(QStringLiteral("TCodeForm_CodeForm_TPanel_SearchPanel_TGroupBox_GroupBox2_TBitBtn_ReplaceLastBtn_Glyph_Data.png")),  tr("Last"),  repGrp);
    btnRepFirst->setFixedHeight(24);
    btnRepLast->setFixedHeight(24);
    rrow2->addWidget(btnRepFirst);
    rrow2->addWidget(btnRepLast);
    repLay->addLayout(rrow2);

    auto* btnRepAll = new QPushButton(skin.dfmGlyph(QStringLiteral("TCodeForm_CodeForm_TPanel_SearchPanel_TGroupBox_GroupBox2_TBitBtn_ReplaceAllBtn_Glyph_Data.png")), tr("Replace All"), repGrp);
    btnRepAll->setFixedHeight(24);
    repLay->addWidget(btnRepAll);

    if (showAllTabsOption) {
        const QString repLabel = allTabsLabel.contains(QStringLiteral("both"), Qt::CaseInsensitive)
                                     ? tr("Replace in both tabs")
                                     : tr("Replace in all tabs");
        m_replaceAllTabsCheck = new QCheckBox(repLabel, repGrp);
        repLay->addWidget(m_replaceAllTabsCheck);
    }

    root->addWidget(repGrp);
    root->addStretch(1);

    auto emitPat = [this]() {
        emit searchPatternChanged(findText(), caseSensitive(), wholeWord());
    };
    connect(m_findBox, &QComboBox::currentTextChanged, this, emitPat);
    connect(m_caseCheck, &QCheckBox::toggled, this, emitPat);
    connect(m_wholeCheck, &QCheckBox::toggled, this, emitPat);

    auto fireFind = [this](int mode) {
        recordComboHistory(m_findBox);
        emit findRequested(mode);
    };
    connect(btnNext, &QPushButton::clicked, this, [fireFind]() { fireFind(0); });
    connect(btnPrev, &QPushButton::clicked, this, [fireFind]() { fireFind(1); });
    connect(btnFirst, &QPushButton::clicked, this, [fireFind]() { fireFind(2); });
    connect(btnLast, &QPushButton::clicked, this, [fireFind]() { fireFind(3); });

    auto fireRep = [this](int mode) {
        recordComboHistory(m_findBox);
        recordComboHistory(m_replaceBox);
        emit replaceRequested(mode);
    };
    connect(btnRepNext, &QPushButton::clicked, this, [fireRep]() { fireRep(0); });
    connect(btnRepPrev, &QPushButton::clicked, this, [fireRep]() { fireRep(1); });
    connect(btnRepFirst, &QPushButton::clicked, this, [fireRep]() { fireRep(2); });
    connect(btnRepLast, &QPushButton::clicked, this, [fireRep]() { fireRep(3); });
    connect(btnRepAll, &QPushButton::clicked, this, [this]() {
        recordComboHistory(m_findBox);
        recordComboHistory(m_replaceBox);
        emit replaceAllRequested();
    });
}

void CodeSearchPanel::recordComboHistory(QComboBox* cb) {
    const QString t = cb->currentText();
    if (!t.isEmpty() && cb->findText(t) < 0) {
        cb->insertItem(0, t);
        cb->setCurrentIndex(0);
    }
}

void CodeSearchPanel::focusFindBox(const QString& initialText) {
    if (!initialText.isEmpty()) {
        m_findBox->setCurrentText(initialText);
    }
    m_findBox->setFocus();
    if (auto* le = m_findBox->lineEdit()) {
        le->selectAll();
    }
}

QString CodeSearchPanel::findText() const { return m_findBox->currentText(); }
QString CodeSearchPanel::replaceText() const { return m_replaceBox->currentText(); }
bool CodeSearchPanel::caseSensitive() const { return m_caseCheck->isChecked(); }
bool CodeSearchPanel::wholeWord() const { return m_wholeCheck->isChecked(); }
bool CodeSearchPanel::searchInAllTabs() const { return m_findAllTabsCheck && m_findAllTabsCheck->isChecked(); }
bool CodeSearchPanel::replaceInAllTabs() const { return m_replaceAllTabsCheck && m_replaceAllTabsCheck->isChecked(); }

// ============================================================================
// CodeEditorTabBar (Exact 1:1 GMS 1.4 code editor tab strip)
// ============================================================================
CodeEditorTabBar::CodeEditorTabBar(QWidget* parent) : QWidget(parent) {
    setFixedHeight(22);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void CodeEditorTabBar::setClosableTabs(bool closable) {
    m_closableTabs = closable;
    update();
}

void CodeEditorTabBar::setShowAddTab(bool showAdd) {
    m_showAddTab = showAdd;
    update();
}

QString CodeEditorTabBar::tabText(int index) const {
    return (index >= 0 && index < m_tabs.size()) ? m_tabs[index] : QString();
}

int CodeEditorTabBar::addTab(const QString& text) {
    m_tabs.append(text);
    const int idx = m_tabs.size() - 1;
    if (m_currentIndex < 0) {
        m_currentIndex = 0;
    }
    update();
    return idx;
}

void CodeEditorTabBar::setTabText(int index, const QString& text) {
    if (index < 0 || index >= m_tabs.size()) return;
    if (m_tabs[index] == text) return;
    m_tabs[index] = text;
    update();
}

void CodeEditorTabBar::removeTab(int index) {
    if (index < 0 || index >= m_tabs.size()) return;
    m_tabs.removeAt(index);
    if (m_tabs.isEmpty()) {
        m_currentIndex = -1;
    } else if (m_currentIndex >= m_tabs.size()) {
        m_currentIndex = m_tabs.size() - 1;
    } else if (index < m_currentIndex) {
        --m_currentIndex;
    }
    m_scrollX = qBound(0, m_scrollX, qMax(0, totalContentWidth() - width()));
    update();
}

void CodeEditorTabBar::setCurrentIndex(int index) {
    if (index < 0 || index >= m_tabs.size()) return;
    const bool changed = (m_currentIndex != index);
    m_currentIndex = index;
    ensureTabVisible(index);
    update();
    if (changed) {
        emit currentChanged(m_currentIndex);
    }
}

void CodeEditorTabBar::clearTabs() {
    m_tabs.clear();
    m_currentIndex = -1;
    m_scrollX = 0;
    update();
}

void CodeEditorTabBar::recomputeLayout() const {
    m_layout.resize(m_tabs.size());
    const QFontMetrics fm(SkinManager::uiFont());
    int x = 2 - m_scrollX;
    const int tabY = 2;
    const int tabH = height() - 3; // Leaves 1px crisp bottom divider line below tabs

    for (int i = 0; i < m_tabs.size(); ++i) {
        const int textW = fm.horizontalAdvance(m_tabs[i]);
        const int extraW = m_closableTabs ? 28 : 16;
        const int tabW = qMax(m_closableTabs ? 60 : 44, textW + extraW);
        QRect r(x, tabY, tabW, tabH);
        QRect closeR;
        if (m_closableTabs) {
            closeR = QRect(r.right() - 14, r.top() + (r.height() - 10) / 2, 11, 11);
        }
        m_layout[i] = {r, closeR};
        x += tabW;
    }

    if (m_showAddTab) {
        m_addTabRect = QRect(x, tabY, 36, tabH);
    } else {
        m_addTabRect = QRect();
    }
}

int CodeEditorTabBar::totalContentWidth() const {
    recomputeLayout();
    int right = 2;
    if (!m_layout.isEmpty()) {
        right = m_layout.last().tabRect.right() + m_scrollX + 2;
    }
    if (m_showAddTab) {
        right = m_addTabRect.right() + m_scrollX + 2;
    }
    return right;
}

void CodeEditorTabBar::ensureTabVisible(int index) {
    recomputeLayout();
    if (index < 0 || index >= m_layout.size()) return;
    const QRect r = m_layout[index].tabRect;
    if (r.left() < 2) {
        m_scrollX = qMax(0, m_scrollX + (r.left() - 2));
    } else if (r.right() > width() - 2) {
        m_scrollX = qMax(0, m_scrollX + (r.right() - (width() - 2)));
    }
}

void CodeEditorTabBar::paintEvent(QPaintEvent*) {
    recomputeLayout();
    QPainter p(this);
    const bool dark = SkinManager::instance().isDarkSkin();
    const QColor stripBg = dark ? SkinManager::instance().colors().windowFace : palette().window().color();
    p.fillRect(rect(), stripBg);

    auto drawTabShell = [&](const QRect& r, bool selected) {
        QStyleOptionTab opt;
        opt.initFrom(this);
        opt.rect = r;
        opt.shape = QTabBar::RoundedNorth;
        opt.state = QStyle::State_Enabled;
        if (selected) {
            opt.state |= QStyle::State_Selected | QStyle::State_Active;
        }
        style()->drawControl(QStyle::CE_TabBarTabShape, &opt, &p, this);
    };

    const QFont tabFont = SkinManager::uiFont(false);
    p.setFont(tabFont);

    // Paint inactive tabs first, then add-tab stub, then active tab on top
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < m_tabs.size(); ++i) {
            const bool selected = (i == m_currentIndex);
            if ((pass == 0 && selected) || (pass == 1 && !selected)) {
                continue;
            }
            const QRect& r = m_layout[i].tabRect;
            if (r.right() < 0 || r.left() > width()) continue;

            drawTabShell(r, selected);

            const int rightPad = m_closableTabs ? 16 : 6;
            const QRect textR(r.left() + 8, r.top() + (selected ? 2 : 1),
                              qMax(0, r.width() - 8 - rightPad), r.height() - 2);
            if (dark) {
                p.setPen(selected ? QColor(255, 255, 255) : QColor(210, 210, 210));
            } else {
                p.setPen(QColor(0, 0, 0));
            }
            p.drawText(textR, Qt::AlignVCenter | Qt::AlignLeft, m_tabs[i]);

            if (m_closableTabs) {
                const QRect& cr = m_layout[i].closeRect;
                const bool canClose = (m_tabs.size() > 1);
                const bool hovered = (canClose && m_hoverCloseTab == i);
                QColor xColor;
                if (hovered) {
                    xColor = dark ? QColor(255, 255, 255) : QColor(200, 30, 30);
                } else if (canClose) {
                    xColor = dark ? QColor(120, 120, 120) : QColor(110, 110, 110);
                } else {
                    xColor = dark ? QColor(74, 74, 74) : QColor(155, 155, 155);
                }
                p.save();
                p.setPen(QPen(xColor, 1));
                const int cx = cr.center().x();
                const int cy = cr.center().y();
                p.drawLine(cx - 2, cy - 2, cx + 2, cy + 2);
                p.drawLine(cx + 2, cy - 2, cx - 2, cy + 2);
                p.restore();
            }
        }

        if (pass == 0 && m_showAddTab && !m_addTabRect.isEmpty()) {
            drawTabShell(m_addTabRect, false);
            if (m_hoverAddTab) {
                p.fillRect(m_addTabRect.adjusted(2, 2, -2, -1),
                           dark ? QColor(255, 255, 255, 22) : QColor(0, 0, 0, 16));
            }
        }
    }

    // Crisp bottom separator line right above the code editor pane (exact GMS 1.4 look)
    p.setPen(dark ? QColor(168, 168, 168) : QColor(160, 160, 160));
    p.drawLine(0, height() - 1, width(), height() - 1);
}

void CodeEditorTabBar::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton && event->button() != Qt::MiddleButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    recomputeLayout();
    const QPoint pos = event->pos();

    if (event->button() == Qt::LeftButton && m_showAddTab && m_addTabRect.contains(pos)) {
        emit addTabRequested();
        return;
    }

    for (int i = 0; i < m_layout.size(); ++i) {
        if (!m_layout[i].tabRect.contains(pos)) continue;
        if (m_closableTabs && m_tabs.size() > 1 &&
            (event->button() == Qt::MiddleButton || m_layout[i].closeRect.contains(pos))) {
            emit tabCloseRequested(i);
            return;
        }
        if (event->button() == Qt::LeftButton) {
            setCurrentIndex(i);
            return;
        }
    }
}

void CodeEditorTabBar::mouseMoveEvent(QMouseEvent* event) {
    recomputeLayout();
    const QPoint pos = event->pos();
    int newClose = -1;
    for (int i = 0; i < m_layout.size(); ++i) {
        if (m_closableTabs && m_layout[i].closeRect.contains(pos)) {
            newClose = i;
            break;
        }
    }
    const bool newAdd = (m_showAddTab && m_addTabRect.contains(pos));
    if (newAdd && !m_hoverAddTab) {
        setToolTip(tr("Add a new sub-script"));
    } else if (!newAdd && m_hoverAddTab) {
        setToolTip(QString());
    }
    if (newClose != m_hoverCloseTab || newAdd != m_hoverAddTab) {
        m_hoverCloseTab = newClose;
        m_hoverAddTab = newAdd;
        update();
    }
}

void CodeEditorTabBar::leaveEvent(QEvent* event) {
    if (m_hoverCloseTab != -1 || m_hoverAddTab) {
        m_hoverCloseTab = -1;
        m_hoverAddTab = false;
        setToolTip(QString());
        update();
    }
    QWidget::leaveEvent(event);
}

void CodeEditorTabBar::wheelEvent(QWheelEvent* event) {
    const int maxScroll = qMax(0, totalContentWidth() - width());
    if (maxScroll <= 0) {
        event->ignore();
        return;
    }
    const int delta = (event->angleDelta().y() != 0) ? event->angleDelta().y() : event->angleDelta().x();
    m_scrollX = qBound(0, m_scrollX - (delta > 0 ? 48 : -48), maxScroll);
    update();
    event->accept();
}

void CodeEditorTabBar::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    m_scrollX = qBound(0, m_scrollX, qMax(0, totalContentWidth() - width()));
}

// ============================================================================
// CodeErrorBar (Exact 1:1 GMS 1.4 bottom syntax error panel)
// ============================================================================
CodeErrorBar::CodeErrorBar(QWidget* parent) : QWidget(parent) {
    setFixedHeight(22);
    setVisible(false);
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void CodeErrorBar::setErrors(const QVector<GmlSyntaxError>& errors) {
    m_errors = errors;
    setVisible(!m_errors.isEmpty());
    if (m_errors.isEmpty()) {
        setToolTip(QString());
    } else if (m_errors.size() == 1) {
        setToolTip(displayText() + QStringLiteral("\n") + tr("Click to jump to error"));
    } else {
        QStringList lines;
        lines.reserve(m_errors.size() + 1);
        for (const auto& e : m_errors) {
            lines.append(QStringLiteral("ERROR at line %1 pos %2: %3").arg(e.line).arg(e.column).arg(e.message));
        }
        lines.append(tr("Click to jump to first error"));
        setToolTip(lines.join(QLatin1Char('\n')));
    }
    update();
}

QString CodeErrorBar::displayText() const {
    if (m_errors.isEmpty()) return {};
    const auto& e = m_errors.first();
    return QStringLiteral("ERROR at line %1 pos %2: %3").arg(e.line).arg(e.column).arg(e.message);
}

void CodeErrorBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const bool dark = SkinManager::instance().isDarkSkin();
    const QColor baseBg = dark ? SkinManager::instance().colors().windowFace : palette().window().color();
    const QColor bg = m_hovered ? (dark ? baseBg.lighter(110) : baseBg.darker(104)) : baseBg;
    p.fillRect(rect(), bg);

    // Classic GMS 1.4 VCL sunken error panel border (crisp light-gray outer frame + dark inner top/left)
    const QColor outerBorder = dark ? QColor(148, 148, 148) : QColor(130, 135, 144);
    const QColor innerShadow = dark ? QColor(34, 34, 34) : QColor(160, 160, 160);
    p.setPen(outerBorder);
    p.drawRect(0, 0, width() - 1, height() - 1);
    p.setPen(innerShadow);
    p.drawLine(1, 1, width() - 2, 1);
    p.drawLine(1, 1, 1, height() - 2);

    if (m_errors.isEmpty()) return;

    // 1:1 GMS 1.4 warning triangle icon (14x14 crisp white tile + dark-green warning triangle + white '!')
    const int iconSize = 14;
    const int ix = 8;
    const int iy = (height() - iconSize) / 2;
    p.fillRect(ix, iy, iconSize, iconSize, QColor(255, 255, 255));

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    QPolygonF tri;
    tri << QPointF(ix + 7.0, iy + 1.2)
        << QPointF(ix + 13.0, iy + 12.6)
        << QPointF(ix + 1.0, iy + 12.6);
    p.setBrush(QColor(46, 98, 24));
    p.setPen(QPen(QColor(22, 42, 14), 1.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPolygon(tri);

    // Crisp white exclamation mark inside triangle
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255));
    p.drawRect(ix + 6, iy + 5, 2, 4);
    p.drawRect(ix + 6, iy + 10, 2, 2);
    p.restore();

    // Error text: "ERROR at line X pos Y: <message>"
    const QFont f = SkinManager::uiFont(false);
    p.setFont(f);
    p.setPen(dark ? QColor(238, 238, 238) : QColor(0, 0, 0));
    const int textX = ix + iconSize + 7;
    const QRect textRect(textX, 1, qMax(0, width() - textX - 8), height() - 2);
    const QString elided = QFontMetrics(f).elidedText(displayText(), Qt::ElideRight, textRect.width());
    p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, elided);
}

void CodeErrorBar::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && !m_errors.isEmpty()) {
        const auto& first = m_errors.first();
        emit errorClicked(first.line, first.column);
        return;
    }
    QWidget::mousePressEvent(event);
}

void CodeErrorBar::enterEvent(QEnterEvent* event) {
    m_hovered = true;
    update();
    QWidget::enterEvent(event);
}

void CodeErrorBar::leaveEvent(QEvent* event) {
    m_hovered = false;
    update();
    QWidget::leaveEvent(event);
}

} // namespace gmide

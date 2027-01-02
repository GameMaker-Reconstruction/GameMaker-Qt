#include "ui/editors/TimelineEditorForm.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"
#include "ui/dialogs/KeyBindingsRuntime.h"
#include "ui/editors/ActionParamsDialog.h"
#include "ui/editors/CodeActionEditorForm.h"
#include "ui/editors/DnDActionWidgets.h"
#include "ui/editors/ImageProcessing.h"

#include <QDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QVBoxLayout>
#include <algorithm>

namespace gmide {

namespace {

// Exact 3px solid vertical divider matching Delphi TTimeLineForm Splitter1 (Color=2171169 / #212121)
class TimelineGroove : public QWidget {
public:
    explicit TimelineGroove(QWidget* parent = nullptr) : QWidget(parent) { setFixedWidth(3); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const bool dark = SkinManager::instance().isDarkSkin();
        p.fillRect(rect(), dark ? QColor(33, 33, 33) : QColor(200, 200, 200));
    }
};

} // namespace

TimelineEditorForm::TimelineEditorForm(const QString& resourceKey,
                                       const TimelineResource& timeline,
                                       const Project* project,
                                       const AppSettings& settings,
                                       QWidget* parent)
    : ResourceEditorWindow(resourceKey, parent),
      m_originalName(timeline.name),
      m_working(timeline),
      m_project(project),
      m_settings(settings) {
    const ProjectDialect dialect = project ? project->dialect : ProjectDialect::GMS14;
    setWindowTitle(tr("Time Line Properties: %1").arg(timeline.name));
    // Exact GMS 1.4 TTimeLineForm proportions (wider Actions area like runtime GMS, 360px client height)
    resize(780, 360);
    setMinimumSize(580, 346);

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 2, 0);
    root->setSpacing(0);

    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    const QString flatEditStyle = dark
        ? QStringLiteral("QLineEdit { background-color: #212121; color: #FFFFFF; border: 1px solid #303030; padding: 0px 3px; }"
                         "QLineEdit:focus { border: 1px solid %1; }").arg(skin.colors().accent.name())
        : QStringLiteral("QLineEdit { padding: 0px 2px; }");

    // --- Left ButtonPanel (exact 1:1 TTimeLineForm.json 169x360 pixel coordinates + authentic DFM glyphs) ---
    auto* leftCol = new QWidget(this);
    leftCol->setFixedWidth(169);
    auto* lLay = new QVBoxLayout(leftCol);
    lLay->setContentsMargins(0, 0, 0, 0);
    lLay->setSpacing(0);

    auto* topBlock = new QWidget(leftCol);
    topBlock->setFixedSize(169, 232);

    auto* nameLbl = new QLabel(tr("&Name:"), topBlock);
    nameLbl->setGeometry(8, 8, 45, 17);
    m_nameEdit = new QLineEdit(timeline.name, topBlock);
    m_nameEdit->setGeometry(8, 32, 155, 19);
    m_nameEdit->setStyleSheet(flatEditStyle);
    nameLbl->setBuddy(m_nameEdit);

    auto mkBtn = [&](const QString& glyphName, const QString& cap, int x, int y, int w = 75, int h = 25) {
        auto* b = new QPushButton(skin.dfmGlyph(glyphName), cap, topBlock);
        b->setIconSize(QSize(16, 16));
        b->setGeometry(x, y, w, h);
        return b;
    };
    auto* addBtn    = mkBtn(QStringLiteral("TTimeLineForm_TimeLineForm_TPanel_ButtonPanel_TBitBtn_AddBtn_Glyph_Data.png"),       tr("&Add"),       8, 81);
    auto* changeBtn = mkBtn(QStringLiteral("TTimeLineForm_TimeLineForm_TPanel_ButtonPanel_TBitBtn_ChangeBtn_Glyph_Data.png"),    tr("&Change"),   89, 81);
    auto* delBtn    = mkBtn(QStringLiteral("TTimeLineForm_TimeLineForm_TPanel_ButtonPanel_TBitBtn_Delete_Glyph_Data.png"),       tr("&Delete"),    8, 112);
    auto* clearBtn  = mkBtn(QStringLiteral("TTimeLineForm_TimeLineForm_TPanel_ButtonPanel_TBitBtn_ClearBtn_Glyph_Data.png"),     tr("C&lear"),    89, 112);
    auto* shiftBtn  = mkBtn(QStringLiteral("TTimeLineForm_TimeLineForm_TPanel_ButtonPanel_TBitBtn_ShiftBtn_Glyph_Data.png"),     tr("&Shift"),     8, 161);
    auto* dupBtn    = mkBtn(QStringLiteral("TTimeLineForm_TimeLineForm_TPanel_ButtonPanel_TBitBtn_DuplicateBtn_Glyph_Data.png"), tr("D&uplicate"),88, 161);
    auto* spreadBtn = mkBtn(QStringLiteral("TTimeLineForm_TimeLineForm_TPanel_ButtonPanel_TBitBtn_SpreadBtn_Glyph_Data.png"),    tr("S&pread"),    8, 192);
    auto* mergeBtn  = mkBtn(QStringLiteral("TTimeLineForm_TimeLineForm_TPanel_ButtonPanel_TBitBtn_MergeBtn_Glyph_Data.png"),     tr("&Merge"),    88, 192);

    lLay->addWidget(topBlock, 0);
    lLay->addStretch(1);

    auto* botBlock = new QWidget(leftCol);
    botBlock->setFixedSize(169, 114);
    auto* infoBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TTimeLineForm_TimeLineForm_TPanel_ButtonPanel_TBitBtn_ShowInformationBtn_Glyph_Data.png")),
        tr("Show &Information"), botBlock);
    infoBtn->setGeometry(17, 16, 137, 25);
    auto* okBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TTimeLineForm_TimeLineForm_TPanel_ButtonPanel_TBitBtn_OKBtn_Glyph_Data.png")),
        tr("&OK"), botBlock);
    okBtn->setGeometry(40, 71, 89, 25);
    lLay->addWidget(botBlock, 0);

    root->addWidget(leftCol, 0);
    root->addWidget(new TimelineGroove(this), 0);

    // --- Center Moments & Actions (exact TTimeLineForm.json ActionPanel) ---
    auto* centerPanel = new QWidget(this);
    auto* cLay = new QHBoxLayout(centerPanel);
    cLay->setContentsMargins(6, 7, 5, 8);
    cLay->setSpacing(6);

    auto* momCol = new QWidget(centerPanel);
    momCol->setFixedWidth(82);
    auto* mLay = new QVBoxLayout(momCol);
    mLay->setContentsMargins(0, 0, 0, 0);
    mLay->setSpacing(3);
    mLay->addWidget(new QLabel(tr("Moments:"), momCol));
    m_momentList = new QListWidget(momCol);
    mLay->addWidget(m_momentList, 1);
    cLay->addWidget(momCol, 0);

    auto* actCol = new QWidget(centerPanel);
    auto* aLay = new QVBoxLayout(actCol);
    aLay->setContentsMargins(0, 0, 0, 0);
    aLay->setSpacing(3);
    aLay->addWidget(new QLabel(tr("Actions:"), actCol));
    m_actionList = new ActionListWidget(actCol);
    m_actionList->setDialect(dialect);
    aLay->addWidget(m_actionList, 1);
    cLay->addWidget(actCol, 1);

    root->addWidget(centerPanel, 1);

    // --- Far-Right Multi-Column Vertical Action Palette (146px) ---
    m_actionPalette = new ActionPaletteWidget(this);
    m_actionPalette->loadForDialect(dialect);
    root->addWidget(m_actionPalette, 0);

    connect(m_nameEdit, &QLineEdit::textEdited, this, [this]() { setDirty(true); });
    connect(okBtn, &QPushButton::clicked, this, &ResourceEditorWindow::acceptAndClose);
    connect(addBtn, &QPushButton::clicked, this, &TimelineEditorForm::onAddMoment);
    connect(changeBtn, &QPushButton::clicked, this, &TimelineEditorForm::onChangeMoment);
    connect(delBtn, &QPushButton::clicked, this, &TimelineEditorForm::onDeleteMoment);
    connect(clearBtn, &QPushButton::clicked, this, &TimelineEditorForm::onClearMoments);
    connect(shiftBtn, &QPushButton::clicked, this, &TimelineEditorForm::onShiftMoments);
    connect(dupBtn, &QPushButton::clicked, this, &TimelineEditorForm::onDuplicateMoments);
    connect(spreadBtn, &QPushButton::clicked, this, &TimelineEditorForm::onSpreadMoments);
    connect(mergeBtn, &QPushButton::clicked, this, &TimelineEditorForm::onMergeMoments);
    connect(infoBtn, &QPushButton::clicked, this, &TimelineEditorForm::onShowInformation);

    connect(m_momentList, &QListWidget::currentRowChanged, this, &TimelineEditorForm::onMomentSelectionChanged);
    connect(m_momentList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        if (item) onMomentDoubleClicked(m_momentList->row(item));
    });
    connect(m_actionList, &ActionListWidget::editActionRequested, this, &TimelineEditorForm::onEditAction);
    connect(m_actionList, &ActionListWidget::paletteActionDropped, this, &TimelineEditorForm::onInsertPaletteAction);
    connect(m_actionList, &ActionListWidget::actionsChanged, this, &TimelineEditorForm::onActionsModified);
    connect(m_actionPalette, &ActionPaletteWidget::actionClicked, this, [this](int libId, int actId) {
        onInsertPaletteAction(libId, actId, m_actionList->actions().size());
    });

    sortAndRefreshMoments(m_working.moments.isEmpty() ? -1 : m_working.moments.first().step);
    KeyBindingsRuntime::instance().autoBindFormAnchors(QStringLiteral("TimeLineForm"), this);
}

void TimelineEditorForm::syncCurrentMomentActions() {
    if (m_currentMomentIdx >= 0 && m_currentMomentIdx < m_working.moments.size()) {
        m_working.moments[m_currentMomentIdx].actions = m_actionList->actions();
    }
}

void TimelineEditorForm::sortAndRefreshMoments(int selectStep) {
    m_currentMomentIdx = -1;
    std::sort(m_working.moments.begin(), m_working.moments.end(),
              [](const TimelineMoment& a, const TimelineMoment& b) { return a.step < b.step; });

    m_momentList->blockSignals(true);
    m_momentList->clear();
    int selRow = -1;
    for (int i = 0; i < m_working.moments.size(); ++i) {
        m_momentList->addItem(tr("Step %1").arg(m_working.moments[i].step));
        if (m_working.moments[i].step == selectStep) selRow = i;
    }

    if (m_working.moments.isEmpty()) {
        m_momentList->blockSignals(false);
        m_actionList->setActions({});
        return;
    }
    if (selRow < 0) selRow = 0;
    m_momentList->setCurrentRow(selRow);
    m_momentList->blockSignals(false);
    onMomentSelectionChanged(selRow);
}

void TimelineEditorForm::onMomentSelectionChanged(int row) {
    syncCurrentMomentActions();
    m_currentMomentIdx = row;
    if (row >= 0 && row < m_working.moments.size()) {
        m_actionList->setActions(m_working.moments[row].actions);
    } else {
        m_actionList->setActions({});
    }
}

void TimelineEditorForm::onMomentDoubleClicked(int row) {
    if (row < 0 || row >= m_working.moments.size()) return;
    if (m_currentMomentIdx != row) {
        m_momentList->setCurrentRow(row);
    }
    const auto& actions = m_actionList->actions();
    for (int i = 0; i < actions.size(); ++i) {
        if (actions[i].libId == 1 && actions[i].id == 603) {
            m_actionList->setCurrentRow(i);
            launchCodeActionEditor(i);
            return;
        }
    }
    onInsertPaletteAction(1, 603, actions.size());
}

void TimelineEditorForm::onAddMoment() {
    const int suggested = m_working.moments.isEmpty() ? 0 : (m_working.moments.last().step + 1);
    int step = suggested;
    if (!ProvideValuesDialog::askOne(this, tr("Add a Moment"), tr("Indicate the moment:"), suggested, 0, 10000000, &step)) {
        return;
    }
    syncCurrentMomentActions();
    for (int i = 0; i < m_working.moments.size(); ++i) {
        if (m_working.moments[i].step == step) {
            m_momentList->setCurrentRow(i);
            return;
        }
    }
    m_working.moments.append(TimelineMoment{step, {}});
    sortAndRefreshMoments(step);
    setDirty(true);
}

void TimelineEditorForm::onChangeMoment() {
    if (m_currentMomentIdx < 0 || m_currentMomentIdx >= m_working.moments.size()) return;
    const int cur = m_working.moments[m_currentMomentIdx].step;
    int step = cur;
    if (!ProvideValuesDialog::askOne(this, tr("Change a Moment"), tr("New moment:"), cur, 0, 10000000, &step) || step == cur) {
        return;
    }
    syncCurrentMomentActions();
    for (int i = 0; i < m_working.moments.size(); ++i) {
        if (i != m_currentMomentIdx && m_working.moments[i].step == step) {
            VclMessageBox::warning(this, tr("Change Moment"), tr("Step %1 already exists.").arg(step));
            return;
        }
    }
    m_working.moments[m_currentMomentIdx].step = step;
    sortAndRefreshMoments(step);
    setDirty(true);
}

void TimelineEditorForm::onDeleteMoment() {
    if (m_currentMomentIdx < 0 || m_currentMomentIdx >= m_working.moments.size()) return;
    m_working.moments.removeAt(m_currentMomentIdx);
    m_currentMomentIdx = -1;
    sortAndRefreshMoments(-1);
    setDirty(true);
}

void TimelineEditorForm::onClearMoments() {
    if (m_working.moments.isEmpty()) return;
    if (VclMessageBox::question(this, tr("Clear Moments"), tr("Remove all moments from this time line?")) != QMessageBox::Yes) {
        return;
    }
    m_working.moments.clear();
    m_currentMomentIdx = -1;
    sortAndRefreshMoments(-1);
    setDirty(true);
}

void TimelineEditorForm::onShiftMoments() {
    if (m_working.moments.isEmpty()) return;
    int delta = 0;
    if (!ProvideValuesDialog::askOne(this, tr("Shift Moments"), tr("Shift by steps:"), 0, -100000, 100000, &delta) || delta == 0) {
        return;
    }
    syncCurrentMomentActions();
    for (auto& m : m_working.moments) {
        m.step = qMax(0, m.step + delta);
    }
    sortAndRefreshMoments(-1);
    setDirty(true);
}

void TimelineEditorForm::onDuplicateMoments() {
    if (m_currentMomentIdx < 0 || m_currentMomentIdx >= m_working.moments.size()) return;
    int target = m_working.moments[m_currentMomentIdx].step + 1;
    if (!ProvideValuesDialog::askOne(this, tr("Duplicate Moment"), tr("Target step:"), target, 0, 10000000, &target)) {
        return;
    }
    syncCurrentMomentActions();
    TimelineMoment copy = m_working.moments[m_currentMomentIdx];
    copy.step = target;
    m_working.moments.append(std::move(copy));
    sortAndRefreshMoments(target);
    setDirty(true);
}

void TimelineEditorForm::onSpreadMoments() {
    if (m_working.moments.size() < 2) return;
    int stepGap = 2;
    if (!ProvideValuesDialog::askOne(this, tr("Spread Moments"), tr("Space between moments:"), 2, 1, 10000, &stepGap)) {
        return;
    }
    syncCurrentMomentActions();
    const int start = m_working.moments.first().step;
    for (int i = 0; i < m_working.moments.size(); ++i) {
        m_working.moments[i].step = start + i * stepGap;
    }
    sortAndRefreshMoments(start);
    setDirty(true);
}

void TimelineEditorForm::onMergeMoments() {
    if (m_working.moments.size() < 2) return;
    int target = m_working.moments.first().step;
    if (!ProvideValuesDialog::askOne(this, tr("Merge Moments"), tr("Merge into step:"), target, 0, 10000000, &target)) {
        return;
    }
    syncCurrentMomentActions();
    TimelineMoment merged;
    merged.step = target;
    for (const auto& m : m_working.moments) {
        for (const auto& a : m.actions) merged.actions.append(a);
    }
    m_working.moments = {std::move(merged)};
    m_currentMomentIdx = -1;
    sortAndRefreshMoments(target);
    setDirty(true);
}

void TimelineEditorForm::onShowInformation() {
    syncCurrentMomentActions();
    const ProjectDialect dialect = m_project ? m_project->dialect : ProjectDialect::GMS14;
    QString info = tr("Information about time line: %1\n\n").arg(m_nameEdit->text().trimmed());
    for (const auto& m : m_working.moments) {
        info += tr("Step %1:\n").arg(m.step);
        for (const auto& a : m.actions) {
            info += QStringLiteral("  ") + formatActionDescription(a, dialect) + QLatin1Char('\n');
        }
        info += QLatin1Char('\n');
    }
    VclDialog dlg(this, VclTitleBar::CloseOnly, true);
    dlg.setWindowTitle(tr("Time Line Information: %1").arg(m_nameEdit->text().trimmed()));
    dlg.resize(480, 360);
    auto* lay = new QVBoxLayout(dlg.contentWidget());
    lay->setContentsMargins(6, 6, 6, 6);
    auto* txt = new QPlainTextEdit(dlg.contentWidget());
    txt->setReadOnly(true);
    txt->setPlainText(info);
    lay->addWidget(txt, 1);
    dlg.exec();
}

void TimelineEditorForm::launchCodeActionEditor(int actionRow, int jumpLine1Based, int jumpColumn1Based) {
    if (m_currentMomentIdx < 0 || m_currentMomentIdx >= m_working.moments.size()) return;
    syncCurrentMomentActions();
    const auto& moment = m_working.moments[m_currentMomentIdx];
    if (actionRow < 0 || actionRow >= moment.actions.size()) return;
    const ActionData& act = moment.actions[actionRow];

    if (!m_trackedName) m_trackedName = std::make_shared<QString>(m_originalName);
    const int step = moment.step;
    const QString initCode = act.arguments.isEmpty() ? QString() : act.arguments.first().value;
    const QString initWho = act.whoName;
    const QString tlDisplay = m_nameEdit->text().trimmed().isEmpty() ? m_originalName : m_nameEdit->text().trimmed();

    QPointer<TimelineEditorForm> self(this);
    std::shared_ptr<QString> trackedName = m_trackedName;

    CodeEditorLaunchRequest req;
    req.resourceKey = QStringLiteral("code:tl:%1:%2:%3").arg(*trackedName).arg(step).arg(actionRow);
    req.title = tr("Event: %1_Step_%2_%3").arg(tlDisplay).arg(step).arg(actionRow + 1);
    req.initialCode = initCode;
    req.initialWhoName = initWho;
    req.showAppliesTo = true;
    req.ownerCategory = ResourceCategory::Timelines;
    req.ownerTrackedName = trackedName;
    req.parentEditor = this;
    req.onParentCommit = [self, step, actionRow](const QString& code, const QString& whoName) {
        if (self) {
            self->applyCodeActionEdit(step, actionRow, code, whoName);
        }
    };
    req.onLiveOverlay = [self, trackedName, step, actionRow](Project& snapshot, const QString& code, const QString& whoName) {
        const QString targetName = self ? self->resolvedLiveName(snapshot) : *trackedName;
        if (auto* tl = snapshot.timelines.findByName(targetName)) {
            for (auto& m : tl->moments) {
                if (m.step == step) {
                    if (actionRow >= 0 && actionRow < m.actions.size() &&
                        m.actions[actionRow].libId == 1 && m.actions[actionRow].id == 603) {
                        m.actions[actionRow].whoName = whoName;
                        m.actions[actionRow].arguments = {{1, code}};
                    }
                    break;
                }
            }
        }
    };
    req.jumpLine1Based = jumpLine1Based;
    req.jumpColumn1Based = jumpColumn1Based;
    emit openCodeEditorRequested(req);
}

void TimelineEditorForm::openMomentCodeActionAt(int step, int actionRow, int line1Based, int column1Based) {
    int targetRow = -1;
    for (int i = 0; i < m_working.moments.size(); ++i) {
        if (m_working.moments[i].step == step) {
            targetRow = i;
            break;
        }
    }
    if (targetRow < 0) return;
    m_momentList->setCurrentRow(targetRow);
    onMomentSelectionChanged(targetRow);
    if (actionRow >= 0 && actionRow < m_working.moments[targetRow].actions.size()) {
        const auto& act = m_working.moments[targetRow].actions[actionRow];
        if (act.libId == 1 && act.id == 603) {
            launchCodeActionEditor(actionRow, line1Based, column1Based);
        }
    }
}

void TimelineEditorForm::applyCodeActionEdit(int momentStep, int actionRow, const QString& code, const QString& whoName) {
    syncCurrentMomentActions();
    for (int i = 0; i < m_working.moments.size(); ++i) {
        auto& m = m_working.moments[i];
        if (m.step == momentStep) {
            if (actionRow >= 0 && actionRow < m.actions.size() &&
                m.actions[actionRow].libId == 1 && m.actions[actionRow].id == 603) {
                m.actions[actionRow].whoName = whoName;
                m.actions[actionRow].arguments = {{1, code}};
                if (i == m_currentMomentIdx) {
                    m_actionList->updateActionAt(actionRow, m.actions[actionRow]);
                }
                setDirty(true);
            }
            break;
        }
    }
}

void TimelineEditorForm::onEditAction(int actionRow) {
    if (actionRow < 0 || actionRow >= m_actionList->actions().size()) return;
    ActionData copy = m_actionList->actions().at(actionRow);
    if (copy.libId == 1 && copy.id == 603) {
        launchCodeActionEditor(actionRow);
        return;
    }
    if (ActionParamsDialog::editAction(copy, m_project, m_settings, this)) {
        m_actionList->updateActionAt(actionRow, copy);
    }
}

void TimelineEditorForm::onInsertPaletteAction(int libId, int actionId, int insertRow) {
    if (m_currentMomentIdx < 0 || m_currentMomentIdx >= m_working.moments.size()) {
        onAddMoment();
        if (m_currentMomentIdx < 0) return;
    }
    const ProjectDialect dialect = m_project ? m_project->dialect : ProjectDialect::GMS14;
    ActionData act = createDefaultAction(dialect, libId, actionId);
    if (libId == 1 && actionId == 603) {
        const int clampedRow = qBound(0, insertRow, m_actionList->actions().size());
        m_actionList->insertActionAt(clampedRow, act);
        launchCodeActionEditor(clampedRow);
        return;
    }
    if (ActionParamsDialog::editAction(act, m_project, m_settings, this)) {
        m_actionList->insertActionAt(insertRow, act);
    }
}

void TimelineEditorForm::onActionsModified() {
    syncCurrentMomentActions();
    setDirty(true);
}

bool TimelineEditorForm::validateAndCommit() {
    const QString newName = m_nameEdit->text().trimmed();
    if (newName.isEmpty()) {
        VclMessageBox::warning(this, tr("Time Line Properties"), tr("Time line name cannot be empty."));
        m_nameEdit->setFocus();
        return false;
    }
    if (m_project && newName != m_originalName && m_project->resourceNameExists(newName)) {
        VclMessageBox::warning(this, tr("Time Line Properties"),
                             tr("A resource named '%1' already exists.").arg(newName));
        m_nameEdit->setFocus();
        return false;
    }
    syncCurrentMomentActions();
    m_working.name = newName;
    const QString prevName = m_originalName;
    emit timelineCommitted(prevName, m_working);
    m_originalName = newName;
    if (m_trackedName) *m_trackedName = newName;
    return true;
}

QString TimelineEditorForm::resolvedLiveName(const Project& snapshot) const {
    const QString cand = m_nameEdit->text().trimmed();
    if (!cand.isEmpty() && cand != m_originalName && snapshot.timelines.findByName(cand)) {
        return cand;
    }
    return m_originalName;
}

void TimelineEditorForm::applyLiveEditsTo(Project& snapshot) const {
    QString targetName = m_originalName;
    const QString cand = m_nameEdit->text().trimmed();
    if (!cand.isEmpty() && cand != m_originalName && !snapshot.resourceNameExists(cand)) {
        if (snapshot.renameResource(ResourceCategory::Timelines, m_originalName, cand)) {
            targetName = cand;
        }
    }
    if (auto* dst = snapshot.timelines.findByName(targetName)) {
        TimelineResource live = m_working;
        if (m_currentMomentIdx >= 0 && m_currentMomentIdx < live.moments.size()) {
            live.moments[m_currentMomentIdx].actions = m_actionList->actions();
        }
        live.name = targetName;
        *dst = std::move(live);
    }
}

static int timelineActionArgKindForCategory(ResourceCategory cat) {
    switch (cat) {
    case ResourceCategory::Sprites:     return 5;
    case ResourceCategory::Sounds:      return 6;
    case ResourceCategory::Backgrounds: return 7;
    case ResourceCategory::Paths:       return 8;
    case ResourceCategory::Scripts:     return 9;
    case ResourceCategory::Objects:     return 10;
    case ResourceCategory::Rooms:       return 11;
    case ResourceCategory::Fonts:       return 12;
    case ResourceCategory::Timelines:   return 14;
    default:                            return -1;
    }
}

void TimelineEditorForm::onProjectResourceRenamed(ResourceCategory cat,
                                                  const QString& oldName,
                                                  const QString& newName) {
    if (cat == ResourceCategory::Timelines && oldName == m_originalName) {
        const bool matchesOrig = (m_nameEdit->text().trimmed() == m_originalName);
        m_originalName = newName;
        m_working.name = newName;
        if (m_trackedName) *m_trackedName = newName;
        if (matchesOrig) {
            const bool wasDirty = isDirty();
            m_nameEdit->blockSignals(true);
            m_nameEdit->setText(newName);
            m_nameEdit->blockSignals(false);
            setDirty(wasDirty);
        }
        setWindowTitle(tr("Time Line Properties: %1").arg(newName));
        setResourceKey(QStringLiteral("res:%1:%2").arg(static_cast<int>(ResourceCategory::Timelines)).arg(newName));
        return;
    }

    syncCurrentMomentActions();
    bool changed = false;
    const int argKind = timelineActionArgKindForCategory(cat);
    for (auto& mom : m_working.moments) {
        for (auto& act : mom.actions) {
            if (cat == ResourceCategory::Objects && act.whoName == oldName) {
                act.whoName = newName;
                changed = true;
            }
            if (argKind >= 0) {
                for (auto& arg : act.arguments) {
                    if (arg.kind == argKind && arg.value == oldName) {
                        arg.value = newName;
                        changed = true;
                    }
                }
            }
        }
    }
    if (changed && m_currentMomentIdx >= 0 && m_currentMomentIdx < m_working.moments.size()) {
        m_actionList->setActions(m_working.moments[m_currentMomentIdx].actions);
    }
}

bool TimelineEditorForm::onProjectResourceDeleted(ResourceCategory cat, const QString& name) {
    if (cat == ResourceCategory::Timelines && name == m_originalName) {
        return true;
    }
    syncCurrentMomentActions();
    bool changed = false;
    const int argKind = timelineActionArgKindForCategory(cat);
    for (auto& mom : m_working.moments) {
        for (auto& act : mom.actions) {
            if (cat == ResourceCategory::Objects && act.whoName == name) {
                act.whoName = QStringLiteral("self");
                changed = true;
            }
            if (argKind >= 0) {
                for (auto& arg : act.arguments) {
                    if (arg.kind == argKind && arg.value == name) {
                        arg.value.clear();
                        changed = true;
                    }
                }
            }
        }
    }
    if (changed && m_currentMomentIdx >= 0 && m_currentMomentIdx < m_working.moments.size()) {
        m_actionList->setActions(m_working.moments[m_currentMomentIdx].actions);
    }
    return false;
}

} // namespace gmide

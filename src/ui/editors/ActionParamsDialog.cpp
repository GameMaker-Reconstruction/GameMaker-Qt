#include "ui/editors/ActionParamsDialog.h"
#include "skin/ColPalette.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"
#include "ui/editors/CodeActionEditorForm.h"
#include "ui/editors/DnDActionWidgets.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QToolButton>
#include <QVBoxLayout>

namespace gmide {

namespace {

bool argTypeToCategory(int argType, ResourceCategory& outCat) {
    switch (argType) {
    case 5:  outCat = ResourceCategory::Sprites;     return true;
    case 6:  outCat = ResourceCategory::Sounds;      return true;
    case 7:  outCat = ResourceCategory::Backgrounds; return true;
    case 8:  outCat = ResourceCategory::Paths;       return true;
    case 9:  outCat = ResourceCategory::Scripts;     return true;
    case 10: outCat = ResourceCategory::Objects;     return true;
    case 11: outCat = ResourceCategory::Rooms;       return true;
    case 12: outCat = ResourceCategory::Fonts;       return true;
    case 14: outCat = ResourceCategory::Timelines;   return true;
    default: return false;
    }
}

} // namespace

ActionParamsDialog::ActionParamsDialog(const ActionData& action,
                                       const Project* project,
                                       QWidget* parent)
    : QDialog(parent), m_working(action), m_project(project) {
    const ProjectDialect dialect = project ? project->dialect : ProjectDialect::GMS14;
    m_def = ActionLibraryRegistry::instance().findAction(dialect, action.libId, action.id);
    m_isMotionBox = (m_def && m_def->interfaceKind == 2);

    const QString title = m_def && !m_def->description.isEmpty()
                              ? m_def->description
                              : (m_def ? m_def->name : tr("Action Properties"));
    setWindowTitle(title);
    setWindowIcon(SkinManager::instance().appIcon());

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_titleBar = new VclTitleBar(this, VclTitleBar::CloseOnly, false, this);
    outer->addWidget(m_titleBar, 0);

    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();

    // Compute exact TActionForm.json client height (ClientWidth=304 fixed)
    const int argCount = m_def ? qMin(m_def->argCount, m_def->args.size()) : action.arguments.size();
    const int topY = action.useApplyTo ? 96 : 56;
    const int bodyH = m_isMotionBox
                          ? (topY + 188)
                          : (topY + qMax(1, argCount) * 25 + ((action.useRelative || action.isQuestion) ? 32 : 8));
    const int clientH = bodyH + 34;

    auto* body = new QWidget(this);
    body->setFixedSize(304, clientH);

    // --- ActionImg (exact 8, 16, 32, 32) ---
    auto* iconLbl = new QLabel(body);
    iconLbl->setGeometry(8, 16, 32, 32);
    iconLbl->setAlignment(Qt::AlignCenter);
    iconLbl->setPixmap(actionDisplayPixmap(action.libId, action.id, dialect));

    // --- Applies to WhoBox (exact 48, 8, 249, 81) ---
    if (action.useApplyTo) {
        auto* whoBox = new QGroupBox(tr(" Applies to "), body);
        whoBox->setGeometry(48, 6, 249, 82);

        m_whoSelf = new QRadioButton(tr("Self"), whoBox);
        m_whoSelf->setGeometry(8, 16, 113, 17);
        m_whoOther = new QRadioButton(tr("Other"), whoBox);
        m_whoOther->setGeometry(8, 33, 64, 17);
        m_whoObject = new QRadioButton(tr("Object:"), whoBox);
        m_whoObject->setGeometry(8, 51, 60, 17);

        m_whoNameEdit = new QLineEdit(whoBox);
        m_whoNameEdit->setGeometry(70, 50, 146, 20);
        auto* whoMenuBtn = new QToolButton(whoBox);
        whoMenuBtn->setGeometry(219, 50, 22, 20);
        whoMenuBtn->setIconSize(QSize(16, 16));
        whoMenuBtn->setIcon(skin.resourcePickerIcon());
        whoMenuBtn->setAutoRaise(true);
        connect(whoMenuBtn, &QToolButton::clicked, this, [this, whoMenuBtn]() {
            QMenu menu(this);
            populateResourcePickerMenu(&menu, m_project, ResourceCategory::Objects, false, QString(),
                [this](const QString& objName) {
                    m_whoObject->setChecked(true);
                    m_whoNameEdit->setText(objName);
                });
            menu.exec(whoMenuBtn->mapToGlobal(QPoint(0, whoMenuBtn->height())));
        });

        if (action.whoName.isEmpty() || action.whoName == QStringLiteral("self")) {
            m_whoSelf->setChecked(true);
        } else if (action.whoName == QStringLiteral("other")) {
            m_whoOther->setChecked(true);
        } else {
            m_whoObject->setChecked(true);
            m_whoNameEdit->setText(action.whoName);
        }
        const bool showObjPicker = m_whoObject->isChecked();
        m_whoNameEdit->setVisible(showObjPicker);
        whoMenuBtn->setVisible(showObjPicker);
        connect(m_whoObject, &QRadioButton::toggled, this, [this, whoMenuBtn](bool on) {
            m_whoNameEdit->setVisible(on);
            whoMenuBtn->setVisible(on);
        });
    } else {
        auto* titleLbl = new QLabel(title, body);
        titleLbl->setGeometry(48, 22, 248, 20);
        titleLbl->setFont(SkinManager::uiFont(true));
    }

    // --- Center: MotionBox (interfaceKind == 2) OR ValueBox (exact TActionForm.json) ---
    if (m_isMotionBox) {
        auto* dirLbl = new QLabel(tr("Directions:"), body);
        dirLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        dirLbl->setGeometry(8, topY + 46, 86, 17);

        // Exact 3x3 25x25 buttons with extracted TActionForm Motion1..Motion9 arrow glyphs
        const int layoutOrder[3][3] = {{6, 7, 8}, {3, 4, 5}, {0, 1, 2}};
        const QString dirBits = (action.arguments.size() > 0 && action.arguments[0].value.size() == 9)
                                    ? action.arguments[0].value
                                    : QStringLiteral("000010000");

        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                const int bitIdx = layoutOrder[r][c];
                const QString glyphFile = QStringLiteral(
                    "TActionForm_ActionForm_TPanel_MotionBox_TSpeedButton_Motion%1_Glyph_Data.png")
                    .arg(bitIdx + 1);
                auto* b = new QPushButton(skin.dfmGlyph(glyphFile), QString(), body);
                b->setIconSize(QSize(16, 16));
                b->setCheckable(true);
                b->setChecked(dirBits[bitIdx] == QLatin1Char('1'));
                b->setGeometry(104 + c * 25, topY + 14 + r * 25, 25, 25);
                m_motionBtns[bitIdx] = b;
            }
        }

        auto* spdLbl = new QLabel(tr("Speed:"), body);
        spdLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        spdLbl->setGeometry(8, topY + 106, 86, 17);
        m_motionSpeedEdit = new QLineEdit(action.arguments.size() > 1 ? action.arguments[1].value : QStringLiteral("0"), body);
        m_motionSpeedEdit->setGeometry(103, topY + 104, 161, 21);

        if (action.useRelative) {
            m_relativeCheck = new QCheckBox(tr("Relative"), body);
            m_relativeCheck->setChecked(action.relative);
            m_relativeCheck->setGeometry(104, topY + 150, 89, 17);
        }
    } else {
        m_rows.resize(argCount);

        for (int i = 0; i < argCount; ++i) {
            const int rowY = topY + 6 + i * 25;
            const QString cap = (m_def && i < m_def->args.size() && !m_def->args[i].caption.isEmpty())
                                    ? m_def->args[i].caption
                                    : tr("Argument %1:").arg(i);
            const int argType = (m_def && i < m_def->args.size())
                                    ? m_def->args[i].type
                                    : (i < action.arguments.size() ? action.arguments[i].kind : 0);
            const QString curVal = (i < action.arguments.size()) ? action.arguments[i].value : QString();

            m_rows[i].type = argType;
            auto* lbl = new QLabel(cap, body);
            lbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            lbl->setGeometry(8, rowY + 1, 90, 17);

            ResourceCategory resCat;
            if (argType == 3) {
                auto* cb = new QComboBox(body);
                cb->setGeometry(104, rowY, 162, 20);
                cb->addItem(tr("false"), QStringLiteral("0"));
                cb->addItem(tr("true"), QStringLiteral("1"));
                const bool isTrue = (curVal == QStringLiteral("1") || curVal == QStringLiteral("-1") ||
                                     curVal.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0);
                cb->setCurrentIndex(isTrue ? 1 : 0);
                m_rows[i].combo = cb;
            } else if (argType == 4 && m_def && !m_def->args[i].menuOptions.isEmpty()) {
                auto* cb = new QComboBox(body);
                cb->setGeometry(104, rowY, 162, 20);
                const QStringList opts = m_def->args[i].menuOptions.split(QLatin1Char('|'));
                for (int k = 0; k < opts.size(); ++k) {
                    cb->addItem(opts[k], QString::number(k));
                }
                const int curIdx = qBound(0, curVal.toInt(), qMax(0, opts.size() - 1));
                cb->setCurrentIndex(curIdx);
                m_rows[i].combo = cb;
            } else if (argType == 13) {
                quint32 bgr = curVal.toUInt();
                QColor qc = ColPalette::fromDelphiColorRef(bgr);
                auto* cbtn = new QPushButton(body);
                cbtn->setGeometry(104, rowY, 162, 20);
                cbtn->setStyleSheet(QStringLiteral("background-color: %1; border: 1px solid #808080;").arg(qc.name()));
                m_rows[i].colorBtn = cbtn;
                m_rows[i].colorValue = bgr;
                connect(cbtn, &QPushButton::clicked, this, [this, i, cbtn]() {
                    const QColor picked = QColorDialog::getColor(ColPalette::fromDelphiColorRef(m_rows[i].colorValue), this, tr("Select Color"));
                    if (picked.isValid()) {
                        m_rows[i].colorValue = ColPalette::toDelphiColorRef(picked);
                        cbtn->setStyleSheet(QStringLiteral("background-color: %1; border: 1px solid #808080;").arg(picked.name()));
                    }
                });
            } else if (argTypeToCategory(argType, resCat)) {
                auto* le = new QLineEdit(curVal, body);
                le->setGeometry(104, rowY, 162, 20);
                auto* mbtn = new QToolButton(body);
                mbtn->setGeometry(269, rowY, 22, 20);
                mbtn->setIconSize(QSize(16, 16));
                mbtn->setIcon(skin.resourcePickerIcon());
                mbtn->setAutoRaise(true);
                connect(mbtn, &QToolButton::clicked, this, [this, le, mbtn, resCat]() {
                    QMenu menu(this);
                    populateResourcePickerMenu(&menu, m_project, resCat, true, tr("<none>"),
                        [le](const QString& chosen) { le->setText(chosen); });
                    menu.exec(mbtn->mapToGlobal(QPoint(0, mbtn->height())));
                });
                m_rows[i].edit = le;
            } else {
                auto* le = new QLineEdit(curVal, body);
                le->setGeometry(104, rowY, 162, 20);
                m_rows[i].edit = le;
            }
        }

        const int flagY = topY + 6 + qMax(1, argCount) * 25 + 6;
        if (action.useRelative) {
            m_relativeCheck = new QCheckBox(tr("Relative"), body);
            m_relativeCheck->setChecked(action.relative);
            m_relativeCheck->setGeometry(104, flagY, 89, 17);
        }
        if (action.isQuestion) {
            m_notCheck = new QCheckBox(tr("NOT"), body);
            m_notCheck->setChecked(action.isNot);
            m_notCheck->setGeometry(action.useRelative ? 199 : 104, flagY, 88, 17);
        }
    }

    // --- OK / Cancel Row (exact TActionForm.json 8 / 225, 73x25) ---
    auto* okBtn = new QPushButton(skin.toolbarIcon(18), tr("&OK"), body);
    okBtn->setGeometry(8, clientH - 30, 73, 25);
    okBtn->setDefault(true);
    auto* cancelBtn = new QPushButton(skin.toolbarIcon(65), tr("&Cancel"), body);
    cancelBtn->setGeometry(223, clientH - 30, 73, 25);
    connect(okBtn, &QPushButton::clicked, this, &ActionParamsDialog::onAccept);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    outer->addWidget(body, 1);

    setFixedSize(304 + (dark ? 8 : 0), clientH + (dark ? 34 : 0));
    m_borderCtrl = new VclWindowBorderController(this, m_titleBar, false, this);
    m_borderCtrl->applyCurrentSkin();
}

void ActionParamsDialog::onAccept() {
    if (m_working.useApplyTo) {
        if (m_whoOther && m_whoOther->isChecked()) {
            m_working.whoName = QStringLiteral("other");
        } else if (m_whoObject && m_whoObject->isChecked() && !m_whoNameEdit->text().trimmed().isEmpty()) {
            m_working.whoName = m_whoNameEdit->text().trimmed();
        } else {
            m_working.whoName = QStringLiteral("self");
        }
    }

    if (m_isMotionBox) {
        QString bits(9, QLatin1Char('0'));
        for (int i = 0; i < 9; ++i) {
            if (m_motionBtns[i] && m_motionBtns[i]->isChecked()) {
                bits[i] = QLatin1Char('1');
            }
        }
        m_working.arguments = {
            {1, bits},
            {0, m_motionSpeedEdit ? m_motionSpeedEdit->text() : QStringLiteral("0")},
        };
    } else {
        m_working.arguments.clear();
        m_working.arguments.reserve(m_rows.size());
        for (const auto& row : m_rows) {
            ActionArgument arg;
            arg.kind = row.type;
            if (row.combo) {
                arg.value = row.combo->currentData().toString();
            } else if (row.colorBtn) {
                arg.value = QString::number(row.colorValue);
            } else if (row.edit) {
                arg.value = row.edit->text();
            }
            m_working.arguments.append(std::move(arg));
        }
    }

    if (m_relativeCheck) m_working.relative = m_relativeCheck->isChecked();
    if (m_notCheck) m_working.isNot = m_notCheck->isChecked();
    accept();
}

bool ActionParamsDialog::editAction(ActionData& inOutAction,
                                    const Project* project,
                                    const AppSettings& settings,
                                    QWidget* parent) {
    // 603 Execute Code opens full TCodeForm!
    if (inOutAction.libId == 1 && inOutAction.id == 603) {
        QString curCode = inOutAction.arguments.isEmpty() ? QString() : inOutAction.arguments.first().value;
        QString curWho = inOutAction.whoName;
        if (CodeActionEditorForm::editModal(tr("Execute Code"), curCode, curWho, true, project, settings, parent)) {
            inOutAction.whoName = curWho;
            inOutAction.arguments = {{1, curCode}};
            return true;
        }
        return false;
    }

    // Parameterless structural actions (Begin Block 422, End Block 424, Else 421, Exit 425) need no dialog
    const ProjectDialect dialect = project ? project->dialect : ProjectDialect::GMS14;
    const ActionDef* def = ActionLibraryRegistry::instance().findAction(dialect, inOutAction.libId, inOutAction.id);
    const int argCount = def ? def->argCount : inOutAction.arguments.size();
    if (argCount == 0 && !inOutAction.useApplyTo && !inOutAction.useRelative && !inOutAction.isQuestion) {
        return true;
    }

    ActionParamsDialog dlg(inOutAction, project, parent);
    if (dlg.exec() == QDialog::Accepted) {
        inOutAction = dlg.resultAction();
        return true;
    }
    return false;
}

void ActionParamsDialog::paintEvent(QPaintEvent* event) {
    QDialog::paintEvent(event);
    if (m_borderCtrl) {
        QPainter p(this);
        m_borderCtrl->paintBorders(p);
    }
}

} // namespace gmide

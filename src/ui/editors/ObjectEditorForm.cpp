#include "ui/editors/ObjectEditorForm.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"
#include "ui/dialogs/KeyBindingsRuntime.h"
#include "ui/editors/ActionParamsDialog.h"
#include "ui/editors/CodeActionEditorForm.h"
#include "ui/editors/DnDActionWidgets.h"
#include "ui/editors/EventSelectorDialog.h"
#include "ui/editors/ObjectPhysicsShapeDialog.h"

#include <QCheckBox>
#include <QDialog>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSplitter>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>

namespace gmide {

namespace {

constexpr int kEventRoleType = Qt::UserRole + 20;
constexpr int kEventRoleObjName = Qt::UserRole + 21;

// Owner-draw delegate matching GMS 1.4 / GM 8.1 TObjectForm Events list:
//   - Standard events: [16x16 event icon] [Event name]
//   - Collision events: [16x16 collision arrows] + 2px + [16x16 target object sprite thumbnail] + [Object name]
class EventListDelegate : public QStyledItemDelegate {
public:
    explicit EventListDelegate(const Project* project, QObject* parent = nullptr)
        : QStyledItemDelegate(parent), m_project(project) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QSize sz = QStyledItemDelegate::sizeHint(option, index);
        sz.setHeight(20);
        return sz;
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);

        painter->save();
        const bool selected = (opt.state & QStyle::State_Selected);
        if (selected) {
            painter->fillRect(opt.rect, QColor(0, 120, 212));
        }

        const int iconY = opt.rect.y() + (opt.rect.height() - 16) / 2;
        int x = opt.rect.x() + 2;
        if (!opt.icon.isNull()) {
            opt.icon.paint(painter, QRect(x, iconY, 16, 16), Qt::AlignCenter);
        }
        x += 18;

        if (index.data(kEventRoleType).toInt() == 4) {
            const QString targetObj = index.data(kEventRoleObjName).toString();
            const QPixmap thumb = objectSpriteThumbnail16(m_project, targetObj);
            if (!thumb.isNull()) {
                painter->drawPixmap(x, iconY, 16, 16, thumb);
                x += 18;
            }
        }

        const int textLeft = x + 3;
        const QRect textRect(textLeft, opt.rect.y(), qMax(0, opt.rect.right() - textLeft - 4), opt.rect.height());
        painter->setFont(SkinManager::uiFont());
        painter->setPen(selected ? QColor(255, 255, 255) : SkinManager::instance().colors().textPrimary);
        painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, opt.text);
        painter->restore();
    }

private:
    const Project* m_project = nullptr;
};

// Exact 3px solid vertical divider matching Delphi TSplitter (Color=clBackground / #212121 in dark skin)
class SubtleGroove : public QWidget {
public:
    explicit SubtleGroove(QWidget* parent = nullptr) : QWidget(parent) {
        setFixedWidth(3);
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const bool dark = SkinManager::instance().isDarkSkin();
        p.fillRect(rect(), dark ? QColor(33, 33, 33) : QColor(200, 200, 200));
    }
};

// Exact Delphi TObjectForm Panel3 (Anchors=[akLeft, akTop, akBottom]):
//   - Label7 ("Children:") stays pinned at top
//   - ChildrenListBox stretches vertically from Top=0 down to ShowInformationBtn, capped at MaxHeight=100
//   - ShowInformationBtn & OKBtn anchor strictly to bottom
class ObjectLeftBottomPanel : public QWidget {
public:
    explicit ObjectLeftBottomPanel(QWidget* parent = nullptr) : QWidget(parent) {
        setFixedWidth(166);
        setMinimumHeight(105);
    }

    QLabel* childrenLabel = nullptr;
    QListWidget* childrenList = nullptr;
    QPushButton* showInfoBtn = nullptr;
    QPushButton* okBtn = nullptr;

protected:
    void resizeEvent(QResizeEvent* event) override {
        QWidget::resizeEvent(event);
        const int h = height();
        if (childrenLabel) {
            childrenLabel->setGeometry(5, 3, 42, 14);
        }
        if (showInfoBtn) {
            showInfoBtn->setGeometry(18, h - 54, 131, 25);
        }
        if (okBtn) {
            okBtn->setGeometry(44, h - 28, 75, 25);
        }
        if (childrenList) {
            const int listH = qBound(45, h - 60, 100); // Exact Delphi Constraints.MaxHeight=100
            childrenList->setGeometry(47, 0, 114, listH);
        }
    }
};

} // namespace

ObjectEditorForm::ObjectEditorForm(const QString& resourceKey,
                                   const ObjectResource& obj,
                                   const Project* project,
                                   const AppSettings& settings,
                                   QWidget* parent)
    : ResourceEditorWindow(resourceKey, parent),
      m_originalName(obj.name),
      m_trackedName(std::make_shared<QString>(obj.name)),
      m_working(obj),
      m_project(project),
      m_settings(settings) {
    const ProjectDialect dialect = project ? project->dialect : ProjectDialect::GMS14;
    m_hasPhysics = DialectFeatureProfile::forDialect(dialect).hasPhysics;

    setWindowTitle(tr("Object Properties: %1").arg(obj.name));
    // Exact GMS 1.4 TObjectForm client dimensions (814x346 without physics, 974x346 with physics)
    resize(m_hasPhysics && obj.physicsObject ? 974 : 814, 346);
    setMinimumSize(600, 346);

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 2, 0);
    root->setSpacing(0);

    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();

    // Flat dark input style matching Delphi TEdit (BevelOuter=bvNone) vs framed TPanel resource readouts (#ACA899)
    const QString flatEditStyle = dark
        ? QStringLiteral("QLineEdit { background-color: #212121; color: #FFFFFF; border: 1px solid #303030; padding: 0px 3px; }"
                         "QLineEdit:focus { border: 1px solid %1; }").arg(skin.colors().accent.name())
        : QStringLiteral("QLineEdit { padding: 0px 2px; }");
    const QString boxReadoutStyle = dark
        ? QStringLiteral("QLabel { background-color: #212121; color: #FFFFFF; border: 1px solid #ACA899; padding: 0px 2px; }")
        : QStringLiteral("QLabel { background-color: #FFFFFF; color: #000000; border: 1px solid #7A7A7A; padding: 0px 2px; }");

    auto makePickerBtn = [&](QWidget* parentW, const QString& tip) {
        auto* btn = new QToolButton(parentW);
        btn->setIconSize(QSize(16, 16));
        btn->setIcon(skin.resourcePickerIcon());
        btn->setAutoRaise(true);
        btn->setStyleSheet(QStringLiteral("QToolButton { border: none; padding: 0px; background: transparent; }"
                                          "QToolButton:hover { border: 1px solid #808080; }"));
        btn->setToolTip(tip);
        return btn;
    };

    // =========================================================================
    // Column 1: Main Object Settings (exact 1:1 TObjectForm.json Panel1 geometry)
    //   Width = 166px (fixed), Height >= 346px (Panel3 anchors to bottom!)
    // =========================================================================
    auto* leftCol = new QWidget(this);
    leftCol->setFixedWidth(166);
    auto* lLay = new QVBoxLayout(leftCol);
    lLay->setContentsMargins(0, 0, 0, 0);
    lLay->setSpacing(0);

    // Top block (exact 166x241 coordinates from TObjectForm.json)
    auto* topBlock = new QWidget(leftCol);
    topBlock->setFixedSize(166, 241);

    auto* nameLbl = new QLabel(tr("&Name:"), topBlock);
    nameLbl->setGeometry(8, 8, 36, 19);
    m_nameEdit = new QLineEdit(obj.name, topBlock);
    m_nameEdit->setGeometry(48, 8, 113, 19);
    m_nameEdit->setStyleSheet(flatEditStyle);
    nameLbl->setBuddy(m_nameEdit);

    // Sprite GroupBox (exact Left=8, Top=32, Width=153, Height=74)
    auto* sprGrp = new QGroupBox(tr(" Sprite "), topBlock);
    sprGrp->setGeometry(8, 28, 153, 78);

    m_spriteThumb = new QLabel(sprGrp);
    m_spriteThumb->setGeometry(8, 19, 17, 17);
    m_spriteThumb->setAlignment(Qt::AlignCenter);

    m_spriteNameEdit = new QLabel(sprGrp);
    m_spriteNameEdit->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    m_spriteNameEdit->setGeometry(31, 18, 89, 21);
    m_spriteNameEdit->setStyleSheet(boxReadoutStyle);

    auto* sprMenuBtn = makePickerBtn(sprGrp, tr("Click to select sprite to use"));
    sprMenuBtn->setGeometry(123, 18, 22, 21);

    auto* newSprBtn = new QPushButton(tr("New"), sprGrp);
    newSprBtn->setGeometry(13, 47, 58, 20);
    m_editSprBtn = new QPushButton(tr("Edit"), sprGrp);
    m_editSprBtn->setGeometry(84, 47, 57, 20);

    // Flags (exact TObjectForm.json positions: 23px row step!)
    m_visibleCheck = new QCheckBox(tr("&Visible"), topBlock);
    m_visibleCheck->setChecked(obj.visible);
    m_visibleCheck->setGeometry(8, 112, 68, 17);

    m_solidCheck = new QCheckBox(tr("So&lid"), topBlock);
    m_solidCheck->setChecked(obj.solid);
    m_solidCheck->setGeometry(82, 114, 73, 17);

    m_persistentCheck = new QCheckBox(tr("P&ersistent"), topBlock);
    m_persistentCheck->setChecked(obj.persistent);
    m_persistentCheck->setGeometry(8, 135, 72, 17);

    if (m_hasPhysics) {
        m_usesPhysicsCheck = new QCheckBox(tr("Uses Physics"), topBlock);
        m_usesPhysicsCheck->setChecked(obj.physicsObject);
        m_usesPhysicsCheck->setGeometry(82, 136, 84, 17);
    }

    // Depth row (exact Label6 8,161 & DepthValue 47,160,112,19)
    auto* depthLbl = new QLabel(tr("&Depth:"), topBlock);
    depthLbl->setGeometry(8, 161, 36, 17);
    m_depthEdit = new QLineEdit(QString::number(obj.depth), topBlock);
    m_depthEdit->setValidator(new QIntValidator(-100000000, 100000000, m_depthEdit));
    m_depthEdit->setGeometry(47, 160, 112, 19);
    m_depthEdit->setStyleSheet(flatEditStyle);
    depthLbl->setBuddy(m_depthEdit);

    // Parent row (exact 5,186,44,22 | 51,187,93,21 | 145,187,20,21)
    auto* openParentBtn = new QPushButton(tr("Parent"), topBlock);
    openParentBtn->setGeometry(5, 186, 44, 22);
    m_parentNameEdit = new QLabel(obj.parentName.isEmpty() ? tr("<no parent>") : obj.parentName, topBlock);
    m_parentNameEdit->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    m_parentNameEdit->setGeometry(51, 187, 93, 21);
    m_parentNameEdit->setStyleSheet(boxReadoutStyle);
    auto* parentMenuBtn = makePickerBtn(topBlock, tr("Click to select parent object"));
    parentMenuBtn->setGeometry(145, 187, 20, 21);

    // Mask row (exact 5,213,44,21 | 51,213,93,21 | 145,213,20,21)
    auto* openMaskBtn = new QPushButton(tr("Mask"), topBlock);
    openMaskBtn->setGeometry(5, 213, 44, 21);
    m_maskNameEdit = new QLabel(obj.maskName.isEmpty() ? tr("<same as sprite>") : obj.maskName, topBlock);
    m_maskNameEdit->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    m_maskNameEdit->setGeometry(51, 213, 93, 21);
    m_maskNameEdit->setStyleSheet(boxReadoutStyle);
    auto* maskMenuBtn = makePickerBtn(topBlock, tr("Click to select mask sprite"));
    maskMenuBtn->setGeometry(145, 213, 20, 21);

    lLay->addWidget(topBlock, 0);

    // Bottom Panel3 (exact TObjectForm.json Anchors: Children top+stretch max 100px, ShowInfo/OK bottom!)
    auto* botBlock = new ObjectLeftBottomPanel(leftCol);

    botBlock->childrenLabel = new QLabel(tr("Children:"), botBlock);
    m_childrenList = new QListWidget(botBlock);
    botBlock->childrenList = m_childrenList;
    connect(m_childrenList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* it) {
        if (it && it->data(Qt::UserRole).toBool()) {
            emit openResourceRequested(ResourceCategory::Objects, it->text());
        }
    });

    auto* showInfoBtn = new QPushButton(skin.toolbarIcon(38), tr("Show &Information"), botBlock);
    botBlock->showInfoBtn = showInfoBtn;
    connect(showInfoBtn, &QPushButton::clicked, this, &ObjectEditorForm::onShowObjectInformation);

    auto* okBtn = new QPushButton(skin.toolbarIcon(18), tr("&OK"), botBlock);
    botBlock->okBtn = okBtn;
    connect(okBtn, &QPushButton::clicked, this, &ResourceEditorWindow::acceptAndClose);

    lLay->addWidget(botBlock, 1);

    root->addWidget(leftCol, 0);

    // =========================================================================
    // Column 1b: Collapsible GMS Physics Properties GroupBox (exact TObjectForm.json)
    //   PhysicsProperties: Left=167, Top=7, Width=152, Height=327 inside Panel1
    // =========================================================================
    if (m_hasPhysics) {
        auto* physHost = new QWidget(this);
        physHost->setFixedWidth(158);
        m_physicsGroup = new QGroupBox(tr("Physics Properties"), physHost);
        m_physicsGroup->setGeometry(2, 7, 152, 327);

        auto* shGrp = new QGroupBox(tr("Collision Shape"), m_physicsGroup);
        shGrp->setGeometry(6, 18, 139, 74);
        m_physCircleRad = new QRadioButton(tr("Circle"), shGrp);
        m_physBoxRad = new QRadioButton(tr("Box"), shGrp);
        m_physConvexRad = new QRadioButton(tr("Convex Shape"), shGrp);
        m_physCircleRad->setGeometry(8, 16, 118, 17);
        m_physBoxRad->setGeometry(8, 34, 118, 17);
        m_physConvexRad->setGeometry(8, 52, 118, 17);
        m_physCircleRad->setChecked(obj.physicsShape == 0);
        m_physBoxRad->setChecked(obj.physicsShape == 1);
        m_physConvexRad->setChecked(obj.physicsShape == 2);

        auto* modShapeBtn = new QPushButton(tr("Modify Collision Shape"), m_physicsGroup);
        modShapeBtn->setGeometry(14, 98, 124, 25);
        connect(modShapeBtn, &QPushButton::clicked, this, &ObjectEditorForm::onModifyPhysicsShape);

        auto addPropRow = [&](int topY, const QString& label, const QString& val) {
            auto* lbl = new QLabel(label, m_physicsGroup);
            lbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            lbl->setGeometry(4, topY + 2, 85, 16);
            auto* le = new QLineEdit(val, m_physicsGroup);
            le->setGeometry(93, topY, 53, 19);
            le->setStyleSheet(flatEditStyle);
            connect(le, &QLineEdit::textEdited, this, [this]() { setDirty(true); });
            return le;
        };
        m_physDensityEdit = addPropRow(128, tr("Density:"), QString::number(obj.physicsDensity));
        m_physRestitutionEdit = addPropRow(153, tr("Restitution:"), QString::number(obj.physicsRestitution));
        m_physGroupEdit = addPropRow(176, tr("Collision Group:"), QString::number(obj.physicsGroup));
        m_physLinDampEdit = addPropRow(201, tr("Linear Damping:"), QString::number(obj.physicsLinearDamping));
        m_physAngDampEdit = addPropRow(225, tr("Angular Damping:"), QString::number(obj.physicsAngularDamping));
        m_physFrictionEdit = addPropRow(250, tr("Friction:"), QString::number(obj.physicsFriction));

        m_physSensorCheck = new QCheckBox(tr("Sensor"), m_physicsGroup);
        m_physSensorCheck->setChecked(obj.physicsSensor);
        m_physSensorCheck->setGeometry(5, 275, 60, 17);

        m_physAwakeCheck = new QCheckBox(tr("Start Awake"), m_physicsGroup);
        m_physAwakeCheck->setChecked(obj.physicsAwake);
        m_physAwakeCheck->setGeometry(66, 275, 82, 17);

        m_physKinematicCheck = new QCheckBox(tr("Kinematic"), m_physicsGroup);
        m_physKinematicCheck->setChecked(obj.physicsKinematic);
        m_physKinematicCheck->setGeometry(66, 298, 78, 17);

        physHost->setVisible(obj.physicsObject);
        root->addWidget(physHost, 0);

        connect(m_usesPhysicsCheck, &QCheckBox::toggled, this, [this, physHost](bool checked) {
            const bool wasVisible = physHost->isVisible();
            physHost->setVisible(checked);
            if (wasVisible != checked) {
                const int delta = checked ? 158 : -158;
                if (QWidget* host = window(); host && host != this) {
                    host->resize(qMax(620, host->width() + delta), host->height());
                } else {
                    resize(qMax(620, width() + delta), height());
                }
            }
            setDirty(true);
        });
        connect(m_physCircleRad, &QRadioButton::toggled, this, [this]() { setDirty(true); });
        connect(m_physBoxRad, &QRadioButton::toggled, this, [this]() { setDirty(true); });
        connect(m_physConvexRad, &QRadioButton::toggled, this, [this]() { setDirty(true); });
        connect(m_physSensorCheck, &QCheckBox::toggled, this, [this]() { setDirty(true); });
        connect(m_physAwakeCheck, &QCheckBox::toggled, this, [this]() { setDirty(true); });
        connect(m_physKinematicCheck, &QCheckBox::toggled, this, [this]() { setDirty(true); });
    }

    // Subtle 3px vertical groove between Left Panel (and Physics) and Events/Actions
    root->addWidget(new SubtleGroove(this), 0);

    // =========================================================================
    // Columns 2 & 3: Resizable QSplitter (EventPanel2 | Actions) matching TObjectForm.json
    // =========================================================================
    auto* centerSplit = new QSplitter(Qt::Horizontal, this);
    centerSplit->setHandleWidth(3);
    centerSplit->setChildrenCollapsible(false);

    // Column 2: Events Panel (exact 200px minimum width so narrowing window NEVER squeezes Events!)
    auto* evCol = new QWidget(centerSplit);
    evCol->setMinimumWidth(200);
    auto* evLay = new QVBoxLayout(evCol);
    evLay->setContentsMargins(6, 5, 6, 8);
    evLay->setSpacing(0);

    auto* evLbl = new QLabel(tr("Events:"), evCol);
    evLbl->setFixedHeight(15);
    evLay->addWidget(evLbl);

    m_eventList = new QListWidget(evCol);
    m_eventList->setIconSize(QSize(16, 16));
    m_eventList->setItemDelegate(new EventListDelegate(m_project, m_eventList));
    m_eventList->setContextMenuPolicy(Qt::CustomContextMenu);
    evLay->addWidget(m_eventList, 1);

    evLay->addSpacing(10);
    auto* addEvBtn = new QPushButton(tr("Add Event"), evCol);
    addEvBtn->setFixedHeight(25);
    evLay->addWidget(addEvBtn);

    evLay->addSpacing(6);
    auto* evBtnRow = new QHBoxLayout();
    evBtnRow->setContentsMargins(0, 0, 0, 0);
    evBtnRow->setSpacing(0);
    auto* delEvBtn = new QPushButton(tr("Delete"), evCol);
    delEvBtn->setFixedSize(73, 25);
    auto* chgEvBtn = new QPushButton(tr("Change"), evCol);
    chgEvBtn->setFixedSize(75, 25);
    evBtnRow->addWidget(delEvBtn);
    evBtnRow->addStretch(1);
    evBtnRow->addWidget(chgEvBtn);
    evLay->addLayout(evBtnRow);
    centerSplit->addWidget(evCol);

    // Column 3: Actions Panel (stretches & shrinks down to ~85px before hitting MinWidth=600)
    auto* actCol = new QWidget(centerSplit);
    actCol->setMinimumWidth(85);
    auto* actLay = new QVBoxLayout(actCol);
    actLay->setContentsMargins(6, 5, 5, 8);
    actLay->setSpacing(0);

    auto* actLbl = new QLabel(tr("Actions:"), actCol);
    actLbl->setFixedHeight(15);
    actLay->addWidget(actLbl);

    m_actionList = new ActionListWidget(actCol);
    m_actionList->setDialect(dialect);
    actLay->addWidget(m_actionList, 1);
    centerSplit->addWidget(actCol);

    centerSplit->setStretchFactor(0, 0);
    centerSplit->setStretchFactor(1, 1);
    centerSplit->setSizes({200, 296});
    root->addWidget(centerSplit, 1);

    // =========================================================================
    // Column 4: Multi-Column Vertical-Tab DnD Action Library Palette (146px)
    // =========================================================================
    m_actionPalette = new ActionPaletteWidget(this);
    m_actionPalette->loadForDialect(dialect);
    root->addWidget(m_actionPalette, 0);

    // --- Wire all signals ---
    connect(sprMenuBtn, &QToolButton::clicked, this, &ObjectEditorForm::onChooseSprite);
    connect(newSprBtn, &QPushButton::clicked, this, [this]() { emit createSpriteForObjectRequested(m_working.name); });
    connect(m_editSprBtn, &QPushButton::clicked, this, [this]() {
        if (!m_working.spriteName.isEmpty()) emit openResourceRequested(ResourceCategory::Sprites, m_working.spriteName);
    });
    connect(openParentBtn, &QPushButton::clicked, this, [this]() {
        if (!m_working.parentName.isEmpty()) emit openResourceRequested(ResourceCategory::Objects, m_working.parentName);
    });
    connect(parentMenuBtn, &QToolButton::clicked, this, &ObjectEditorForm::onChooseParent);
    connect(openMaskBtn, &QPushButton::clicked, this, [this]() {
        if (!m_working.maskName.isEmpty()) emit openResourceRequested(ResourceCategory::Sprites, m_working.maskName);
    });
    connect(maskMenuBtn, &QToolButton::clicked, this, &ObjectEditorForm::onChooseMask);

    connect(m_nameEdit, &QLineEdit::textEdited, this, [this]() { setDirty(true); });
    connect(m_depthEdit, &QLineEdit::textEdited, this, [this]() { setDirty(true); });
    connect(m_visibleCheck, &QCheckBox::toggled, this, [this]() { setDirty(true); });
    connect(m_solidCheck, &QCheckBox::toggled, this, [this]() { setDirty(true); });
    connect(m_persistentCheck, &QCheckBox::toggled, this, [this]() { setDirty(true); });

    connect(m_eventList, &QListWidget::currentRowChanged, this, &ObjectEditorForm::onEventSelectionChanged);
    connect(m_eventList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        if (item) onEventDoubleClicked(m_eventList->row(item));
    });
    connect(m_eventList, &QWidget::customContextMenuRequested, this, &ObjectEditorForm::onEventsContextMenu);
    connect(addEvBtn, &QPushButton::clicked, this, &ObjectEditorForm::onAddEvent);
    connect(delEvBtn, &QPushButton::clicked, this, &ObjectEditorForm::onDeleteEvent);
    connect(chgEvBtn, &QPushButton::clicked, this, &ObjectEditorForm::onChangeEvent);

    connect(m_actionList, &ActionListWidget::editActionRequested, this, &ObjectEditorForm::onEditAction);
    connect(m_actionList, &ActionListWidget::paletteActionDropped, this, &ObjectEditorForm::onInsertPaletteAction);
    connect(m_actionList, &ActionListWidget::actionsChanged, this, &ObjectEditorForm::onActionsModified);
    connect(m_actionPalette, &ActionPaletteWidget::actionClicked, this, [this](int libId, int actId) {
        onInsertPaletteAction(libId, actId, m_actionList->actions().size());
    });

    sortEventsCanonically();
    refreshSpritePreview();
    refreshChildrenList();
    refreshEventList(m_working.events.isEmpty() ? -1 : 0);
    KeyBindingsRuntime::instance().autoBindFormAnchors(QStringLiteral("ObjectForm"), this);
}

void ObjectEditorForm::assignSpriteName(const QString& spriteName) {
    m_working.spriteName = spriteName;
    refreshSpritePreview();
    setDirty(true);
}

void ObjectEditorForm::refreshSpritePreview() {
    const bool hasSprite = !m_working.spriteName.isEmpty();
    m_spriteNameEdit->setText(hasSprite ? m_working.spriteName : tr("<no sprite>"));
    m_spriteThumb->clear();
    m_spriteThumb->setVisible(hasSprite);
    if (m_editSprBtn) {
        m_editSprBtn->setVisible(hasSprite);
    }
    if (m_project && hasSprite) {
        if (const auto* spr = m_project->sprites.findByName(m_working.spriteName); spr && !spr->frames.isEmpty()) {
            m_spriteThumb->setPixmap(QPixmap::fromImage(spr->frames.first().scaled(16, 16, Qt::KeepAspectRatio, Qt::FastTransformation)));
        }
    }
}

void ObjectEditorForm::refreshChildrenList() {
    if (!m_childrenList) return;
    m_childrenList->clear();
    int found = 0;
    if (m_project) {
        for (int i = 0; i < m_project->objects.slotCount(); ++i) {
            if (const auto* o = m_project->objects.atSlot(i); o && o->parentName == m_originalName) {
                auto* it = new QListWidgetItem(o->name, m_childrenList);
                it->setData(Qt::UserRole, true);
                ++found;
            }
        }
    }
    if (found == 0) {
        auto* noneItem = new QListWidgetItem(tr("<None>"), m_childrenList);
        noneItem->setData(Qt::UserRole, false);
        noneItem->setFlags(Qt::ItemIsEnabled);
    }
}

void ObjectEditorForm::sortEventsCanonically() {
    std::stable_sort(m_working.events.begin(), m_working.events.end(),
                     [](const ObjectEvent& a, const ObjectEvent& b) {
                         if (a.eventType != b.eventType) return a.eventType < b.eventType;
                         if (a.eventType == 4) return a.eventObjName.compare(b.eventObjName, Qt::CaseInsensitive) < 0;
                         if (a.eventType == 11) return a.triggerName.compare(b.triggerName, Qt::CaseInsensitive) < 0;
                         return a.eventNumb < b.eventNumb;
                     });
}

void ObjectEditorForm::refreshEventList(int selectRow) {
    m_currentEventIdx = -1;
    m_eventList->blockSignals(true);
    m_eventList->clear();
    for (const auto& ev : m_working.events) {
        auto* it = new QListWidgetItem(eventDisplayIcon(ev), eventDisplayName(ev), m_eventList);
        it->setData(kEventRoleType, ev.eventType);
        it->setData(kEventRoleObjName, ev.eventObjName);
    }

    if (m_working.events.isEmpty()) {
        m_eventList->blockSignals(false);
        m_actionList->setActions({});
        return;
    }
    const int target = (selectRow >= 0 && selectRow < m_working.events.size()) ? selectRow : 0;
    m_eventList->setCurrentRow(target);
    m_eventList->blockSignals(false);
    onEventSelectionChanged(target);
}

void ObjectEditorForm::syncCurrentEventActionsFromWidget() {
    if (m_currentEventIdx >= 0 && m_currentEventIdx < m_working.events.size()) {
        m_working.events[m_currentEventIdx].actions = m_actionList->actions();
    }
}

int ObjectEditorForm::findEventIndex(const ObjectEvent& ev) const {
    for (int i = 0; i < m_working.events.size(); ++i) {
        const auto& e = m_working.events[i];
        if (e.eventType != ev.eventType) continue;
        if (ev.eventType == 4 && e.eventObjName == ev.eventObjName) return i;
        if (ev.eventType == 11 && e.triggerName == ev.triggerName) return i;
        if (ev.eventType != 4 && ev.eventType != 11 && e.eventNumb == ev.eventNumb) return i;
    }
    return -1;
}

void ObjectEditorForm::onChooseSprite() {
    QMenu menu(this);
    populateResourcePickerMenu(&menu, m_project, ResourceCategory::Sprites, true, tr("<no sprite>"),
        [this](const QString& name) {
            m_working.spriteName = name;
            refreshSpritePreview();
            setDirty(true);
        });
    menu.exec(QCursor::pos());
}

void ObjectEditorForm::onChooseParent() {
    QMenu menu(this);
    populateResourcePickerMenu(&menu, m_project, ResourceCategory::Objects, true, tr("<no parent>"),
        [this](const QString& name) {
            if (name == m_originalName || name == m_nameEdit->text().trimmed()) {
                VclMessageBox::warning(this, tr("Parent Object"), tr("An object cannot be its own parent."));
                return;
            }
            m_working.parentName = name;
            m_parentNameEdit->setText(name.isEmpty() ? tr("<no parent>") : name);
            setDirty(true);
        });
    menu.exec(QCursor::pos());
}

void ObjectEditorForm::onChooseMask() {
    QMenu menu(this);
    populateResourcePickerMenu(&menu, m_project, ResourceCategory::Sprites, true, tr("<same as sprite>"),
        [this](const QString& name) {
            m_working.maskName = name;
            m_maskNameEdit->setText(name.isEmpty() ? tr("<same as sprite>") : name);
            setDirty(true);
        });
    menu.exec(QCursor::pos());
}

void ObjectEditorForm::onUsesPhysicsToggled(bool checked) {
    if (m_physicsGroup) {
        const bool wasVisible = m_physicsGroup->isVisible();
        m_physicsGroup->setVisible(checked);
        if (wasVisible != checked) {
            const int delta = checked ? 162 : -162;
            if (QWidget* host = window(); host && host != this) {
                host->resize(qMax(600, host->width() + delta), host->height());
            } else {
                resize(qMax(600, width() + delta), height());
            }
        }
    }
    setDirty(true);
}

void ObjectEditorForm::onModifyPhysicsShape() {
    const SpriteResource* spr = nullptr;
    if (m_project) {
        const QString& sname = m_working.maskName.isEmpty() ? m_working.spriteName : m_working.maskName;
        if (!sname.isEmpty()) spr = m_project->sprites.findByName(sname);
    }
    const int curShape = m_physCircleRad->isChecked() ? 0 : (m_physBoxRad->isChecked() ? 1 : 2);
    ObjectPhysicsShapeDialog dlg(spr, curShape, m_working.physicsShapePoints, this);
    if (dlg.exec() == QDialog::Accepted) {
        m_working.physicsShape = dlg.resultShape();
        m_working.physicsShapePoints = dlg.resultPoints();
        m_physCircleRad->setChecked(m_working.physicsShape == 0);
        m_physBoxRad->setChecked(m_working.physicsShape == 1);
        m_physConvexRad->setChecked(m_working.physicsShape == 2);
        setDirty(true);
    }
}

void ObjectEditorForm::onShowObjectInformation() {
    syncCurrentEventActionsFromWidget();
    const ProjectDialect dialect = m_project ? m_project->dialect : ProjectDialect::GMS14;
    QString info;
    info += tr("Information about object: %1\n\n").arg(m_nameEdit->text().trimmed());
    info += tr("Sprite: %1\n").arg(m_working.spriteName.isEmpty() ? tr("<no sprite>") : m_working.spriteName);
    info += tr("Solid: %1\n").arg(m_solidCheck->isChecked() ? tr("true") : tr("false"));
    info += tr("Visible: %1\n").arg(m_visibleCheck->isChecked() ? tr("true") : tr("false"));
    info += tr("Depth: %1\n").arg(m_depthEdit->text());
    info += tr("Persistent: %1\n").arg(m_persistentCheck->isChecked() ? tr("true") : tr("false"));
    info += tr("Parent: %1\n").arg(m_working.parentName.isEmpty() ? tr("<no parent>") : m_working.parentName);
    info += tr("Mask: %1\n\n").arg(m_working.maskName.isEmpty() ? tr("<same as sprite>") : m_working.maskName);

    for (const auto& ev : m_working.events) {
        info += eventDisplayName(ev) + QStringLiteral(":\n");
        for (const auto& a : ev.actions) {
            info += QStringLiteral("  ") + formatActionDescription(a, dialect) + QLatin1Char('\n');
            if (a.libId == 1 && a.id == 603 && !a.arguments.isEmpty()) {
                for (const QString& line : a.arguments.first().value.split(QLatin1Char('\n'))) {
                    info += QStringLiteral("    ") + line + QLatin1Char('\n');
                }
            }
        }
        info += QLatin1Char('\n');
    }

    VclDialog dlg(this, VclTitleBar::CloseOnly, true);
    dlg.setWindowTitle(tr("Object Information: %1").arg(m_nameEdit->text().trimmed()));
    dlg.resize(520, 420);
    auto* lay = new QVBoxLayout(dlg.contentWidget());
    lay->setContentsMargins(6, 6, 6, 6);
    auto* txt = new QPlainTextEdit(dlg.contentWidget());
    txt->setReadOnly(true);
    txt->setFont(QFont(m_settings.codeFontFamily, m_settings.codeFontSize));
    txt->setPlainText(info);
    lay->addWidget(txt, 1);
    dlg.exec();
}

void ObjectEditorForm::onEventSelectionChanged(int row) {
    syncCurrentEventActionsFromWidget();
    m_currentEventIdx = row;
    if (row >= 0 && row < m_working.events.size()) {
        m_actionList->setActions(m_working.events[row].actions);
    } else {
        m_actionList->setActions({});
    }
}

void ObjectEditorForm::onEventDoubleClicked(int row) {
    if (row < 0 || row >= m_working.events.size()) return;
    if (m_currentEventIdx != row) {
        m_eventList->setCurrentRow(row);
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

void ObjectEditorForm::onAddEvent() {
    EventSelectorDialog dlg(m_project, this);
    if (dlg.exec() != QDialog::Accepted) return;
    ObjectEvent chosen = dlg.selectedEvent();
    const int existing = findEventIndex(chosen);
    if (existing >= 0) {
        m_eventList->setCurrentRow(existing);
        return;
    }
    syncCurrentEventActionsFromWidget();
    const ObjectEvent target = chosen;
    m_working.events.append(std::move(chosen));
    sortEventsCanonically();
    m_currentEventIdx = -1;
    refreshEventList(findEventIndex(target));
    setDirty(true);
}

void ObjectEditorForm::onChangeEvent() {
    if (m_currentEventIdx < 0 || m_currentEventIdx >= m_working.events.size()) return;
    EventSelectorDialog dlg(m_project, this);
    if (dlg.exec() != QDialog::Accepted) return;
    ObjectEvent chosen = dlg.selectedEvent();
    const int existing = findEventIndex(chosen);
    if (existing >= 0 && existing != m_currentEventIdx) {
        VclMessageBox::information(this, tr("Change Event"), tr("That event already exists on this object."));
        return;
    }
    syncCurrentEventActionsFromWidget();
    chosen.actions = m_working.events[m_currentEventIdx].actions;
    const ObjectEvent target = chosen;
    m_working.events[m_currentEventIdx] = std::move(chosen);
    sortEventsCanonically();
    m_currentEventIdx = -1;
    refreshEventList(findEventIndex(target));
    setDirty(true);
}

void ObjectEditorForm::onDeleteEvent() {
    if (m_currentEventIdx < 0 || m_currentEventIdx >= m_working.events.size()) return;
    m_working.events.removeAt(m_currentEventIdx);
    const int nextRow = qMin(m_currentEventIdx, m_working.events.size() - 1);
    m_currentEventIdx = -1;
    refreshEventList(nextRow);
    setDirty(true);
}

void ObjectEditorForm::onEventsContextMenu(const QPoint& pos) {
    QMenu menu(this);
    menu.addAction(tr("&Add Event..."), this, &ObjectEditorForm::onAddEvent);
    QAction* chg = menu.addAction(tr("&Change Event..."), this, &ObjectEditorForm::onChangeEvent);
    QAction* del = menu.addAction(tr("&Delete Event"), this, &ObjectEditorForm::onDeleteEvent);
    chg->setEnabled(m_currentEventIdx >= 0);
    del->setEnabled(m_currentEventIdx >= 0);
    KeyBindingsRuntime::ensureMenuAutoMnemonics(&menu);
    menu.exec(m_eventList->viewport()->mapToGlobal(pos));
}

void ObjectEditorForm::launchCodeActionEditor(int actionRow, int jumpLine1Based, int jumpColumn1Based) {
    if (m_currentEventIdx < 0 || m_currentEventIdx >= m_working.events.size()) return;
    syncCurrentEventActionsFromWidget();
    const auto& ev = m_working.events[m_currentEventIdx];
    if (actionRow < 0 || actionRow >= ev.actions.size()) return;
    const ActionData& act = ev.actions[actionRow];

    const int evType = ev.eventType;
    const int evNumb = ev.eventNumb;
    const QString evObjName = ev.eventObjName;
    const QString trigName = ev.triggerName;
    const QString initCode = act.arguments.isEmpty() ? QString() : act.arguments.first().value;
    const QString initWho = act.whoName;
    const QString evLabel = eventDisplayName(ev);
    const QString objDisplay = m_nameEdit->text().trimmed().isEmpty() ? m_originalName : m_nameEdit->text().trimmed();

    QPointer<ObjectEditorForm> self(this);
    std::shared_ptr<QString> trackedName = m_trackedName;

    CodeEditorLaunchRequest req;
    req.resourceKey = QStringLiteral("code:obj:%1:%2:%3:%4:%5:%6")
                          .arg(*trackedName)
                          .arg(evType)
                          .arg(evNumb)
                          .arg(evObjName, trigName)
                          .arg(actionRow);
    req.title = tr("Event: %1_%2_%3").arg(objDisplay, evLabel).arg(actionRow + 1);
    req.initialCode = initCode;
    req.initialWhoName = initWho;
    req.showAppliesTo = true;
    req.ownerCategory = ResourceCategory::Objects;
    req.ownerTrackedName = trackedName;
    req.parentEditor = this;
    req.onParentCommit = [self, evType, evNumb, evObjName, trigName, actionRow](const QString& code, const QString& whoName) {
        if (self) {
            self->applyCodeActionEdit(evType, evNumb, evObjName, trigName, actionRow, code, whoName);
        }
    };
    req.onLiveOverlay = [self, trackedName, evType, evNumb, evObjName, trigName, actionRow](
                            Project& snapshot, const QString& code, const QString& whoName) {
        const QString targetName = self ? self->resolvedLiveName(snapshot) : *trackedName;
        if (auto* obj = snapshot.objects.findByName(targetName)) {
            for (auto& e : obj->events) {
                if (e.eventType == evType && e.eventNumb == evNumb &&
                    e.eventObjName == evObjName && e.triggerName == trigName) {
                    if (actionRow >= 0 && actionRow < e.actions.size() &&
                        e.actions[actionRow].libId == 1 && e.actions[actionRow].id == 603) {
                        e.actions[actionRow].whoName = whoName;
                        e.actions[actionRow].arguments = {{1, code}};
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

void ObjectEditorForm::openEventCodeActionAt(int eventType,
                                             int eventNumb,
                                             const QString& eventObjName,
                                             const QString& triggerName,
                                             int actionRow,
                                             int line1Based,
                                             int column1Based) {
    int targetEventRow = -1;
    for (int i = 0; i < m_working.events.size(); ++i) {
        const auto& e = m_working.events[i];
        if (e.eventType == eventType && e.eventNumb == eventNumb &&
            e.eventObjName == eventObjName && e.triggerName == triggerName) {
            targetEventRow = i;
            break;
        }
    }
    if (targetEventRow < 0) return;
    m_eventList->setCurrentRow(targetEventRow);
    onEventSelectionChanged(targetEventRow);
    if (actionRow >= 0 && actionRow < m_working.events[targetEventRow].actions.size()) {
        const auto& act = m_working.events[targetEventRow].actions[actionRow];
        if (act.libId == 1 && act.id == 603) {
            launchCodeActionEditor(actionRow, line1Based, column1Based);
        }
    }
}

void ObjectEditorForm::applyCodeActionEdit(int eventType,
                                           int eventNumb,
                                           const QString& eventObjName,
                                           const QString& triggerName,
                                           int actionRow,
                                           const QString& code,
                                           const QString& whoName) {
    syncCurrentEventActionsFromWidget();
    for (int i = 0; i < m_working.events.size(); ++i) {
        auto& e = m_working.events[i];
        if (e.eventType == eventType && e.eventNumb == eventNumb &&
            e.eventObjName == eventObjName && e.triggerName == triggerName) {
            if (actionRow >= 0 && actionRow < e.actions.size() &&
                e.actions[actionRow].libId == 1 && e.actions[actionRow].id == 603) {
                e.actions[actionRow].whoName = whoName;
                e.actions[actionRow].arguments = {{1, code}};
                if (i == m_currentEventIdx) {
                    m_actionList->updateActionAt(actionRow, e.actions[actionRow]);
                }
                setDirty(true);
            }
            break;
        }
    }
}

void ObjectEditorForm::onEditAction(int actionRow) {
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

void ObjectEditorForm::onInsertPaletteAction(int libId, int actionId, int insertRow) {
    if (m_currentEventIdx < 0 || m_currentEventIdx >= m_working.events.size()) {
        // Automatically prompt to add an event if none is selected yet (matching GM UX!)
        onAddEvent();
        if (m_currentEventIdx < 0) return;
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

void ObjectEditorForm::onActionsModified() {
    syncCurrentEventActionsFromWidget();
    setDirty(true);
}

bool ObjectEditorForm::validateAndCommit() {
    const QString newName = m_nameEdit->text().trimmed();
    if (newName.isEmpty()) {
        VclMessageBox::warning(this, tr("Object Properties"), tr("Object name cannot be empty."));
        m_nameEdit->setFocus();
        return false;
    }
    if (m_project && newName != m_originalName && m_project->resourceNameExists(newName)) {
        VclMessageBox::warning(this, tr("Object Properties"),
                             tr("A resource named '%1' already exists.").arg(newName));
        m_nameEdit->setFocus();
        return false;
    }

    syncCurrentEventActionsFromWidget();
    m_working.name = newName;
    m_working.visible = m_visibleCheck->isChecked();
    m_working.solid = m_solidCheck->isChecked();
    m_working.persistent = m_persistentCheck->isChecked();
    m_working.depth = m_depthEdit->text().toInt();

    if (m_hasPhysics) {
        m_working.physicsObject = m_usesPhysicsCheck->isChecked();
        m_working.physicsShape = m_physCircleRad->isChecked() ? 0 : (m_physBoxRad->isChecked() ? 1 : 2);
        m_working.physicsDensity = m_physDensityEdit->text().toDouble();
        m_working.physicsRestitution = m_physRestitutionEdit->text().toDouble();
        m_working.physicsGroup = m_physGroupEdit->text().toInt();
        m_working.physicsLinearDamping = m_physLinDampEdit->text().toDouble();
        m_working.physicsAngularDamping = m_physAngDampEdit->text().toDouble();
        m_working.physicsFriction = m_physFrictionEdit->text().toDouble();
        m_working.physicsSensor = m_physSensorCheck->isChecked();
        m_working.physicsAwake = m_physAwakeCheck->isChecked();
        m_working.physicsKinematic = m_physKinematicCheck->isChecked();
    }

    const QString prevName = m_originalName;
    emit objectCommitted(prevName, m_working);
    m_originalName = newName;
    if (m_trackedName) *m_trackedName = newName;
    return true;
}

QString ObjectEditorForm::resolvedLiveName(const Project& snapshot) const {
    const QString cand = m_nameEdit->text().trimmed();
    if (!cand.isEmpty() && cand != m_originalName && snapshot.objects.findByName(cand)) {
        return cand;
    }
    return m_originalName;
}

void ObjectEditorForm::applyLiveEditsTo(Project& snapshot) const {
    QString targetName = m_originalName;
    const QString cand = m_nameEdit->text().trimmed();
    if (!cand.isEmpty() && cand != m_originalName && !snapshot.resourceNameExists(cand)) {
        if (snapshot.renameResource(ResourceCategory::Objects, m_originalName, cand)) {
            targetName = cand;
        }
    }
    if (auto* dst = snapshot.objects.findByName(targetName)) {
        ObjectResource live = m_working;
        if (m_currentEventIdx >= 0 && m_currentEventIdx < live.events.size()) {
            live.events[m_currentEventIdx].actions = m_actionList->actions();
        }
        live.name = targetName;
        live.visible = m_visibleCheck->isChecked();
        live.solid = m_solidCheck->isChecked();
        live.persistent = m_persistentCheck->isChecked();
        live.depth = m_depthEdit->text().toInt();
        if (m_hasPhysics) {
            live.physicsObject = m_usesPhysicsCheck->isChecked();
            live.physicsShape = m_physCircleRad->isChecked() ? 0 : (m_physBoxRad->isChecked() ? 1 : 2);
            live.physicsDensity = m_physDensityEdit->text().toDouble();
            live.physicsRestitution = m_physRestitutionEdit->text().toDouble();
            live.physicsGroup = m_physGroupEdit->text().toInt();
            live.physicsLinearDamping = m_physLinDampEdit->text().toDouble();
            live.physicsAngularDamping = m_physAngDampEdit->text().toDouble();
            live.physicsFriction = m_physFrictionEdit->text().toDouble();
            live.physicsSensor = m_physSensorCheck->isChecked();
            live.physicsAwake = m_physAwakeCheck->isChecked();
            live.physicsKinematic = m_physKinematicCheck->isChecked();
        }
        *dst = std::move(live);
    }
}

static int objectActionArgKindForCategory(ResourceCategory cat) {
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

void ObjectEditorForm::onProjectResourceRenamed(ResourceCategory cat,
                                                const QString& oldName,
                                                const QString& newName) {
    if (cat == ResourceCategory::Objects && oldName == m_originalName) {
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
        setWindowTitle(tr("Object Properties: %1").arg(newName));
        setResourceKey(QStringLiteral("res:%1:%2").arg(static_cast<int>(ResourceCategory::Objects)).arg(newName));
        refreshChildrenList();
        return;
    }

    syncCurrentEventActionsFromWidget();
    bool eventsChanged = false;
    bool actionsChanged = false;

    if (cat == ResourceCategory::Sprites) {
        if (m_working.spriteName == oldName) {
            m_working.spriteName = newName;
            refreshSpritePreview();
        }
        if (m_working.maskName == oldName) {
            m_working.maskName = newName;
            if (m_maskNameEdit) m_maskNameEdit->setText(newName);
        }
        if (m_eventList) m_eventList->viewport()->update();
    } else if (cat == ResourceCategory::Objects) {
        if (m_working.parentName == oldName) {
            m_working.parentName = newName;
            if (m_parentNameEdit) m_parentNameEdit->setText(newName);
        }
        for (auto& ev : m_working.events) {
            if (ev.eventType == 4 && ev.eventObjName == oldName) {
                ev.eventObjName = newName;
                eventsChanged = true;
            }
            for (auto& act : ev.actions) {
                if (act.whoName == oldName) {
                    act.whoName = newName;
                    actionsChanged = true;
                }
            }
        }
        refreshChildrenList();
    } else if (cat == ResourceCategory::Triggers) {
        for (auto& ev : m_working.events) {
            if (ev.eventType == 11 && ev.triggerName == oldName) {
                ev.triggerName = newName;
                eventsChanged = true;
            }
        }
    }

    const int argKind = objectActionArgKindForCategory(cat);
    if (argKind >= 0) {
        for (auto& ev : m_working.events) {
            for (auto& act : ev.actions) {
                for (auto& arg : act.arguments) {
                    if (arg.kind == argKind && arg.value == oldName) {
                        arg.value = newName;
                        actionsChanged = true;
                    }
                }
            }
        }
    }

    if (eventsChanged) {
        const int prevIdx = m_currentEventIdx;
        sortEventsCanonically();
        m_currentEventIdx = -1;
        refreshEventList(m_working.events.isEmpty() ? -1 : qBound(0, prevIdx, m_working.events.size() - 1));
    } else if (actionsChanged && m_currentEventIdx >= 0 && m_currentEventIdx < m_working.events.size()) {
        m_actionList->setActions(m_working.events[m_currentEventIdx].actions);
    }
}

bool ObjectEditorForm::onProjectResourceDeleted(ResourceCategory cat, const QString& name) {
    if (cat == ResourceCategory::Objects && name == m_originalName) {
        return true;
    }

    syncCurrentEventActionsFromWidget();
    bool eventsChanged = false;
    bool actionsChanged = false;

    if (cat == ResourceCategory::Sprites) {
        if (m_working.spriteName == name) {
            m_working.spriteName.clear();
            refreshSpritePreview();
        }
        if (m_working.maskName == name) {
            m_working.maskName.clear();
            if (m_maskNameEdit) m_maskNameEdit->setText(tr("<same as sprite>"));
        }
        if (m_eventList) m_eventList->viewport()->update();
    } else if (cat == ResourceCategory::Objects) {
        if (m_working.parentName == name) {
            m_working.parentName.clear();
            if (m_parentNameEdit) m_parentNameEdit->setText(tr("<no parent>"));
        }
        const int beforeEv = m_working.events.size();
        m_working.events.erase(
            std::remove_if(m_working.events.begin(), m_working.events.end(),
                           [&](const ObjectEvent& ev) { return ev.eventType == 4 && ev.eventObjName == name; }),
            m_working.events.end());
        if (m_working.events.size() != beforeEv) {
            eventsChanged = true;
        }
        for (auto& ev : m_working.events) {
            for (auto& act : ev.actions) {
                if (act.whoName == name) {
                    act.whoName = QStringLiteral("self");
                    actionsChanged = true;
                }
            }
        }
        refreshChildrenList();
    } else if (cat == ResourceCategory::Triggers) {
        const int beforeEv = m_working.events.size();
        m_working.events.erase(
            std::remove_if(m_working.events.begin(), m_working.events.end(),
                           [&](const ObjectEvent& ev) { return ev.eventType == 11 && ev.triggerName == name; }),
            m_working.events.end());
        if (m_working.events.size() != beforeEv) {
            eventsChanged = true;
        }
    }

    const int argKind = objectActionArgKindForCategory(cat);
    if (argKind >= 0) {
        for (auto& ev : m_working.events) {
            for (auto& act : ev.actions) {
                for (auto& arg : act.arguments) {
                    if (arg.kind == argKind && arg.value == name) {
                        arg.value.clear();
                        actionsChanged = true;
                    }
                }
            }
        }
    }

    if (eventsChanged) {
        const int prevIdx = m_currentEventIdx;
        m_currentEventIdx = -1;
        refreshEventList(m_working.events.isEmpty() ? -1 : qBound(0, prevIdx, m_working.events.size() - 1));
    } else if (actionsChanged && m_currentEventIdx >= 0 && m_currentEventIdx < m_working.events.size()) {
        m_actionList->setActions(m_working.events[m_currentEventIdx].actions);
    }
    return false;
}

void ObjectEditorForm::onProjectResourceUpdated(ResourceCategory cat, const QString& name) {
    if (cat == ResourceCategory::Sprites) {
        if (name == m_working.spriteName) {
            refreshSpritePreview();
        }
        if (m_eventList) m_eventList->viewport()->update();
    } else if (cat == ResourceCategory::Objects) {
        refreshChildrenList();
        if (m_eventList) m_eventList->viewport()->update();
    }
}

// Exact Delphi TObjectForm Panel3 (Anchors=[akLeft, akTop, akBottom]):
//   - Label7 ("Children:") stays pinned at top
//   - ChildrenListBox stretches vertically from Top=0 down to ShowInformationBtn, capped at MaxHeight=100
//   - ShowInformationBtn & OKBtn anchor strictly to bottom
class ObjectLeftBottomPanel : public QWidget {
public:
    explicit ObjectLeftBottomPanel(QWidget* parent = nullptr) : QWidget(parent) {
        setFixedWidth(166);
        setMinimumHeight(105);
    }

    QLabel* childrenLabel = nullptr;
    QListWidget* childrenList = nullptr;
    QPushButton* showInfoBtn = nullptr;
    QPushButton* okBtn = nullptr;

protected:
    void resizeEvent(QResizeEvent* event) override {
        QWidget::resizeEvent(event);
        const int h = height();
        if (childrenLabel) {
            childrenLabel->setGeometry(5, 3, 42, 14);
        }
        if (showInfoBtn) {
            showInfoBtn->setGeometry(18, h - 54, 131, 25);
        }
        if (okBtn) {
            okBtn->setGeometry(44, h - 28, 75, 25);
        }
        if (childrenList) {
            const int listH = qBound(45, h - 60, 100); // Exact Delphi Constraints.MaxHeight=100
            childrenList->setGeometry(47, 0, 114, listH);
        }
    }
};

} // namespace gmide

#include "ui/editors/EventSelectorDialog.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"
#include "ui/editors/DnDActionWidgets.h"

#include <QGridLayout>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

namespace gmide {

EventSelectorDialog::EventSelectorDialog(const Project* project, QWidget* parent)
    : QDialog(parent), m_project(project) {
    setWindowTitle(tr("Choose the Event to Add"));
    setWindowIcon(SkinManager::instance().appIcon());

    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    // Exact TEventForm.json ClientWidth=249, ClientHeight=244 (+ VCLSkin chrome 8x34)
    setFixedSize(249 + (dark ? 8 : 0), 244 + (dark ? 34 : 0));

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_titleBar = new VclTitleBar(this, VclTitleBar::CloseOnly, false, this);
    outer->addWidget(m_titleBar, 0);

    auto* content = new QWidget(this);
    content->setFixedSize(249, 244);

    const bool isGms = !project || DialectFeatureProfile::forDialect(project->dialect).hasAsyncEvents;

    auto makeBtn = [&](const QString& text, int eventIconIdx, int x, int y) {
        auto* b = new QPushButton(skin.eventIcon(eventIconIdx), text, content);
        b->setGeometry(x, y, 112, 24);
        b->setStyleSheet(QStringLiteral("QPushButton { text-align: left; padding-left: 8px; }"));
        return b;
    };

    // Exact 1:1 TEventForm.json pixel coordinates
    auto* btnCreate     = makeBtn(tr("C&reate"), 0, 10, 8);
    auto* btnDestroy    = makeBtn(tr("&Destroy"), 1, 10, 40);
    auto* btnAlarm      = makeBtn(tr("A&larm"), 2, 10, 72);
    auto* btnStep       = makeBtn(tr("&Step"), 3, 10, 104);
    auto* btnCollision  = makeBtn(tr("C&ollision"), 4, 10, 136);
    auto* btnKeyboard   = makeBtn(tr("&Keyboard"), 5, 10, 166);

    auto* btnMouse      = makeBtn(tr("&Mouse"), 6, 128, 8);
    auto* btnOther      = makeBtn(tr("Ot&her"), 7, 128, 40);
    auto* btnDraw       = makeBtn(tr("Dr&aw"), 8, 128, 72);
    auto* btnKeyPress   = makeBtn(tr("Key &Press"), 9, 128, 104);
    auto* btnKeyRelease = makeBtn(tr("Ke&y Release"), 10, 128, 136);
    auto* btnExtra      = isGms ? makeBtn(tr("&Asynchronous"), 12, 128, 166)
                                : makeBtn(tr("&Trigger"), 11, 128, 166);

    auto* cancelBtn = new QPushButton(skin.toolbarIcon(65), tr("Ca&ncel"), content);
    cancelBtn->setGeometry(69, 208, 112, 24);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    outer->addWidget(content, 1);

    connect(btnCreate, &QPushButton::clicked, this, [this]() { finishWith(0, 0); });
    connect(btnDestroy, &QPushButton::clicked, this, [this]() { finishWith(1, 0); });
    connect(btnAlarm, &QPushButton::clicked, this, [this, btnAlarm]() { popupAlarmMenu(btnAlarm); });
    connect(btnStep, &QPushButton::clicked, this, [this, btnStep]() { popupStepMenu(btnStep); });
    connect(btnCollision, &QPushButton::clicked, this, [this, btnCollision]() { popupCollisionMenu(btnCollision); });
    connect(btnKeyboard, &QPushButton::clicked, this, [this, btnKeyboard]() { popupKeyMenu(btnKeyboard, 5); });
    connect(btnMouse, &QPushButton::clicked, this, [this, btnMouse]() { popupMouseMenu(btnMouse); });
    connect(btnOther, &QPushButton::clicked, this, [this, btnOther]() { popupOtherMenu(btnOther); });
    connect(btnDraw, &QPushButton::clicked, this, [this, btnDraw, isGms]() {
        if (isGms) popupDrawMenu(btnDraw);
        else finishWith(8, 0);
    });
    connect(btnKeyPress, &QPushButton::clicked, this, [this, btnKeyPress]() { popupKeyMenu(btnKeyPress, 9); });
    connect(btnKeyRelease, &QPushButton::clicked, this, [this, btnKeyRelease]() { popupKeyMenu(btnKeyRelease, 10); });
    connect(btnExtra, &QPushButton::clicked, this, [this, btnExtra, isGms]() {
        if (isGms) popupAsyncMenu(btnExtra);
        else popupTriggerMenu(btnExtra);
    });

    m_borderCtrl = new VclWindowBorderController(this, m_titleBar, false, this);
    m_borderCtrl->applyCurrentSkin();
}

void EventSelectorDialog::finishWith(int type, int numb, const QString& objName, const QString& trigName) {
    m_result = ObjectEvent{};
    m_result.eventType = type;
    m_result.eventNumb = numb;
    m_result.eventObjName = objName;
    m_result.triggerName = trigName;
    accept();
}

void EventSelectorDialog::popupAlarmMenu(QWidget* anchor) {
    QMenu menu(this);
    for (int i = 0; i < 12; ++i) {
        connect(menu.addAction(tr("Alarm %1").arg(i)), &QAction::triggered, this, [this, i]() { finishWith(2, i); });
    }
    menu.exec(anchor->mapToGlobal(QPoint(anchor->width(), 0)));
}

void EventSelectorDialog::popupStepMenu(QWidget* anchor) {
    QMenu menu(this);
    connect(menu.addAction(tr("Step")), &QAction::triggered, this, [this]() { finishWith(3, 0); });
    connect(menu.addAction(tr("Begin Step")), &QAction::triggered, this, [this]() { finishWith(3, 1); });
    connect(menu.addAction(tr("End Step")), &QAction::triggered, this, [this]() { finishWith(3, 2); });
    menu.exec(anchor->mapToGlobal(QPoint(anchor->width(), 0)));
}

void EventSelectorDialog::popupCollisionMenu(QWidget* anchor) {
    QMenu menu(this);
    populateResourcePickerMenu(&menu, m_project, ResourceCategory::Objects, false, QString(),
        [this](const QString& objName) { finishWith(4, 0, objName); });
    menu.exec(anchor->mapToGlobal(QPoint(anchor->width(), 0)));
}

void EventSelectorDialog::popupKeyMenu(QWidget* anchor, int eventType) {
    QMenu menu(this);
    auto addK = [&](QMenu* m, const QString& label, int vk) {
        connect(m->addAction(label), &QAction::triggered, this, [this, eventType, vk]() { finishWith(eventType, vk); });
    };

    addK(&menu, tr("<Left>"), 37);
    addK(&menu, tr("<Right>"), 39);
    addK(&menu, tr("<Up>"), 38);
    addK(&menu, tr("<Down>"), 40);
    menu.addSeparator();
    addK(&menu, tr("<Ctrl>"), 17);
    addK(&menu, tr("<Alt>"), 18);
    addK(&menu, tr("<Shift>"), 16);
    addK(&menu, tr("<Space>"), 32);
    addK(&menu, tr("<Enter>"), 13);
    menu.addSeparator();

    QMenu* keypad = menu.addMenu(tr("Keypad"));
    for (int i = 0; i <= 9; ++i) addK(keypad, QStringLiteral("Keypad %1").arg(i), 96 + i);
    addK(keypad, QStringLiteral("Keypad /"), 111);
    addK(keypad, QStringLiteral("Keypad *"), 106);
    addK(keypad, QStringLiteral("Keypad -"), 109);
    addK(keypad, QStringLiteral("Keypad +"), 107);
    addK(keypad, QStringLiteral("Keypad ."), 110);

    QMenu* digits = menu.addMenu(tr("Digits"));
    for (int i = 0; i <= 9; ++i) addK(digits, QString::number(i), 48 + i);

    QMenu* letters = menu.addMenu(tr("Letters"));
    for (char c = 'A'; c <= 'Z'; ++c) addK(letters, QString(QLatin1Char(c)), static_cast<int>(c));

    QMenu* fkeys = menu.addMenu(tr("Function keys"));
    for (int i = 1; i <= 12; ++i) addK(fkeys, QStringLiteral("F%1").arg(i), 111 + i);

    QMenu* others = menu.addMenu(tr("Others"));
    addK(others, tr("<Backspace>"), 8);
    addK(others, tr("<Escape>"), 27);
    addK(others, tr("<Home>"), 36);
    addK(others, tr("<End>"), 35);
    addK(others, tr("<Page up>"), 33);
    addK(others, tr("<Page down>"), 34);
    addK(others, tr("<Delete>"), 46);
    addK(others, tr("<Insert>"), 45);

    menu.addSeparator();
    addK(&menu, tr("<No key>"), 0);
    addK(&menu, tr("<Any key>"), 1);

    menu.exec(anchor->mapToGlobal(QPoint(anchor->width(), 0)));
}

void EventSelectorDialog::popupMouseMenu(QWidget* anchor) {
    QMenu menu(this);
    auto addM = [&](QMenu* m, const QString& label, int id) {
        connect(m->addAction(label), &QAction::triggered, this, [this, id]() { finishWith(6, id); });
    };
    addM(&menu, tr("Left button"), 0);
    addM(&menu, tr("Right button"), 1);
    addM(&menu, tr("Middle button"), 2);
    menu.addSeparator();
    addM(&menu, tr("No button"), 3);
    menu.addSeparator();
    addM(&menu, tr("Left pressed"), 4);
    addM(&menu, tr("Right pressed"), 5);
    addM(&menu, tr("Middle pressed"), 6);
    menu.addSeparator();
    addM(&menu, tr("Left released"), 7);
    addM(&menu, tr("Right released"), 8);
    addM(&menu, tr("Middle released"), 9);
    menu.addSeparator();
    addM(&menu, tr("Mouse enter"), 10);
    addM(&menu, tr("Mouse leave"), 11);
    menu.addSeparator();
    addM(&menu, tr("Mouse wheel up"), 60);
    addM(&menu, tr("Mouse wheel down"), 61);
    menu.addSeparator();

    QMenu* glob = menu.addMenu(tr("Global mouse"));
    addM(glob, tr("Global left button"), 50);
    addM(glob, tr("Global right button"), 51);
    addM(glob, tr("Global middle button"), 52);
    glob->addSeparator();
    addM(glob, tr("Global left pressed"), 53);
    addM(glob, tr("Global right pressed"), 54);
    addM(glob, tr("Global middle pressed"), 55);
    glob->addSeparator();
    addM(glob, tr("Global left released"), 56);
    addM(glob, tr("Global right released"), 57);
    addM(glob, tr("Global middle released"), 58);

    QMenu* joy1 = menu.addMenu(tr("Joystick 1"));
    addM(joy1, tr("Left"), 16); addM(joy1, tr("Right"), 17); addM(joy1, tr("Up"), 18); addM(joy1, tr("Down"), 19);
    joy1->addSeparator();
    for (int i = 1; i <= 8; ++i) addM(joy1, tr("Button %1").arg(i), 20 + i);

    QMenu* joy2 = menu.addMenu(tr("Joystick 2"));
    addM(joy2, tr("Left"), 31); addM(joy2, tr("Right"), 32); addM(joy2, tr("Up"), 33); addM(joy2, tr("Down"), 34);
    joy2->addSeparator();
    for (int i = 1; i <= 8; ++i) addM(joy2, tr("Button %1").arg(i), 35 + i);

    menu.exec(anchor->mapToGlobal(QPoint(anchor->width(), 0)));
}

void EventSelectorDialog::popupOtherMenu(QWidget* anchor) {
    QMenu menu(this);
    auto addO = [&](QMenu* m, const QString& label, int id) {
        connect(m->addAction(label), &QAction::triggered, this, [this, id]() { finishWith(7, id); });
    };
    addO(&menu, tr("Outside room"), 0);
    addO(&menu, tr("Intersect boundary"), 1);
    menu.addSeparator();
    QMenu* views = menu.addMenu(tr("Views"));
    for (int i = 0; i < 8; ++i) addO(views, tr("Outside view %1").arg(i), 40 + i);
    views->addSeparator();
    for (int i = 0; i < 8; ++i) addO(views, tr("Boundary view %1").arg(i), 50 + i);
    menu.addSeparator();
    addO(&menu, tr("Game start"), 2);
    addO(&menu, tr("Game end"), 3);
    menu.addSeparator();
    addO(&menu, tr("Room start"), 4);
    addO(&menu, tr("Room end"), 5);
    menu.addSeparator();
    addO(&menu, tr("No more lives"), 6);
    addO(&menu, tr("No more health"), 9);
    menu.addSeparator();
    addO(&menu, tr("Animation end"), 7);
    addO(&menu, tr("Animation update"), 58);
    addO(&menu, tr("Animation event"), 59);
    menu.addSeparator();
    addO(&menu, tr("End of path"), 8);
    menu.addSeparator();
    QMenu* user = menu.addMenu(tr("User defined"));
    for (int i = 0; i < 16; ++i) addO(user, tr("User %1").arg(i), 10 + i);

    menu.exec(anchor->mapToGlobal(QPoint(anchor->width(), 0)));
}

void EventSelectorDialog::popupDrawMenu(QWidget* anchor) {
    QMenu menu(this);
    auto addD = [&](const QString& label, int id) {
        connect(menu.addAction(label), &QAction::triggered, this, [this, id]() { finishWith(8, id); });
    };
    addD(tr("Draw"), 0);
    addD(tr("Draw GUI"), 64);
    menu.addSeparator();
    addD(tr("Draw Begin"), 72);
    addD(tr("Draw End"), 73);
    addD(tr("Draw GUI Begin"), 74);
    addD(tr("Draw GUI End"), 75);
    menu.addSeparator();
    addD(tr("PreDraw"), 76);
    addD(tr("PostDraw"), 77);
    menu.addSeparator();
    addD(tr("Resize"), 65);

    menu.exec(anchor->mapToGlobal(QPoint(anchor->width(), 0)));
}

void EventSelectorDialog::popupAsyncMenu(QWidget* anchor) {
    QMenu menu(this);
    auto addA = [&](const QString& label, int id) {
        connect(menu.addAction(label), &QAction::triggered, this, [this, id]() { finishWith(7, id); });
    };
    addA(tr("Image Loaded"), 60);
    addA(tr("HTTP"), 62);
    addA(tr("Dialog"), 63);
    addA(tr("IAP"), 66);
    addA(tr("Cloud"), 67);
    addA(tr("Networking"), 68);
    addA(tr("Steam"), 69);
    addA(tr("Social"), 70);
    addA(tr("Push Notification"), 71);
    addA(tr("Save / Load"), 72);
    addA(tr("Audio Recording"), 73);
    addA(tr("Audio Playback"), 74);
    addA(tr("System Event"), 75);

    menu.exec(anchor->mapToGlobal(QPoint(anchor->width(), 0)));
}

void EventSelectorDialog::popupTriggerMenu(QWidget* anchor) {
    QMenu menu(this);
    if (m_project) {
        const QStringList names = m_project->triggers.activeNames();
        if (names.isEmpty()) {
            menu.addAction(tr("(No triggers defined)"))->setEnabled(false);
        } else {
            for (const QString& tn : names) {
                connect(menu.addAction(tn), &QAction::triggered, this, [this, tn]() {
                    finishWith(11, 0, QString(), tn);
                });
            }
        }
    }
    menu.exec(anchor->mapToGlobal(QPoint(anchor->width(), 0)));
}

void EventSelectorDialog::paintEvent(QPaintEvent* event) {
    QDialog::paintEvent(event);
    if (m_borderCtrl) {
        QPainter p(this);
        m_borderCtrl->paintBorders(p);
    }
}

} // namespace gmide

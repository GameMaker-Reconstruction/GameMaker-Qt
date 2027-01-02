#include "ui/dialogs/KeyBindingsRuntime.h"
#include "core/KeyBindingsManager.h"
#include "ui/editors/ResourceEditorWindow.h"

#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QRadioButton>
#include <QSet>
#include <QShortcut>
#include <QTabBar>
#include <QTextEdit>
#include <QWidget>
#include <algorithm>

namespace gmide {

namespace {

bool isTextEditingWidget(QWidget* w) {
    if (!w) return false;
    if (qobject_cast<QLineEdit*>(w) ||
        qobject_cast<QPlainTextEdit*>(w) ||
        qobject_cast<QTextEdit*>(w) ||
        qobject_cast<QAbstractSpinBox*>(w) ||
        qobject_cast<QKeySequenceEdit*>(w)) {
        return true;
    }
    if (auto* cb = qobject_cast<QComboBox*>(w)) {
        if (cb->isEditable()) return true;
    }
    // Viewport child of QPlainTextEdit / QTextEdit
    if (QWidget* p = w->parentWidget()) {
        if (qobject_cast<QPlainTextEdit*>(p) || qobject_cast<QTextEdit*>(p)) {
            return true;
        }
    }
    return false;
}

bool isInsideMenuWidget(QWidget* w) {
    for (QWidget* cur = w; cur; cur = cur->parentWidget()) {
        if (qobject_cast<QMenuBar*>(cur) || qobject_cast<QMenu*>(cur)) {
            return true;
        }
    }
    return false;
}

QWidget* findBareMnemonicScope(QWidget* start) {
    for (QWidget* cur = start; cur; cur = cur->parentWidget()) {
        if (cur->property("gm_disableBareMnemonics").toBool()) {
            return nullptr;
        }
        if (qobject_cast<ResourceEditorWindow*>(cur) || qobject_cast<QDialog*>(cur)) {
            return cur;
        }
    }
    return nullptr;
}

bool scopeHasActiveBareKeyShortcut(QWidget* scope, int qtKey, Qt::KeyboardModifiers shiftOnly) {
    if (!scope) return false;
    const QKeySequence bareSeq(static_cast<Qt::Key>(qtKey));
    const QKeySequence shiftSeq(QKeyCombination(shiftOnly, static_cast<Qt::Key>(qtKey)));

    auto matchesSeq = [&](const QKeySequence& s) {
        if (s.isEmpty()) return false;
        return s == bareSeq || (shiftOnly != Qt::NoModifier && s == shiftSeq);
    };

    const auto shortcuts = scope->findChildren<QShortcut*>();
    for (QShortcut* sc : shortcuts) {
        if (sc && sc->isEnabled() && matchesSeq(sc->key())) {
            return true;
        }
    }
    const auto actions = scope->findChildren<QAction*>();
    for (QAction* act : actions) {
        if (act && act->isEnabled() && matchesSeq(act->shortcut())) {
            return true;
        }
    }
    for (QAction* act : scope->actions()) {
        if (act && act->isEnabled() && matchesSeq(act->shortcut())) {
            return true;
        }
    }
    return false;
}

QString widgetTextForAnchor(QWidget* w) {
    if (auto* btn = qobject_cast<QAbstractButton*>(w)) return btn->text();
    if (auto* lbl = qobject_cast<QLabel*>(w)) return lbl->text();
    return {};
}

void setWidgetTextForAnchor(QWidget* w, const QString& text) {
    if (auto* btn = qobject_cast<QAbstractButton*>(w)) {
        btn->setText(text);
    } else if (auto* lbl = qobject_cast<QLabel*>(w)) {
        lbl->setText(text);
    }
}

} // namespace

KeyBindingsRuntime::KeyBindingsRuntime(QObject* parent) : QObject(parent) {
    connect(&KeyBindingsManager::instance(), &KeyBindingsManager::bindingsChanged,
            this, &KeyBindingsRuntime::refreshAllBindings);
}

KeyBindingsRuntime& KeyBindingsRuntime::instance() {
    static KeyBindingsRuntime s_inst;
    return s_inst;
}

void KeyBindingsRuntime::installApplicationFilter(QApplication* app) {
    if (!app || m_filterInstalled) return;
    app->installEventFilter(this);
    m_filterInstalled = true;
}

void KeyBindingsRuntime::bindAction(const QString& formId, const QString& entryName, QAction* action,
                                    bool bindKey, bool bindAnchor, const QKeySequence& fallbackKey) {
    if (!action || formId.isEmpty() || entryName.isEmpty()) return;

    ActionBinding b;
    b.formId = formId;
    b.entryName = entryName;
    b.plainCaption = KeyBindingsManager::stripMnemonic(action->text());
    b.action = action;
    b.bindKey = bindKey;
    b.bindAnchor = bindAnchor;
    b.fallbackKey = fallbackKey.isEmpty() ? action->shortcut() : fallbackKey;

    // Replace existing binding for the same QAction if re-bound
    for (auto& existing : m_actionBindings) {
        if (existing.action == action) {
            existing = b;
            applyOneAction(existing);
            return;
        }
    }
    m_actionBindings.append(b);
    applyOneAction(m_actionBindings.last());
}

void KeyBindingsRuntime::bindMenu(const QString& formId, const QString& entryName, QMenu* menu) {
    if (!menu || formId.isEmpty() || entryName.isEmpty()) return;

    MenuBinding b;
    b.formId = formId;
    b.entryName = entryName;
    b.plainCaption = KeyBindingsManager::stripMnemonic(menu->title());
    b.menu = menu;

    for (auto& existing : m_menuBindings) {
        if (existing.menu == menu) {
            existing = b;
            applyOneMenu(existing);
            return;
        }
    }
    m_menuBindings.append(b);
    applyOneMenu(m_menuBindings.last());
}

void KeyBindingsRuntime::bindShortcut(const QString& formId, const QString& entryName, QShortcut* shortcut,
                                      const QKeySequence& fallbackKey) {
    if (!shortcut || formId.isEmpty() || entryName.isEmpty()) return;

    ShortcutBinding b;
    b.formId = formId;
    b.entryName = entryName;
    b.shortcut = shortcut;
    b.fallbackKey = fallbackKey.isEmpty() ? shortcut->key() : fallbackKey;

    for (auto& existing : m_shortcutBindings) {
        if (existing.shortcut == shortcut) {
            existing = b;
            applyOneShortcut(existing);
            return;
        }
    }
    m_shortcutBindings.append(b);
    applyOneShortcut(m_shortcutBindings.last());
}

void KeyBindingsRuntime::bindControlAnchor(const QString& formId, const QString& entryName, QWidget* widget) {
    if (!widget || formId.isEmpty() || entryName.isEmpty()) return;

    ControlAnchorBinding b;
    b.formId = formId;
    b.entryName = entryName;
    b.plainCaption = KeyBindingsManager::stripMnemonic(widgetTextForAnchor(widget));
    b.widget = widget;

    for (auto& existing : m_controlBindings) {
        if (existing.widget == widget) {
            existing = b;
            applyOneControl(existing);
            return;
        }
    }
    m_controlBindings.append(b);
    applyOneControl(m_controlBindings.last());
}

void KeyBindingsRuntime::bindTabAnchor(const QString& formId, const QString& entryName, QWidget* tabBarWidget,
                                       const QString& plainLabel,
                                       std::function<void(const QString&)> setLabelFn,
                                       std::function<bool()> isActiveFn,
                                       std::function<void()> activateFn) {
    if (!tabBarWidget || formId.isEmpty() || entryName.isEmpty()) return;

    TabAnchorBinding b;
    b.formId = formId;
    b.entryName = entryName;
    b.plainLabel = KeyBindingsManager::stripMnemonic(plainLabel);
    b.tabBar = tabBarWidget;
    b.setLabelFn = std::move(setLabelFn);
    b.isActiveFn = std::move(isActiveFn);
    b.activateFn = std::move(activateFn);

    m_tabBindings.append(std::move(b));
    applyOneTab(m_tabBindings.last());
}

void KeyBindingsRuntime::applyPopupAction(const QString& formId, const QString& entryName, QAction* action,
                                          const QString& fallbackAnchor, const QKeySequence& fallbackKey) {
    if (!action || formId.isEmpty() || entryName.isEmpty()) return;
    const QString plain = KeyBindingsManager::stripMnemonic(action->text());
    const auto* e = KeyBindingsManager::instance().findEntry(formId, entryName);

    QKeySequence seq = fallbackKey;
    QString anchor = fallbackAnchor;
    if (e) {
        seq = KeyBindingsManager::parseGmsKeyString(e->keyString, e->keyWord);
        if (!e->anchor.trimmed().isEmpty()) {
            anchor = e->anchor.trimmed();
        }
    }
    if (!seq.isEmpty()) {
        action->setShortcut(seq);
    }
    if (!anchor.isEmpty()) {
        action->setText(KeyBindingsManager::applyAnchorToCaption(plain, anchor));
    }
}

void KeyBindingsRuntime::ensureMenuAutoMnemonics(QMenu* menu) {
    if (!menu) return;
    QSet<QChar> used;
    for (QAction* act : menu->actions()) {
        if (!act || act->isSeparator()) continue;
        const QString mn = KeyBindingsManager::extractMnemonic(act->text());
        if (!mn.isEmpty()) {
            used.insert(mn[0].toUpper());
        }
    }
    for (QAction* act : menu->actions()) {
        if (!act || act->isSeparator()) continue;
        if (!KeyBindingsManager::extractMnemonic(act->text()).isEmpty()) continue;
        const QString plain = KeyBindingsManager::stripMnemonic(act->text());
        QChar chosen;
        for (const QChar c : plain) {
            if (c.isLetterOrNumber() && !used.contains(c.toUpper())) {
                chosen = c;
                break;
            }
        }
        if (!chosen.isNull()) {
            used.insert(chosen.toUpper());
            act->setText(KeyBindingsManager::applyAnchorToCaption(plain, QString(chosen)));
        }
    }
}

void KeyBindingsRuntime::autoBindFormAnchors(const QString& formId, QWidget* form) {
    if (!form || formId.isEmpty()) return;
    auto& mgr = KeyBindingsManager::instance();

    const auto widgets = form->findChildren<QWidget*>();
    for (QWidget* w : widgets) {
        if (!w || isInsideMenuWidget(w)) continue;
        const bool isBtn = (qobject_cast<QAbstractButton*>(w) != nullptr);
        auto* lbl = qobject_cast<QLabel*>(w);
        const bool isBuddyLbl = (lbl != nullptr && lbl->buddy() != nullptr);
        if (!isBtn && !isBuddyLbl) continue;

        const QString plain = KeyBindingsManager::stripMnemonic(widgetTextForAnchor(w)).trimmed();
        if (plain.isEmpty()) continue;

        const KeyBindingEntry* entry = nullptr;
        if (!w->objectName().isEmpty()) {
            entry = mgr.findEntry(formId, w->objectName());
        }
        if (!entry) {
            entry = mgr.findEntryByCaption(formId, plain, /*preferredType=*/1);
        }
        if (entry) {
            bindControlAnchor(formId, entry->name, w);
        }
    }
}

void KeyBindingsRuntime::autoBindFormMenus(const QString& formId, QMenuBar* menuBar) {
    if (!menuBar || formId.isEmpty()) return;
    auto& mgr = KeyBindingsManager::instance();

    std::function<void(QMenu*)> walkMenu = [&](QMenu* menu) {
        if (!menu) return;
        const QString mPlain = KeyBindingsManager::stripMnemonic(menu->title()).trimmed();
        if (!mPlain.isEmpty()) {
            const KeyBindingEntry* mEntry = !menu->objectName().isEmpty()
                                                ? mgr.findEntry(formId, menu->objectName())
                                                : nullptr;
            if (!mEntry) {
                mEntry = mgr.findEntryByCaption(formId, mPlain, /*preferredType=*/0);
            }
            if (mEntry) {
                bindMenu(formId, mEntry->name, menu);
            }
        }
        for (QAction* act : menu->actions()) {
            if (!act || act->isSeparator()) continue;
            if (QMenu* sub = act->menu()) {
                walkMenu(sub);
                continue;
            }
            const QString aPlain = KeyBindingsManager::stripMnemonic(act->text()).trimmed();
            if (aPlain.isEmpty()) continue;
            const KeyBindingEntry* aEntry = !act->objectName().isEmpty()
                                                ? mgr.findEntry(formId, act->objectName())
                                                : nullptr;
            if (!aEntry) {
                aEntry = mgr.findEntryByCaption(formId, aPlain, /*preferredType=*/0);
            }
            if (aEntry) {
                bindAction(formId, aEntry->name, act, /*bindKey=*/true, /*bindAnchor=*/true, act->shortcut());
            }
        }
    };

    for (QAction* topAct : menuBar->actions()) {
        if (topAct && topAct->menu()) {
            walkMenu(topAct->menu());
        }
    }
}

void KeyBindingsRuntime::applyOneAction(const ActionBinding& b) {
    if (!b.action) return;
    auto& mgr = KeyBindingsManager::instance();
    const KeyBindingEntry* e = mgr.findEntry(b.formId, b.entryName);
    if (b.bindKey) {
        if (e) {
            b.action->setShortcut(KeyBindingsManager::parseGmsKeyString(e->keyString, e->keyWord));
        } else {
            b.action->setShortcut(b.fallbackKey);
        }
    }
    if (b.bindAnchor && e) {
        b.action->setText(KeyBindingsManager::applyAnchorToCaption(b.plainCaption, e->anchor));
    }
}

void KeyBindingsRuntime::applyOneMenu(const MenuBinding& b) {
    if (!b.menu) return;
    if (const KeyBindingEntry* e = KeyBindingsManager::instance().findEntry(b.formId, b.entryName)) {
        b.menu->setTitle(KeyBindingsManager::applyAnchorToCaption(b.plainCaption, e->anchor));
    }
}

void KeyBindingsRuntime::applyOneShortcut(const ShortcutBinding& b) {
    if (!b.shortcut) return;
    auto& mgr = KeyBindingsManager::instance();
    if (const KeyBindingEntry* e = mgr.findEntry(b.formId, b.entryName)) {
        b.shortcut->setKey(KeyBindingsManager::parseGmsKeyString(e->keyString, e->keyWord));
    } else {
        b.shortcut->setKey(b.fallbackKey);
    }
}

void KeyBindingsRuntime::applyOneControl(const ControlAnchorBinding& b) {
    if (!b.widget) return;
    if (const KeyBindingEntry* e = KeyBindingsManager::instance().findEntry(b.formId, b.entryName)) {
        setWidgetTextForAnchor(b.widget, KeyBindingsManager::applyAnchorToCaption(b.plainCaption, e->anchor));
    }
}

void KeyBindingsRuntime::applyOneTab(TabAnchorBinding& b) {
    if (!b.tabBar) return;
    QString anchor;
    if (const KeyBindingEntry* e = KeyBindingsManager::instance().findEntry(b.formId, b.entryName)) {
        anchor = e->anchor;
    }
    b.currentLabel = KeyBindingsManager::applyAnchorToCaption(b.plainLabel, anchor);
    if (b.setLabelFn) {
        b.setLabelFn(b.currentLabel);
    }
}

void KeyBindingsRuntime::refreshAllBindings() {
    auto prune = [](auto& vec, auto getPtr) {
        vec.erase(std::remove_if(vec.begin(), vec.end(),
                                 [&](const auto& item) { return getPtr(item).isNull(); }),
                  vec.end());
    };
    prune(m_actionBindings, [](const ActionBinding& b) { return b.action; });
    prune(m_menuBindings, [](const MenuBinding& b) { return b.menu; });
    prune(m_shortcutBindings, [](const ShortcutBinding& b) { return b.shortcut; });
    prune(m_controlBindings, [](const ControlAnchorBinding& b) { return b.widget; });
    prune(m_tabBindings, [](const TabAnchorBinding& b) { return b.tabBar; });

    for (const auto& b : m_actionBindings) applyOneAction(b);
    for (const auto& b : m_menuBindings) applyOneMenu(b);
    for (const auto& b : m_shortcutBindings) applyOneShortcut(b);
    for (const auto& b : m_controlBindings) applyOneControl(b);
    for (auto& b : m_tabBindings) applyOneTab(b);
}

bool KeyBindingsRuntime::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::ShortcutOverride) {
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            auto* ke = static_cast<QKeyEvent*>(event);
            const Qt::KeyboardModifiers mods = ke->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
            // Suppress parent window single-key QShortcuts (e.g. RoomEditorForm 'C', 'F', 'M')
            // while a QMenu popup is open so QMenu receives the key for its '&' mnemonics.
            if (mods == Qt::NoModifier) {
                const int k = ke->key();
                if ((k >= Qt::Key_A && k <= Qt::Key_Z) ||
                    (k >= Qt::Key_0 && k <= Qt::Key_9) ||
                    (ke->text().size() == 1 && ke->text()[0].isLetterOrNumber())) {
                    ke->accept();
                    return true;
                }
            } else {
                // If the open popup menu has an enabled action matching this modified shortcut
                // (e.g. Alt+D for Delete), accept ShortcutOverride and invoke it cleanly from KeyPress.
                const Qt::KeyboardModifiers allMods =
                    ke->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier);
                const QKeySequence pressed(QKeyCombination(allMods, static_cast<Qt::Key>(ke->key())));
                for (QAction* act : menu->actions()) {
                    if (act && act->isEnabled() && !act->shortcut().isEmpty() && act->shortcut() == pressed) {
                        ke->accept();
                        return true;
                    }
                }
            }
        }
    } else if (event->type() == QEvent::KeyPress) {
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            auto* ke = static_cast<QKeyEvent*>(event);
            const Qt::KeyboardModifiers mods = ke->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
            if (mods != Qt::NoModifier && watched == menu) {
                const Qt::KeyboardModifiers allMods =
                    ke->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier);
                const QKeySequence pressed(QKeyCombination(allMods, static_cast<Qt::Key>(ke->key())));
                for (QAction* act : menu->actions()) {
                    if (act && act->isEnabled() && !act->shortcut().isEmpty() && act->shortcut() == pressed) {
                        menu->close();
                        act->trigger();
                        ke->accept();
                        return true;
                    }
                }
            }
        }
        if (handleMnemonicKeyPress(watched, event)) {
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}

bool KeyBindingsRuntime::handleMnemonicKeyPress(QObject* watched, QEvent* event) {
    auto* ke = static_cast<QKeyEvent*>(event);
    if (ke->isAutoRepeat()) return false;
    if (QApplication::activePopupWidget() != nullptr) return false;

    const Qt::KeyboardModifiers mods = ke->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
    const bool altOnly = (mods == Qt::AltModifier);
    const bool bareKey = (mods == Qt::NoModifier);
    if (!bareKey && !altOnly) return false;

    QChar ch;
    const int k = ke->key();
    if (k >= Qt::Key_A && k <= Qt::Key_Z) {
        ch = QChar('A' + (k - Qt::Key_A));
    } else if (k >= Qt::Key_0 && k <= Qt::Key_9) {
        ch = QChar('0' + (k - Qt::Key_0));
    } else if (ke->text().size() == 1 && ke->text()[0].isLetterOrNumber()) {
        ch = ke->text()[0].toUpper();
    } else {
        return false;
    }

    QWidget* focusW = QApplication::focusWidget();
    QWidget* watchedW = qobject_cast<QWidget*>(watched);
    if (!watchedW) return false;

    // Only inspect on the initial target delivery so bubbled events don't fire twice
    if (focusW) {
        if (watchedW != focusW) return false;
        if (bareKey && isTextEditingWidget(focusW)) return false;
    } else {
        if (watchedW != QApplication::activeWindow()) return false;
    }

    QWidget* scope = findBareMnemonicScope(focusW ? focusW : watchedW);
    if (!scope) {
        QWidget* probe = focusW ? focusW : watchedW;
        if (probe && !probe->property("gm_disableBareMnemonics").toBool()) {
            scope = probe->findChild<ResourceEditorWindow*>();
            if (scope && scope->property("gm_disableBareMnemonics").toBool()) {
                scope = nullptr;
            }
        }
    }
    if (!scope) return false;

    // Explicit form-level single-key / Alt+key shortcuts (e.g. RoomEditorForm C/F/M or Alt+D) take priority
    if (bareKey && scopeHasActiveBareKeyShortcut(scope, k, ke->modifiers() & Qt::ShiftModifier)) {
        return false;
    }
    if (altOnly) {
        // Check if an explicit Alt+<key> QShortcut / QAction exists on scope before firing custom tab Alt+key
        const QKeySequence altSeq(QKeyCombination(Qt::AltModifier, static_cast<Qt::Key>(k)));
        for (QShortcut* sc : scope->findChildren<QShortcut*>()) {
            if (sc && sc->isEnabled() && sc->key() == altSeq) return false;
        }
        // Only handle custom bound tabs (e.g. MultiLineTabBar) on Alt+key; Qt handles native widgets on Alt+key
        for (const auto& tb : m_tabBindings) {
            if (!tb.tabBar || !tb.tabBar->isVisibleTo(scope) || !tb.tabBar->isEnabled()) continue;
            if (!scope->isAncestorOf(tb.tabBar)) continue;
            const QString mn = KeyBindingsManager::extractMnemonic(tb.currentLabel);
            if (!mn.isEmpty() && mn[0].toUpper() == ch) {
                if (tb.activateFn) tb.activateFn();
                ke->accept();
                return true;
            }
        }
        return false;
    }

    // --- Bare-key (no Alt) handling ---
    // 1. Check inactive tabs first (custom tab bars like RoomEditorForm MultiLineTabBar + standard QTabBar)
    //    matching Delphi TPageControl.CMDialogChar so b/v/h/o/s/t switch tabs from any tab cleanly.
    for (const auto& tb : m_tabBindings) {
        if (!tb.tabBar || !tb.tabBar->isVisibleTo(scope) || !tb.tabBar->isEnabled()) continue;
        if (!scope->isAncestorOf(tb.tabBar)) continue;
        if (tb.isActiveFn && tb.isActiveFn()) continue;
        const QString mn = KeyBindingsManager::extractMnemonic(tb.currentLabel);
        if (!mn.isEmpty() && mn[0].toUpper() == ch) {
            if (tb.activateFn) tb.activateFn();
            ke->accept();
            return true;
        }
    }
    for (QTabBar* qtb : scope->findChildren<QTabBar*>()) {
        if (!qtb || !qtb->isVisibleTo(scope) || !qtb->isEnabled()) continue;
        for (int ti = 0; ti < qtb->count(); ++ti) {
            if (ti == qtb->currentIndex() || !qtb->isTabEnabled(ti)) continue;
            const QString mn = KeyBindingsManager::extractMnemonic(qtb->tabText(ti));
            if (!mn.isEmpty() && mn[0].toUpper() == ch) {
                qtb->setCurrentIndex(ti);
                ke->accept();
                return true;
            }
        }
    }

    // 2. Collect all visible, enabled button/buddy-label controls in `scope` whose '&' Anchor matches `ch`
    struct Candidate {
        QWidget* widget = nullptr;
        QWidget* focusTarget = nullptr;
        bool isButton = false;
    };
    QVector<Candidate> candidates;

    const auto children = scope->findChildren<QWidget*>();
    for (QWidget* w : children) {
        if (!w || !w->isVisibleTo(scope) || !w->isEnabled() || isInsideMenuWidget(w)) {
            continue;
        }
        if (auto* btn = qobject_cast<QAbstractButton*>(w)) {
            const QString mn = KeyBindingsManager::extractMnemonic(btn->text());
            if (!mn.isEmpty() && mn[0].toUpper() == ch) {
                candidates.append({btn, btn, true});
            }
        } else if (auto* lbl = qobject_cast<QLabel*>(w)) {
            QWidget* buddy = lbl->buddy();
            if (buddy && buddy->isVisibleTo(scope) && buddy->isEnabled()) {
                const QString mn = KeyBindingsManager::extractMnemonic(lbl->text());
                if (!mn.isEmpty() && mn[0].toUpper() == ch) {
                    candidates.append({lbl, buddy, false});
                }
            }
        }
    }

    if (candidates.isEmpty()) {
        return false;
    }

    // If multiple controls share the same Anchor (e.g. MaskForm Rectangle & Right = 'R'),
    // cycle cleanly to the next candidate after the currently focused control.
    int pickIdx = 0;
    if (candidates.size() > 1 && focusW) {
        for (int i = 0; i < candidates.size(); ++i) {
            if (candidates[i].focusTarget == focusW || candidates[i].widget == focusW) {
                pickIdx = (i + 1) % candidates.size();
                break;
            }
        }
    }

    const Candidate& picked = candidates[pickIdx];
    if (picked.isButton) {
        auto* btn = static_cast<QAbstractButton*>(picked.widget);
        if (qobject_cast<QCheckBox*>(btn) || qobject_cast<QRadioButton*>(btn)) {
            btn->setFocus(Qt::ShortcutFocusReason);
        }
        btn->click();
    } else if (picked.focusTarget) {
        picked.focusTarget->setFocus(Qt::ShortcutFocusReason);
        if (auto* le = qobject_cast<QLineEdit*>(picked.focusTarget)) {
            le->selectAll();
        }
    }
    ke->accept();
    return true;
}

} // namespace gmide

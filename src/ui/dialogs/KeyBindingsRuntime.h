#pragma once

#include <QKeySequence>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVector>
#include <functional>

class QAction;
class QApplication;
class QMenu;
class QMenuBar;
class QShortcut;
class QWidget;

namespace gmide {

// Runtime engine for GMS 1.4-style key bindings:
//  1. Application-wide bare-key Anchor/mnemonic dispatcher (triggers form controls without
//     holding Alt when focus is not in a text input, matching Delphi VCL CM_DIALOGCHAR).
//  2. Live QAction / QShortcut / QWidget caption-anchor bindings that update immediately
//     whenever KeyBindingsManager::bindingsChanged() fires.
class KeyBindingsRuntime : public QObject {
    Q_OBJECT
public:
    static KeyBindingsRuntime& instance();

    // Install the global bare-mnemonic event filter on QApplication (call once at startup).
    void installApplicationFilter(QApplication* app);

    // Bind a QAction's key sequence and/or mnemonic caption to (formId, entryName).
    void bindAction(const QString& formId, const QString& entryName, QAction* action,
                    bool bindKey = true, bool bindAnchor = true,
                    const QKeySequence& fallbackKey = QKeySequence());

    // Bind a QMenu's title mnemonic to (formId, entryName).
    void bindMenu(const QString& formId, const QString& entryName, QMenu* menu);

    // Bind a QShortcut's key sequence to (formId, entryName).
    void bindShortcut(const QString& formId, const QString& entryName, QShortcut* shortcut,
                      const QKeySequence& fallbackKey = QKeySequence());

    // Bind a QAbstractButton or QLabel's mnemonic caption to (formId, entryName).
    void bindControlAnchor(const QString& formId, const QString& entryName, QWidget* widget);

    // Bind a custom tab bar tab (e.g. RoomEditorForm::MultiLineTabBar) to (formId, entryName)
    // so both bare-key and Alt+key switch tabs and live-update the underlined letter.
    void bindTabAnchor(const QString& formId, const QString& entryName, QWidget* tabBarWidget,
                       const QString& plainLabel,
                       std::function<void(const QString&)> setLabelFn,
                       std::function<bool()> isActiveFn,
                       std::function<void()> activateFn);

    // Apply KeyBindings shortcut + Anchor to a transient context-menu QAction.
    void applyPopupAction(const QString& formId, const QString& entryName, QAction* action,
                          const QString& fallbackAnchor = QString(),
                          const QKeySequence& fallbackKey = QKeySequence());

    // Emulate Delphi TMenu.AutoHotkeys = maAutomatic: assign unique '&' mnemonics to any
    // QAction in `menu` that does not already have one so single-key selection works in popups.
    static void ensureMenuAutoMnemonics(QMenu* menu);

    // Automatically match and bind all QAbstractButton & buddy-QLabel controls inside `form`
    // against `type == 1` entries in `formId` (by objectName first, then plain caption).
    void autoBindFormAnchors(const QString& formId, QWidget* form);

    // Automatically match and bind all QMenu / QAction entries in `menuBar` against `type == 0`
    // entries in `formId` (by objectName first, then plain caption).
    void autoBindFormMenus(const QString& formId, QMenuBar* menuBar);

    // Re-apply all tracked live bindings (invoked automatically on bindingsChanged()).
    void refreshAllBindings();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    explicit KeyBindingsRuntime(QObject* parent = nullptr);

    struct ActionBinding {
        QString formId;
        QString entryName;
        QString plainCaption;
        QPointer<QAction> action;
        bool bindKey = true;
        bool bindAnchor = true;
        QKeySequence fallbackKey;
    };

    struct MenuBinding {
        QString formId;
        QString entryName;
        QString plainCaption;
        QPointer<QMenu> menu;
    };

    struct ShortcutBinding {
        QString formId;
        QString entryName;
        QPointer<QShortcut> shortcut;
        QKeySequence fallbackKey;
    };

    struct ControlAnchorBinding {
        QString formId;
        QString entryName;
        QString plainCaption;
        QPointer<QWidget> widget;
    };

    struct TabAnchorBinding {
        QString formId;
        QString entryName;
        QString plainLabel;
        QString currentLabel;
        QPointer<QWidget> tabBar;
        std::function<void(const QString&)> setLabelFn;
        std::function<bool()> isActiveFn;
        std::function<void()> activateFn;
    };

    void applyOneAction(const ActionBinding& b);
    void applyOneMenu(const MenuBinding& b);
    void applyOneShortcut(const ShortcutBinding& b);
    void applyOneControl(const ControlAnchorBinding& b);
    void applyOneTab(TabAnchorBinding& b);

    bool handleMnemonicKeyPress(QObject* watched, QEvent* event);

    bool m_filterInstalled = false;
    QVector<ActionBinding> m_actionBindings;
    QVector<MenuBinding> m_menuBindings;
    QVector<ShortcutBinding> m_shortcutBindings;
    QVector<ControlAnchorBinding> m_controlBindings;
    QVector<TabAnchorBinding> m_tabBindings;
};

} // namespace gmide

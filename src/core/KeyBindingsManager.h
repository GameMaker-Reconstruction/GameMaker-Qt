#pragma once

#include <QKeySequence>
#include <QObject>
#include <QString>
#include <QVector>

namespace gmide {

struct KeyBindingEntry {
    bool isHeader = false; // <header>-1</header> section divider row
    QString name;          // <name> control / menu item identifier
    QString caption;       // <caption> display text without '&'
    int type = 1;          // 0 = menu/action shortcut (Key + Anchor), 1 = form control (Anchor only)
    QString keyString;     // <string> GMS key text (e.g. "Ctrl+S", "Shift+Ctrl+S", "F5")
    int keyWord = 0;       // <word> Windows VK code for official GMS 1.4 XML compatibility
    QString anchor;        // <anchor> single-character mnemonic (triggers with or without Alt)
};

struct KeyBindingSection {
    QString formId;        // XML tag name ("MainForm", "SpriteForm", "RoomForm", ...)
    QString displayName;   // Tab title ("General", "Sprite Properties", "Room Properties", ...)
    QVector<KeyBindingEntry> entries;
};

// Manages GMS 1.4-compatible KeyBindings.xml (Keys + Anchors), user overrides,
// Import/Export, Defaults, and live change notifications across the IDE.
class KeyBindingsManager : public QObject {
    Q_OBJECT
public:
    static KeyBindingsManager& instance();

    // Load factory defaults from <resourcesDir>/data/KeyBindings.xml, then merge user overrides.
    void initialize(const QString& resourcesDir);

    QString userConfigPath() const;

    const QVector<KeyBindingSection>& sections() const { return m_sections; }
    const QVector<KeyBindingSection>& defaultSections() const { return m_defaults; }

    // Replace active sections (from KeyBindingsDialog OK), persist to user config, and notify listeners.
    bool applyAndSave(const QVector<KeyBindingSection>& updatedSections, QString* errorOut = nullptr);

    // Import/Export official GMS 1.4 KeyBindings.xml files.
    static bool loadXmlFile(const QString& filePath, QVector<KeyBindingSection>& outSections, QString* errorOut = nullptr);
    static bool saveXmlFile(const QString& filePath, const QVector<KeyBindingSection>& sections, QString* errorOut = nullptr);

    // Merge source overrides (matched by formId + entry name) into target sections.
    static void mergeOverrides(QVector<KeyBindingSection>& target, const QVector<KeyBindingSection>& overrides);

    // Lookup helpers
    const KeyBindingEntry* findEntry(const QString& formId, const QString& entryName) const;
    const KeyBindingEntry* findEntryByCaption(const QString& formId, const QString& plainCaption,
                                              int preferredType = -1) const;

    QKeySequence keySequence(const QString& formId, const QString& entryName,
                             const QKeySequence& fallback = QKeySequence()) const;
    QString anchorFor(const QString& formId, const QString& entryName,
                      const QString& fallback = QString()) const;

    // Caption / mnemonic formatting (exact GMS 1.4 anchor insertion)
    static QString stripMnemonic(const QString& text);
    static QString extractMnemonic(const QString& text);
    static QString applyAnchorToCaption(const QString& plainCaption, const QString& anchorChar);

    // GMS key string <-> Qt QKeySequence conversion
    static QKeySequence parseGmsKeyString(const QString& gmsKey, int vkWord = 0);
    static QString formatGmsKeyString(const QKeySequence& seq, int* vkWordOut = nullptr);
    static QString formatGmsKeyFromEvent(int qtKey, Qt::KeyboardModifiers mods, int* vkWordOut = nullptr);

    // Official GMS 1.4 formId -> tab title mapping
    static QString displayNameForForm(const QString& formId);

signals:
    void bindingsChanged();

private:
    explicit KeyBindingsManager(QObject* parent = nullptr);

    QString m_defaultXmlPath;
    QVector<KeyBindingSection> m_defaults;
    QVector<KeyBindingSection> m_sections;
};

} // namespace gmide

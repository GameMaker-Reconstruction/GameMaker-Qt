#include "core/KeyBindingsManager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSaveFile>
#include <QStandardPaths>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

namespace gmide {

namespace {

int qtKeyToWinVk(int key) {
    if (key >= Qt::Key_A && key <= Qt::Key_Z) {
        return 'A' + (key - Qt::Key_A);
    }
    if (key >= Qt::Key_0 && key <= Qt::Key_9) {
        return '0' + (key - Qt::Key_0);
    }
    if (key >= Qt::Key_F1 && key <= Qt::Key_F12) {
        return 0x70 + (key - Qt::Key_F1);
    }
    switch (key) {
    case Qt::Key_Backspace: return 0x08;
    case Qt::Key_Tab:       return 0x09;
    case Qt::Key_Return:
    case Qt::Key_Enter:     return 0x0D;
    case Qt::Key_Escape:    return 0x1B;
    case Qt::Key_Space:     return 0x20;
    case Qt::Key_PageUp:    return 0x21;
    case Qt::Key_PageDown:  return 0x22;
    case Qt::Key_End:       return 0x23;
    case Qt::Key_Home:      return 0x24;
    case Qt::Key_Left:      return 0x25;
    case Qt::Key_Up:        return 0x26;
    case Qt::Key_Right:     return 0x27;
    case Qt::Key_Down:      return 0x28;
    case Qt::Key_Insert:    return 0x2D;
    case Qt::Key_Delete:    return 0x2E;
    case Qt::Key_Plus:      return 0x6B;
    case Qt::Key_Minus:     return 0xBD;
    case Qt::Key_Equal:     return 0xBB;
    case Qt::Key_Asterisk:  return 0x6A;
    case Qt::Key_Slash:     return 0x6F;
    case Qt::Key_Comma:     return 0xBC;
    case Qt::Key_Period:    return 0xBE;
    case Qt::Key_Semicolon: return 0xBA;
    case Qt::Key_BracketLeft:  return 0xDB;
    case Qt::Key_BracketRight: return 0xDD;
    case Qt::Key_Backslash:    return 0xDC;
    case Qt::Key_Apostrophe:   return 0xDE;
    case Qt::Key_QuoteLeft:    return 0xC0;
    default:                return 0;
    }
}

QString qtKeyToGmsToken(int key, Qt::KeyboardModifiers mods) {
    if (key >= Qt::Key_A && key <= Qt::Key_Z) {
        return QString(QChar('A' + (key - Qt::Key_A)));
    }
    if (key >= Qt::Key_0 && key <= Qt::Key_9) {
        const QString d = QString(QChar('0' + (key - Qt::Key_0)));
        if (mods & Qt::KeypadModifier) {
            return d + QStringLiteral(" (Numpad)");
        }
        return d;
    }
    if (key >= Qt::Key_F1 && key <= Qt::Key_F12) {
        return QStringLiteral("F%1").arg(1 + (key - Qt::Key_F1));
    }
    switch (key) {
    case Qt::Key_Insert:       return QStringLiteral("Ins");
    case Qt::Key_Delete:       return QStringLiteral("Del");
    case Qt::Key_Backspace:    return QStringLiteral("BkSp");
    case Qt::Key_Return:
    case Qt::Key_Enter:        return QStringLiteral("Enter");
    case Qt::Key_PageUp:       return QStringLiteral("PgUp");
    case Qt::Key_PageDown:     return QStringLiteral("PgDn");
    case Qt::Key_Home:         return QStringLiteral("Home");
    case Qt::Key_End:          return QStringLiteral("End");
    case Qt::Key_Escape:       return QStringLiteral("Esc");
    case Qt::Key_Space:        return QStringLiteral("Space");
    case Qt::Key_Tab:          return QStringLiteral("Tab");
    case Qt::Key_Left:         return QStringLiteral("Left");
    case Qt::Key_Right:        return QStringLiteral("Right");
    case Qt::Key_Up:           return QStringLiteral("Up");
    case Qt::Key_Down:         return QStringLiteral("Down");
    case Qt::Key_Plus:         return QStringLiteral("+");
    case Qt::Key_Minus:        return QStringLiteral("-");
    case Qt::Key_Equal:        return QStringLiteral("=");
    case Qt::Key_Asterisk:     return QStringLiteral("*");
    case Qt::Key_Slash:        return QStringLiteral("/");
    case Qt::Key_Comma:        return QStringLiteral(",");
    case Qt::Key_Period:       return QStringLiteral(".");
    case Qt::Key_Less:         return QStringLiteral(",");
    case Qt::Key_Greater:      return QStringLiteral(".");
    case Qt::Key_Semicolon:    return QStringLiteral(";");
    case Qt::Key_BracketLeft:  return QStringLiteral("[");
    case Qt::Key_BracketRight: return QStringLiteral("]");
    case Qt::Key_Backslash:    return QStringLiteral("\\");
    case Qt::Key_Apostrophe:   return QStringLiteral("'");
    case Qt::Key_QuoteLeft:    return QStringLiteral("`");
    default: {
        const QString s = QKeySequence(key).toString(QKeySequence::PortableText);
        return s;
    }
    }
}

int parseBaseKeyToken(const QString& tokenRaw) {
    const QString t = tokenRaw.trimmed();
    if (t.isEmpty()) return 0;

    // Handle "<digit> (Numpad)"
    QString base = t;
    if (base.endsWith(QStringLiteral("(Numpad)"), Qt::CaseInsensitive)) {
        base = base.left(base.size() - 8).trimmed();
    }

    if (base.size() == 1) {
        const QChar c = base[0].toUpper();
        if (c >= QLatin1Char('A') && c <= QLatin1Char('Z')) {
            return Qt::Key_A + (c.unicode() - 'A');
        }
        if (c >= QLatin1Char('0') && c <= QLatin1Char('9')) {
            return Qt::Key_0 + (c.unicode() - '0');
        }
        switch (base[0].unicode()) {
        case '+': return Qt::Key_Plus;
        case '-': return Qt::Key_Minus;
        case '=': return Qt::Key_Equal;
        case '*': return Qt::Key_Asterisk;
        case '/': return Qt::Key_Slash;
        case ',': return Qt::Key_Comma;
        case '.': return Qt::Key_Period;
        case ';': return Qt::Key_Semicolon;
        case '[': return Qt::Key_BracketLeft;
        case ']': return Qt::Key_BracketRight;
        case '\\': return Qt::Key_Backslash;
        case '\'': return Qt::Key_Apostrophe;
        case '`': return Qt::Key_QuoteLeft;
        default: break;
        }
    }

    const QString lo = base.toLower();
    if (lo.startsWith(QLatin1Char('f')) && lo.size() >= 2 && lo.size() <= 3) {
        bool ok = false;
        const int fnum = lo.mid(1).toInt(&ok);
        if (ok && fnum >= 1 && fnum <= 24) {
            return Qt::Key_F1 + (fnum - 1);
        }
    }
    if (lo == QStringLiteral("ins") || lo == QStringLiteral("insert")) return Qt::Key_Insert;
    if (lo == QStringLiteral("del") || lo == QStringLiteral("delete")) return Qt::Key_Delete;
    if (lo == QStringLiteral("bksp") || lo == QStringLiteral("backspace")) return Qt::Key_Backspace;
    if (lo == QStringLiteral("enter") || lo == QStringLiteral("return")) return Qt::Key_Return;
    if (lo == QStringLiteral("esc") || lo == QStringLiteral("escape")) return Qt::Key_Escape;
    if (lo == QStringLiteral("pgup") || lo == QStringLiteral("pageup")) return Qt::Key_PageUp;
    if (lo == QStringLiteral("pgdn") || lo == QStringLiteral("pgdown") || lo == QStringLiteral("pagedown")) return Qt::Key_PageDown;
    if (lo == QStringLiteral("home")) return Qt::Key_Home;
    if (lo == QStringLiteral("end")) return Qt::Key_End;
    if (lo == QStringLiteral("space")) return Qt::Key_Space;
    if (lo == QStringLiteral("tab")) return Qt::Key_Tab;
    if (lo == QStringLiteral("left")) return Qt::Key_Left;
    if (lo == QStringLiteral("right")) return Qt::Key_Right;
    if (lo == QStringLiteral("up")) return Qt::Key_Up;
    if (lo == QStringLiteral("down")) return Qt::Key_Down;

    const QKeySequence seq = QKeySequence::fromString(base, QKeySequence::PortableText);
    if (!seq.isEmpty()) {
        return seq[0].key();
    }
    return 0;
}

} // namespace

KeyBindingsManager::KeyBindingsManager(QObject* parent) : QObject(parent) {}

KeyBindingsManager& KeyBindingsManager::instance() {
    static KeyBindingsManager s_inst;
    return s_inst;
}

QString KeyBindingsManager::userConfigPath() const {
    const QString cfgDir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    return QDir(cfgDir).filePath(QStringLiteral("KeyBindings.xml"));
}

void KeyBindingsManager::initialize(const QString& resourcesDir) {
    m_defaultXmlPath = QDir(resourcesDir).filePath(QStringLiteral("data/KeyBindings.xml"));
    m_defaults.clear();
    m_sections.clear();

    if (QFileInfo::exists(m_defaultXmlPath)) {
        loadXmlFile(m_defaultXmlPath, m_defaults);
    }
    m_sections = m_defaults;

    const QString userPath = userConfigPath();
    if (QFileInfo::exists(userPath)) {
        QVector<KeyBindingSection> userSections;
        if (loadXmlFile(userPath, userSections)) {
            if (m_sections.isEmpty()) {
                m_sections = userSections;
            } else {
                mergeOverrides(m_sections, userSections);
            }
        }
    }
}

bool KeyBindingsManager::applyAndSave(const QVector<KeyBindingSection>& updatedSections, QString* errorOut) {
    m_sections = updatedSections;
    const bool ok = saveXmlFile(userConfigPath(), m_sections, errorOut);
    emit bindingsChanged();
    return ok;
}

bool KeyBindingsManager::loadXmlFile(const QString& filePath, QVector<KeyBindingSection>& outSections, QString* errorOut) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (errorOut) *errorOut = QStringLiteral("Unable to open key bindings file: %1").arg(filePath);
        return false;
    }

    QVector<KeyBindingSection> parsed;
    QXmlStreamReader xml(&f);
    if (!xml.readNextStartElement() || xml.name() != u"Key_Bindings") {
        if (errorOut) *errorOut = QStringLiteral("Invalid key bindings XML (missing <Key_Bindings> root).");
        return false;
    }

    while (xml.readNextStartElement()) {
        KeyBindingSection sec;
        sec.formId = xml.name().toString();
        sec.displayName = displayNameForForm(sec.formId);

        while (xml.readNextStartElement()) {
            if (xml.name() == u"Shortcut") {
                KeyBindingEntry e;
                while (xml.readNextStartElement()) {
                    const auto tag = xml.name();
                    if (tag == u"header") {
                        const QString v = xml.readElementText().trimmed();
                        e.isHeader = (v == QStringLiteral("-1") || v == QStringLiteral("1") ||
                                      v.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0);
                    } else if (tag == u"name") {
                        e.name = xml.readElementText();
                    } else if (tag == u"caption") {
                        e.caption = xml.readElementText();
                    } else if (tag == u"type") {
                        e.type = xml.readElementText().trimmed().toInt();
                    } else if (tag == u"string") {
                        e.keyString = xml.readElementText();
                    } else if (tag == u"word") {
                        e.keyWord = xml.readElementText().trimmed().toInt();
                    } else if (tag == u"anchor") {
                        e.anchor = xml.readElementText();
                    } else {
                        xml.skipCurrentElement();
                    }
                }
                sec.entries.append(std::move(e));
            } else {
                xml.skipCurrentElement();
            }
        }
        parsed.append(std::move(sec));
    }

    if (xml.hasError()) {
        if (errorOut) *errorOut = QStringLiteral("XML parse error: %1").arg(xml.errorString());
        return false;
    }

    outSections = std::move(parsed);
    return true;
}

bool KeyBindingsManager::saveXmlFile(const QString& filePath, const QVector<KeyBindingSection>& sections, QString* errorOut) {
    QDir().mkpath(QFileInfo(filePath).absolutePath());
    QSaveFile f(filePath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (errorOut) *errorOut = QStringLiteral("Unable to write key bindings file: %1").arg(filePath);
        return false;
    }

    QXmlStreamWriter xml(&f);
    xml.setAutoFormatting(true);
    xml.setAutoFormattingIndent(2);
    xml.writeStartElement(QStringLiteral("Key_Bindings"));
    for (const auto& sec : sections) {
        xml.writeStartElement(sec.formId);
        for (const auto& e : sec.entries) {
            xml.writeStartElement(QStringLiteral("Shortcut"));
            xml.writeTextElement(QStringLiteral("header"), e.isHeader ? QStringLiteral("-1") : QStringLiteral("0"));
            xml.writeTextElement(QStringLiteral("name"), e.name);
            xml.writeTextElement(QStringLiteral("caption"), e.caption);
            xml.writeTextElement(QStringLiteral("type"), QString::number(e.type));
            xml.writeTextElement(QStringLiteral("string"), e.keyString);
            xml.writeTextElement(QStringLiteral("word"), QString::number(e.keyWord));
            xml.writeTextElement(QStringLiteral("anchor"), e.anchor);
            xml.writeEndElement();
        }
        xml.writeEndElement();
    }
    xml.writeEndElement();

    if (!f.commit()) {
        if (errorOut) *errorOut = QStringLiteral("Failed to commit key bindings file: %1").arg(filePath);
        return false;
    }
    return true;
}

void KeyBindingsManager::mergeOverrides(QVector<KeyBindingSection>& target,
                                        const QVector<KeyBindingSection>& overrides) {
    QHash<QString, int> secIdx;
    for (int i = 0; i < target.size(); ++i) {
        secIdx.insert(target[i].formId, i);
    }

    for (const auto& oSec : overrides) {
        const auto it = secIdx.constFind(oSec.formId);
        if (it == secIdx.constEnd()) {
            secIdx.insert(oSec.formId, target.size());
            target.append(oSec);
            continue;
        }
        auto& dstSec = target[it.value()];
        QHash<QString, int> entryIdx;
        for (int i = 0; i < dstSec.entries.size(); ++i) {
            const auto& e = dstSec.entries[i];
            if (!e.isHeader && !e.name.isEmpty()) {
                entryIdx.insert(e.name + QLatin1Char('|') + QString::number(e.type), i);
            }
        }
        for (const auto& oEntry : oSec.entries) {
            if (oEntry.name.isEmpty()) continue;
            if (oEntry.isHeader) {
                for (auto& dst : dstSec.entries) {
                    if (dst.isHeader && dst.name == oEntry.name) {
                        dst.anchor = oEntry.anchor;
                        break;
                    }
                }
                continue;
            }
            const QString key = oEntry.name + QLatin1Char('|') + QString::number(oEntry.type);
            auto eit = entryIdx.constFind(key);
            if (eit != entryIdx.constEnd()) {
                dstSec.entries[eit.value()].keyString = oEntry.keyString;
                dstSec.entries[eit.value()].keyWord = oEntry.keyWord;
                dstSec.entries[eit.value()].anchor = oEntry.anchor;
            } else {
                // Fallback match by entry name alone
                for (auto& dst : dstSec.entries) {
                    if (!dst.isHeader && dst.name == oEntry.name) {
                        dst.keyString = oEntry.keyString;
                        dst.keyWord = oEntry.keyWord;
                        dst.anchor = oEntry.anchor;
                        break;
                    }
                }
            }
        }
    }
}

const KeyBindingEntry* KeyBindingsManager::findEntry(const QString& formId, const QString& entryName) const {
    for (const auto& sec : m_sections) {
        if (sec.formId.compare(formId, Qt::CaseInsensitive) != 0) continue;
        // Prefer non-header exact match first, then header exact match (tabs & top-level menus)
        for (const auto& e : sec.entries) {
            if (!e.isHeader && e.name == entryName) {
                return &e;
            }
        }
        for (const auto& e : sec.entries) {
            if (e.isHeader && e.name == entryName) {
                return &e;
            }
        }
        // Case-insensitive fallback
        for (const auto& e : sec.entries) {
            if (e.name.compare(entryName, Qt::CaseInsensitive) == 0) {
                return &e;
            }
        }
        return nullptr;
    }
    return nullptr;
}

const KeyBindingEntry* KeyBindingsManager::findEntryByCaption(const QString& formId,
                                                              const QString& plainCaption,
                                                              int preferredType) const {
    const QString needle = stripMnemonic(plainCaption).trimmed();
    if (needle.isEmpty()) return nullptr;

    auto normalizeLoose = [](QString s) {
        s = s.trimmed();
        if (s.endsWith(QStringLiteral("..."))) s.chop(3);
        if (s.endsWith(QLatin1Char(':'))) s.chop(1);
        return s.trimmed();
    };
    const QString needleLoose = normalizeLoose(needle);

    for (const auto& sec : m_sections) {
        if (sec.formId.compare(formId, Qt::CaseInsensitive) != 0) continue;

        const KeyBindingEntry* looseMatch = nullptr;
        for (const auto& e : sec.entries) {
            if (e.isHeader) continue;
            if (preferredType >= 0 && e.type != preferredType) continue;
            const QString cand = e.caption.trimmed();
            if (cand.compare(needle, Qt::CaseInsensitive) == 0) {
                return &e;
            }
            if (!looseMatch && !needleLoose.isEmpty() &&
                normalizeLoose(cand).compare(needleLoose, Qt::CaseInsensitive) == 0) {
                looseMatch = &e;
            }
        }
        if (looseMatch) return looseMatch;
        return nullptr;
    }
    return nullptr;
}

QKeySequence KeyBindingsManager::keySequence(const QString& formId, const QString& entryName,
                                             const QKeySequence& fallback) const {
    if (const auto* e = findEntry(formId, entryName)) {
        return parseGmsKeyString(e->keyString, e->keyWord);
    }
    return fallback;
}

QString KeyBindingsManager::anchorFor(const QString& formId, const QString& entryName,
                                      const QString& fallback) const {
    if (const auto* e = findEntry(formId, entryName)) {
        return e->anchor;
    }
    return fallback;
}

QString KeyBindingsManager::stripMnemonic(const QString& text) {
    QString out;
    out.reserve(text.size());
    for (int i = 0; i < text.size(); ++i) {
        if (text[i] == QLatin1Char('&')) {
            if (i + 1 < text.size() && text[i + 1] == QLatin1Char('&')) {
                out.append(QLatin1Char('&'));
                ++i;
            }
            continue;
        }
        out.append(text[i]);
    }
    return out;
}

QString KeyBindingsManager::extractMnemonic(const QString& text) {
    for (int i = 0; i < text.size(); ++i) {
        if (text[i] == QLatin1Char('&')) {
            if (i + 1 < text.size()) {
                if (text[i + 1] == QLatin1Char('&')) {
                    ++i; // Escaped literal ampersand
                    continue;
                }
                return QString(text[i + 1]);
            }
        }
    }
    return {};
}

QString KeyBindingsManager::applyAnchorToCaption(const QString& plainCaption, const QString& anchorChar) {
    // Preserve literal '&' in plain text as '&&' before inserting the single mnemonic '&'
    QString clean = stripMnemonic(plainCaption);
    const QString a = anchorChar.trimmed();
    if (a.isEmpty()) {
        clean.replace(QLatin1Char('&'), QStringLiteral("&&"));
        return clean;
    }

    const QChar target = a[0];
    int idx = clean.indexOf(target, 0, Qt::CaseSensitive);
    if (idx < 0) {
        idx = clean.indexOf(target, 0, Qt::CaseInsensitive);
    }

    QString out;
    out.reserve(clean.size() + 2);
    for (int i = 0; i < clean.size(); ++i) {
        if (i == idx) {
            out.append(QLatin1Char('&'));
        }
        if (clean[i] == QLatin1Char('&')) {
            out.append(QStringLiteral("&&"));
        } else {
            out.append(clean[i]);
        }
    }
    return out;
}

QKeySequence KeyBindingsManager::parseGmsKeyString(const QString& gmsKey, int /*vkWord*/) {
    const QString trimmed = gmsKey.trimmed();
    if (trimmed.isEmpty()) {
        return QKeySequence();
    }

    // Special case: literal "+" alone or ending with "++" (e.g., "Ctrl++")
    if (trimmed == QStringLiteral("+")) {
        return QKeySequence(Qt::Key_Plus);
    }

    Qt::KeyboardModifiers mods = Qt::NoModifier;
    QString rest = trimmed;

    // Repeatedly strip known modifier prefixes (Ctrl+, Shift+, Alt+, Meta+)
    while (true) {
        if (rest.startsWith(QStringLiteral("Ctrl+"), Qt::CaseInsensitive)) {
            mods |= Qt::ControlModifier;
            rest.remove(0, 5);
        } else if (rest.startsWith(QStringLiteral("Shift+"), Qt::CaseInsensitive)) {
            mods |= Qt::ShiftModifier;
            rest.remove(0, 6);
        } else if (rest.startsWith(QStringLiteral("Alt+"), Qt::CaseInsensitive)) {
            mods |= Qt::AltModifier;
            rest.remove(0, 4);
        } else if (rest.startsWith(QStringLiteral("Meta+"), Qt::CaseInsensitive)) {
            mods |= Qt::MetaModifier;
            rest.remove(0, 5);
        } else {
            break;
        }
    }

    const int baseKey = parseBaseKeyToken(rest);
    if (baseKey == 0) {
        return QKeySequence();
    }
    return QKeySequence(QKeyCombination(mods, static_cast<Qt::Key>(baseKey)));
}

QString KeyBindingsManager::formatGmsKeyFromEvent(int qtKey, Qt::KeyboardModifiers mods, int* vkWordOut) {
    // Ignore bare modifier presses
    if (qtKey == 0 ||
        qtKey == Qt::Key_Control || qtKey == Qt::Key_Shift ||
        qtKey == Qt::Key_Alt || qtKey == Qt::Key_Meta ||
        qtKey == Qt::Key_AltGr || qtKey == Qt::Key_unknown) {
        return {};
    }

    QStringList parts;
    if (mods & Qt::ControlModifier) parts.append(QStringLiteral("Ctrl"));
    if (mods & Qt::AltModifier)     parts.append(QStringLiteral("Alt"));
    if (mods & Qt::ShiftModifier) {
        // Don't double-prefix Shift when the key itself is already a shifted symbol like '+' or '*'
        if (qtKey != Qt::Key_Plus && qtKey != Qt::Key_Asterisk) {
            parts.append(QStringLiteral("Shift"));
        }
    }

    const QString keyTok = qtKeyToGmsToken(qtKey, mods);
    if (keyTok.isEmpty()) {
        return {};
    }
    parts.append(keyTok);

    if (vkWordOut) {
        *vkWordOut = qtKeyToWinVk(qtKey);
    }
    return parts.join(QLatin1Char('+'));
}

QString KeyBindingsManager::formatGmsKeyString(const QKeySequence& seq, int* vkWordOut) {
    if (seq.isEmpty()) {
        if (vkWordOut) *vkWordOut = 0;
        return {};
    }
    const QKeyCombination comb = seq[0];
    return formatGmsKeyFromEvent(comb.key(), comb.keyboardModifiers(), vkWordOut);
}

QString KeyBindingsManager::displayNameForForm(const QString& formId) {
    static const QHash<QString, QString> kMap = {
        {QStringLiteral("MainForm"),               QStringLiteral("General")},
        {QStringLiteral("SpriteForm"),             QStringLiteral("Sprite Properties")},
        {QStringLiteral("MaskForm"),               QStringLiteral("Sprite Mask Properties")},
        {QStringLiteral("SpriteEditorForm"),       QStringLiteral("Sprite Editor")},
        {QStringLiteral("StripForm"),              QStringLiteral("Sprite Strip Settings")},
        {QStringLiteral("PlacementForm"),          QStringLiteral("Sprite Placement Settings")},
        {QStringLiteral("SoundForm"),              QStringLiteral("Sound Properties")},
        {QStringLiteral("BackgroundForm"),         QStringLiteral("Background Properties")},
        {QStringLiteral("ImageEditorForm"),        QStringLiteral("Image Editor")},
        {QStringLiteral("ChangeForm"),             QStringLiteral("Image Editor Changes")},
        {QStringLiteral("GridForm"),               QStringLiteral("Image Editor Grid Settings")},
        {QStringLiteral("ResizeDialog"),           QStringLiteral("Image Editor Canvas Resize")},
        {QStringLiteral("TranspForm"),             QStringLiteral("Image Editor Transparency Settings")},
        {QStringLiteral("PathForm"),               QStringLiteral("Path Properties")},
        {QStringLiteral("ScriptForm"),             QStringLiteral("Script Properties")},
        {QStringLiteral("ShaderForm"),             QStringLiteral("Shader Properties")},
        {QStringLiteral("FontForm"),               QStringLiteral("Font Properties")},
        {QStringLiteral("TimeLineForm"),           QStringLiteral("TimeLine Properties")},
        {QStringLiteral("ObjectForm"),             QStringLiteral("Object Properties")},
        {QStringLiteral("RoomForm"),               QStringLiteral("Room Properties")},
        {QStringLiteral("InstanceOrder"),          QStringLiteral("Room Instance Order")},
        {QStringLiteral("InstancePropertiesForm"), QStringLiteral("Room Instance Properties")},
        {QStringLiteral("SCM_ConflictForm"),       QStringLiteral("Source Control Conflicts")},
        {QStringLiteral("CommitLog"),              QStringLiteral("Source Control Commit Message")},
        {QStringLiteral("SCM_StatusForm"),         QStringLiteral("Source Control Status")},
        {QStringLiteral("SCM_History"),            QStringLiteral("Source Control History")},
    };
    return kMap.value(formId, formId);
}

} // namespace gmide

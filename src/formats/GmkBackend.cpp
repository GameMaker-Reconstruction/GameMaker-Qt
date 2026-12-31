#include "formats/GmkBackend.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStringConverter>
#include <QtEndian>
#include <cstring>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace gmide {

namespace {

constexpr quint32 kGmkMagic = 1234321u;

// ============================================================================
// Text encoding helper (UTF-8 for .gm81; configurable ANSI codepage for .gmk)
// ============================================================================
class GmkTextCodec {
public:
    explicit GmkTextCodec(bool utf8, const QString& legacyName)
        : m_utf8(utf8), m_legacyName(legacyName.trimmed()) {}

    QString decode(const QByteArray& bytes) const {
        if (bytes.isEmpty()) {
            return {};
        }
        if (m_utf8 || m_legacyName.compare(QStringLiteral("UTF-8"), Qt::CaseInsensitive) == 0) {
            return QString::fromUtf8(bytes);
        }
        if (m_legacyName.compare(QStringLiteral("Latin1"), Qt::CaseInsensitive) == 0 ||
            m_legacyName.compare(QStringLiteral("ISO-8859-1"), Qt::CaseInsensitive) == 0) {
            return QString::fromLatin1(bytes);
        }
#ifdef Q_OS_WIN
        const UINT cp = winCodePage();
        const int wlen = MultiByteToWideChar(cp, 0, bytes.constData(), bytes.size(), nullptr, 0);
        if (wlen > 0) {
            QString out(wlen, Qt::Uninitialized);
            MultiByteToWideChar(cp, 0, bytes.constData(), bytes.size(),
                                reinterpret_cast<LPWSTR>(out.data()), wlen);
            return out;
        }
#else
        if (!m_legacyName.isEmpty() && m_legacyName.compare(QStringLiteral("System"), Qt::CaseInsensitive) != 0) {
            auto named = QStringDecoder(m_legacyName.toUtf8().constData());
            if (named.isValid()) {
                return named.decode(bytes);
            }
        }
#endif
        auto dec = QStringDecoder(QStringConverter::System);
        return dec.decode(bytes);
    }

    QByteArray encode(const QString& text) const {
        if (text.isEmpty()) {
            return {};
        }
        if (m_utf8 || m_legacyName.compare(QStringLiteral("UTF-8"), Qt::CaseInsensitive) == 0) {
            return text.toUtf8();
        }
        if (m_legacyName.compare(QStringLiteral("Latin1"), Qt::CaseInsensitive) == 0 ||
            m_legacyName.compare(QStringLiteral("ISO-8859-1"), Qt::CaseInsensitive) == 0) {
            return text.toLatin1();
        }
#ifdef Q_OS_WIN
        const UINT cp = winCodePage();
        const int blen = WideCharToMultiByte(cp, 0, reinterpret_cast<LPCWCH>(text.utf16()),
                                             text.size(), nullptr, 0, nullptr, nullptr);
        if (blen > 0) {
            QByteArray out(blen, Qt::Uninitialized);
            WideCharToMultiByte(cp, 0, reinterpret_cast<LPCWCH>(text.utf16()),
                                text.size(), out.data(), blen, nullptr, nullptr);
            return out;
        }
#else
        if (!m_legacyName.isEmpty() && m_legacyName.compare(QStringLiteral("System"), Qt::CaseInsensitive) != 0) {
            auto named = QStringEncoder(m_legacyName.toUtf8().constData());
            if (named.isValid()) {
                return named.encode(text);
            }
        }
#endif
        auto enc = QStringEncoder(QStringConverter::System);
        return enc.encode(text);
    }

private:
#ifdef Q_OS_WIN
    UINT winCodePage() const {
        const QString n = m_legacyName.toLower();
        if (n.isEmpty() || n == QStringLiteral("system")) return CP_ACP;
        if (n.contains(QStringLiteral("936")) || n.contains(QStringLiteral("gbk")) || n.contains(QStringLiteral("gb2312"))) return 936;
        if (n.contains(QStringLiteral("932")) || n.contains(QStringLiteral("shift"))) return 932;
        if (n.contains(QStringLiteral("949")) || n.contains(QStringLiteral("euc-kr"))) return 949;
        if (n.contains(QStringLiteral("950")) || n.contains(QStringLiteral("big5"))) return 950;
        if (n.contains(QStringLiteral("1252"))) return 1252;
        if (n.contains(QStringLiteral("1251"))) return 1251;
        if (n.contains(QStringLiteral("1250"))) return 1250;
        return CP_ACP;
    }
#endif
    bool m_utf8 = true;
    QString m_legacyName;
};

// ============================================================================
// Raw zlib compress / decompress via Qt6 qCompress / qUncompress
// (qCompress prepends 4-byte big-endian size before standard RFC-1950 zlib)
// ============================================================================
QByteArray zlibDecompressRaw(const QByteArray& compressed, bool* okOut = nullptr) {
    if (compressed.isEmpty()) {
        if (okOut) *okOut = true;
        return {};
    }
    // Provide a generous initial big-endian size hint; Qt's qUncompress grows automatically on Z_BUF_ERROR.
    const quint32 hint = static_cast<quint32>(qMax(compressed.size() * 4, 4096));
    QByteArray wrapped;
    wrapped.resize(4 + compressed.size());
    qToBigEndian(hint, reinterpret_cast<uchar*>(wrapped.data()));
    std::memcpy(wrapped.data() + 4, compressed.constData(), static_cast<size_t>(compressed.size()));

    QByteArray out = qUncompress(wrapped);
    if (okOut) {
        // An empty zlib stream decompresses to empty bytes without error; non-empty valid streams return non-empty.
        *okOut = !out.isEmpty() || compressed.size() <= 16;
    }
    return out;
}

QByteArray zlibCompressRaw(const QByteArray& raw) {
    if (raw.isEmpty()) {
        // Canonical empty RFC-1950 zlib stream
        static const char kEmptyZlib[] = {0x78, char(0x9c), 0x03, 0x00, 0x00, 0x00, 0x00, 0x01};
        return QByteArray(kEmptyZlib, sizeof(kEmptyZlib));
    }
    QByteArray wrapped = qCompress(raw, 6);
    if (wrapped.size() <= 4) {
        return {};
    }
    return wrapped.mid(4);
}

// ============================================================================
// Binary Reader & Writer
// ============================================================================
class Reader {
public:
    Reader(const QByteArray& buf, const GmkTextCodec& codec) : m_buf(buf), m_codec(codec) {}

    bool ok() const { return m_ok; }
    int pos() const { return m_pos; }
    int remaining() const { return m_buf.size() - m_pos; }

    quint32 u32() {
        if (m_pos + 4 > m_buf.size()) { m_ok = false; return 0; }
        quint32 v = 0;
        std::memcpy(&v, m_buf.constData() + m_pos, 4);
        m_pos += 4;
        return qFromLittleEndian(v);
    }

    qint32 i32() { return static_cast<qint32>(u32()); }
    bool b32() { return u32() != 0; }

    double f64() {
        if (m_pos + 8 > m_buf.size()) { m_ok = false; return 0.0; }
        double v = 0.0;
        std::memcpy(&v, m_buf.constData() + m_pos, 8);
        m_pos += 8;
        return v;
    }

    QByteArray bytes(int n) {
        if (n < 0 || m_pos + n > m_buf.size()) { m_ok = false; return {}; }
        QByteArray out = m_buf.mid(m_pos, n);
        m_pos += n;
        return out;
    }

    QByteArray lenBytes() {
        const quint32 n = u32();
        if (!m_ok || n > 256u * 1024u * 1024u) { m_ok = false; return {}; }
        return bytes(static_cast<int>(n));
    }

    QString str() { return m_codec.decode(lenBytes()); }

    QByteArray zlibBlock() {
        const QByteArray comp = lenBytes();
        if (!m_ok) {
            return {};
        }
        bool zok = false;
        QByteArray raw = zlibDecompressRaw(comp, &zok);
        if (!zok) {
            m_ok = false;
        }
        return raw;
    }

private:
    const QByteArray& m_buf;
    const GmkTextCodec& m_codec;
    int m_pos = 0;
    bool m_ok = true;
};

class Writer {
public:
    explicit Writer(const GmkTextCodec& codec) : m_codec(codec) {}

    const QByteArray& data() const { return m_buf; }

    void u32(quint32 v) {
        const quint32 le = qToLittleEndian(v);
        m_buf.append(reinterpret_cast<const char*>(&le), 4);
    }

    void i32(qint32 v) { u32(static_cast<quint32>(v)); }
    void b32(bool v) { u32(v ? 1u : 0u); }

    void f64(double v) {
        m_buf.append(reinterpret_cast<const char*>(&v), 8);
    }

    void bytes(const QByteArray& b) { m_buf.append(b); }

    void lenBytes(const QByteArray& b) {
        u32(static_cast<quint32>(b.size()));
        m_buf.append(b);
    }

    void str(const QString& s) { lenBytes(m_codec.encode(s)); }

    void zlibBlock(const QByteArray& raw) { lenBytes(zlibCompressRaw(raw)); }

private:
    QByteArray m_buf;
    const GmkTextCodec& m_codec;
};

// ============================================================================
// Image <-> GM8 raw BGRA top-down helpers
// ============================================================================
QImage readGm8Image(Reader& r, quint32 w, quint32 h) {
    if (w == 0 || h == 0) {
        return {};
    }
    const QByteArray raw = r.lenBytes();
    const qint64 expected = static_cast<qint64>(w) * static_cast<qint64>(h) * 4;
    if (!r.ok() || raw.size() < expected) {
        return {};
    }
    QImage img(static_cast<int>(w), static_cast<int>(h), QImage::Format_ARGB32);
    const int rowBytes = static_cast<int>(w) * 4;
    for (quint32 y = 0; y < h; ++y) {
        std::memcpy(img.scanLine(static_cast<int>(y)),
                    raw.constData() + static_cast<qsizetype>(y) * rowBytes,
                    static_cast<size_t>(rowBytes));
    }
    return img;
}

void writeGm8Image(Writer& w, const QImage& src) {
    if (src.isNull() || src.width() <= 0 || src.height() <= 0) {
        w.u32(0);
        w.u32(0);
        return;
    }
    const QImage img = (src.format() == QImage::Format_ARGB32) ? src : src.convertToFormat(QImage::Format_ARGB32);
    w.u32(static_cast<quint32>(img.width()));
    w.u32(static_cast<quint32>(img.height()));
    const int rowBytes = img.width() * 4;
    QByteArray raw;
    raw.resize(rowBytes * img.height());
    for (int y = 0; y < img.height(); ++y) {
        std::memcpy(raw.data() + static_cast<qsizetype>(y) * rowBytes,
                    img.constScanLine(y),
                    static_cast<size_t>(rowBytes));
    }
    w.lenBytes(raw);
}

// ============================================================================
// Action binary read/write (unresolved indices temporarily stored as strings
// during load, then resolved to canonical resource names once all slots exist)
// ============================================================================
ActionData readAction(Reader& r, qint32& outWhoRaw) {
    ActionData a;
    (void)r.u32(); // actVer = 440
    a.libId = r.i32();
    a.id = r.i32();
    a.kind = r.i32();
    a.useRelative = r.b32();
    a.isQuestion = r.b32();
    a.useApplyTo = r.b32();
    a.execType = r.i32();
    a.functionName = r.str();
    a.codeString = r.str();
    const int argCount = r.i32();
    const int kindCount = r.i32();
    QVector<int> kinds;
    kinds.reserve(kindCount);
    for (int i = 0; i < kindCount; ++i) {
        kinds.append(r.i32());
    }
    outWhoRaw = r.i32();
    a.relative = r.b32();
    const int valCount = r.i32();
    QStringList vals;
    vals.reserve(valCount);
    for (int i = 0; i < valCount; ++i) {
        vals.append(r.str());
    }
    a.isNot = r.b32();

    const int n = qMin(argCount, qMin(kinds.size(), vals.size()));
    a.arguments.reserve(n);
    for (int i = 0; i < n; ++i) {
        ActionArgument arg;
        arg.kind = kinds[i];
        arg.value = vals[i];
        a.arguments.append(std::move(arg));
    }
    return a;
}

QString resolveResourceNameByKind(const Project& p, int argKind, int slotIdx) {
    if (slotIdx < 0) {
        return {};
    }
    switch (argKind) {
    case 5:  if (const auto* r = p.sprites.atSlot(slotIdx)) return r->name; break;
    case 6:  if (const auto* r = p.sounds.atSlot(slotIdx)) return r->name; break;
    case 7:  if (const auto* r = p.backgrounds.atSlot(slotIdx)) return r->name; break;
    case 8:  if (const auto* r = p.paths.atSlot(slotIdx)) return r->name; break;
    case 9:  if (const auto* r = p.scripts.atSlot(slotIdx)) return r->name; break;
    case 10: if (const auto* r = p.objects.atSlot(slotIdx)) return r->name; break;
    case 11: if (const auto* r = p.rooms.atSlot(slotIdx)) return r->name; break;
    case 12: if (const auto* r = p.fonts.atSlot(slotIdx)) return r->name; break;
    case 14: if (const auto* r = p.timelines.atSlot(slotIdx)) return r->name; break;
    default: break;
    }
    return {};
}

int resolveSlotIndexByKind(const Project& p, int argKind, const QString& name) {
    if (name.isEmpty() || name == QStringLiteral("<undefined>")) {
        return -1;
    }
    switch (argKind) {
    case 5:  return p.sprites.indexOfName(name);
    case 6:  return p.sounds.indexOfName(name);
    case 7:  return p.backgrounds.indexOfName(name);
    case 8:  return p.paths.indexOfName(name);
    case 9:  return p.scripts.indexOfName(name);
    case 10: return p.objects.indexOfName(name);
    case 11: return p.rooms.indexOfName(name);
    case 12: return p.fonts.indexOfName(name);
    case 14: return p.timelines.indexOfName(name);
    default: return -1;
    }
}

bool isResourceArgKind(int k) {
    return (k >= 5 && k <= 12) || k == 14;
}

void resolveActionIndicesToNames(const Project& p, ActionData& a, qint32 whoRaw) {
    if (whoRaw == -1) {
        a.whoName = QStringLiteral("self");
    } else if (whoRaw == -2) {
        a.whoName = QStringLiteral("other");
    } else if (whoRaw >= 0) {
        if (const auto* obj = p.objects.atSlot(whoRaw)) {
            a.whoName = obj->name;
        } else {
            a.whoName = QStringLiteral("self");
        }
    } else {
        a.whoName = QStringLiteral("self");
    }

    for (ActionArgument& arg : a.arguments) {
        if (isResourceArgKind(arg.kind)) {
            bool okInt = false;
            const int idx = arg.value.toInt(&okInt);
            if (okInt) {
                arg.value = resolveResourceNameByKind(p, arg.kind, idx);
            }
        }
    }
}

void writeAction(Writer& w, const Project& p, const ActionData& a) {
    w.u32(440);
    w.i32(a.libId);
    w.i32(a.id);
    w.i32(a.kind);
    w.b32(a.useRelative);
    w.b32(a.isQuestion);
    w.b32(a.useApplyTo);
    w.i32(a.execType);
    w.str(a.functionName);
    w.str(a.codeString);
    w.i32(a.arguments.size());
    w.u32(8); // Always 8 argument kind slots in GM8
    for (int i = 0; i < 8; ++i) {
        w.i32(i < a.arguments.size() ? a.arguments[i].kind : 0);
    }

    qint32 who = -1;
    if (a.whoName == QStringLiteral("self") || a.whoName.isEmpty()) {
        who = -1;
    } else if (a.whoName == QStringLiteral("other")) {
        who = -2;
    } else {
        const int oidx = p.objects.indexOfName(a.whoName);
        who = (oidx >= 0) ? oidx : -1;
    }
    w.i32(who);
    w.b32(a.relative);
    w.u32(8); // Always 8 argument value slots in GM8
    for (int i = 0; i < 8; ++i) {
        if (i < a.arguments.size()) {
            const ActionArgument& arg = a.arguments[i];
            if (isResourceArgKind(arg.kind)) {
                const int idx = resolveSlotIndexByKind(p, arg.kind, arg.value);
                w.str(QString::number(idx));
            } else {
                w.str(arg.value);
            }
        } else {
            w.str(QStringLiteral("0"));
        }
    }
    w.b32(a.isNot);
}

// ============================================================================
// Resource Tree binary mapping
// ============================================================================
struct GmkTreeRootSpec {
    ResourceCategory category;
    quint32 groupId;
    quint32 status; // 1 = folder root, 3 = special leaf
    const char* defaultName;
};

constexpr GmkTreeRootSpec kGmkTreeRoots[12] = {
    {ResourceCategory::Sprites,        2,  1, "Sprites"},
    {ResourceCategory::Sounds,         3,  1, "Sounds"},
    {ResourceCategory::Backgrounds,    6,  1, "Backgrounds"},
    {ResourceCategory::Paths,          8,  1, "Paths"},
    {ResourceCategory::Scripts,        7,  1, "Scripts"},
    {ResourceCategory::Fonts,          9,  1, "Fonts"},
    {ResourceCategory::Timelines,      12, 1, "Time Lines"},
    {ResourceCategory::Objects,        1,  1, "Objects"},
    {ResourceCategory::Rooms,          4,  1, "Rooms"},
    {ResourceCategory::GameInfo,       10, 3, "Game Information"},
    {ResourceCategory::GlobalSettings, 11, 3, "Global Game Settings"},
    {ResourceCategory::Extensions,     13, 3, "Extension Packages"},
};

QString resourceNameForTreeSlot(const Project& p, quint32 groupId, int slotIdx) {
    switch (groupId) {
    case 1:  if (const auto* r = p.objects.atSlot(slotIdx)) return r->name; break;
    case 2:  if (const auto* r = p.sprites.atSlot(slotIdx)) return r->name; break;
    case 3:  if (const auto* r = p.sounds.atSlot(slotIdx)) return r->name; break;
    case 4:  if (const auto* r = p.rooms.atSlot(slotIdx)) return r->name; break;
    case 6:  if (const auto* r = p.backgrounds.atSlot(slotIdx)) return r->name; break;
    case 7:  if (const auto* r = p.scripts.atSlot(slotIdx)) return r->name; break;
    case 8:  if (const auto* r = p.paths.atSlot(slotIdx)) return r->name; break;
    case 9:  if (const auto* r = p.fonts.atSlot(slotIdx)) return r->name; break;
    case 12: if (const auto* r = p.timelines.atSlot(slotIdx)) return r->name; break;
    default: break;
    }
    return {};
}

int slotIndexForTreeResource(const Project& p, quint32 groupId, const QString& name) {
    switch (groupId) {
    case 1:  return p.objects.indexOfName(name);
    case 2:  return p.sprites.indexOfName(name);
    case 3:  return p.sounds.indexOfName(name);
    case 4:  return p.rooms.indexOfName(name);
    case 6:  return p.backgrounds.indexOfName(name);
    case 7:  return p.scripts.indexOfName(name);
    case 8:  return p.paths.indexOfName(name);
    case 9:  return p.fonts.indexOfName(name);
    case 12: return p.timelines.indexOfName(name);
    default: return -1;
    }
}

ResourceTreeNode readTreeNode(Reader& r, const Project& p, quint32& outGroup) {
    const quint32 status = r.u32();
    const quint32 group = r.u32();
    const quint32 index = r.u32();
    const QString rawName = r.str();
    const quint32 childCount = r.u32();
    outGroup = group;

    ResourceTreeNode node;
    node.isGroup = (status == 1 || status == 2);
    if (node.isGroup) {
        node.name = rawName;
    } else {
        const QString resolved = resourceNameForTreeSlot(p, group, static_cast<int>(index));
        node.name = resolved.isEmpty() ? rawName : resolved;
    }

    node.children.reserve(static_cast<int>(childCount));
    for (quint32 i = 0; i < childCount; ++i) {
        quint32 childGroup = group;
        ResourceTreeNode ch = readTreeNode(r, p, childGroup);
        node.children.append(std::move(ch));
    }
    return node;
}

void writeTreeChildren(Writer& w, const Project& p, quint32 groupId, const QVector<ResourceTreeNode>& children) {
    // Filter out leaves that don't exist in slot arrays
    QVector<const ResourceTreeNode*> valid;
    valid.reserve(children.size());
    for (const ResourceTreeNode& ch : children) {
        if (ch.isGroup || slotIndexForTreeResource(p, groupId, ch.name) >= 0) {
            valid.append(&ch);
        }
    }
    w.u32(static_cast<quint32>(valid.size()));
    for (const ResourceTreeNode* ch : valid) {
        if (ch->isGroup) {
            w.u32(2); // Group
            w.u32(groupId);
            w.u32(0);
            w.str(ch->name);
            writeTreeChildren(w, p, groupId, ch->children);
        } else {
            const int idx = slotIndexForTreeResource(p, groupId, ch->name);
            w.u32(3); // Resource leaf
            w.u32(groupId);
            w.u32(static_cast<quint32>(idx));
            w.str(ch->name);
            w.u32(0);
        }
    }
}

} // namespace

bool GmkBackend::canHandlePath(const QString& path) const {
    const QString lower = path.toLower();
    return lower.endsWith(QStringLiteral(".gmk")) || lower.endsWith(QStringLiteral(".gm81"));
}

ProjectIoResult GmkBackend::load(const QString& path, Project& outProject, const ProjectIoOptions& options) {
    ProjectIoResult res;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        res.errorMessage = QStringLiteral("Unable to open file: %1").arg(path);
        return res;
    }
    const QByteArray fileBytes = file.readAll();
    if (fileBytes.size() < 28) {
        res.errorMessage = QStringLiteral("File is too small to be a valid .gmk/.gm81 project.");
        return res;
    }

    // Peek magic & version before choosing UTF-8 vs legacy codepage
    quint32 magic = 0, version = 0;
    std::memcpy(&magic, fileBytes.constData(), 4);
    std::memcpy(&version, fileBytes.constData() + 4, 4);
    magic = qFromLittleEndian(magic);
    version = qFromLittleEndian(version);

    if (magic != kGmkMagic) {
        res.errorMessage = QStringLiteral("Invalid GMK header magic (expected 1234321, got %1).").arg(magic);
        return res;
    }
    if (version != 800 && version != 810) {
        res.errorMessage = QStringLiteral("Unsupported GMK version %1 (supported: 800 / 810).").arg(version);
        return res;
    }

    const bool isGm81 = (version == 810);
    const GmkTextCodec codec(isGm81, options.gmkLegacyEncoding);
    Reader r(fileBytes, codec);

    Project p = Project::createEmpty(isGm81 ? ProjectDialect::GM81 : ProjectDialect::GM80);
    p.filePath = QFileInfo(path).absoluteFilePath();
    p.projectName = QFileInfo(path).completeBaseName();

    (void)r.u32(); // magic
    (void)r.u32(); // version
    p.gameId = r.u32();
    p.guid = r.bytes(16);

    const qint64 totalBytes = qMax<qint64>(1, fileBytes.size());
    auto reportLoad = [&](const QString& label) {
        if (!options.onProgress) return;
        const int pct = static_cast<int>(qBound(qint64(0), (static_cast<qint64>(r.pos()) * 100) / totalBytes, qint64(100)));
        options.onProgress(pct, label);
    };

    // --- Settings ---
    reportLoad(QStringLiteral("settings"));
    {
        const quint32 sver = r.u32();
        if (sver != 800) {
            res.warnings.append(QStringLiteral("Unexpected Settings version %1.").arg(sver));
        }
        const QByteArray sblob = r.zlibBlock();
        Reader sr(sblob, codec);
        auto& gs = p.gm8Settings;
        gs.fullscreen = sr.b32();
        gs.interpolatePixels = sr.b32();
        gs.dontDrawBorder = sr.b32();
        gs.displayCursor = sr.b32();
        gs.scaling = sr.i32();
        gs.allowResize = sr.b32();
        gs.alwaysOnTop = sr.b32();
        gs.clearColor = sr.u32();
        gs.setResolution = sr.b32();
        gs.colorDepth = sr.i32();
        gs.resolution = sr.i32();
        gs.frequency = sr.i32();
        gs.dontShowButtons = sr.b32();
        const quint32 vsyncFlags = sr.u32();
        gs.vsync = (vsyncFlags & 1u) != 0;
        gs.swapCreationEvents = (vsyncFlags & 0x80000000u) != 0;
        gs.disableScreensaver = sr.b32();
        gs.f4FullscreenToggle = sr.b32();
        gs.f1HelpMenu = sr.b32();
        gs.escCloseGame = sr.b32();
        gs.f5SaveF6Load = sr.b32();
        gs.f9Screenshot = sr.b32();
        gs.treatCloseAsEsc = sr.b32();
        gs.priority = sr.i32();
        gs.freezeOnLoseFocus = sr.b32();
        gs.loadingBarMode = sr.i32();
        if (gs.loadingBarMode == 2) {
            if (sr.b32()) gs.loadingBarBackPng = sr.lenBytes();
            if (sr.b32()) gs.loadingBarFrontPng = sr.lenBytes();
        }
        gs.customLoadImage = sr.b32();
        if (gs.customLoadImage) {
            gs.loadImageBytes = sr.lenBytes();
        }
        gs.loadTransparent = sr.b32();
        gs.loadAlpha = sr.i32();
        gs.scaleProgressBar = sr.b32();
        gs.iconBytes = sr.lenBytes();
        gs.showErrorMessages = sr.b32();
        gs.logErrors = sr.b32();
        gs.alwaysAbort = sr.b32();
        const quint32 uninitBits = sr.u32();
        gs.zeroUninitializedVars = (uninitBits & 1u) != 0;
        gs.errorOnUninitializedArgs = (uninitBits & 2u) != 0;
        gs.author = sr.str();
        gs.version = sr.str();
        gs.lastChanged = sr.f64();
        gs.information = sr.str();
        gs.versionMajor = sr.u32();
        gs.versionMinor = sr.u32();
        gs.versionRelease = sr.u32();
        gs.versionBuild = sr.u32();
        gs.company = sr.str();
        gs.product = sr.str();
        gs.copyright = sr.str();
        gs.description = sr.str();
        if (sr.remaining() >= 8) {
            gs.buildTimestamp = sr.f64();
        }
    }

    // --- Triggers ---
    {
        (void)r.u32(); // ver 800
        const quint32 count = r.u32();
        for (quint32 i = 0; i < count; ++i) {
            const QByteArray blob = r.zlibBlock();
            Reader tr(blob, codec);
            if (!tr.b32()) {
                p.triggers.appendEmptySlot();
                continue;
            }
            (void)tr.u32(); // ver 800
            TriggerResource trig;
            trig.name = tr.str();
            reportLoad(QStringLiteral("triggers\\") + trig.name);
            trig.condition = tr.str();
            trig.momentKind = tr.i32();
            trig.constantName = tr.str();
            p.triggers.append(std::move(trig));
        }
        p.triggersTimestamp = r.f64();
    }

    // --- Constants ---
    {
        (void)r.u32(); // ver 800
        const quint32 count = r.u32();
        p.macros.reserve(static_cast<int>(count));
        for (quint32 i = 0; i < count; ++i) {
            MacroEntry m;
            m.name = r.str();
            m.value = r.str();
            p.macros.append(std::move(m));
        }
        p.constantsTimestamp = r.f64();
    }

    // --- Sounds ---
    {
        (void)r.u32(); // ver 800
        const quint32 count = r.u32();
        for (quint32 i = 0; i < count; ++i) {
            const QByteArray blob = r.zlibBlock();
            Reader br(blob, codec);
            if (!br.b32()) { p.sounds.appendEmptySlot(); continue; }
            SoundResource s;
            s.name = br.str();
            reportLoad(QStringLiteral("sounds\\") + s.name);
            s.lastChanged = br.f64();
            (void)br.u32(); // ver 800
            s.kind = br.i32();
            s.extension = br.str();
            s.origName = br.str();
            if (br.b32()) {
                s.data = br.lenBytes();
            }
            s.effects = br.i32();
            s.volume = br.f64();
            s.pan = br.f64();
            s.preload = br.b32();
            p.sounds.append(std::move(s));
        }
    }

    // --- Sprites ---
    {
        (void)r.u32(); // ver 800
        const quint32 count = r.u32();
        for (quint32 i = 0; i < count; ++i) {
            const QByteArray blob = r.zlibBlock();
            Reader br(blob, codec);
            if (!br.b32()) { p.sprites.appendEmptySlot(); continue; }
            SpriteResource s;
            s.name = br.str();
            reportLoad(QStringLiteral("sprites\\") + s.name);
            s.lastChanged = br.f64();
            (void)br.u32(); // ver 800
            s.originX = br.i32();
            s.originY = br.i32();
            const quint32 frameCount = br.u32();
            s.frames.reserve(static_cast<int>(frameCount));
            for (quint32 fi = 0; fi < frameCount; ++fi) {
                (void)br.u32(); // fver 800
                const quint32 fw = br.u32();
                const quint32 fh = br.u32();
                s.frames.append(readGm8Image(br, fw, fh));
            }
            s.colKind = br.i32();
            s.alphaTolerance = br.i32();
            s.separateMasks = br.b32();
            s.bboxMode = br.i32();
            s.bboxLeft = br.i32();
            s.bboxRight = br.i32();
            s.bboxBottom = br.i32();
            s.bboxTop = br.i32();
            p.sprites.append(std::move(s));
        }
    }

    // --- Backgrounds ---
    {
        (void)r.u32(); // ver 800
        const quint32 count = r.u32();
        for (quint32 i = 0; i < count; ++i) {
            const QByteArray blob = r.zlibBlock();
            Reader br(blob, codec);
            if (!br.b32()) { p.backgrounds.appendEmptySlot(); continue; }
            BackgroundResource bg;
            bg.name = br.str();
            reportLoad(QStringLiteral("backgrounds\\") + bg.name);
            bg.lastChanged = br.f64();
            (void)br.u32(); // ver 710
            bg.isTileset = br.b32();
            bg.tileWidth = br.i32();
            bg.tileHeight = br.i32();
            bg.tileHOffset = br.i32();
            bg.tileVOffset = br.i32();
            bg.tileHSep = br.i32();
            bg.tileVSep = br.i32();
            (void)br.u32(); // imgVer 800
            const quint32 bw = br.u32();
            const quint32 bh = br.u32();
            bg.image = readGm8Image(br, bw, bh);
            p.backgrounds.append(std::move(bg));
        }
    }

    // --- Paths ---
    {
        (void)r.u32(); // ver 800
        const quint32 count = r.u32();
        for (quint32 i = 0; i < count; ++i) {
            const QByteArray blob = r.zlibBlock();
            Reader br(blob, codec);
            if (!br.b32()) { p.paths.appendEmptySlot(); continue; }
            PathResource pt;
            pt.name = br.str();
            reportLoad(QStringLiteral("paths\\") + pt.name);
            pt.lastChanged = br.f64();
            (void)br.u32(); // ver 530
            pt.kind = br.i32();
            pt.closed = br.b32();
            pt.precision = br.i32();
            pt.backRoomIndex = br.i32();
            pt.hSnap = br.i32();
            pt.vSnap = br.i32();
            const quint32 pcnt = br.u32();
            pt.points.reserve(static_cast<int>(pcnt));
            for (quint32 pi = 0; pi < pcnt; ++pi) {
                PathPoint pp;
                pp.x = br.f64();
                pp.y = br.f64();
                pp.speed = br.f64();
                pt.points.append(pp);
            }
            p.paths.append(std::move(pt));
        }
    }

    // --- Scripts ---
    {
        (void)r.u32(); // ver 800
        const quint32 count = r.u32();
        for (quint32 i = 0; i < count; ++i) {
            const QByteArray blob = r.zlibBlock();
            Reader br(blob, codec);
            if (!br.b32()) { p.scripts.appendEmptySlot(); continue; }
            ScriptResource sc;
            sc.name = br.str();
            reportLoad(QStringLiteral("scripts\\") + sc.name);
            sc.lastChanged = br.f64();
            (void)br.u32(); // ver 800
            sc.code = br.str();
            p.scripts.append(std::move(sc));
        }
    }

    // --- Fonts ---
    {
        (void)r.u32(); // ver 800
        const quint32 count = r.u32();
        for (quint32 i = 0; i < count; ++i) {
            const QByteArray blob = r.zlibBlock();
            Reader br(blob, codec);
            if (!br.b32()) { p.fonts.appendEmptySlot(); continue; }
            FontResource f;
            f.name = br.str();
            reportLoad(QStringLiteral("fonts\\") + f.name);
            f.lastChanged = br.f64();
            (void)br.u32(); // ver 800
            f.fontName = br.str();
            f.size = br.i32();
            f.bold = br.b32();
            f.italic = br.b32();
            const quint32 rstartRaw = br.u32();
            const quint32 rendRaw = br.u32();

            int rangeStart = static_cast<int>(rstartRaw);
            if (isGm81) {
                rangeStart = static_cast<int>(rstartRaw & 0xFFFFu);
                f.charset = static_cast<int>((rstartRaw >> 16) & 0xFFu);
                const quint32 aaRaw = (rstartRaw >> 24) & 0xFFu;
                f.aa = (aaRaw == 0) ? 3 : static_cast<int>(aaRaw - 1);
            } else {
                f.charset = 1;
                f.aa = 3;
            }
            f.ranges = {{rangeStart, static_cast<int>(rendRaw)}};
            f.atlasDirty = true;
            p.fonts.append(std::move(f));
        }
    }

    // Deferred index-to-name resolution records for Timelines, Objects, Rooms
    struct PendingActionWho {
        bool isTimeline = false;
        int ownerSlot = 0;
        int listIdx = 0;
        int actIdx = 0;
        qint32 whoRaw = -1;
    };
    QVector<PendingActionWho> pendingWhos;

    // --- Timelines ---
    {
        (void)r.u32(); // ver 800
        const quint32 count = r.u32();
        for (quint32 i = 0; i < count; ++i) {
            const QByteArray blob = r.zlibBlock();
            Reader br(blob, codec);
            if (!br.b32()) { p.timelines.appendEmptySlot(); continue; }
            TimelineResource tl;
            tl.name = br.str();
            reportLoad(QStringLiteral("timelines\\") + tl.name);
            tl.lastChanged = br.f64();
            (void)br.u32(); // ver 500
            const quint32 mcnt = br.u32();
            tl.moments.reserve(static_cast<int>(mcnt));
            for (quint32 mi = 0; mi < mcnt; ++mi) {
                TimelineMoment m;
                m.step = br.i32();
                (void)br.u32(); // evVer 400
                const quint32 acnt = br.u32();
                m.actions.reserve(static_cast<int>(acnt));
                for (quint32 ai = 0; ai < acnt; ++ai) {
                    qint32 whoRaw = -1;
                    m.actions.append(readAction(br, whoRaw));
                    pendingWhos.append({true, static_cast<int>(i), static_cast<int>(mi), static_cast<int>(ai), whoRaw});
                }
                tl.moments.append(std::move(m));
            }
            p.timelines.append(std::move(tl));
        }
    }

    // --- Objects ---
    struct PendingObjRefs {
        int slot = 0;
        qint32 sprIdx = -1;
        qint32 parentIdx = -100;
        qint32 maskIdx = -1;
    };
    QVector<PendingObjRefs> pendingObjRefs;

    {
        (void)r.u32(); // ver 800
        const quint32 count = r.u32();
        for (quint32 i = 0; i < count; ++i) {
            const QByteArray blob = r.zlibBlock();
            Reader br(blob, codec);
            if (!br.b32()) { p.objects.appendEmptySlot(); continue; }
            ObjectResource obj;
            obj.name = br.str();
            reportLoad(QStringLiteral("objects\\") + obj.name);
            obj.lastChanged = br.f64();
            (void)br.u32(); // ver 430
            const qint32 sprIdx = br.i32();
            obj.solid = br.b32();
            obj.visible = br.b32();
            obj.depth = br.i32();
            obj.persistent = br.b32();
            const qint32 parentIdx = br.i32();
            const qint32 maskIdx = br.i32();
            pendingObjRefs.append({static_cast<int>(i), sprIdx, parentIdx, maskIdx});

            const quint32 maxEvType = br.u32();
            for (quint32 et = 0; et <= maxEvType; ++et) {
                while (br.ok()) {
                    const qint32 enumb = br.i32();
                    if (enumb == -1) {
                        break;
                    }
                    ObjectEvent ev;
                    ev.eventType = static_cast<int>(et);
                    ev.eventNumb = enumb;
                    (void)br.u32(); // evVer 400
                    const quint32 acnt = br.u32();
                    ev.actions.reserve(static_cast<int>(acnt));
                    const int evIdx = obj.events.size();
                    for (quint32 ai = 0; ai < acnt; ++ai) {
                        qint32 whoRaw = -1;
                        ev.actions.append(readAction(br, whoRaw));
                        pendingWhos.append({false, static_cast<int>(i), evIdx, static_cast<int>(ai), whoRaw});
                    }
                    obj.events.append(std::move(ev));
                }
            }
            p.objects.append(std::move(obj));
        }
    }

    // --- Rooms ---
    struct PendingRoomRefs {
        int slot = 0;
        qint32 bgIdx[8];
        qint32 viewFollowIdx[8];
        QVector<qint32> instObjIdx;
        QVector<qint32> tileBgIdx;
    };
    QVector<PendingRoomRefs> pendingRoomRefs;

    {
        (void)r.u32(); // ver 800
        const quint32 count = r.u32();
        for (quint32 i = 0; i < count; ++i) {
            const QByteArray blob = r.zlibBlock();
            Reader br(blob, codec);
            if (!br.b32()) { p.rooms.appendEmptySlot(); continue; }
            RoomResource rm;
            PendingRoomRefs refs;
            refs.slot = static_cast<int>(i);
            for (int k = 0; k < 8; ++k) { refs.bgIdx[k] = -1; refs.viewFollowIdx[k] = -1; }

            rm.name = br.str();
            reportLoad(QStringLiteral("rooms\\") + rm.name);
            rm.lastChanged = br.f64();
            (void)br.u32(); // ver 541
            rm.caption = br.str();
            rm.width = br.i32();
            rm.height = br.i32();
            rm.hSnap = br.i32();
            rm.vSnap = br.i32();
            rm.isometric = br.b32();
            rm.speed = br.i32();
            rm.persistent = br.b32();
            rm.bgColor = br.u32();
            const quint32 bgFlags = br.u32();
            rm.showBgColor = (bgFlags & 1u) != 0;
            rm.clearViewBackground = (bgFlags & 2u) == 0;
            rm.creationCode = br.str();

            const quint32 bgCnt = br.u32();
            for (quint32 bi = 0; bi < bgCnt; ++bi) {
                RoomBackground bg;
                bg.visible = br.b32();
                bg.foreground = br.b32();
                const qint32 bidx = br.i32();
                bg.x = br.i32();
                bg.y = br.i32();
                bg.tileH = br.b32();
                bg.tileV = br.b32();
                bg.hSpeed = br.i32();
                bg.vSpeed = br.i32();
                bg.stretch = br.b32();
                if (bi < 8) {
                    rm.backgrounds[bi] = bg;
                    refs.bgIdx[bi] = bidx;
                }
            }

            rm.enableViews = br.b32();
            const quint32 viewCnt = br.u32();
            for (quint32 vi = 0; vi < viewCnt; ++vi) {
                RoomView v;
                v.visible = br.b32();
                v.xView = br.i32();
                v.yView = br.i32();
                v.wView = br.i32();
                v.hView = br.i32();
                v.xPort = br.i32();
                v.yPort = br.i32();
                v.wPort = br.i32();
                v.hPort = br.i32();
                v.hBorder = br.i32();
                v.vBorder = br.i32();
                v.hSpeed = br.i32();
                v.vSpeed = br.i32();
                const qint32 fidx = br.i32();
                if (vi < 8) {
                    rm.views[vi] = v;
                    refs.viewFollowIdx[vi] = fidx;
                }
            }

            const quint32 instCnt = br.u32();
            rm.instances.reserve(static_cast<int>(instCnt));
            refs.instObjIdx.reserve(static_cast<int>(instCnt));
            for (quint32 ii = 0; ii < instCnt; ++ii) {
                RoomInstance inst;
                inst.x = br.i32();
                inst.y = br.i32();
                const qint32 oidx = br.i32();
                inst.id = br.u32();
                inst.name = QStringLiteral("inst_%1").arg(inst.id, 8, 16, QLatin1Char('0')).toUpper();
                inst.creationCode = br.str();
                inst.locked = br.b32();
                rm.instances.append(std::move(inst));
                refs.instObjIdx.append(oidx);
            }

            const quint32 tileCnt = br.u32();
            rm.tiles.reserve(static_cast<int>(tileCnt));
            refs.tileBgIdx.reserve(static_cast<int>(tileCnt));
            for (quint32 ti = 0; ti < tileCnt; ++ti) {
                RoomTile tile;
                tile.x = br.i32();
                tile.y = br.i32();
                const qint32 bidx = br.i32();
                tile.xo = br.i32();
                tile.yo = br.i32();
                tile.w = br.i32();
                tile.h = br.i32();
                tile.depth = br.i32();
                tile.id = br.u32();
                tile.name = QStringLiteral("tile_%1").arg(tile.id, 8, 16, QLatin1Char('0')).toUpper();
                tile.locked = br.b32();
                rm.tiles.append(std::move(tile));
                refs.tileBgIdx.append(bidx);
            }

            auto& ms = rm.makerSettings;
            ms.isSet = br.b32();
            ms.editorWidth = br.i32();
            ms.editorHeight = br.i32();
            ms.showGrid = br.b32();
            ms.showObjects = br.b32();
            ms.showTiles = br.b32();
            ms.showBackgrounds = br.b32();
            ms.showForegrounds = br.b32();
            ms.showViews = br.b32();
            ms.deleteUnderlyingObjects = br.b32();
            ms.deleteUnderlyingTiles = br.b32();
            ms.currentTab = br.i32();
            ms.scrollX = br.i32();
            ms.scrollY = br.i32();

            p.rooms.append(std::move(rm));
            pendingRoomRefs.append(std::move(refs));
        }
    }

    // --- Resolve cross-resource slot indices into canonical names ---
    for (int i = 0; i < p.paths.slotCount(); ++i) {
        if (auto* pt = p.paths.atSlot(i)) {
            if (pt->backRoomIndex >= 0) {
                if (const auto* rm = p.rooms.atSlot(pt->backRoomIndex)) {
                    pt->backRoomName = rm->name;
                }
            }
        }
    }

    for (const auto& ref : pendingObjRefs) {
        if (auto* obj = p.objects.atSlot(ref.slot)) {
            if (ref.sprIdx >= 0) {
                if (const auto* s = p.sprites.atSlot(ref.sprIdx)) obj->spriteName = s->name;
            }
            if (ref.parentIdx >= 0) {
                if (const auto* par = p.objects.atSlot(ref.parentIdx)) obj->parentName = par->name;
            }
            if (ref.maskIdx >= 0) {
                if (const auto* m = p.sprites.atSlot(ref.maskIdx)) obj->maskName = m->name;
            }
            for (ObjectEvent& ev : obj->events) {
                if (ev.eventType == 4 && ev.eventNumb >= 0) {
                    if (const auto* col = p.objects.atSlot(ev.eventNumb)) {
                        ev.eventObjName = col->name;
                    }
                } else if (ev.eventType == 11 && ev.eventNumb >= 0) {
                    if (const auto* tr = p.triggers.atSlot(ev.eventNumb)) {
                        ev.triggerName = tr->name;
                    }
                }
            }
        }
    }

    for (const auto& pw : pendingWhos) {
        if (pw.isTimeline) {
            if (auto* tl = p.timelines.atSlot(pw.ownerSlot)) {
                resolveActionIndicesToNames(p, tl->moments[pw.listIdx].actions[pw.actIdx], pw.whoRaw);
            }
        } else {
            if (auto* obj = p.objects.atSlot(pw.ownerSlot)) {
                resolveActionIndicesToNames(p, obj->events[pw.listIdx].actions[pw.actIdx], pw.whoRaw);
            }
        }
    }

    for (const auto& ref : pendingRoomRefs) {
        if (auto* rm = p.rooms.atSlot(ref.slot)) {
            for (int k = 0; k < 8; ++k) {
                if (ref.bgIdx[k] >= 0) {
                    if (const auto* bg = p.backgrounds.atSlot(ref.bgIdx[k])) {
                        rm->backgrounds[k].bgName = bg->name;
                    }
                }
                if (ref.viewFollowIdx[k] >= 0) {
                    if (const auto* obj = p.objects.atSlot(ref.viewFollowIdx[k])) {
                        rm->views[k].followObjName = obj->name;
                    }
                }
            }
            for (int ii = 0; ii < ref.instObjIdx.size(); ++ii) {
                if (const auto* obj = p.objects.atSlot(ref.instObjIdx[ii])) {
                    rm->instances[ii].objName = obj->name;
                }
            }
            for (int ti = 0; ti < ref.tileBgIdx.size(); ++ti) {
                if (const auto* bg = p.backgrounds.atSlot(ref.tileBgIdx[ti])) {
                    rm->tiles[ti].bgName = bg->name;
                }
            }
        }
    }

    // --- Post-resource sections ---
    p.lastInstanceId = r.u32();
    p.lastTileId = r.u32();

    // Includes
    {
        (void)r.u32(); // ver 800
        const quint32 count = r.u32();
        p.includedFiles.reserve(static_cast<int>(count));
        for (quint32 i = 0; i < count; ++i) {
            const QByteArray blob = r.zlibBlock();
            Reader ir(blob, codec);
            IncludedFileResource inc;
            inc.lastChanged = ir.f64();
            (void)ir.u32(); // ver 800
            inc.name = ir.str();
            reportLoad(QStringLiteral("datafiles\\") + inc.name);
            inc.filePath = ir.str();
            inc.origName = inc.name;
            inc.isOriginal = ir.b32();
            inc.size = ir.u32();
            inc.store = ir.b32();
            if (inc.store) {
                inc.data = ir.lenBytes();
            }
            inc.exportAction = ir.i32();
            inc.exportDir = ir.str();
            inc.overwrite = ir.b32();
            inc.freeData = ir.b32();
            inc.removeEnd = ir.b32();
            inc.configCopyToMask.insert(QStringLiteral("Default"), -1);
            p.includedFiles.append(std::move(inc));
        }
    }

    // Extension Packages
    {
        (void)r.u32(); // ver 700
        const quint32 count = r.u32();
        for (quint32 i = 0; i < count; ++i) {
            p.gm8ExtensionPackages.append(r.str());
        }
    }

    // Game Information
    {
        (void)r.u32(); // ver 800
        const QByteArray blob = r.zlibBlock();
        Reader gr(blob, codec);
        p.gameInfo.bgColor = gr.u32();
        p.gameInfo.newWindow = gr.b32();
        p.gameInfo.caption = gr.str();
        p.gameInfo.left = gr.i32();
        p.gameInfo.top = gr.i32();
        p.gameInfo.width = gr.i32();
        p.gameInfo.height = gr.i32();
        p.gameInfo.border = gr.b32();
        p.gameInfo.resizable = gr.b32();
        p.gameInfo.onTop = gr.b32();
        p.gameInfo.freezeGame = gr.b32();
        p.gameInfo.lastChanged = gr.f64();
        p.gameInfo.rtfText = gr.str();
    }

    // Library Creation Codes
    {
        (void)r.u32(); // ver 500
        const quint32 count = r.u32();
        for (quint32 i = 0; i < count; ++i) {
            p.libCreationCodes.append(r.str());
        }
    }

    // Room Execution Order
    {
        (void)r.u32(); // ver 700
        const quint32 count = r.u32();
        p.roomOrder.clear();
        p.roomOrder.reserve(static_cast<int>(count));
        for (quint32 i = 0; i < count; ++i) {
            p.roomOrder.append(r.i32());
        }
    }

    // Resource Tree (12 fixed roots)
    for (int ti = 0; ti < 12 && r.ok() && r.remaining() > 0; ++ti) {
        quint32 groupId = 0;
        ResourceTreeNode root = readTreeNode(r, p, groupId);
        for (const auto& spec : kGmkTreeRoots) {
            if (spec.groupId == groupId && spec.status == 1) {
                p.trees.insert(spec.category, std::move(root));
                break;
            }
        }
    }

    if (!r.ok()) {
        res.errorMessage = QStringLiteral("Binary parse error reading %1 (corrupt or truncated stream).").arg(path);
        return res;
    }

    p.synchronizeTreesAndOrders();
    p.dirty = false;
    p.dirtyState.clearAllClean();
    outProject = std::move(p);
    res.ok = true;
    return res;
}

ProjectIoResult GmkBackend::save(const QString& path, const Project& project, const ProjectIoOptions& options) {
    ProjectIoResult res;
    const bool isGm81 = path.toLower().endsWith(QStringLiteral(".gm81")) ||
                        options.targetDialect == ProjectDialect::GM81;
    const GmkTextCodec codec(isGm81, options.gmkLegacyEncoding);
    Writer w(codec);

    res.warnings = project.collectConversionWarnings(isGm81 ? ProjectDialect::GM81 : ProjectDialect::GM80);

    const int totalItems = qMax(1,
        1 +
        project.triggers.activeCount() +
        project.sounds.activeCount() +
        project.sprites.activeCount() +
        project.backgrounds.activeCount() +
        project.paths.activeCount() +
        project.scripts.activeCount() +
        project.fonts.activeCount() +
        project.timelines.activeCount() +
        project.objects.activeCount() +
        project.rooms.activeCount() +
        project.includedFiles.size() + 1);
    int doneItems = 0;
    auto reportSave = [&](const QString& label) {
        if (!options.onProgress) return;
        const int pct = qBound(0, (doneItems * 100) / totalItems, 100);
        options.onProgress(pct, label);
        ++doneItems;
    };

    // Header
    w.u32(kGmkMagic);
    w.u32(isGm81 ? 810u : 800u);
    w.u32(project.gameId);
    QByteArray guid = project.guid;
    if (guid.size() != 16) {
        guid.resize(16);
    }
    w.bytes(guid);

    // Settings
    reportSave(QStringLiteral("settings"));
    {
        w.u32(800);
        Writer sw(codec);
        const auto& gs = project.gm8Settings;
        sw.b32(gs.fullscreen);
        sw.b32(gs.interpolatePixels);
        sw.b32(gs.dontDrawBorder);
        sw.b32(gs.displayCursor);
        sw.i32(gs.scaling);
        sw.b32(gs.allowResize);
        sw.b32(gs.alwaysOnTop);
        sw.u32(gs.clearColor);
        sw.b32(gs.setResolution);
        sw.i32(gs.colorDepth);
        sw.i32(gs.resolution);
        sw.i32(gs.frequency);
        sw.b32(gs.dontShowButtons);
        quint32 vsyncFlags = gs.vsync ? 1u : 0u;
        if (gs.swapCreationEvents) {
            vsyncFlags |= 0x80000000u;
        }
        sw.u32(vsyncFlags);
        sw.b32(gs.disableScreensaver);
        sw.b32(gs.f4FullscreenToggle);
        sw.b32(gs.f1HelpMenu);
        sw.b32(gs.escCloseGame);
        sw.b32(gs.f5SaveF6Load);
        sw.b32(gs.f9Screenshot);
        sw.b32(gs.treatCloseAsEsc);
        sw.i32(gs.priority);
        sw.b32(gs.freezeOnLoseFocus);
        sw.i32(gs.loadingBarMode);
        if (gs.loadingBarMode == 2) {
            sw.b32(!gs.loadingBarBackPng.isEmpty());
            if (!gs.loadingBarBackPng.isEmpty()) sw.lenBytes(gs.loadingBarBackPng);
            sw.b32(!gs.loadingBarFrontPng.isEmpty());
            if (!gs.loadingBarFrontPng.isEmpty()) sw.lenBytes(gs.loadingBarFrontPng);
        }
        sw.b32(gs.customLoadImage && !gs.loadImageBytes.isEmpty());
        if (gs.customLoadImage && !gs.loadImageBytes.isEmpty()) {
            sw.lenBytes(gs.loadImageBytes);
        }
        sw.b32(gs.loadTransparent);
        sw.i32(gs.loadAlpha);
        sw.b32(gs.scaleProgressBar);
        sw.lenBytes(gs.iconBytes);
        sw.b32(gs.showErrorMessages);
        sw.b32(gs.logErrors);
        sw.b32(gs.alwaysAbort);
        quint32 uninitBits = 0;
        if (gs.zeroUninitializedVars) uninitBits |= 1u;
        if (gs.errorOnUninitializedArgs) uninitBits |= 2u;
        sw.u32(uninitBits);
        sw.str(gs.author);
        sw.str(gs.version);
        sw.f64(gs.lastChanged);
        sw.str(gs.information);
        sw.u32(gs.versionMajor);
        sw.u32(gs.versionMinor);
        sw.u32(gs.versionRelease);
        sw.u32(gs.versionBuild);
        sw.str(gs.company);
        sw.str(gs.product);
        sw.str(gs.copyright);
        sw.str(gs.description);
        sw.f64(gs.buildTimestamp);
        w.zlibBlock(sw.data());
    }

    // Triggers
    {
        w.u32(800);
        w.u32(static_cast<quint32>(project.triggers.slotCount()));
        for (int i = 0; i < project.triggers.slotCount(); ++i) {
            Writer tw(codec);
            if (const auto* t = project.triggers.atSlot(i)) {
                reportSave(QStringLiteral("triggers\\") + t->name);
                tw.u32(1);
                tw.u32(800);
                tw.str(t->name);
                tw.str(t->condition);
                tw.i32(t->momentKind);
                tw.str(t->constantName);
            } else {
                tw.u32(0);
            }
            w.zlibBlock(tw.data());
        }
        w.f64(project.triggersTimestamp);
    }

    // Constants
    {
        w.u32(800);
        w.u32(static_cast<quint32>(project.macros.size()));
        for (const auto& m : project.macros) {
            w.str(m.name);
            w.str(m.value);
        }
        w.f64(project.constantsTimestamp);
    }

    // Sounds
    {
        w.u32(800);
        w.u32(static_cast<quint32>(project.sounds.slotCount()));
        for (int i = 0; i < project.sounds.slotCount(); ++i) {
            Writer bw(codec);
            if (const auto* s = project.sounds.atSlot(i)) {
                reportSave(QStringLiteral("sounds\\") + s->name);
                bw.u32(1);
                bw.str(s->name);
                bw.f64(s->lastChanged);
                bw.u32(800);
                bw.i32(s->kind);
                bw.str(s->extension);
                bw.str(s->origName);
                bw.b32(!s->data.isEmpty());
                if (!s->data.isEmpty()) bw.lenBytes(s->data);
                bw.i32(s->effects);
                bw.f64(s->volume);
                bw.f64(s->pan);
                bw.b32(s->preload);
            } else {
                bw.u32(0);
            }
            w.zlibBlock(bw.data());
        }
    }

    // Sprites
    {
        w.u32(800);
        w.u32(static_cast<quint32>(project.sprites.slotCount()));
        for (int i = 0; i < project.sprites.slotCount(); ++i) {
            Writer bw(codec);
            if (const auto* s = project.sprites.atSlot(i)) {
                reportSave(QStringLiteral("sprites\\") + s->name);
                bw.u32(1);
                bw.str(s->name);
                bw.f64(s->lastChanged);
                bw.u32(800);
                bw.i32(s->originX);
                bw.i32(s->originY);
                bw.u32(static_cast<quint32>(s->frames.size()));
                for (const QImage& f : s->frames) {
                    bw.u32(800);
                    writeGm8Image(bw, f);
                }
                bw.i32(s->colKind);
                bw.i32(s->alphaTolerance);
                bw.b32(s->separateMasks);
                bw.i32(s->bboxMode);
                bw.i32(s->bboxLeft);
                bw.i32(s->bboxRight);
                bw.i32(s->bboxBottom);
                bw.i32(s->bboxTop);
            } else {
                bw.u32(0);
            }
            w.zlibBlock(bw.data());
        }
    }

    // Backgrounds
    {
        w.u32(800);
        w.u32(static_cast<quint32>(project.backgrounds.slotCount()));
        for (int i = 0; i < project.backgrounds.slotCount(); ++i) {
            Writer bw(codec);
            if (const auto* bg = project.backgrounds.atSlot(i)) {
                reportSave(QStringLiteral("backgrounds\\") + bg->name);
                bw.u32(1);
                bw.str(bg->name);
                bw.f64(bg->lastChanged);
                bw.u32(710);
                bw.b32(bg->isTileset);
                bw.i32(bg->tileWidth);
                bw.i32(bg->tileHeight);
                bw.i32(bg->tileHOffset);
                bw.i32(bg->tileVOffset);
                bw.i32(bg->tileHSep);
                bw.i32(bg->tileVSep);
                bw.u32(800);
                writeGm8Image(bw, bg->image);
            } else {
                bw.u32(0);
            }
            w.zlibBlock(bw.data());
        }
    }

    // Paths
    {
        w.u32(800);
        w.u32(static_cast<quint32>(project.paths.slotCount()));
        for (int i = 0; i < project.paths.slotCount(); ++i) {
            Writer bw(codec);
            if (const auto* pt = project.paths.atSlot(i)) {
                reportSave(QStringLiteral("paths\\") + pt->name);
                bw.u32(1);
                bw.str(pt->name);
                bw.f64(pt->lastChanged);
                bw.u32(530);
                bw.i32(pt->kind);
                bw.b32(pt->closed);
                bw.i32(pt->precision);
                const int rmIdx = pt->backRoomName.isEmpty()
                                      ? pt->backRoomIndex
                                      : project.rooms.indexOfName(pt->backRoomName);
                bw.i32(rmIdx);
                bw.i32(pt->hSnap);
                bw.i32(pt->vSnap);
                bw.u32(static_cast<quint32>(pt->points.size()));
                for (const auto& pp : pt->points) {
                    bw.f64(pp.x);
                    bw.f64(pp.y);
                    bw.f64(pp.speed);
                }
            } else {
                bw.u32(0);
            }
            w.zlibBlock(bw.data());
        }
    }

    // Scripts
    {
        w.u32(800);
        w.u32(static_cast<quint32>(project.scripts.slotCount()));
        for (int i = 0; i < project.scripts.slotCount(); ++i) {
            Writer bw(codec);
            if (const auto* sc = project.scripts.atSlot(i)) {
                reportSave(QStringLiteral("scripts\\") + sc->name);
                bw.u32(1);
                bw.str(sc->name);
                bw.f64(sc->lastChanged);
                bw.u32(800);
                bw.str(sc->code);
            } else {
                bw.u32(0);
            }
            w.zlibBlock(bw.data());
        }
    }

    // Fonts
    {
        w.u32(800);
        w.u32(static_cast<quint32>(project.fonts.slotCount()));
        for (int i = 0; i < project.fonts.slotCount(); ++i) {
            Writer bw(codec);
            if (const auto* f = project.fonts.atSlot(i)) {
                reportSave(QStringLiteral("fonts\\") + f->name);
                bw.u32(1);
                bw.str(f->name);
                bw.f64(f->lastChanged);
                bw.u32(800);
                bw.str(f->fontName);
                bw.i32(f->size);
                bw.b32(f->bold);
                bw.b32(f->italic);
                const int rStart = f->ranges.isEmpty() ? 32 : f->ranges.first().start;
                const int rEnd = f->ranges.isEmpty() ? 127 : f->ranges.first().end;
                quint32 packedStart = static_cast<quint32>(rStart & 0xFFFF);
                if (isGm81) {
                    const quint32 aaEnc = static_cast<quint32>(qBound(0, f->aa, 3) + 1);
                    packedStart |= (static_cast<quint32>(f->charset & 0xFF) << 16);
                    packedStart |= (aaEnc << 24);
                }
                bw.u32(packedStart);
                bw.u32(static_cast<quint32>(rEnd));
            } else {
                bw.u32(0);
            }
            w.zlibBlock(bw.data());
        }
    }

    // Timelines
    {
        w.u32(800);
        w.u32(static_cast<quint32>(project.timelines.slotCount()));
        for (int i = 0; i < project.timelines.slotCount(); ++i) {
            Writer bw(codec);
            if (const auto* tl = project.timelines.atSlot(i)) {
                reportSave(QStringLiteral("timelines\\") + tl->name);
                bw.u32(1);
                bw.str(tl->name);
                bw.f64(tl->lastChanged);
                bw.u32(500);
                bw.u32(static_cast<quint32>(tl->moments.size()));
                for (const auto& m : tl->moments) {
                    bw.i32(m.step);
                    bw.u32(400);
                    bw.u32(static_cast<quint32>(m.actions.size()));
                    for (const auto& act : m.actions) {
                        writeAction(bw, project, act);
                    }
                }
            } else {
                bw.u32(0);
            }
            w.zlibBlock(bw.data());
        }
    }

    // Objects
    {
        w.u32(800);
        w.u32(static_cast<quint32>(project.objects.slotCount()));
        for (int i = 0; i < project.objects.slotCount(); ++i) {
            Writer bw(codec);
            if (const auto* obj = project.objects.atSlot(i)) {
                reportSave(QStringLiteral("objects\\") + obj->name);
                bw.u32(1);
                bw.str(obj->name);
                bw.f64(obj->lastChanged);
                bw.u32(430);
                bw.i32(obj->spriteName.isEmpty() ? -1 : project.sprites.indexOfName(obj->spriteName));
                bw.b32(obj->solid);
                bw.b32(obj->visible);
                bw.i32(obj->depth);
                bw.b32(obj->persistent);
                const int parIdx = obj->parentName.isEmpty() ? -100 : project.objects.indexOfName(obj->parentName);
                bw.i32(parIdx < 0 ? -100 : parIdx);
                bw.i32(obj->maskName.isEmpty() ? -1 : project.sprites.indexOfName(obj->maskName));

                bw.u32(11); // Event types 0..11
                for (int et = 0; et <= 11; ++et) {
                    for (const auto& ev : obj->events) {
                        if (ev.eventType != et) {
                            continue;
                        }
                        int enumb = ev.eventNumb;
                        if (et == 4) {
                            enumb = project.objects.indexOfName(ev.eventObjName);
                            if (enumb < 0) continue;
                        } else if (et == 11) {
                            enumb = project.triggers.indexOfName(ev.triggerName);
                            if (enumb < 0) continue;
                        }
                        bw.i32(enumb);
                        bw.u32(400);
                        bw.u32(static_cast<quint32>(ev.actions.size()));
                        for (const auto& act : ev.actions) {
                            writeAction(bw, project, act);
                        }
                    }
                    bw.i32(-1); // End of event type list
                }
            } else {
                bw.u32(0);
            }
            w.zlibBlock(bw.data());
        }
    }

    // Rooms
    {
        w.u32(800);
        w.u32(static_cast<quint32>(project.rooms.slotCount()));
        for (int i = 0; i < project.rooms.slotCount(); ++i) {
            Writer bw(codec);
            if (const auto* rm = project.rooms.atSlot(i)) {
                reportSave(QStringLiteral("rooms\\") + rm->name);
                bw.u32(1);
                bw.str(rm->name);
                bw.f64(rm->lastChanged);
                bw.u32(541);
                bw.str(rm->caption);
                bw.i32(rm->width);
                bw.i32(rm->height);
                bw.i32(rm->hSnap);
                bw.i32(rm->vSnap);
                bw.b32(rm->isometric);
                bw.i32(rm->speed);
                bw.b32(rm->persistent);
                bw.u32(rm->bgColor);
                quint32 bgFlags = rm->showBgColor ? 1u : 0u;
                if (!rm->clearViewBackground) {
                    bgFlags |= 2u;
                }
                bw.u32(bgFlags);
                bw.str(rm->creationCode);

                bw.u32(8);
                for (int bi = 0; bi < 8; ++bi) {
                    const auto& bg = rm->backgrounds[bi];
                    bw.b32(bg.visible);
                    bw.b32(bg.foreground);
                    bw.i32(bg.bgName.isEmpty() ? -1 : project.backgrounds.indexOfName(bg.bgName));
                    bw.i32(bg.x);
                    bw.i32(bg.y);
                    bw.b32(bg.tileH);
                    bw.b32(bg.tileV);
                    bw.i32(bg.hSpeed);
                    bw.i32(bg.vSpeed);
                    bw.b32(bg.stretch);
                }

                bw.b32(rm->enableViews);
                bw.u32(8);
                for (int vi = 0; vi < 8; ++vi) {
                    const auto& v = rm->views[vi];
                    bw.b32(v.visible);
                    bw.i32(v.xView);
                    bw.i32(v.yView);
                    bw.i32(v.wView);
                    bw.i32(v.hView);
                    bw.i32(v.xPort);
                    bw.i32(v.yPort);
                    bw.i32(v.wPort);
                    bw.i32(v.hPort);
                    bw.i32(v.hBorder);
                    bw.i32(v.vBorder);
                    bw.i32(v.hSpeed);
                    bw.i32(v.vSpeed);
                    bw.i32(v.followObjName.isEmpty() ? -1 : project.objects.indexOfName(v.followObjName));
                }

                bw.u32(static_cast<quint32>(rm->instances.size()));
                for (const auto& inst : rm->instances) {
                    bw.i32(inst.x);
                    bw.i32(inst.y);
                    bw.i32(project.objects.indexOfName(inst.objName));
                    bw.u32(inst.id);
                    bw.str(inst.creationCode);
                    bw.b32(inst.locked);
                }

                bw.u32(static_cast<quint32>(rm->tiles.size()));
                for (const auto& tile : rm->tiles) {
                    bw.i32(tile.x);
                    bw.i32(tile.y);
                    bw.i32(project.backgrounds.indexOfName(tile.bgName));
                    bw.i32(tile.xo);
                    bw.i32(tile.yo);
                    bw.i32(tile.w);
                    bw.i32(tile.h);
                    bw.i32(tile.depth);
                    bw.u32(tile.id);
                    bw.b32(tile.locked);
                }

                const auto& ms = rm->makerSettings;
                bw.b32(ms.isSet);
                bw.i32(ms.editorWidth);
                bw.i32(ms.editorHeight);
                bw.b32(ms.showGrid);
                bw.b32(ms.showObjects);
                bw.b32(ms.showTiles);
                bw.b32(ms.showBackgrounds);
                bw.b32(ms.showForegrounds);
                bw.b32(ms.showViews);
                bw.b32(ms.deleteUnderlyingObjects);
                bw.b32(ms.deleteUnderlyingTiles);
                bw.i32(ms.currentTab);
                bw.i32(ms.scrollX);
                bw.i32(ms.scrollY);
            } else {
                bw.u32(0);
            }
            w.zlibBlock(bw.data());
        }
    }

    w.u32(project.lastInstanceId);
    w.u32(project.lastTileId);

    // Includes
    {
        w.u32(800);
        w.u32(static_cast<quint32>(project.includedFiles.size()));
        for (const auto& inc : project.includedFiles) {
            reportSave(QStringLiteral("datafiles\\") + inc.name);
            Writer iw(codec);
            iw.f64(inc.lastChanged);
            iw.u32(800);
            iw.str(inc.name);
            iw.str(inc.filePath.isEmpty() ? inc.name : inc.filePath);
            iw.b32(inc.isOriginal);
            iw.u32(inc.data.isEmpty() ? inc.size : static_cast<quint32>(inc.data.size()));
            iw.b32(inc.store && !inc.data.isEmpty());
            if (inc.store && !inc.data.isEmpty()) {
                iw.lenBytes(inc.data);
            }
            iw.i32(inc.exportAction);
            iw.str(inc.exportDir);
            iw.b32(inc.overwrite);
            iw.b32(inc.freeData);
            iw.b32(inc.removeEnd);
            w.zlibBlock(iw.data());
        }
    }

    // Extension packages
    {
        QStringList pkgs = project.gm8ExtensionPackages;
        if (pkgs.isEmpty() && !project.gmsExtensions.isEmpty()) {
            for (const auto& e : project.gmsExtensions) {
                pkgs.append(e.name);
            }
        }
        w.u32(700);
        w.u32(static_cast<quint32>(pkgs.size()));
        for (const QString& pkg : pkgs) {
            w.str(pkg);
        }
    }

    // Game Information
    {
        w.u32(800);
        Writer gw(codec);
        const auto& gi = project.gameInfo;
        gw.u32(gi.bgColor);
        gw.b32(gi.newWindow);
        gw.str(gi.caption);
        gw.i32(gi.left);
        gw.i32(gi.top);
        gw.i32(gi.width);
        gw.i32(gi.height);
        gw.b32(gi.border);
        gw.b32(gi.resizable);
        gw.b32(gi.onTop);
        gw.b32(gi.freezeGame);
        gw.f64(gi.lastChanged);
        gw.str(gi.rtfText);
        w.zlibBlock(gw.data());
    }

    // Library Creation Codes
    {
        w.u32(500);
        w.u32(static_cast<quint32>(project.libCreationCodes.size()));
        for (const QString& c : project.libCreationCodes) {
            w.str(c);
        }
    }

    // Room Execution Order
    {
        QVector<int> order = project.roomOrder;
        if (order.isEmpty()) {
            for (int i = 0; i < project.rooms.slotCount(); ++i) {
                if (project.rooms.hasSlot(i)) order.append(i);
            }
        }
        w.u32(700);
        w.u32(static_cast<quint32>(order.size()));
        for (int idx : order) {
            w.i32(idx);
        }
    }

    // Resource Tree (12 fixed roots)
    for (const auto& spec : kGmkTreeRoots) {
        w.u32(spec.status);
        w.u32(spec.groupId);
        w.u32(0);
        const auto* tree = project.findCategoryTree(spec.category);
        if (spec.status == 1) {
            w.str(QString::fromLatin1(spec.defaultName));
            if (tree) {
                writeTreeChildren(w, project, spec.groupId, tree->children);
            } else {
                w.u32(0);
            }
        } else {
            w.str(QString::fromLatin1(spec.defaultName));
            w.u32(0);
        }
    }

    // Atomic file write via QSaveFile
    reportSave(QFileInfo(path).fileName());
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) {
        res.errorMessage = QStringLiteral("Unable to write file: %1").arg(path);
        return res;
    }
    if (out.write(w.data()) != w.data().size() || !out.commit()) {
        res.errorMessage = QStringLiteral("Failed committing saved file: %1").arg(path);
        return res;
    }

    if (options.onProgress) {
        options.onProgress(100, QFileInfo(path).fileName());
    }

    res.ok = true;
    return res;
}

} // namespace gmide

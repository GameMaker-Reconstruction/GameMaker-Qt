#include "core/Gm8ExtensionManager.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QSet>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <cstring>

namespace gmide {

namespace {

// ============================================================================
// Exact GM 8.1 CStream.Encrypt / Decrypt permutation tables (sub_52F48C)
// Used by .gex packages (offset 13) and .dat extension payloads (offset 5).
// ============================================================================
struct GexCipherTables {
    std::array<uint8_t, 256> enc{};
    std::array<uint8_t, 256> dec{};
};

GexCipherTables makeGexCipherTables(int32_t seed) {
    int32_t a = (seed % 250) + 6;
    if (a < 0) a += 256;
    int32_t b = seed / 250;
    if (b < 0) b += 256;

    GexCipherTables t;
    for (int i = 0; i < 256; ++i) {
        t.enc[static_cast<size_t>(i)] = static_cast<uint8_t>(i);
        t.dec[static_cast<size_t>(i)] = static_cast<uint8_t>(i);
    }
    for (int i = 1; i <= 10000; ++i) {
        const int idx = ((b + a * i) % 254) + 1;
        std::swap(t.enc[static_cast<size_t>(idx)], t.enc[static_cast<size_t>(idx + 1)]);
    }
    for (int i = 1; i < 256; ++i) {
        t.dec[t.enc[static_cast<size_t>(i)]] = static_cast<uint8_t>(i);
    }
    return t;
}

void applyTableInPlace(QByteArray& buf, int startOffset, const std::array<uint8_t, 256>& table) {
    if (startOffset < 0 || startOffset >= buf.size()) return;
    auto* p = reinterpret_cast<uint8_t*>(buf.data());
    for (int i = startOffset; i < buf.size(); ++i) {
        p[i] = table[p[i]];
    }
}

QByteArray zlibDecompressRaw(const QByteArray& compressed, bool* okOut = nullptr) {
    if (compressed.isEmpty()) {
        if (okOut) *okOut = true;
        return {};
    }
    const quint32 hint = static_cast<quint32>(qMax<qint64>(static_cast<qint64>(compressed.size()) * 4, 4096));
    QByteArray wrapped;
    wrapped.resize(4 + compressed.size());
    qToBigEndian(hint, reinterpret_cast<uchar*>(wrapped.data()));
    std::memcpy(wrapped.data() + 4, compressed.constData(), static_cast<size_t>(compressed.size()));
    const QByteArray out = qUncompress(wrapped);
    if (okOut) {
        *okOut = !out.isEmpty() || compressed.size() <= 16;
    }
    return out;
}

bool writeBinaryAtomic(const QString& path, const QByteArray& bytes, QString* errOut) {
    const QFileInfo fi(path);
    if (!QDir().mkpath(fi.absolutePath())) {
        if (errOut) *errOut = QStringLiteral("Unable to create directory: %1").arg(fi.absolutePath());
        return false;
    }
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (errOut) *errOut = QStringLiteral("Unable to open file for writing: %1").arg(path);
        return false;
    }
    if (f.write(bytes) != bytes.size() || !f.commit()) {
        if (errOut) *errOut = QStringLiteral("Failed writing file: %1").arg(path);
        return false;
    }
    return true;
}

bool copyFileOverwrite(const QString& src, const QString& dst, QString* errOut) {
    if (QFileInfo(src).canonicalFilePath() == QFileInfo(dst).canonicalFilePath() && QFileInfo::exists(dst)) {
        return true;
    }
    QFile in(src);
    if (!in.open(QIODevice::ReadOnly)) {
        if (errOut) *errOut = QStringLiteral("Unable to read file: %1").arg(src);
        return false;
    }
    return writeBinaryAtomic(dst, in.readAll(), errOut);
}

// ============================================================================
// Binary stream reader / writer for .ged & .gex metadata (UTF-8 strings)
// ============================================================================
class GedReader {
public:
    explicit GedReader(const QByteArray& bytes, int startPos = 0)
        : m_bytes(bytes), m_pos(startPos) {}

    bool ok() const { return m_ok; }
    int pos() const { return m_pos; }
    int remaining() const { return m_bytes.size() - m_pos; }

    uint32_t u32() {
        if (!m_ok || m_pos + 4 > m_bytes.size()) {
            m_ok = false;
            return 0;
        }
        uint32_t v = 0;
        std::memcpy(&v, m_bytes.constData() + m_pos, 4);
        m_pos += 4;
        return qFromLittleEndian(v);
    }

    int32_t i32() { return static_cast<int32_t>(u32()); }
    bool b32() { return u32() != 0; }

    QByteArray lenBytes() {
        const uint32_t n = u32();
        if (!m_ok || n > static_cast<uint32_t>(remaining())) {
            m_ok = false;
            return {};
        }
        QByteArray out = m_bytes.mid(m_pos, static_cast<int>(n));
        m_pos += static_cast<int>(n);
        return out;
    }

    QString str() {
        const QByteArray b = lenBytes();
        return QString::fromUtf8(b);
    }

private:
    const QByteArray& m_bytes;
    int m_pos = 0;
    bool m_ok = true;
};

class GedWriter {
public:
    explicit GedWriter(int reserveBytes = 1024) { m_buf.reserve(reserveBytes); }

    const QByteArray& bytes() const { return m_buf; }

    void u32(uint32_t v) {
        const uint32_t le = qToLittleEndian(v);
        m_buf.append(reinterpret_cast<const char*>(&le), 4);
    }

    void i32(int32_t v) { u32(static_cast<uint32_t>(v)); }
    void b32(bool v) { u32(v ? 1u : 0u); }

    void lenBytes(const QByteArray& b) {
        u32(static_cast<uint32_t>(b.size()));
        m_buf.append(b);
    }

    void str(const QString& s) {
        lenBytes(s.toUtf8());
    }

private:
    QByteArray m_buf;
};

bool parseGedStream(GedReader& r, Gm8ExtensionPackage& out, QString* errOut) {
    out = Gm8ExtensionPackage{};
    const uint32_t ver = r.u32();
    if (!r.ok() || ver != 700u) {
        if (errOut) *errOut = QStringLiteral("Unsupported or corrupted extension header version (%1).").arg(ver);
        return false;
    }
    out.editable = r.b32();
    out.name = r.str();
    out.folderName = r.str();
    out.version = r.str();
    out.author = r.str();
    out.date = r.str();
    out.license = r.str();
    out.info = r.str();
    out.helpfile = r.str();
    out.includeHelp = r.b32();

    const uint32_t usesCount = r.u32();
    if (!r.ok() || usesCount > 1024u) {
        if (errOut) *errOut = QStringLiteral("Invalid extension dependency count.");
        return false;
    }
    out.uses.reserve(static_cast<int>(usesCount));
    for (uint32_t i = 0; i < usesCount && r.ok(); ++i) {
        out.uses.append(r.str());
    }

    const uint32_t fileCount = r.u32();
    if (!r.ok() || fileCount > 4096u) {
        if (errOut) *errOut = QStringLiteral("Invalid extension file count.");
        return false;
    }
    out.files.reserve(static_cast<int>(fileCount));
    for (uint32_t fi = 0; fi < fileCount && r.ok(); ++fi) {
        const uint32_t fver = r.u32();
        if (!r.ok() || fver != 700u) {
            if (errOut) *errOut = QStringLiteral("Invalid extension file block version (%1).").arg(fver);
            return false;
        }
        Gm8ExtensionFile f;
        f.filename = r.str();
        f.origFilename = r.str();
        f.kind = r.i32();
        f.initFunc = r.str();
        f.finalFunc = r.str();

        const uint32_t fnCount = r.u32();
        if (!r.ok() || fnCount > 65536u) {
            if (errOut) *errOut = QStringLiteral("Invalid extension function count.");
            return false;
        }
        f.functions.reserve(static_cast<int>(fnCount));
        for (uint32_t j = 0; j < fnCount && r.ok(); ++j) {
            const uint32_t fnVer = r.u32();
            if (!r.ok() || fnVer != 700u) {
                if (errOut) *errOut = QStringLiteral("Invalid extension function version (%1).").arg(fnVer);
                return false;
            }
            Gm8ExtensionFunction fn;
            fn.name = r.str();
            fn.externalName = r.str();
            fn.callConv = r.i32();
            fn.helpLine = r.str();
            fn.hidden = r.b32();
            fn.argCount = r.i32();
            for (int k = 0; k < 17; ++k) {
                fn.argTypes[static_cast<size_t>(k)] = r.i32();
            }
            fn.retType = r.i32();
            if (fn.retType < 1 || fn.retType > 2) fn.retType = 2;
            f.functions.append(std::move(fn));
        }

        const uint32_t cCount = r.u32();
        if (!r.ok() || cCount > 65536u) {
            if (errOut) *errOut = QStringLiteral("Invalid extension constant count.");
            return false;
        }
        f.constants.reserve(static_cast<int>(cCount));
        for (uint32_t j = 0; j < cCount && r.ok(); ++j) {
            const uint32_t cVer = r.u32();
            if (!r.ok() || cVer != 700u) {
                if (errOut) *errOut = QStringLiteral("Invalid extension constant version (%1).").arg(cVer);
                return false;
            }
            Gm8ExtensionConstant c;
            c.name = r.str();
            c.value = r.str();
            c.hidden = r.b32();
            f.constants.append(std::move(c));
        }

        out.files.append(std::move(f));
    }

    if (!r.ok()) {
        if (errOut) *errOut = QStringLiteral("Unexpected end of extension stream.");
        return false;
    }
    return true;
}

void writeGedStream(GedWriter& w, const Gm8ExtensionPackage& pkg) {
    w.u32(700);
    w.b32(false); // editable = false on installed .ged (matches CExtensionPackage.SaveToStream)
    w.str(pkg.name);
    w.str(pkg.folderName);
    w.str(pkg.version);
    w.str(pkg.author);
    w.str(pkg.date);
    w.str(pkg.license);
    w.str(pkg.info);
    w.str(pkg.helpfile);
    w.b32(pkg.includeHelp);
    w.u32(static_cast<uint32_t>(pkg.uses.size()));
    for (const QString& u : pkg.uses) {
        w.str(u);
    }
    w.u32(static_cast<uint32_t>(pkg.files.size()));
    for (const auto& f : pkg.files) {
        w.u32(700);
        w.str(f.filename);
        w.str(f.origFilename);
        w.i32(f.kind);
        w.str(f.initFunc);
        w.str(f.finalFunc);
        w.u32(static_cast<uint32_t>(f.functions.size()));
        for (const auto& fn : f.functions) {
            w.u32(700);
            w.str(fn.name);
            w.str(fn.externalName);
            w.i32(fn.callConv);
            w.str(fn.helpLine);
            w.b32(fn.hidden);
            w.i32(fn.argCount);
            for (int k = 0; k < 17; ++k) {
                w.i32(fn.argTypes[static_cast<size_t>(k)]);
            }
            w.i32(fn.retType);
        }
        w.u32(static_cast<uint32_t>(f.constants.size()));
        for (const auto& c : f.constants) {
            w.u32(700);
            w.str(c.name);
            w.str(c.value);
            w.b32(c.hidden);
        }
    }
}

struct CachedGedEntry {
    qint64 mtimeMs = 0;
    qint64 fileSize = 0;
    Gm8ExtensionPackage pkg;
};

QMutex g_gedCacheMutex;
QHash<QString, CachedGedEntry> g_gedCache;

bool loadGedCached(const QString& gedPath, Gm8ExtensionPackage& out) {
    const QFileInfo fi(gedPath);
    if (!fi.exists()) return false;
    const QString key = fi.absoluteFilePath().toLower();
    const qint64 mtime = fi.lastModified().toMSecsSinceEpoch();
    const qint64 fsize = fi.size();

    {
        QMutexLocker lock(&g_gedCacheMutex);
        const auto it = g_gedCache.constFind(key);
        if (it != g_gedCache.constEnd() && it->mtimeMs == mtime && it->fileSize == fsize) {
            out = it->pkg;
            return true;
        }
    }

    Gm8ExtensionPackage parsed;
    if (!Gm8ExtensionManager::parseGedFile(gedPath, parsed)) {
        return false;
    }
    {
        QMutexLocker lock(&g_gedCacheMutex);
        g_gedCache.insert(key, {mtime, fsize, parsed});
    }
    out = std::move(parsed);
    return true;
}

QString sanitizePackageFileStem(const QString& name) {
    QString s = name.trimmed();
    // Strip path separators if any malicious .gex tried directory traversal
    s.replace(QLatin1Char('/'), QLatin1Char('_'));
    s.replace(QLatin1Char('\\'), QLatin1Char('_'));
    return s;
}

} // namespace

QString Gm8ExtensionManager::hostPlatformName() {
#if defined(Q_OS_WIN)
    return QStringLiteral("windows");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("macos");
#else
    return QStringLiteral("linux");
#endif
}

static QString ideDataBaseDir() {
    const QString appDir = QCoreApplication::applicationDirPath();
#ifdef Q_OS_MACOS
    const QString macRes = QDir::cleanPath(QDir(appDir).filePath(QStringLiteral("../Resources")));
    if (QDir(macRes).exists(QStringLiteral("runtime")) || QDir(macRes).exists(QStringLiteral("resources"))) {
        return macRes;
    }
#endif
    return appDir;
}

QString Gm8ExtensionManager::ideExtensionsDir() {
    return QDir::cleanPath(QDir(ideDataBaseDir()).filePath(QStringLiteral("extensions")));
}

QString Gm8ExtensionManager::ideGm8RuntimeDir() {
    return QDir::cleanPath(QDir(ideDataBaseDir()).filePath(QStringLiteral("runtime/gm8/windows")));
}

QString Gm8ExtensionManager::ideGmsRuntimeDir(const QString& platform) {
    const QString plat = platform.isEmpty() ? hostPlatformName() : platform;
    return QDir::cleanPath(QDir(ideDataBaseDir())
                               .filePath(QStringLiteral("runtime/gms/%1").arg(plat)));
}

QStringList Gm8ExtensionManager::extensionSearchDirs(const QString& projectFilePath,
                                                     const QString& explicitRunnerDir) {
    QStringList dirs;
    QSet<QString> seen;
    auto addDir = [&](const QString& p) {
        if (p.isEmpty()) return;
        const QString clean = QDir::cleanPath(QFileInfo(p).absoluteFilePath());
        const QString key = clean.toLower();
        if (!seen.contains(key)) {
            seen.insert(key);
            dirs.append(clean);
        }
    };

    if (!projectFilePath.isEmpty()) {
        addDir(QDir(QFileInfo(projectFilePath).absolutePath()).filePath(QStringLiteral("extensions")));
    }
    addDir(ideExtensionsDir());
    if (!explicitRunnerDir.isEmpty()) {
        addDir(QDir(explicitRunnerDir).filePath(QStringLiteral("extensions")));
    }
    return dirs;
}

bool Gm8ExtensionManager::parseGedBytes(const QByteArray& bytes, Gm8ExtensionPackage& out, QString* errOut) {
    GedReader r(bytes, 0);
    return parseGedStream(r, out, errOut);
}

bool Gm8ExtensionManager::parseGedFile(const QString& gedPath, Gm8ExtensionPackage& out, QString* errOut) {
    QFile f(gedPath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (errOut) *errOut = QStringLiteral("Unable to open extension file: %1").arg(gedPath);
        return false;
    }
    if (!parseGedBytes(f.readAll(), out, errOut)) {
        return false;
    }
    const QFileInfo fi(gedPath);
    out.gedPath = fi.absoluteFilePath();
    out.sourceDir = fi.absolutePath();
    if (out.name.isEmpty()) {
        out.name = fi.completeBaseName();
    }
    const QString datCand = fi.dir().filePath(fi.completeBaseName() + QStringLiteral(".dat"));
    if (QFileInfo::exists(datCand)) {
        out.datPath = QFileInfo(datCand).absoluteFilePath();
    }
    return true;
}

bool Gm8ExtensionManager::writeGedFile(const QString& gedPath, const Gm8ExtensionPackage& pkg, QString* errOut) {
    GedWriter w;
    writeGedStream(w, pkg);
    return writeBinaryAtomic(gedPath, w.bytes(), errOut);
}

QVector<Gm8ExtensionPackage> Gm8ExtensionManager::listAvailablePackages(const QString& projectFilePath) {
    QVector<Gm8ExtensionPackage> result;
    QSet<QString> seenNames;
    const QString projExtDir = projectFilePath.isEmpty()
                                   ? QString()
                                   : QDir::cleanPath(QDir(QFileInfo(projectFilePath).absolutePath())
                                                         .filePath(QStringLiteral("extensions")))
                                         .toLower();

    for (const QString& dirPath : extensionSearchDirs(projectFilePath)) {
        QDir dir(dirPath);
        if (!dir.exists()) continue;
        const bool isProj = (!projExtDir.isEmpty() && QDir::cleanPath(dirPath).toLower() == projExtDir);
        const QStringList geds = dir.entryList({QStringLiteral("*.ged")}, QDir::Files, QDir::Name);
        for (const QString& fn : geds) {
            const QString fullGed = dir.filePath(fn);
            Gm8ExtensionPackage pkg;
            if (!loadGedCached(fullGed, pkg)) continue;
            const QString key = pkg.name.toLower();
            if (seenNames.contains(key)) continue;
            seenNames.insert(key);
            pkg.fromProjectDir = isProj;
            result.append(std::move(pkg));
        }
    }

    std::sort(result.begin(), result.end(), [](const Gm8ExtensionPackage& a, const Gm8ExtensionPackage& b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    return result;
}

bool Gm8ExtensionManager::findPackage(const QString& packageName,
                                      const QString& projectFilePath,
                                      const QString& explicitRunnerDir,
                                      Gm8ExtensionPackage& out) {
    const QString target = packageName.trimmed();
    if (target.isEmpty()) return false;

    const QString projExtDir = projectFilePath.isEmpty()
                                   ? QString()
                                   : QDir::cleanPath(QDir(QFileInfo(projectFilePath).absolutePath())
                                                         .filePath(QStringLiteral("extensions")))
                                         .toLower();

    for (const QString& dirPath : extensionSearchDirs(projectFilePath, explicitRunnerDir)) {
        QDir dir(dirPath);
        if (!dir.exists()) continue;
        const bool isProj = (!projExtDir.isEmpty() && QDir::cleanPath(dirPath).toLower() == projExtDir);

        // Fast direct filename lookup: <packageName>.ged
        const QString directGed = dir.filePath(target + QStringLiteral(".ged"));
        if (QFileInfo::exists(directGed) && loadGedCached(directGed, out)) {
            out.fromProjectDir = isProj;
            return true;
        }

        // Case-insensitive scan fallback (handles Linux / mismatched internal name vs filename)
        const QStringList geds = dir.entryList({QStringLiteral("*.ged")}, QDir::Files);
        for (const QString& fn : geds) {
            const QString stem = QFileInfo(fn).completeBaseName();
            if (stem.compare(target, Qt::CaseInsensitive) == 0) {
                if (loadGedCached(dir.filePath(fn), out)) {
                    out.fromProjectDir = isProj;
                    return true;
                }
            }
        }
    }
    return false;
}

bool Gm8ExtensionManager::resolveRecursive(const QStringList& requestedNames,
                                           const QString& projectFilePath,
                                           const QString& explicitRunnerDir,
                                           QVector<Gm8ExtensionPackage>& outPackages,
                                           QString* errOut,
                                           QString* missingPkgOut) {
    outPackages.clear();
    if (requestedNames.isEmpty()) return true;

    QSet<QString> visited;
    QStringList queue = requestedNames;
    int32_t nextFuncId = 1;

    for (int qi = 0; qi < queue.size(); ++qi) {
        const QString pkgName = queue[qi].trimmed();
        if (pkgName.isEmpty() || visited.contains(pkgName.toLower())) {
            continue;
        }
        visited.insert(pkgName.toLower());

        Gm8ExtensionPackage pkg;
        if (!findPackage(pkgName, projectFilePath, explicitRunnerDir, pkg) || pkg.datPath.isEmpty()) {
            const QStringList dirs = extensionSearchDirs(projectFilePath, explicitRunnerDir);
            if (missingPkgOut) *missingPkgOut = pkgName;
            if (errOut) {
                *errOut = QStringLiteral("Cannot locate GM 8.x extension package '%1' (.ged/.dat) in %2. "
                                         "Import it via Resources -> Select Extension Packages -> Install.")
                              .arg(pkgName, dirs.join(QStringLiteral(", ")));
            }
            return false;
        }

        // Assign sequential runtime function IDs matching GameMaker.exe CExtensionFile.LoadFromStream
        for (auto& f : pkg.files) {
            for (auto& fn : f.functions) {
                fn.id = nextFuncId++;
            }
        }
        for (const QString& dep : pkg.uses) {
            const QString d = dep.trimmed();
            if (!d.isEmpty() && !visited.contains(d.toLower())) {
                queue.append(d);
            }
        }
        outPackages.append(std::move(pkg));
    }

    return true;
}

bool Gm8ExtensionManager::unpackGexFile(const QString& gexPath,
                                        UnpackedGexPackage& out,
                                        QString* errOut) {
    out = UnpackedGexPackage{};
    QFile f(gexPath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (errOut) *errOut = QStringLiteral("Unable to open .gex file: %1").arg(gexPath);
        return false;
    }
    QByteArray data = f.readAll();
    if (data.size() < 16) {
        if (errOut) *errOut = QStringLiteral("Invalid .gex package (file too small).");
        return false;
    }

    uint32_t magic = 0;
    uint32_t ver = 0;
    int32_t seed = 0;
    std::memcpy(&magic, data.constData() + 0, 4);
    std::memcpy(&ver, data.constData() + 4, 4);
    std::memcpy(&seed, data.constData() + 8, 4);
    magic = qFromLittleEndian(magic);
    ver = qFromLittleEndian(ver);
    seed = qFromLittleEndian(seed);

    if (magic != 1234321u || ver != 701u) {
        if (errOut) {
            *errOut = QStringLiteral("Invalid .gex header (magic=%1, version=%2; expected 1234321 / 701).")
                          .arg(magic)
                          .arg(ver);
        }
        return false;
    }

    // Exact sub_713A88: decrypt from offset 12 + 1 = 13
    const GexCipherTables decTables = makeGexCipherTables(seed);
    applyTableInPlace(data, 13, decTables.dec);

    GedReader r(data, 12);
    if (!parseGedStream(r, out.package, errOut)) {
        return false;
    }
    if (out.package.name.trimmed().isEmpty()) {
        out.package.name = QFileInfo(gexPath).completeBaseName();
    }

    if (out.package.includeHelp) {
        const QByteArray helpZlib = r.lenBytes();
        if (!r.ok()) {
            if (errOut) *errOut = QStringLiteral("Truncated help stream in .gex package.");
            return false;
        }
        if (!helpZlib.isEmpty()) {
            bool zok = false;
            out.helpFileBytes = zlibDecompressRaw(helpZlib, &zok);
            if (!zok) {
                if (errOut) *errOut = QStringLiteral("Failed decompressing help file in .gex package.");
                return false;
            }
        }
    }

    out.fileBytes.reserve(out.package.files.size());
    for (int i = 0; i < out.package.files.size(); ++i) {
        const QByteArray z = r.lenBytes();
        if (!r.ok()) {
            if (errOut) *errOut = QStringLiteral("Truncated file #%1 stream in .gex package.").arg(i);
            return false;
        }
        if (z.isEmpty()) {
            out.fileBytes.append(QByteArray());
        } else {
            bool zok = false;
            QByteArray raw = zlibDecompressRaw(z, &zok);
            if (!zok) {
                if (errOut) {
                    *errOut = QStringLiteral("Failed decompressing file '%1' in .gex package.")
                                  .arg(out.package.files[i].filename);
                }
                return false;
            }
            out.fileBytes.append(std::move(raw));
        }
    }

    return true;
}

bool Gm8ExtensionManager::installGexFile(const QString& gexPath,
                                         QString* installedNameOut,
                                         QString* errOut,
                                         bool overwrite) {
    QFile f(gexPath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (errOut) *errOut = QStringLiteral("Unable to open .gex file: %1").arg(gexPath);
        return false;
    }
    QByteArray data = f.readAll();
    if (data.size() < 16) {
        if (errOut) *errOut = QStringLiteral("Invalid .gex package (file too small).");
        return false;
    }

    uint32_t magic = 0;
    uint32_t ver = 0;
    int32_t seed = 0;
    std::memcpy(&magic, data.constData() + 0, 4);
    std::memcpy(&ver, data.constData() + 4, 4);
    std::memcpy(&seed, data.constData() + 8, 4);
    magic = qFromLittleEndian(magic);
    ver = qFromLittleEndian(ver);
    seed = qFromLittleEndian(seed);

    if (magic != 1234321u || ver != 701u) {
        if (errOut) {
            *errOut = QStringLiteral("Invalid .gex header (magic=%1, version=%2; expected 1234321 / 701).")
                          .arg(magic)
                          .arg(ver);
        }
        return false;
    }

    // Exact sub_713A88: decrypt from offset 12 + 1 = 13
    const GexCipherTables decTables = makeGexCipherTables(seed);
    applyTableInPlace(data, 13, decTables.dec);

    GedReader r(data, 12);
    Gm8ExtensionPackage pkg;
    if (!parseGedStream(r, pkg, errOut)) {
        return false;
    }
    if (pkg.name.trimmed().isEmpty()) {
        pkg.name = QFileInfo(gexPath).completeBaseName();
    }

    // Read optional compressed help file stream
    QByteArray helpZlib;
    if (pkg.includeHelp) {
        helpZlib = r.lenBytes();
        if (!r.ok()) {
            if (errOut) *errOut = QStringLiteral("Truncated help stream in .gex package.");
            return false;
        }
    }

    // Read compressed file streams (one per file entry in pkg.files)
    QVector<QByteArray> fileZlibStreams;
    fileZlibStreams.reserve(pkg.files.size());
    for (int i = 0; i < pkg.files.size(); ++i) {
        QByteArray z = r.lenBytes();
        if (!r.ok()) {
            if (errOut) *errOut = QStringLiteral("Truncated file #%1 stream in .gex package.").arg(i);
            return false;
        }
        fileZlibStreams.append(std::move(z));
    }

    const QString extDir = ideExtensionsDir();
    if (!QDir().mkpath(extDir)) {
        if (errOut) *errOut = QStringLiteral("Unable to create IDE extensions folder: %1").arg(extDir);
        return false;
    }

    const QString stem = sanitizePackageFileStem(pkg.name);
    const QString dstGed = QDir(extDir).filePath(stem + QStringLiteral(".ged"));
    const QString dstDat = QDir(extDir).filePath(stem + QStringLiteral(".dat"));
    if (!overwrite && QFileInfo::exists(dstGed)) {
        if (errOut) *errOut = QStringLiteral("Extension package '%1' is already installed.").arg(pkg.name);
        return false;
    }

    // 1. Save optional help file (decompressed)
    if (pkg.includeHelp && !helpZlib.isEmpty()) {
        bool zok = false;
        const QByteArray helpRaw = zlibDecompressRaw(helpZlib, &zok);
        if (zok && !helpRaw.isEmpty()) {
            QString ext = QFileInfo(pkg.helpfile).suffix();
            if (ext.isEmpty()) ext = QStringLiteral("txt");
            const QString helpFileName = stem + QLatin1Char('.') + ext;
            pkg.helpfile = helpFileName;
            writeBinaryAtomic(QDir(extDir).filePath(helpFileName), helpRaw, nullptr);
        }
    }

    // 2. Save action library files (kind == 3) separately as <stem><idx>.lib and pack all other files into .dat
    GedWriter datWriter(64 * 1024);
    const int32_t datSeed = static_cast<int32_t>(
        ((13u + (QRandomGenerator::global()->generate() % 200u)) << 8) +
        (QRandomGenerator::global()->generate() % 256u));
    datWriter.i32(datSeed);

    for (int i = 0; i < pkg.files.size(); ++i) {
        if (pkg.files[i].kind == 3) {
            bool zok = false;
            const QByteArray libRaw = zlibDecompressRaw(fileZlibStreams[i], &zok);
            if (zok && !libRaw.isEmpty()) {
                const QString libPath = QDir(extDir).filePath(QStringLiteral("%1%2.lib").arg(stem).arg(i));
                writeBinaryAtomic(libPath, libRaw, nullptr);
            }
        } else {
            datWriter.lenBytes(fileZlibStreams[i]);
        }
    }

    // Exact sub_713A88: encrypt .dat payload starting at offset 4 + 1 = 5
    QByteArray datBytes = datWriter.bytes();
    const GexCipherTables encTables = makeGexCipherTables(datSeed);
    applyTableInPlace(datBytes, 5, encTables.enc);

    if (!writeBinaryAtomic(dstDat, datBytes, errOut)) {
        return false;
    }
    if (!writeGedFile(dstGed, pkg, errOut)) {
        QFile::remove(dstDat);
        return false;
    }

    clearSymbolCache();
    if (installedNameOut) *installedNameOut = pkg.name;
    return true;
}

bool Gm8ExtensionManager::installGedFile(const QString& gedPath,
                                         QString* installedNameOut,
                                         QString* errOut,
                                         bool overwrite) {
    Gm8ExtensionPackage pkg;
    if (!parseGedFile(gedPath, pkg, errOut)) {
        return false;
    }
    const QFileInfo srcFi(gedPath);
    const QString srcStem = srcFi.completeBaseName();
    const QString srcDat = srcFi.dir().filePath(srcStem + QStringLiteral(".dat"));
    if (!QFileInfo::exists(srcDat)) {
        if (errOut) {
            *errOut = QStringLiteral("Matching .dat file not found next to '%1'.").arg(srcFi.fileName());
        }
        return false;
    }

    const QString extDir = ideExtensionsDir();
    if (!QDir().mkpath(extDir)) {
        if (errOut) *errOut = QStringLiteral("Unable to create IDE extensions folder: %1").arg(extDir);
        return false;
    }

    const QString dstStem = sanitizePackageFileStem(pkg.name.isEmpty() ? srcStem : pkg.name);
    const QString dstGed = QDir(extDir).filePath(dstStem + QStringLiteral(".ged"));
    const QString dstDat = QDir(extDir).filePath(dstStem + QStringLiteral(".dat"));
    if (!overwrite && QFileInfo::exists(dstGed)) {
        if (errOut) *errOut = QStringLiteral("Extension package '%1' is already installed.").arg(dstStem);
        return false;
    }

    if (!copyFileOverwrite(gedPath, dstGed, errOut)) return false;
    if (!copyFileOverwrite(srcDat, dstDat, errOut)) return false;

    // Copy optional help file if present alongside source .ged
    const QString srcHelp = resolveHelpFilePath(pkg);
    if (!srcHelp.isEmpty() && QFileInfo::exists(srcHelp)) {
        const QString helpExt = QFileInfo(srcHelp).suffix();
        const QString dstHelp = QDir(extDir).filePath(
            helpExt.isEmpty() ? QFileInfo(srcHelp).fileName() : (dstStem + QLatin1Char('.') + helpExt));
        copyFileOverwrite(srcHelp, dstHelp, nullptr);
    }

    // Copy optional action .lib files (<srcStem><idx>.lib)
    for (int i = 0; i < pkg.files.size(); ++i) {
        if (pkg.files[i].kind == 3) {
            const QString srcLib = srcFi.dir().filePath(QStringLiteral("%1%2.lib").arg(srcStem).arg(i));
            if (QFileInfo::exists(srcLib)) {
                const QString dstLib = QDir(extDir).filePath(QStringLiteral("%1%2.lib").arg(dstStem).arg(i));
                copyFileOverwrite(srcLib, dstLib, nullptr);
            }
        }
    }

    clearSymbolCache();
    if (installedNameOut) *installedNameOut = pkg.name.isEmpty() ? dstStem : pkg.name;
    return true;
}

int Gm8ExtensionManager::importFromDirectory(const QString& srcDir,
                                             QStringList* importedNamesOut,
                                             QStringList* errorsOut,
                                             bool overwrite) {
    QDir dir(srcDir);
    if (!dir.exists()) {
        if (errorsOut) errorsOut->append(QStringLiteral("Directory does not exist: %1").arg(srcDir));
        return 0;
    }

    int count = 0;
    // Import .ged + .dat pairs first
    const QStringList geds = dir.entryList({QStringLiteral("*.ged")}, QDir::Files, QDir::Name);
    for (const QString& fn : geds) {
        QString name;
        QString err;
        if (installGedFile(dir.filePath(fn), &name, &err, overwrite)) {
            ++count;
            if (importedNamesOut) importedNamesOut->append(name);
        } else if (errorsOut && !err.isEmpty()) {
            errorsOut->append(QStringLiteral("%1: %2").arg(fn, err));
        }
    }
    // Also import any .gex packages in the folder
    const QStringList gexs = dir.entryList({QStringLiteral("*.gex")}, QDir::Files, QDir::Name);
    for (const QString& fn : gexs) {
        QString name;
        QString err;
        if (installGexFile(dir.filePath(fn), &name, &err, overwrite)) {
            ++count;
            if (importedNamesOut) importedNamesOut->append(name);
        } else if (errorsOut && !err.isEmpty()) {
            errorsOut->append(QStringLiteral("%1: %2").arg(fn, err));
        }
    }
    return count;
}

bool Gm8ExtensionManager::uninstallPackage(const QString& packageName, QString* errOut) {
    const QString extDir = ideExtensionsDir();
    QDir dir(extDir);
    if (!dir.exists()) {
        if (errOut) *errOut = QStringLiteral("Extensions directory does not exist.");
        return false;
    }

    const QString stem = sanitizePackageFileStem(packageName);
    QString gedPath = dir.filePath(stem + QStringLiteral(".ged"));
    if (!QFileInfo::exists(gedPath)) {
        // Case-insensitive search
        for (const QString& fn : dir.entryList({QStringLiteral("*.ged")}, QDir::Files)) {
            if (QFileInfo(fn).completeBaseName().compare(stem, Qt::CaseInsensitive) == 0) {
                gedPath = dir.filePath(fn);
                break;
            }
        }
    }
    if (!QFileInfo::exists(gedPath)) {
        if (errOut) *errOut = QStringLiteral("Extension package '%1' is not installed in IDE extensions.").arg(packageName);
        return false;
    }

    Gm8ExtensionPackage pkg;
    const bool parsed = parseGedFile(gedPath, pkg);
    const QString actualStem = QFileInfo(gedPath).completeBaseName();

    if (parsed) {
        const QString helpPath = resolveHelpFilePath(pkg);
        if (!helpPath.isEmpty() && QFileInfo(helpPath).absolutePath().compare(QDir::cleanPath(extDir), Qt::CaseInsensitive) == 0) {
            QFile::remove(helpPath);
        }
        for (int i = 0; i < pkg.files.size(); ++i) {
            if (pkg.files[i].kind == 3) {
                QFile::remove(dir.filePath(QStringLiteral("%1%2.lib").arg(actualStem).arg(i)));
            }
        }
    }

    QFile::remove(dir.filePath(actualStem + QStringLiteral(".dat")));
    const bool removed = QFile::remove(gedPath);
    clearSymbolCache();
    if (!removed && errOut) {
        *errOut = QStringLiteral("Failed to remove %1").arg(gedPath);
    }
    return removed;
}

QString Gm8ExtensionManager::resolveHelpFilePath(const Gm8ExtensionPackage& pkg) {
    if (pkg.sourceDir.isEmpty()) return {};
    const QDir dir(pkg.sourceDir);
    if (!pkg.helpfile.isEmpty()) {
        const QString exact = dir.filePath(pkg.helpfile);
        if (QFileInfo::exists(exact)) return QFileInfo(exact).absoluteFilePath();
        const QString ext = QFileInfo(pkg.helpfile).suffix();
        if (!ext.isEmpty()) {
            const QString stem = pkg.gedPath.isEmpty() ? pkg.name : QFileInfo(pkg.gedPath).completeBaseName();
            const QString byStem = dir.filePath(stem + QLatin1Char('.') + ext);
            if (QFileInfo::exists(byStem)) return QFileInfo(byStem).absoluteFilePath();
        }
    }
    const QString stem = pkg.gedPath.isEmpty() ? pkg.name : QFileInfo(pkg.gedPath).completeBaseName();
    static const char* kHelpExts[] = {"chm", "pdf", "html", "htm", "txt", "rtf"};
    for (const char* ext : kHelpExts) {
        const QString cand = dir.filePath(stem + QLatin1Char('.') + QLatin1String(ext));
        if (QFileInfo::exists(cand)) return QFileInfo(cand).absoluteFilePath();
    }
    return {};
}

Gm8ExtensionSymbols Gm8ExtensionManager::collectActiveSymbols(const QStringList& activePackages,
                                                              const QString& projectFilePath) {
    Gm8ExtensionSymbols out;
    if (activePackages.isEmpty()) return out;

    QSet<QString> visited;
    QSet<QString> seenFuncs;
    QSet<QString> seenConsts;
    QStringList queue = activePackages;

    for (int qi = 0; qi < queue.size(); ++qi) {
        const QString pkgName = queue[qi].trimmed();
        if (pkgName.isEmpty() || visited.contains(pkgName.toLower())) continue;
        visited.insert(pkgName.toLower());

        Gm8ExtensionPackage pkg;
        if (!findPackage(pkgName, projectFilePath, {}, pkg)) continue;

        for (const QString& dep : pkg.uses) {
            const QString d = dep.trimmed();
            if (!d.isEmpty() && !visited.contains(d.toLower())) {
                queue.append(d);
            }
        }
        for (const auto& f : pkg.files) {
            for (const auto& fn : f.functions) {
                if (fn.hidden || fn.name.isEmpty()) continue;
                if (seenFuncs.contains(fn.name)) continue;
                seenFuncs.insert(fn.name);
                out.functions.append({fn.name, fn.helpLine, fn.argCount});
            }
            for (const auto& c : f.constants) {
                if (c.hidden || c.name.isEmpty()) continue;
                if (seenConsts.contains(c.name)) continue;
                seenConsts.insert(c.name);
                out.constants.append(c.name);
            }
        }
    }

    return out;
}

void Gm8ExtensionManager::clearSymbolCache() {
    QMutexLocker lock(&g_gedCacheMutex);
    g_gedCache.clear();
}

} // namespace gmide

#include "core/ToolchainRunner.h"
#include "core/Gm8ExtensionManager.h"
#include "compiler/CompilerDriver.h"
#include "formats/ArchiveExtractor.h"
#include "formats/FontAtlasBaker.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QMetaObject>
#include <QPainter>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringConverter>
#include <QUuid>
#include <QtEndian>

#include <cstring>
#include <functional>
#include <vector>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace gmide {

namespace {

struct GmsTargetSpec {
    QString machine;            // /m=... ("win", "mac", "ubuntu")
    QString runtimeSubdir;      // runtime/gms/<subdir> ("windows", "macos", "linux")
    QString dataExt;            // ".win", ".ios", ".unx"
    QString standaloneDataName; // "data.win", "game.ios", "game.unx"
    qint64 targetMask = 64;
    bool isYyc = false;
    bool isHostRunnable = false;
};

GmsTargetSpec targetSpecForName(const QString& targetName) {
    const QString t = targetName.trimmed().toLower();
#if defined(Q_OS_WIN)
    constexpr bool kWinHost = true;
    constexpr bool kMacHost = false;
    constexpr bool kLinuxHost = false;
#elif defined(Q_OS_MACOS)
    constexpr bool kWinHost = false;
    constexpr bool kMacHost = true;
    constexpr bool kLinuxHost = false;
#else
    constexpr bool kWinHost = false;
    constexpr bool kMacHost = false;
    constexpr bool kLinuxHost = true;
#endif
    if (t.contains(QStringLiteral("mac")) || t.contains(QStringLiteral("osx"))) {
        return {QStringLiteral("mac"), QStringLiteral("macos"), QStringLiteral(".ios"),
                QStringLiteral("game.ios"), 2, false, kMacHost};
    }
    if (t.contains(QStringLiteral("linux")) || t.contains(QStringLiteral("ubuntu"))) {
        return {QStringLiteral("ubuntu"), QStringLiteral("linux"), QStringLiteral(".unx"),
                QStringLiteral("game.unx"), 128, false, kLinuxHost};
    }
    return {QStringLiteral("win"), QStringLiteral("windows"), QStringLiteral(".win"),
            QStringLiteral("data.win"), 64, false, kWinHost};
}

void ensureExecutablePermissions(const QString& filePath) {
#ifndef Q_OS_WIN
    QFile f(filePath);
    if (f.exists()) {
        f.setPermissions(f.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther);
    }
#else
    Q_UNUSED(filePath);
#endif
}

void stripZoneIdentifier(const QString& filePath) {
#ifdef Q_OS_WIN
    if (filePath.isEmpty()) return;
    const std::wstring adsPath = QDir::toNativeSeparators(filePath).toStdWString() + L":Zone.Identifier";
    DeleteFileW(adsPath.c_str());
#else
    Q_UNUSED(filePath);
#endif
}

bool stripPeAuthenticodeSignature(const QString& exePath) {
    QFile f(exePath);
    if (!f.open(QIODevice::ReadWrite)) return false;

    const qint64 fileSize = f.size();
    if (fileSize < 0x40) return false;

    auto readU16At = [&](qint64 off, uint16_t& out) -> bool {
        if (off < 0 || off + 2 > fileSize || !f.seek(off)) return false;
        char b[2];
        if (f.read(b, 2) != 2) return false;
        out = qFromLittleEndian<uint16_t>(b);
        return true;
    };
    auto readU32At = [&](qint64 off, uint32_t& out) -> bool {
        if (off < 0 || off + 4 > fileSize || !f.seek(off)) return false;
        char b[4];
        if (f.read(b, 4) != 4) return false;
        out = qFromLittleEndian<uint32_t>(b);
        return true;
    };

    uint16_t mz = 0;
    uint32_t peOff = 0;
    if (!readU16At(0, mz) || mz != 0x5A4Du || !readU32At(0x3C, peOff)) return false;

    uint32_t peSig = 0;
    uint16_t numSections = 0;
    uint16_t optHdrSize = 0;
    uint16_t optMagic = 0;
    if (!readU32At(peOff, peSig) || peSig != 0x00004550u) return false;
    if (!readU16At(static_cast<qint64>(peOff) + 6, numSections)) return false;
    if (!readU16At(static_cast<qint64>(peOff) + 20, optHdrSize)) return false;
    if (!readU16At(static_cast<qint64>(peOff) + 24, optMagic)) return false;

    qint64 numRvaOff = 0;
    qint64 dataDirOff = 0;
    if (optMagic == 0x010Bu) {        // PE32
        numRvaOff = static_cast<qint64>(peOff) + 24 + 92;
        dataDirOff = static_cast<qint64>(peOff) + 24 + 96;
    } else if (optMagic == 0x020Bu) { // PE32+
        numRvaOff = static_cast<qint64>(peOff) + 24 + 108;
        dataDirOff = static_cast<qint64>(peOff) + 24 + 112;
    } else {
        return false;
    }

    uint32_t numRva = 0;
    if (!readU32At(numRvaOff, numRva) || numRva <= 4) return false;

    // IMAGE_DIRECTORY_ENTRY_SECURITY is DataDirectory[4] (file offset + size)
    const qint64 secDirPos = dataDirOff + 4 * 8;
    const qint64 optHdrEnd = static_cast<qint64>(peOff) + 24 + optHdrSize;
    if (secDirPos + 8 > optHdrEnd) return false;

    uint32_t certOffset = 0;
    uint32_t certSize = 0;
    if (!readU32At(secDirPos, certOffset) || !readU32At(secDirPos + 4, certSize)) return false;
    if (certOffset == 0 && certSize == 0) return true;

    // Compute highest raw end across all PE sections so we never truncate non-certificate data
    uint64_t maxSectionEnd = static_cast<uint64_t>(optHdrEnd) + static_cast<uint64_t>(numSections) * 40ull;
    for (uint16_t i = 0; i < numSections; ++i) {
        const qint64 shOff = optHdrEnd + static_cast<qint64>(i) * 40;
        uint32_t rawSize = 0;
        uint32_t rawPtr = 0;
        if (!readU32At(shOff + 16, rawSize) || !readU32At(shOff + 20, rawPtr)) return false;
        if (rawSize > 0) {
            const uint64_t end = static_cast<uint64_t>(rawPtr) + static_cast<uint64_t>(rawSize);
            if (end > maxSectionEnd) maxSectionEnd = end;
        }
    }

    // Zero DataDirectory[IMAGE_DIRECTORY_ENTRY_SECURITY]
    static const char kZero8[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    if (!f.seek(secDirPos) || f.write(kZero8, 8) != 8) return false;

    // Truncate the trailing Authenticode certificate blob when it sits cleanly at EOF
    if (certSize > 0 &&
        static_cast<uint64_t>(certOffset) >= maxSectionEnd &&
        static_cast<uint64_t>(certOffset) + static_cast<uint64_t>(certSize) == static_cast<uint64_t>(fileSize)) {
        f.resize(static_cast<qint64>(certOffset));
    }

    f.flush();
    return true;
}

bool updatePeCheckSum(const QString& exePath) {
    QFile f(exePath);
    if (!f.open(QIODevice::ReadWrite)) return false;

    const qint64 fileSize = f.size();
    if (fileSize < 0x40 || fileSize > 0xFFFFFFFFll) return false;

    auto readU16At = [&](qint64 off, uint16_t& out) -> bool {
        if (off < 0 || off + 2 > fileSize || !f.seek(off)) return false;
        char b[2];
        if (f.read(b, 2) != 2) return false;
        out = qFromLittleEndian<uint16_t>(b);
        return true;
    };
    auto readU32At = [&](qint64 off, uint32_t& out) -> bool {
        if (off < 0 || off + 4 > fileSize || !f.seek(off)) return false;
        char b[4];
        if (f.read(b, 4) != 4) return false;
        out = qFromLittleEndian<uint32_t>(b);
        return true;
    };

    uint16_t mz = 0;
    uint32_t peOff = 0;
    if (!readU16At(0, mz) || mz != 0x5A4Du || !readU32At(0x3C, peOff)) return false;

    uint32_t peSig = 0;
    uint16_t optMagic = 0;
    if (!readU32At(peOff, peSig) || peSig != 0x00004550u) return false;
    if (!readU16At(static_cast<qint64>(peOff) + 24, optMagic)) return false;
    if (optMagic != 0x010Bu && optMagic != 0x020Bu) return false;

    // OptionalHeader.CheckSum is at offset +64 for both PE32 and PE32+
    const qint64 checksumPos = static_cast<qint64>(peOff) + 24 + 64;
    if (checksumPos + 4 > fileSize) return false;

    static const char kZero4[4] = {0, 0, 0, 0};
    if (!f.seek(checksumPos) || f.write(kZero4, 4) != 4) return false;
    if (!f.seek(0)) return false;

    uint32_t csum = 0;
    bool hasPendingByte = false;
    uint8_t pendingByte = 0;
    std::vector<uint8_t> buf(65536);

    qint64 remaining = fileSize;
    while (remaining > 0) {
        const qint64 want = std::min<qint64>(static_cast<qint64>(buf.size()), remaining);
        const qint64 got = f.read(reinterpret_cast<char*>(buf.data()), want);
        if (got <= 0) return false;
        remaining -= got;

        qint64 i = 0;
        if (hasPendingByte) {
            const uint32_t word = static_cast<uint32_t>(pendingByte) |
                                  (static_cast<uint32_t>(buf[0]) << 8);
            csum += word;
            csum = (csum & 0xFFFFu) + (csum >> 16);
            hasPendingByte = false;
            i = 1;
        }
        for (; i + 1 < got; i += 2) {
            const uint32_t word = static_cast<uint32_t>(buf[static_cast<size_t>(i)]) |
                                  (static_cast<uint32_t>(buf[static_cast<size_t>(i + 1)]) << 8);
            csum += word;
            csum = (csum & 0xFFFFu) + (csum >> 16);
        }
        if (i < got) {
            pendingByte = buf[static_cast<size_t>(i)];
            hasPendingByte = true;
        }
    }
    if (hasPendingByte) {
        csum += static_cast<uint32_t>(pendingByte);
        csum = (csum & 0xFFFFu) + (csum >> 16);
    }
    csum = (csum & 0xFFFFu) + (csum >> 16);
    csum += static_cast<uint32_t>(fileSize);

    char outBytes[4];
    qToLittleEndian(csum, outBytes);
    if (!f.seek(checksumPos) || f.write(outBytes, 4) != 4) return false;
    f.flush();
    return true;
}

struct GmsWindowsPackageMeta {
    QString iconPath;
    QString splashPath;
    bool useSplash = true;
    uint16_t verMajor = 1;
    uint16_t verMinor = 0;
    uint16_t verRelease = 0;
    uint16_t verBuild = 0;
    QString company;
    QString product;
    QString copyright;
    QString description;
};

QString resolveProjectRelativeAsset(const QString& projectPath, QString rel) {
    rel = rel.trimmed();
    if (rel.isEmpty()) return {};
    rel.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (QFileInfo(rel).isAbsolute()) return rel;
    if (projectPath.isEmpty()) return {};
    return QDir(QFileInfo(projectPath).absolutePath()).filePath(rel);
}

bool parseConfigBool(const GmsConfig* cfg, const QString& key, bool defVal) {
    if (!cfg) return defVal;
    const QString v = cfg->optionValue(key).trimmed().toLower();
    if (v.isEmpty()) return defVal;
    if (v == QStringLiteral("true") || v == QStringLiteral("1") || v == QStringLiteral("-1")) return true;
    if (v == QStringLiteral("false") || v == QStringLiteral("0")) return false;
    return defVal;
}

GmsWindowsPackageMeta extractGmsWindowsMetadata(const BuildRequest& req, const QString& fallbackGameName) {
    GmsWindowsPackageMeta meta;
    meta.product = fallbackGameName;
    meta.description = fallbackGameName;

    const GmsConfig* cfg = nullptr;
    if (req.projectSnapshot) {
        const QString wantCfg = req.configName.isEmpty() ? QStringLiteral("Default") : req.configName;
        for (const auto& c : req.projectSnapshot->gmsConfigs) {
            if (c.name == wantCfg) {
                cfg = &c;
                break;
            }
        }
        if (!cfg && !req.projectSnapshot->gmsConfigs.isEmpty()) {
            cfg = &req.projectSnapshot->gmsConfigs.first();
        }
    }

    // Parse version from BuildRequest::versionString first, then active config split fields
    const QStringList vParts = req.versionString.split(QLatin1Char('.'));
    if (vParts.size() >= 1 && !vParts[0].isEmpty()) meta.verMajor = static_cast<uint16_t>(qBound(0, vParts[0].toInt(), 65535));
    if (vParts.size() >= 2 && !vParts[1].isEmpty()) meta.verMinor = static_cast<uint16_t>(qBound(0, vParts[1].toInt(), 65535));
    if (vParts.size() >= 3 && !vParts[2].isEmpty()) meta.verRelease = static_cast<uint16_t>(qBound(0, vParts[2].toInt(), 65535));
    if (vParts.size() >= 4 && !vParts[3].isEmpty()) meta.verBuild = static_cast<uint16_t>(qBound(0, vParts[3].toInt(), 65535));

    if (cfg) {
        auto opt = [&](const QString& primary, const QString& secondary = QString()) -> QString {
            QString v = cfg->optionValue(primary).trimmed();
            if (v.isEmpty() && !secondary.isEmpty()) v = cfg->optionValue(secondary).trimmed();
            return v;
        };
        auto hasOpt = [&](const QString& key) -> bool {
            for (const auto& kv : cfg->options) {
                if (kv.first == key) return true;
            }
            return false;
        };
        if (hasOpt(QStringLiteral("option_windows_major_version"))) {
            meta.verMajor = static_cast<uint16_t>(qBound(0, opt(QStringLiteral("option_windows_major_version")).toInt(), 65535));
            meta.verMinor = static_cast<uint16_t>(qBound(0, opt(QStringLiteral("option_windows_mainor_version")).toInt(), 65535));
            meta.verRelease = static_cast<uint16_t>(qBound(0, opt(QStringLiteral("option_windows_release_version")).toInt(), 65535));
            meta.verBuild = static_cast<uint16_t>(qBound(0, opt(QStringLiteral("option_windows_build_version")).toInt(), 65535));
        }
        meta.company = opt(QStringLiteral("option_windows_company_info"), QStringLiteral("option_version_company"));
        const QString prod = opt(QStringLiteral("option_windows_product_info"), QStringLiteral("option_version_product"));
        if (!prod.isEmpty()) meta.product = prod;
        meta.copyright = opt(QStringLiteral("option_windows_copyright_info"), QStringLiteral("option_version_copyright"));
        const QString desc = opt(QStringLiteral("option_windows_description_info"), QStringLiteral("option_version_description"));
        if (!desc.isEmpty()) meta.description = desc;

        meta.useSplash = parseConfigBool(cfg, QStringLiteral("option_windows_use_splash"), true);
        const QString iconOpt = opt(QStringLiteral("option_windows_game_icon"));
        const QString splashOpt = opt(QStringLiteral("option_windows_splash_screen"));
        meta.iconPath = resolveProjectRelativeAsset(req.projectPath, iconOpt);
        meta.splashPath = resolveProjectRelativeAsset(req.projectPath, splashOpt);
    }

    // Standard GMS 1.4 fallback paths if config didn't specify them explicitly
    if (meta.iconPath.isEmpty() && !req.projectPath.isEmpty()) {
        const QString cfgDir = req.configName.isEmpty() ? QStringLiteral("Default") : req.configName;
        const QString cand = resolveProjectRelativeAsset(
            req.projectPath, QStringLiteral("Configs/%1/windows/runner_icon.ico").arg(cfgDir));
        if (QFileInfo::exists(cand)) meta.iconPath = cand;
    }
    if (meta.splashPath.isEmpty() && !req.projectPath.isEmpty()) {
        const QString cfgDir = req.configName.isEmpty() ? QStringLiteral("Default") : req.configName;
        const QString cand = resolveProjectRelativeAsset(
            req.projectPath, QStringLiteral("Configs/%1/windows/splash.png").arg(cfgDir));
        if (QFileInfo::exists(cand)) meta.splashPath = cand;
    }
    return meta;
}

#ifdef Q_OS_WIN
#pragma pack(push, 1)
struct WinIcoFileHeader {
    uint16_t reserved;
    uint16_t type;
    uint16_t count;
};
struct WinIcoDirEntry {
    uint8_t width;
    uint8_t height;
    uint8_t colorCount;
    uint8_t reserved;
    uint16_t planes;
    uint16_t bitCount;
    uint32_t bytesInRes;
    uint32_t imageOffset;
};
struct WinGrpIconDirEntry {
    uint8_t width;
    uint8_t height;
    uint8_t colorCount;
    uint8_t reserved;
    uint16_t planes;
    uint16_t bitCount;
    uint32_t bytesInRes;
    uint16_t id;
};
#pragma pack(pop)

QByteArray encodeQImageToIco(const QImage& src) {
    if (src.isNull()) return {};
    const int sizes[2] = {32, 16};
    std::vector<QByteArray> dibs;
    dibs.reserve(2);
    for (int sz : sizes) {
        const QImage img = src.scaled(sz, sz, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                               .convertToFormat(QImage::Format_ARGB32);
        QImage canvas(sz, sz, QImage::Format_ARGB32);
        canvas.fill(Qt::transparent);
        {
            QPainter p(&canvas);
            p.drawImage((sz - img.width()) / 2, (sz - img.height()) / 2, img);
        }
        const int maskRowBytes = ((sz + 31) / 32) * 4;
        const int xorBytes = sz * sz * 4;
        const int andBytes = maskRowBytes * sz;
        QByteArray dib;
        dib.resize(40 + xorBytes + andBytes);
        dib.fill(0);
        auto* p32 = reinterpret_cast<uint32_t*>(dib.data());
        p32[0] = 40;
        p32[1] = static_cast<uint32_t>(sz);
        p32[2] = static_cast<uint32_t>(sz * 2);
        reinterpret_cast<uint16_t*>(dib.data() + 12)[0] = 1;
        reinterpret_cast<uint16_t*>(dib.data() + 14)[0] = 32;
        p32[5] = static_cast<uint32_t>(xorBytes + andBytes);

        uint8_t* xorPtr = reinterpret_cast<uint8_t*>(dib.data() + 40);
        uint8_t* andPtr = xorPtr + xorBytes;
        for (int y = 0; y < sz; ++y) {
            const QRgb* scan = reinterpret_cast<const QRgb*>(canvas.constScanLine(sz - 1 - y));
            uint8_t* dstXor = xorPtr + y * sz * 4;
            uint8_t* dstAnd = andPtr + y * maskRowBytes;
            for (int x = 0; x < sz; ++x) {
                const QRgb px = scan[x];
                dstXor[x * 4 + 0] = static_cast<uint8_t>(qBlue(px));
                dstXor[x * 4 + 1] = static_cast<uint8_t>(qGreen(px));
                dstXor[x * 4 + 2] = static_cast<uint8_t>(qRed(px));
                dstXor[x * 4 + 3] = static_cast<uint8_t>(qAlpha(px));
                if (qAlpha(px) < 128) {
                    dstAnd[x / 8] |= static_cast<uint8_t>(0x80u >> (x & 7));
                }
            }
        }
        dibs.push_back(std::move(dib));
    }

    WinIcoFileHeader hdr{0, 1, static_cast<uint16_t>(dibs.size())};
    uint32_t offset = static_cast<uint32_t>(sizeof(WinIcoFileHeader) + dibs.size() * sizeof(WinIcoDirEntry));
    QByteArray out;
    out.append(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    for (size_t i = 0; i < dibs.size(); ++i) {
        WinIcoDirEntry e{};
        e.width = static_cast<uint8_t>(sizes[i]);
        e.height = static_cast<uint8_t>(sizes[i]);
        e.planes = 1;
        e.bitCount = 32;
        e.bytesInRes = static_cast<uint32_t>(dibs[i].size());
        e.imageOffset = offset;
        offset += e.bytesInRes;
        out.append(reinterpret_cast<const char*>(&e), sizeof(e));
    }
    for (const auto& d : dibs) out.append(d);
    return out;
}

struct EnumPeResEntry {
    bool isInt = false;
    WORD intId = 0;
    std::wstring strName;
    std::vector<WORD> langs;
};

BOOL CALLBACK enumPeLangProc(HMODULE, LPCWSTR, LPCWSTR, WORD lang, LONG_PTR lParam) {
    auto* langs = reinterpret_cast<std::vector<WORD>*>(lParam);
    langs->push_back(lang);
    return TRUE;
}

BOOL CALLBACK enumPeNameProc(HMODULE hMod, LPCWSTR type, LPWSTR name, LONG_PTR lParam) {
    auto* out = reinterpret_cast<std::vector<EnumPeResEntry>*>(lParam);
    EnumPeResEntry entry;
    if (IS_INTRESOURCE(name)) {
        entry.isInt = true;
        entry.intId = static_cast<WORD>(reinterpret_cast<uintptr_t>(name));
    } else {
        entry.isInt = false;
        entry.strName = name;
    }
    EnumResourceLanguagesW(hMod, type, name, enumPeLangProc, reinterpret_cast<LONG_PTR>(&entry.langs));
    out->push_back(std::move(entry));
    return TRUE;
}

// Builds a standard Win32 RT_VERSION (VS_VERSIONINFO) resource payload
QByteArray buildWin32VersionInfoBlob(const GmsWindowsPackageMeta& meta,
                                     const QString& internalName,
                                     const QString& originalFilename) {
    auto align4 = [](QByteArray& b) {
        while ((b.size() & 3) != 0) b.append('\0');
    };
    auto appendU16 = [](QByteArray& b, uint16_t v) {
        char buf[2];
        qToLittleEndian(v, buf);
        b.append(buf, 2);
    };
    auto appendU32 = [](QByteArray& b, uint32_t v) {
        char buf[4];
        qToLittleEndian(v, buf);
        b.append(buf, 4);
    };
    auto appendUtf16Z = [&](QByteArray& b, const QString& s) {
        const auto u = s.utf16();
        for (int i = 0; i < s.size(); ++i) appendU16(b, u[i]);
        appendU16(b, 0);
    };
    auto makeStringEntry = [&](const QString& key, const QString& val) -> QByteArray {
        QByteArray b;
        appendU16(b, 0);                                    // wLength (patched below)
        appendU16(b, static_cast<uint16_t>(val.size() + 1)); // wValueLength in WCHARs incl. NUL
        appendU16(b, 1);                                    // wType = text
        appendUtf16Z(b, key);
        align4(b);
        appendUtf16Z(b, val);
        const uint16_t len = static_cast<uint16_t>(b.size());
        qToLittleEndian(len, b.data());
        return b;
    };

    const QString verStr = QStringLiteral("%1.%2.%3.%4")
                               .arg(meta.verMajor)
                               .arg(meta.verMinor)
                               .arg(meta.verRelease)
                               .arg(meta.verBuild);

    // StringTable "040904b0" (US English, Unicode)
    QByteArray strTable;
    appendU16(strTable, 0);
    appendU16(strTable, 0);
    appendU16(strTable, 1);
    appendUtf16Z(strTable, QStringLiteral("040904b0"));
    align4(strTable);

    const QVector<QPair<QString, QString>> kv = {
        {QStringLiteral("CompanyName"), meta.company},
        {QStringLiteral("FileDescription"), meta.description},
        {QStringLiteral("FileVersion"), verStr},
        {QStringLiteral("InternalName"), internalName},
        {QStringLiteral("LegalCopyright"), meta.copyright},
        {QStringLiteral("OriginalFilename"), originalFilename},
        {QStringLiteral("ProductName"), meta.product},
        {QStringLiteral("ProductVersion"), verStr},
    };
    for (int i = 0; i < kv.size(); ++i) {
        if (i > 0) align4(strTable);
        strTable.append(makeStringEntry(kv[i].first, kv[i].second));
    }
    qToLittleEndian(static_cast<uint16_t>(strTable.size()), strTable.data());

    // StringFileInfo
    QByteArray sfi;
    appendU16(sfi, 0);
    appendU16(sfi, 0);
    appendU16(sfi, 1);
    appendUtf16Z(sfi, QStringLiteral("StringFileInfo"));
    align4(sfi);
    sfi.append(strTable);
    qToLittleEndian(static_cast<uint16_t>(sfi.size()), sfi.data());

    // Var "Translation" = (0x0409, 0x04B0)
    QByteArray varNode;
    appendU16(varNode, 0);
    appendU16(varNode, 4); // 4 bytes binary value
    appendU16(varNode, 0); // wType = binary
    appendUtf16Z(varNode, QStringLiteral("Translation"));
    align4(varNode);
    appendU16(varNode, 0x0409u);
    appendU16(varNode, 0x04B0u);
    qToLittleEndian(static_cast<uint16_t>(varNode.size()), varNode.data());

    // VarFileInfo
    QByteArray vfi;
    appendU16(vfi, 0);
    appendU16(vfi, 0);
    appendU16(vfi, 1);
    appendUtf16Z(vfi, QStringLiteral("VarFileInfo"));
    align4(vfi);
    vfi.append(varNode);
    qToLittleEndian(static_cast<uint16_t>(vfi.size()), vfi.data());

    // Root VS_VERSION_INFO
    QByteArray root;
    appendU16(root, 0);  // wLength (patched below)
    appendU16(root, 52); // sizeof(VS_FIXEDFILEINFO)
    appendU16(root, 0);  // wType = binary
    appendUtf16Z(root, QStringLiteral("VS_VERSION_INFO"));
    align4(root);

    // VS_FIXEDFILEINFO (52 bytes)
    const uint32_t verMS = (static_cast<uint32_t>(meta.verMajor) << 16) | static_cast<uint32_t>(meta.verMinor);
    const uint32_t verLS = (static_cast<uint32_t>(meta.verRelease) << 16) | static_cast<uint32_t>(meta.verBuild);
    appendU32(root, 0xFEEF04BDu); // dwSignature
    appendU32(root, 0x00010000u); // dwStrucVersion
    appendU32(root, verMS);       // dwFileVersionMS
    appendU32(root, verLS);       // dwFileVersionLS
    appendU32(root, verMS);       // dwProductVersionMS
    appendU32(root, verLS);       // dwProductVersionLS
    appendU32(root, 0x0000003Fu); // dwFileFlagsMask
    appendU32(root, 0x00000000u); // dwFileFlags
    appendU32(root, 0x00040004u); // dwFileOS = VOS_NT_WINDOWS32
    appendU32(root, 0x00000001u); // dwFileType = VFT_APP
    appendU32(root, 0x00000000u); // dwFileSubtype
    appendU32(root, 0x00000000u); // dwFileDateMS
    appendU32(root, 0x00000000u); // dwFileDateLS

    align4(root);
    root.append(sfi);
    align4(root);
    root.append(vfi);
    qToLittleEndian(static_cast<uint16_t>(root.size()), root.data());
    return root;
}

void patchPeIconAndVersionWin(const QString& exePath,
                              const GmsWindowsPackageMeta& meta,
                              const QString& internalName,
                              const QString& originalFilename) {
    if (!QFileInfo::exists(exePath)) return;

    // Strip any Mark-of-the-Web ADS and pre-existing Authenticode signature BEFORE
    // mutating PE resources so the output executable is a clean unsigned PE rather than
    // a binary with a corrupted/tampered signature (HashMismatch).
    stripZoneIdentifier(exePath);
    stripPeAuthenticodeSignature(exePath);

    // Load replacement icon bytes (if configured and readable)
    QByteArray icoBytes;
    if (!meta.iconPath.isEmpty() && QFileInfo::exists(meta.iconPath)) {
        QFile f(meta.iconPath);
        if (f.open(QIODevice::ReadOnly)) {
            const QByteArray raw = f.readAll();
            bool validIco = false;
            if (raw.size() >= static_cast<int>(sizeof(WinIcoFileHeader) + sizeof(WinIcoDirEntry))) {
                WinIcoFileHeader hdr{};
                std::memcpy(&hdr, raw.constData(), sizeof(hdr));
                if (hdr.reserved == 0 && hdr.type == 1 && hdr.count > 0 && hdr.count <= 32) {
                    const size_t dirEnd = sizeof(WinIcoFileHeader) + static_cast<size_t>(hdr.count) * sizeof(WinIcoDirEntry);
                    if (static_cast<size_t>(raw.size()) >= dirEnd) {
                        icoBytes = raw;
                        validIco = true;
                    }
                }
            }
            if (!validIco) {
                QImage img;
                if (img.loadFromData(raw)) {
                    icoBytes = encodeQImageToIco(img);
                }
            }
        }
    }

    const std::wstring wpath = QDir::toNativeSeparators(exePath).toStdWString();

    // 1. Inspect existing RT_GROUP_ICON, RT_ICON, RT_VERSION entries and immediately FreeLibrary
    std::vector<EnumPeResEntry> existingGroups;
    std::vector<EnumPeResEntry> existingIcons;
    std::vector<EnumPeResEntry> existingVersions;
    if (HMODULE hMod = LoadLibraryExW(wpath.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE)) {
        EnumResourceNamesW(hMod, RT_GROUP_ICON, enumPeNameProc, reinterpret_cast<LONG_PTR>(&existingGroups));
        EnumResourceNamesW(hMod, RT_ICON, enumPeNameProc, reinterpret_cast<LONG_PTR>(&existingIcons));
        EnumResourceNamesW(hMod, RT_VERSION, enumPeNameProc, reinterpret_cast<LONG_PTR>(&existingVersions));
        FreeLibrary(hMod);
    }

    HANDLE hUpd = BeginUpdateResourceW(wpath.c_str(), FALSE);
    if (!hUpd) return;

    bool ok = true;

    // 2. Replace icon group + icon images under the binary's original primary group ID
    //    (e.g. #152 for GMS Runner.exe, #3000 for IExpress wextract.exe)
    if (!icoBytes.isEmpty()) {
        WinIcoFileHeader hdr{};
        std::memcpy(&hdr, icoBytes.constData(), sizeof(hdr));

        // Remove all existing RT_GROUP_ICON & RT_ICON resources across all languages
        for (const auto& g : existingGroups) {
            LPCWSTR gName = g.isInt ? MAKEINTRESOURCEW(g.intId) : g.strName.c_str();
            for (WORD lang : g.langs) {
                UpdateResourceW(hUpd, RT_GROUP_ICON, gName, lang, nullptr, 0);
            }
        }
        for (const auto& ic : existingIcons) {
            LPCWSTR iName = ic.isInt ? MAKEINTRESOURCEW(ic.intId) : ic.strName.c_str();
            for (WORD lang : ic.langs) {
                UpdateResourceW(hUpd, RT_ICON, iName, lang, nullptr, 0);
            }
        }

        const bool useIntGrp = existingGroups.empty() ? true : existingGroups.front().isInt;
        const WORD grpIntId = existingGroups.empty() ? static_cast<WORD>(1) : existingGroups.front().intId;
        const std::wstring grpStrName = existingGroups.empty() ? std::wstring() : existingGroups.front().strName;
        const WORD iconLang = (!existingGroups.empty() && !existingGroups.front().langs.empty())
                                  ? existingGroups.front().langs.front()
                                  : MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US);

        std::vector<uint8_t> grpBuf(sizeof(WinIcoFileHeader) + static_cast<size_t>(hdr.count) * sizeof(WinGrpIconDirEntry));
        std::memcpy(grpBuf.data(), &hdr, sizeof(hdr));

        bool iconOk = true;
        for (uint16_t i = 0; i < hdr.count; ++i) {
            WinIcoDirEntry e{};
            std::memcpy(&e, icoBytes.constData() + sizeof(WinIcoFileHeader) + i * sizeof(WinIcoDirEntry), sizeof(e));
            if (e.imageOffset + e.bytesInRes > static_cast<uint32_t>(icoBytes.size())) {
                iconOk = false;
                break;
            }
            const uint16_t resId = static_cast<uint16_t>(1 + i);
            WinGrpIconDirEntry ge{};
            ge.width = e.width;
            ge.height = e.height;
            ge.colorCount = e.colorCount;
            ge.reserved = 0;
            ge.planes = e.planes ? e.planes : 1;
            ge.bitCount = e.bitCount ? e.bitCount : 32;
            ge.bytesInRes = e.bytesInRes;
            ge.id = resId;
            std::memcpy(grpBuf.data() + sizeof(WinIcoFileHeader) + i * sizeof(WinGrpIconDirEntry), &ge, sizeof(ge));

            if (!UpdateResourceW(hUpd, RT_ICON, MAKEINTRESOURCEW(resId), iconLang,
                                 const_cast<char*>(icoBytes.constData() + e.imageOffset), e.bytesInRes)) {
                iconOk = false;
                break;
            }
        }
        if (iconOk) {
            LPCWSTR targetGrp = useIntGrp ? MAKEINTRESOURCEW(grpIntId) : grpStrName.c_str();
            if (!UpdateResourceW(hUpd, RT_GROUP_ICON, targetGrp, iconLang,
                                 grpBuf.data(), static_cast<DWORD>(grpBuf.size()))) {
                iconOk = false;
            }
        }
        if (!iconOk) ok = false;
    }

    // 3. Replace RT_VERSION #1 with project version/metadata
    {
        for (const auto& v : existingVersions) {
            LPCWSTR vName = v.isInt ? MAKEINTRESOURCEW(v.intId) : v.strName.c_str();
            for (WORD lang : v.langs) {
                UpdateResourceW(hUpd, RT_VERSION, vName, lang, nullptr, 0);
            }
        }
        QByteArray verBlob = buildWin32VersionInfoBlob(meta, internalName, originalFilename);
        const WORD verLang = MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US);
        if (!UpdateResourceW(hUpd, RT_VERSION, MAKEINTRESOURCEW(1), verLang,
                             verBlob.data(), static_cast<DWORD>(verBlob.size()))) {
            ok = false;
        }
    }

    EndUpdateResourceW(hUpd, ok ? FALSE : TRUE);
    updatePeCheckSum(exePath);
}

QString toIExpressNativePath(const QString& path) {
    const QString native = QDir::toNativeSeparators(path);
    bool allAscii = true;
    for (QChar ch : native) {
        if (ch.unicode() >= 128) {
            allAscii = false;
            break;
        }
    }
    if (allAscii) return native;
    const std::wstring w = native.toStdWString();
    const DWORD needed = GetShortPathNameW(w.c_str(), nullptr, 0);
    if (needed > 0) {
        std::wstring shortBuf(needed, L'\0');
        const DWORD len = GetShortPathNameW(w.c_str(), shortBuf.data(), needed);
        if (len > 0 && len < needed) {
            shortBuf.resize(len);
            return QString::fromStdWString(shortBuf);
        }
    }
    return native;
}

QString resolveWindowsIExpressExe() {
    const QString sysRoot = qEnvironmentVariable("SystemRoot", QStringLiteral("C:\\Windows"));
    const QString wow64 = QDir(sysRoot).filePath(QStringLiteral("SysWOW64/iexpress.exe"));
    if (QFileInfo::exists(wow64)) return QDir::toNativeSeparators(wow64);
    const QString sys32 = QDir(sysRoot).filePath(QStringLiteral("System32/iexpress.exe"));
    if (QFileInfo::exists(sys32)) return QDir::toNativeSeparators(sys32);
    return {};
}

bool buildIExpressSingleExe(const QString& stageDir,
                            const QString& innerExeName,
                            const QString& finalDestPath,
                            const QString& gameName,
                            const GmsWindowsPackageMeta& meta,
                            const std::function<void(const QString&)>& logFn,
                            QString* errorOut) {
    const QString iexpressExe = resolveWindowsIExpressExe();
    if (iexpressExe.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Fatal Error: Windows IExpress.exe was not found in SystemRoot\\SysWOW64 or System32.");
        return false;
    }

    // Warn if staging directory has nested subdirectories (IExpress only packs flat files)
    const QStringList subDirs = QDir(stageDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (!subDirs.isEmpty() && logFn) {
        logFn(QStringLiteral("Warning: Single runtime executable (IExpress) does not preserve Included Files subdirectories (%1). "
                             "Use 'Compressed Applications zip (*.zip)' if your game relies on subfolders.")
                  .arg(subDirs.join(QStringLiteral(", "))));
    }

    QStringList stageFiles = QDir(stageDir).entryList(QDir::Files | QDir::NoDotAndDotDot, QDir::Name);
    if (stageFiles.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Staging directory contains no files to package.");
        return false;
    }
    // Put innerExeName first as FILE0 for neatness
    const int exeIdx = stageFiles.indexOf(innerExeName);
    if (exeIdx > 0) {
        stageFiles.move(exeIdx, 0);
    }

    const QString workDir = QDir(QDir::tempPath()).filePath(
        QStringLiteral("gm_iexpress_%1").arg(QUuid::createUuid().toString(QUuid::Id128)));
    if (!QDir().mkpath(workDir)) {
        if (errorOut) *errorOut = QStringLiteral("Unable to create IExpress temp directory: %1").arg(workDir);
        return false;
    }
    struct WorkDirGuard {
        QString dir;
        ~WorkDirGuard() {
            if (!dir.isEmpty()) QDir(dir).removeRecursively();
        }
    } workGuard{workDir};

    const QString tempOutExe = QDir(workDir).filePath(gameName + QStringLiteral(".exe"));
    const QString sedPath = QDir(workDir).filePath(QStringLiteral("__SelfExtractingArchive_file__.sed"));
    QString srcDirNative = toIExpressNativePath(stageDir);
    if (!srcDirNative.endsWith(QLatin1Char('\\'))) srcDirNative += QLatin1Char('\\');
    const QString targetNative = toIExpressNativePath(tempOutExe);

    // Build exact GMS 1.4 IExpress directive (.sed)
    QString sed;
    sed += QStringLiteral("[Version]\r\n");
    sed += QStringLiteral("Class=IEXPRESS\r\n");
    sed += QStringLiteral("SEDVersion=3\r\n");
    sed += QStringLiteral("[Options]\r\n");
    sed += QStringLiteral("PackagePurpose=InstallApp\r\n");
    sed += QStringLiteral("ShowInstallProgramWindow=0\r\n"); // 0 = Default (SW_SHOWNORMAL); 1 = Hidden (SW_HIDE)
    sed += QStringLiteral("HideExtractAnimation=1\r\n");
    sed += QStringLiteral("UseLongFileName=1\r\n");
    sed += QStringLiteral("InsideCompressed=0\r\n");
    sed += QStringLiteral("CAB_FixedSize=0\r\n");
    sed += QStringLiteral("CAB_ResvCodeSigning=0\r\n");
    sed += QStringLiteral("RebootMode=N\r\n");
    sed += QStringLiteral("InstallPrompt=%InstallPrompt%\r\n");
    sed += QStringLiteral("DisplayLicense=%DisplayLicense%\r\n");
    sed += QStringLiteral("FinishMessage=%FinishMessage%\r\n");
    sed += QStringLiteral("TargetName=%TargetName%\r\n");
    sed += QStringLiteral("FriendlyName=%FriendlyName%\r\n");
    sed += QStringLiteral("AppLaunched=%AppLaunched%\r\n");
    sed += QStringLiteral("PostInstallCmd=%PostInstallCmd%\r\n");
    sed += QStringLiteral("AdminQuietInstCmd=%AdminQuietInstCmd%\r\n");
    sed += QStringLiteral("UserQuietInstCmd=%UserQuietInstCmd%\r\n");
    sed += QStringLiteral("SourceFiles=SourceFiles\r\n");
    sed += QStringLiteral("[Strings]\r\n");
    sed += QStringLiteral("InstallPrompt=\r\n");
    sed += QStringLiteral("DisplayLicense=\r\n");
    sed += QStringLiteral("FinishMessage=\r\n");
    sed += QStringLiteral("TargetName=%1\r\n").arg(targetNative);
    sed += QStringLiteral("FriendlyName=%1\r\n").arg(meta.product.isEmpty() ? gameName : meta.product);
    sed += QStringLiteral("AppLaunched=%1\r\n").arg(innerExeName);
    sed += QStringLiteral("PostInstallCmd=<None>\r\n");
    sed += QStringLiteral("AdminQuietInstCmd=\r\n");
    sed += QStringLiteral("UserQuietInstCmd=\r\n");
    for (int i = 0; i < stageFiles.size(); ++i) {
        sed += QStringLiteral("FILE%1=\"%2\"\r\n").arg(i).arg(stageFiles[i]);
    }
    sed += QStringLiteral("[SourceFiles]\r\n");
    sed += QStringLiteral("SourceFiles0=%1\r\n").arg(srcDirNative);
    sed += QStringLiteral("[SourceFiles0]\r\n");
    for (int i = 0; i < stageFiles.size(); ++i) {
        sed += QStringLiteral("%FILE%1%=\r\n").arg(i);
    }

    {
        QFile sedFile(sedPath);
        if (!sedFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            if (errorOut) *errorOut = QStringLiteral("Failed writing IExpress directive file: %1").arg(sedPath);
            return false;
        }
        // IExpress uses ANSI GetPrivateProfileStringA -> write system local 8-bit encoding without UTF-8 BOM
        sedFile.write(sed.toLocal8Bit());
    }

    if (logFn) {
        logFn(QStringLiteral("Packaging single runtime executable via IExpress (%1 file(s))...").arg(stageFiles.size()));
    }

    QProcess proc;
    proc.setWorkingDirectory(workDir);
    proc.setProgram(iexpressExe);
    proc.setArguments({QStringLiteral("/N"), QStringLiteral("/Q"),
                       QStringLiteral("__SelfExtractingArchive_file__.sed")});
    proc.start();
    if (!proc.waitForStarted(15000)) {
        if (errorOut) *errorOut = QStringLiteral("Failed to start IExpress.exe: %1").arg(proc.errorString());
        return false;
    }
    while (!proc.waitForFinished(50)) {
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 20);
    }

    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0 || !QFileInfo::exists(tempOutExe) ||
        QFileInfo(tempOutExe).size() <= 0) {
        const QString errOut = QString::fromLocal8Bit(proc.readAllStandardError() + proc.readAllStandardOutput()).trimmed();
        if (errorOut) {
            *errorOut = QStringLiteral("IExpress packaging failed (exit code %1)%2")
                            .arg(proc.exitCode())
                            .arg(errOut.isEmpty() ? QString() : QStringLiteral(": ") + errOut);
        }
        return false;
    }

    // Patch outer self-extracting executable icon (#3000) and version info (#1)
    patchPeIconAndVersionWin(tempOutExe, meta, gameName, QFileInfo(finalDestPath).fileName());

    // Copy finished single executable to user's Unicode destination path
    QDir().mkpath(QFileInfo(finalDestPath).absolutePath());
    if (QFile::exists(finalDestPath) && !QFile::remove(finalDestPath)) {
        if (errorOut) *errorOut = QStringLiteral("Cannot overwrite destination executable (file may be in use): %1").arg(finalDestPath);
        return false;
    }
    if (!QFile::copy(tempOutExe, finalDestPath)) {
        if (errorOut) *errorOut = QStringLiteral("Failed to copy packaged executable to: %1").arg(finalDestPath);
        return false;
    }
    stripZoneIdentifier(finalDestPath);
    return true;
}
#endif

void parseVersionQuad(const QString& ver, int& mv, int& iv, int& rv, int& bv) {
    mv = 1;
    iv = 0;
    rv = 0;
    bv = 0;
    const QStringList parts = ver.split(QLatin1Char('.'));
    if (parts.size() > 0) mv = parts[0].toInt();
    if (parts.size() > 1) iv = parts[1].toInt();
    if (parts.size() > 2) rv = parts[2].toInt();
    if (parts.size() > 3) bv = parts[3].toInt();
}

int removeDirContentsCount(const QString& dirPath) {
    QDir d(dirPath);
    if (!d.exists()) {
        return 0;
    }
    int count = 0;
    QDirIterator it(dirPath, QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        ++count;
    }
    d.removeRecursively();
    return count;
}

} // namespace

ToolchainRunner::ToolchainRunner(QObject* parent) : QObject(parent) {}

ToolchainRunner::~ToolchainRunner() {
    stop();
    // Wait cleanly for any cancelled background compile thread while pumping events
    // so GUI-thread font bake dispatches (if any) cannot deadlock on shutdown.
    for (const auto& t : m_compileThreads) {
        while (t && t->isRunning()) {
            QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 10);
            t->wait(10);
        }
    }
}

bool ToolchainRunner::isBusy() const {
    return m_stage != Stage::Idle;
}

QString ToolchainRunner::sanitizeGameName(const QString& rawName) {
    QString out;
    out.reserve(rawName.size());
    for (const QChar ch : rawName) {
        if (ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('-')) {
            out.append(ch);
        } else if (ch.isSpace()) {
            out.append(QLatin1Char('_'));
        }
    }
    if (out.isEmpty()) {
        return QStringLiteral("Untitled");
    }
    return out;
}

QStringList ToolchainRunner::splitCommandArgs(const QString& raw) {
    QStringList args;
    QString cur;
    bool inQuotes = false;
    QChar quoteChar;
    for (int i = 0; i < raw.size(); ++i) {
        const QChar ch = raw[i];
        if (inQuotes) {
            if (ch == quoteChar) {
                inQuotes = false;
            } else if (ch == QLatin1Char('\\') && i + 1 < raw.size() && raw[i + 1] == quoteChar) {
                cur.append(quoteChar);
                ++i;
            } else {
                cur.append(ch);
            }
        } else if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
            inQuotes = true;
            quoteChar = ch;
        } else if (ch.isSpace()) {
            if (!cur.isEmpty()) {
                args.append(cur);
                cur.clear();
            }
        } else {
            cur.append(ch);
        }
    }
    if (!cur.isEmpty()) {
        args.append(cur);
    }
    return args;
}

QString ToolchainRunner::resolveBuiltInCompiler() {
#ifdef Q_OS_WIN
    const QString exeName = QStringLiteral("gm-compiler.exe");
#else
    const QString exeName = QStringLiteral("gm-compiler");
#endif
    const QStringList searchDirs = {
        QCoreApplication::applicationDirPath(),
        QDir::currentPath(),
        QDir(QDir::currentPath()).filePath(QStringLiteral("build")),
    };
    for (const QString& dir : searchDirs) {
        if (dir.isEmpty()) continue;
        const QString cand = QDir(dir).filePath(exeName);
        if (QFileInfo::exists(cand)) {
            return QDir::toNativeSeparators(QFileInfo(cand).absoluteFilePath());
        }
    }
    return {};
}

QString ToolchainRunner::resolveGmsRunner(const AppSettings& settings, const QString& compilerPath) {
    return resolveGmsRunnerForTarget(settings, compilerPath, Gm8ExtensionManager::hostPlatformName());
}

QString ToolchainRunner::resolveGmsRunnerForTarget(const AppSettings& settings,
                                                   const QString& compilerPath,
                                                   const QString& targetPlatformDir) {
    const QString plat = targetPlatformDir.trimmed().toLower();
    const bool isHostTarget = (plat == Gm8ExtensionManager::hostPlatformName());
    if (isHostTarget) {
        const QString configured = settings.gmsRunnerPath.trimmed();
        if (!configured.isEmpty() && QFileInfo::exists(configured)) {
            return QDir::toNativeSeparators(QFileInfo(configured).absoluteFilePath());
        }
    }

    const QString appDir = QCoreApplication::applicationDirPath();
    QStringList searchDirs;
    searchDirs << QDir(appDir).filePath(QStringLiteral("runtime/gms/%1").arg(plat));
    searchDirs << QDir(appDir).filePath(QStringLiteral("../Resources/runtime/gms/%1").arg(plat));
    searchDirs << QDir(appDir).filePath(QStringLiteral("../runtime/gms/%1").arg(plat));
    searchDirs << QDir(QDir::currentPath()).filePath(QStringLiteral("runtime/gms/%1").arg(plat));
    if (isHostTarget) {
        searchDirs << Gm8ExtensionManager::ideGmsRuntimeDir();
        searchDirs << QDir(appDir).filePath(QStringLiteral("runtime/gms"));
        if (!compilerPath.isEmpty()) {
            searchDirs << QFileInfo(compilerPath).absolutePath();
        }
        searchDirs << appDir;
    }

    QStringList candidates;
    if (plat == QStringLiteral("windows")) {
        candidates = {QStringLiteral("Runner.exe")};
    } else if (plat == QStringLiteral("macos")) {
        candidates = {
            QStringLiteral("YoYoRunner.app/Contents/MacOS/Mac_Runner"),
            QStringLiteral("YoYo Runner.app/Contents/MacOS/Mac_Runner"),
            QStringLiteral("Mac_Runner"),
            QStringLiteral("runner"),
        };
    } else {
        candidates = {QStringLiteral("runner"), QStringLiteral("Runner")};
    }

    for (const QString& dirPath : searchDirs) {
        if (dirPath.isEmpty()) continue;
        const QDir dir(dirPath);
        for (const QString& name : candidates) {
            const QString cand = dir.filePath(name);
            if (QFileInfo::exists(cand)) {
                return QDir::toNativeSeparators(QFileInfo(cand).absoluteFilePath());
            }
        }
    }
    return {};
}

QString ToolchainRunner::resolveGm8RunnerDataPath(const AppSettings& settings) {
    const QString p = settings.gm8RunnerPath.trimmed();
    if (p.isEmpty()) {
        return {};
    }
    const QFileInfo fi(p);
    if (fi.isFile() && fi.fileName().compare(QStringLiteral("rundata"), Qt::CaseInsensitive) == 0) {
        return QDir::toNativeSeparators(fi.absoluteFilePath());
    }
    const QDir dir = fi.isDir() ? QDir(fi.absoluteFilePath()) : fi.dir();
    const QString rd = dir.filePath(QStringLiteral("rundata"));
    if (QFileInfo::exists(rd) && QFileInfo::exists(dir.filePath(QStringLiteral("dxdata")))) {
        return QDir::toNativeSeparators(QFileInfo(rd).absoluteFilePath());
    }
    return {};
}

QStringList ToolchainRunner::buildGmsCompilerArgs(const BuildRequest& req,
                                                  const QString& tempDir,
                                                  const QString& cacheDir,
                                                  const QString& outDir,
                                                  const QString& compilerDir) {
    const GmsTargetSpec spec = targetSpecForName(req.targetName);
    const QString gameName = sanitizeGameName(req.projectName);
    const QString cfgName = req.configName.isEmpty() ? QStringLiteral("Default") : req.configName;

    int mv = 1, iv = 0, rv = 0, bv = 0;
    parseVersionQuad(req.versionString, mv, iv, rv, bv);

    QStringList args;
    args << QStringLiteral("/c")
         << QStringLiteral("/m=%1").arg(spec.machine)
         << QStringLiteral("/config=%1").arg(cfgName)
         << QStringLiteral("/tgt=%1").arg(spec.targetMask)
         << QStringLiteral("/obob=True")
         << QStringLiteral("/obpp=False")
         << QStringLiteral("/obru=True")
         << QStringLiteral("/obes=False")
         << QStringLiteral("/i=3")
         << QStringLiteral("/j=%1").arg(qBound(1, req.settings.maxParallelJobs, 32));

    if (spec.isYyc) {
        const QString yycDir = QDir(compilerDir).filePath(QStringLiteral("YYC"));
        if (QDir(yycDir).exists()) {
            args << QStringLiteral("/llS=%1").arg(QDir::toNativeSeparators(yycDir));
        }
    } else {
        args << QStringLiteral("/cvm");
    }

    args << QStringLiteral("/tp=%1").arg(qMax(256, req.texturePageSize))
         << QStringLiteral("/mv=%1").arg(mv)
         << QStringLiteral("/iv=%1").arg(iv)
         << QStringLiteral("/rv=%1").arg(rv)
         << QStringLiteral("/bv=%1").arg(bv)
         << QStringLiteral("/gn=%1").arg(gameName)
         << QStringLiteral("/td=%1").arg(QDir::toNativeSeparators(tempDir))
         << QStringLiteral("/cd=%1").arg(QDir::toNativeSeparators(cacheDir))
         << QStringLiteral("/sh=%1").arg(req.shortCircuit ? QStringLiteral("True") : QStringLiteral("False"));

    if (req.settings.verboseCompileCommands) {
        args << QStringLiteral("/v");
    }
    if (req.mode == BuildMode::Run || req.mode == BuildMode::Debug) {
        args << QStringLiteral("/trun");
    }
    if (req.mode == BuildMode::Debug) {
        args << QStringLiteral("/dbg")
             << QStringLiteral("/dbgp=%1").arg(qBound(1024, req.settings.debuggerPort, 65535));
    }
    if (req.settings.neverLaunchFullscreen && (req.mode == BuildMode::Run || req.mode == BuildMode::Debug)) {
        args << QStringLiteral("/nofs");
    }
    args << QStringLiteral("/hip=127.0.0.1")
         << QStringLiteral("/hprt=%1").arg(qBound(1024, req.settings.webServerPortFrom, 65535))
         << QStringLiteral("/o=%1").arg(QDir::toNativeSeparators(outDir));

    if (!req.settings.gmsExtraCompilerArgs.trimmed().isEmpty()) {
        args << splitCommandArgs(req.settings.gmsExtraCompilerArgs);
    }

    args << QDir::toNativeSeparators(req.projectPath);
    return args;
}

bool ToolchainRunner::start(const BuildRequest& request) {
    if (isBusy()) {
        emit outputLine(tr("A build or running session is already active. Stop it before starting a new one."));
        return false;
    }

    m_activeRequest = request;
    m_stopping = false;
    m_stdoutPending.clear();
    m_stderrPending.clear();

    if (request.mode == BuildMode::Clean) {
        return cleanCache(request);
    }

    if (!request.projectSnapshot && (request.projectPath.isEmpty() || !QFileInfo::exists(request.projectPath))) {
        emit outputLine(tr("Error: Project file does not exist: %1").arg(request.projectPath));
        emit statusChanged(tr("Build Failed"));
        emit finished(false, -1, tr("Project file missing."));
        return false;
    }

    if (request.dialect == ProjectDialect::GMS14) {
        startGmsBuild();
    } else {
        startGm8Build();
    }
    return isBusy();
}

namespace {

void applyExtraCompilerArgs(const QString& rawExtra, compiler::CompileOptions& opts) {
    if (rawExtra.trimmed().isEmpty()) {
        return;
    }
    for (const QString& a : ToolchainRunner::splitCommandArgs(rawExtra)) {
        if (a == QStringLiteral("/v") || a == QStringLiteral("-v") || a == QStringLiteral("--verbose")) {
            opts.verbose = true;
            continue;
        }
        if (a == QStringLiteral("/dbg") || a == QStringLiteral("--dbg") || a == QStringLiteral("--debug")) {
            opts.debugMode = true;
            continue;
        }
        if (a == QStringLiteral("/nofs") || a == QStringLiteral("--nofs")) {
            opts.noFullscreen = true;
            continue;
        }
        const int eq = a.indexOf(QLatin1Char('='));
        if (eq > 0 && (a.startsWith(QLatin1Char('/')) || a.startsWith(QLatin1Char('-')))) {
            QString key = a.left(eq).toLower();
            while (key.startsWith(QLatin1Char('/')) || key.startsWith(QLatin1Char('-'))) key.remove(0, 1);
            const QString val = a.mid(eq + 1);
            if (key == QStringLiteral("tp") || key == QStringLiteral("texturepage")) opts.texturePageSize = val.toInt();
            else if (key == QStringLiteral("j") || key == QStringLiteral("jobs")) opts.maxThreads = val.toInt();
            else if (key == QStringLiteral("rd") || key == QStringLiteral("rundata")) opts.gm8RunnerDataPath = val;
            else if (key == QStringLiteral("dx") || key == QStringLiteral("dxdata")) opts.gm8DxDataPath = val;
            else if (key == QStringLiteral("enc") || key == QStringLiteral("encoding")) opts.gmkLegacyEncoding = val;
            else if (key == QStringLiteral("sh") || key == QStringLiteral("shortcircuit")) {
                opts.shortCircuit = (val.toLower() != QStringLiteral("false") && val != QStringLiteral("0"));
            }
        }
    }
}

} // namespace

void ToolchainRunner::startGmsBuild() {
    const GmsTargetSpec spec = targetSpecForName(m_activeRequest.targetName);
    m_resolvedCompiler = resolveBuiltInCompiler();
    m_resolvedRunner = resolveGmsRunnerForTarget(m_activeRequest.settings, m_resolvedCompiler, spec.runtimeSubdir);

    const QString gameName = sanitizeGameName(m_activeRequest.projectName);
    const QString baseTemp = m_activeRequest.settings.tempDirectory.isEmpty()
                                 ? QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                                 : m_activeRequest.settings.tempDirectory;
    const QString baseCache = m_activeRequest.settings.assetCacheDirectory.isEmpty()
                                  ? QDir(baseTemp).filePath(QStringLiteral("gm_qt_cache"))
                                  : m_activeRequest.settings.assetCacheDirectory;

    m_buildTempDir = QDir(baseTemp).filePath(QStringLiteral("gm_qt_build_%1").arg(gameName));
    m_buildCacheDir = QDir(baseCache).filePath(QStringLiteral("cache_%1").arg(gameName));
    m_buildOutputDir = QDir(m_buildTempDir).filePath(QStringLiteral("out"));

    QDir().mkpath(m_buildTempDir);
    QDir().mkpath(m_buildCacheDir);
    QDir().mkpath(m_buildOutputDir);

    // Purge any stale .yydebug files left over from prior Debug (F6) runs so Runner.exe
    // never auto-loads mismatched debug symbols on a subsequent Run (F5) or Export build.
    {
        QDir outDirObj(m_buildOutputDir);
        for (const QString& dbgName : outDirObj.entryList({QStringLiteral("*.yydebug")}, QDir::Files)) {
            outDirObj.remove(dbgName);
        }
    }

    const QString cfgName = m_activeRequest.configName.isEmpty() ? QStringLiteral("Default") : m_activeRequest.configName;
    int mv = 1, iv = 0, rv = 0, bv = 0;
    parseVersionQuad(m_activeRequest.versionString, mv, iv, rv, bv);

    compiler::CompileOptions compileOpts;
    compileOpts.projectPath = m_activeRequest.projectPath;
    compileOpts.outputDir = m_buildOutputDir;
    compileOpts.cacheDir = m_buildCacheDir;
    compileOpts.gameName = gameName;
    compileOpts.configName = cfgName;
    compileOpts.targetMachine = spec.machine;
    compileOpts.targetMask = spec.targetMask;
    compileOpts.texturePageSize = qMax(256, m_activeRequest.texturePageSize);
    compileOpts.maxThreads = qBound(1, m_activeRequest.settings.maxParallelJobs, 32);
    compileOpts.debugMode = (m_activeRequest.mode == BuildMode::Debug);
    compileOpts.verbose = m_activeRequest.settings.verboseCompileCommands;
    compileOpts.noFullscreen = m_activeRequest.settings.neverLaunchFullscreen &&
                               (m_activeRequest.mode == BuildMode::Run || m_activeRequest.mode == BuildMode::Debug);
    compileOpts.shortCircuit = m_activeRequest.shortCircuit;
    compileOpts.debuggerPort = qBound(1024, m_activeRequest.settings.debuggerPort, 65535);
    compileOpts.versionMajor = mv;
    compileOpts.versionMinor = iv;
    compileOpts.versionRelease = rv;
    compileOpts.versionBuild = bv;
    applyExtraCompilerArgs(m_activeRequest.settings.gmsExtraCompilerArgs, compileOpts);

    // Pre-bake any dirty/unbaked font atlases on the GUI thread before spawning the worker thread
    if (m_activeRequest.projectSnapshot) {
        for (int i = 0; i < m_activeRequest.projectSnapshot->fonts.slotCount(); ++i) {
            if (auto* f = m_activeRequest.projectSnapshot->fonts.atSlot(i)) {
                if (f->atlasDirty || f->atlasImage.isNull() || f->glyphs.isEmpty()) {
                    FontAtlasBaker::bake(*f);
                }
            }
        }
    }

    if (m_activeRequest.settings.showCommandsInCompile) {
        emit outputLine(tr("In-process compile (GMS 1.4): %1 [config=%2, target=%3, tp=%4]")
                            .arg(gameName, cfgName, m_activeRequest.targetName)
                            .arg(compileOpts.texturePageSize));
    }

    startInProcessCompile(compileOpts);
}

void ToolchainRunner::startGm8Build() {
    m_resolvedCompiler = resolveBuiltInCompiler();
    m_resolvedRunner = m_activeRequest.settings.gm8RunnerPath.trimmed();

    const QString gameName = sanitizeGameName(m_activeRequest.projectName);
    const QString baseTemp = m_activeRequest.settings.tempDirectory.isEmpty()
                                 ? QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                                 : m_activeRequest.settings.tempDirectory;
    const QString baseCache = m_activeRequest.settings.assetCacheDirectory.isEmpty()
                                  ? QDir(baseTemp).filePath(QStringLiteral("gm_qt_cache"))
                                  : m_activeRequest.settings.assetCacheDirectory;
    m_buildTempDir = QDir(baseTemp).filePath(QStringLiteral("gm_qt_gm8_%1").arg(gameName));
    m_buildCacheDir = QDir(baseCache).filePath(QStringLiteral("cache_%1").arg(gameName));
    m_buildOutputDir = m_activeRequest.outputTargetPath.isEmpty()
                           ? QDir(m_buildTempDir).filePath(gameName + QStringLiteral(".exe"))
                           : m_activeRequest.outputTargetPath;
    QDir().mkpath(m_buildTempDir);
    QDir().mkpath(QFileInfo(m_buildOutputDir).absolutePath());
    QDir().mkpath(m_buildCacheDir);

    if (QFile::exists(m_buildOutputDir)) {
        QFile::remove(m_buildOutputDir);
    }

    compiler::CompileOptions compileOpts;
    compileOpts.projectPath = m_activeRequest.projectPath;
    compileOpts.outputDir = m_buildOutputDir;
    compileOpts.cacheDir = m_buildCacheDir;
    compileOpts.gameName = gameName;
    compileOpts.maxThreads = qBound(1, m_activeRequest.settings.maxParallelJobs, 32);
    compileOpts.gmkLegacyEncoding = m_activeRequest.settings.gmkLegacyEncoding;
    compileOpts.gm8RunnerDataPath = resolveGm8RunnerDataPath(m_activeRequest.settings);
    compileOpts.verbose = m_activeRequest.settings.verboseCompileCommands;
    compileOpts.debugMode = (m_activeRequest.mode == BuildMode::Debug);
    compileOpts.noFullscreen = m_activeRequest.settings.neverLaunchFullscreen &&
                               (m_activeRequest.mode == BuildMode::Run || m_activeRequest.mode == BuildMode::Debug);
    applyExtraCompilerArgs(m_activeRequest.settings.gm8ExtraCompilerArgs, compileOpts);

    if (m_activeRequest.settings.showCommandsInCompile) {
        emit outputLine(tr("In-process compile (%1): %2 -> %3")
                            .arg(DialectFeatureProfile::displayName(m_activeRequest.dialect),
                                 gameName,
                                 QDir::toNativeSeparators(m_buildOutputDir)));
    }

    startInProcessCompile(compileOpts);
}

void ToolchainRunner::startInProcessCompile(const compiler::CompileOptions& baseOpts) {
    m_stage = Stage::Compiling;
    emit busyChanged(true);
    emit statusChanged(tr("Compiling..."));

    const quint64 gen = ++m_buildGen;
    auto cancelFlag = std::make_shared<std::atomic<bool>>(false);
    m_cancelFlag = cancelFlag;

    QPointer<ToolchainRunner> self(this);
    compiler::CompileOptions opts = baseOpts;
    opts.cancelRequested = cancelFlag.get();
    opts.onLog = [self, gen](const QString& line) {
        if (!self) return;
        QMetaObject::invokeMethod(self, [self, gen, line]() {
            if (self && self->m_buildGen == gen) {
                emit self->outputLine(line);
            }
        }, Qt::QueuedConnection);
    };

    const std::shared_ptr<Project> snapshot = m_activeRequest.projectSnapshot;

    // Prune finished thread pointers
    m_compileThreads.erase(
        std::remove_if(m_compileThreads.begin(), m_compileThreads.end(),
                       [](const QPointer<QThread>& t) { return t.isNull() || t->isFinished(); }),
        m_compileThreads.end());

    QThread* thread = QThread::create([self, gen, snapshot, opts, cancelFlag]() {
        compiler::CompileResult res;
        if (snapshot) {
            res = compiler::CompilerDriver::compileProject(*snapshot, opts);
        } else {
            res = compiler::CompilerDriver::compileProjectFile(opts);
        }
        if (self) {
            QMetaObject::invokeMethod(self, [self, gen, res = std::move(res)]() {
                if (self) {
                    self->onInProcessCompileFinished(gen, res);
                }
            }, Qt::QueuedConnection);
        }
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    m_compileThreads.append(thread);
    thread->start();
}

void ToolchainRunner::onInProcessCompileFinished(quint64 generation, const compiler::CompileResult& result) {
    if (generation != m_buildGen) {
        return; // Stale callback from a stopped/superseded build
    }
    m_cancelFlag.reset();

    if (m_stopping) {
        finishSession(false, -1, tr("Build stopped by user."));
        return;
    }

    for (const auto& diag : result.diagnostics) {
        const QString sev = (diag.severity == compiler::DiagnosticSeverity::Error)
                                ? QStringLiteral("ERROR")
                                : (diag.severity == compiler::DiagnosticSeverity::Warning
                                       ? QStringLiteral("WARNING")
                                       : QStringLiteral("INFO"));
        if (!diag.resourceName.isEmpty()) {
            emit outputLine(QStringLiteral("%1 [%2:%3:%4]: %5")
                                .arg(sev, diag.resourceName)
                                .arg(diag.line)
                                .arg(diag.column)
                                .arg(diag.message));
        } else {
            emit outputLine(QStringLiteral("%1: %2").arg(sev, diag.message));
        }
    }

    if (!result.ok) {
        emit outputLine(tr("Compile failed (%1 ms).").arg(result.elapsedMs));
        emit statusChanged(tr("Build Failed"));
        finishSession(false, 1, tr("Compile failed."));
        return;
    }

    if (m_activeRequest.dialect != ProjectDialect::GMS14) {
        const bool builtExeExists = QFileInfo::exists(m_buildOutputDir) && QFileInfo(m_buildOutputDir).isFile();

        if (m_activeRequest.mode == BuildMode::CreateExecutable) {
            if (builtExeExists) {
                emit outputLine(tr("Created executable: %1 (%2 bytes)")
                                    .arg(QDir::toNativeSeparators(m_buildOutputDir))
                                    .arg(QFileInfo(m_buildOutputDir).size()));
                emit statusChanged(tr("Build Succeeded"));
                finishSession(true, 0, tr("Export completed successfully."));
            } else {
                emit outputLine(tr("GM 8.x build finished (no output file verified at %1).")
                                    .arg(QDir::toNativeSeparators(m_buildOutputDir)));
                emit statusChanged(tr("Done"));
                finishSession(true, 0, tr("GM 8.x build completed."));
            }
            return;
        }

        if (builtExeExists) {
#ifdef Q_OS_WIN
            const QString execProgram = m_buildOutputDir;
            const QStringList runArgs;
            if (m_activeRequest.settings.showCommandsInCompile) {
                emit outputLine(formatCommandLine(execProgram, runArgs));
            }
            m_stage = Stage::Running;
            emit statusChanged(m_activeRequest.mode == BuildMode::Debug ? tr("Debugging...") : tr("Running..."));
            m_runnerProc = new QProcess(this);
            // Match official GM 8.0/8.1/8.2 IDE (sub_6D8984): run temp exe with working directory
            // set to the project's folder so relative external data paths (e.g. data/) resolve cleanly.
            QString runWorkDir;
            if (!m_activeRequest.projectPath.isEmpty()) {
                const QString projDir = QFileInfo(m_activeRequest.projectPath).absolutePath();
                if (QDir(projDir).exists()) {
                    runWorkDir = projDir;
                }
            }
            if (runWorkDir.isEmpty()) {
                runWorkDir = QFileInfo(m_buildOutputDir).absolutePath();
            }
            m_runnerProc->setWorkingDirectory(runWorkDir);
            m_runnerProc->setProgram(execProgram);
            m_runnerProc->setArguments(runArgs);
            connect(m_runnerProc, &QProcess::readyReadStandardOutput, this, [this]() {
                drainProcessStream(m_runnerProc, false);
            });
            connect(m_runnerProc, &QProcess::readyReadStandardError, this, [this]() {
                drainProcessStream(m_runnerProc, true);
            });
            connect(m_runnerProc, &QProcess::finished, this, &ToolchainRunner::onRunnerFinished);
            connect(m_runnerProc, &QProcess::errorOccurred, this, &ToolchainRunner::onRunnerError);
            m_runnerProc->start();
            return;
#else
            emit outputLine(tr("Compiled GM 8.x Windows executable: %1")
                                .arg(QDir::toNativeSeparators(m_buildOutputDir)));
            emit outputLine(tr("Note: Direct execution of GM 8.x Win32 executables is only supported on Windows. "
                               "Use File -> Create Application to export the .exe."));
            emit statusChanged(tr("Compile Succeeded"));
            finishSession(true, 0, tr("GM 8.x Windows executable compiled."));
            return;
#endif
        }
        emit outputLine(tr("GM 8.x build completed successfully."));
        emit statusChanged(tr("Done"));
        finishSession(true, 0, tr("GM 8.x build completed successfully."));
        return;
    }

    // --- GMS 1.4 post-compile step ---
    if (m_activeRequest.mode == BuildMode::CreateExecutable) {
        packageGmsExecutable();
    } else {
        launchGmsRunner();
    }
}

void ToolchainRunner::launchGmsRunner() {
    const GmsTargetSpec spec = targetSpecForName(m_activeRequest.targetName);
    if (!spec.isHostRunnable) {
        emit outputLine(tr("Compiled assets for target '%1' in: %2")
                            .arg(m_activeRequest.targetName, QDir::toNativeSeparators(m_buildOutputDir)));
        emit outputLine(tr("Note: Direct execution for '%1' is only supported on native %1 hosts. "
                           "Use File -> Create Application to export.")
                            .arg(m_activeRequest.targetName));
        emit statusChanged(tr("Compile Succeeded"));
        finishSession(true, 0, tr("Compiled assets for %1.").arg(m_activeRequest.targetName));
        return;
    }

    if (m_resolvedRunner.isEmpty() || !QFileInfo::exists(m_resolvedRunner)) {
        const QString msg = tr("GMS Runner executable for '%1' was not found. "
                               "Configure it under File -> Preferences -> Runtime.")
                                .arg(m_activeRequest.targetName);
        emit outputLine(msg);
        emit statusChanged(tr("Runner Missing"));
        emit toolchainMissing(ProjectDialect::GMS14, msg);
        finishSession(false, -1, msg);
        return;
    }

    const QString gameName = sanitizeGameName(m_activeRequest.projectName);
    QString dataFile = QDir(m_buildOutputDir).filePath(gameName + spec.dataExt);
    if (!QFileInfo::exists(dataFile)) {
        const QString stdFile = QDir(m_buildOutputDir).filePath(spec.standaloneDataName);
        if (QFileInfo::exists(stdFile)) {
            dataFile = stdFile;
        } else {
            const QStringList matches = QDir(m_buildOutputDir).entryList(
                {QStringLiteral("*") + spec.dataExt, QStringLiteral("*.win"), QStringLiteral("*.unx"), QStringLiteral("*.ios")},
                QDir::Files);
            if (!matches.isEmpty()) {
                dataFile = QDir(m_buildOutputDir).filePath(matches.first());
            }
        }
    }

    if (!QFileInfo::exists(dataFile)) {
        const QString msg = tr("Compile succeeded, but no %1 game data file was found in: %2")
                                .arg(spec.dataExt, QDir::toNativeSeparators(m_buildOutputDir));
        emit outputLine(msg);
        emit statusChanged(tr("Build Failed"));
        finishSession(false, -1, msg);
        return;
    }

    ensureExecutablePermissions(m_resolvedRunner);

    const int dbgPort = qBound(1024, m_activeRequest.settings.debuggerPort, 65535);
    QString runProgram = m_resolvedRunner;
    QString runWorkDir = m_buildOutputDir;
    QStringList runArgs;
    QProcessEnvironment runEnv = QProcessEnvironment::systemEnvironment();

    if (spec.machine == QStringLiteral("ubuntu")) {
        // YoYo Games Linux Runner V1.3 ignores external -game paths and always loads
        // <exeDir>/assets/game.unx and <exeDir>/assets/options.ini relative to /proc/self/exe.
        const QString runDir = QDir(m_buildTempDir).filePath(QStringLiteral("run"));
        const QString assetsDir = QDir(runDir).filePath(QStringLiteral("assets"));
        QDir(assetsDir).removeRecursively();
        QDir().mkpath(assetsDir);

        QString copyErr;
        if (!copyDirectoryContents(m_buildOutputDir, assetsDir, &copyErr)) {
            const QString msg = tr("Failed to stage Linux runner assets: %1").arg(copyErr);
            emit outputLine(msg);
            emit statusChanged(tr("Run Failed"));
            finishSession(false, -1, msg);
            return;
        }

        const QString stagedData = QDir(assetsDir).filePath(QFileInfo(dataFile).fileName());
        const QString stdUnx = QDir(assetsDir).filePath(spec.standaloneDataName);
        if (QFileInfo::exists(stagedData) && stagedData != stdUnx) {
            if (QFile::exists(stdUnx)) QFile::remove(stdUnx);
            QFile::rename(stagedData, stdUnx);
        }

        const QString stagedRunner = QDir(runDir).filePath(QStringLiteral("runner"));
        const QFileInfo srcRunnerInfo(m_resolvedRunner);
        const QFileInfo dstRunnerInfo(stagedRunner);
        const bool needCopyRunner = !dstRunnerInfo.exists() ||
                                    dstRunnerInfo.size() != srcRunnerInfo.size() ||
                                    dstRunnerInfo.lastModified() < srcRunnerInfo.lastModified();
        if (needCopyRunner) {
            if (QFile::exists(stagedRunner)) QFile::remove(stagedRunner);
            if (!QFile::copy(m_resolvedRunner, stagedRunner)) {
                const QString msg = tr("Failed to stage Linux runner binary to: %1")
                                        .arg(QDir::toNativeSeparators(stagedRunner));
                emit outputLine(msg);
                emit statusChanged(tr("Run Failed"));
                finishSession(false, -1, msg);
                return;
            }
        }
        ensureExecutablePermissions(stagedRunner);

        // Prepend bundled Linux compatibility libraries (e.g. libssl.so.1.0.0 / libcrypto.so.1.0.0)
        // when present beside the runner executable.
        const QString runnerLibDir = QDir(srcRunnerInfo.absolutePath()).filePath(QStringLiteral("lib"));
        if (QDir(runnerLibDir).exists()) {
            const QString existingLd = runEnv.value(QStringLiteral("LD_LIBRARY_PATH"));
            runEnv.insert(QStringLiteral("LD_LIBRARY_PATH"),
                          existingLd.isEmpty() ? runnerLibDir : (runnerLibDir + QLatin1Char(':') + existingLd));
        }

        runProgram = stagedRunner;
        runWorkDir = runDir;
        if (m_activeRequest.mode == BuildMode::Debug) {
            runArgs << QStringLiteral("-debug");
        }
    } else {
        runArgs << QStringLiteral("-game") << QDir::toNativeSeparators(dataFile);
        if (m_activeRequest.mode == BuildMode::Debug) {
            runArgs << QStringLiteral("-debug");
        }
    }

    if (m_activeRequest.settings.showCommandsInCompile) {
        emit outputLine(formatCommandLine(runProgram, runArgs));
    }

    m_stage = Stage::Running;
    emit statusChanged(m_activeRequest.mode == BuildMode::Debug ? tr("Debugging...") : tr("Running..."));

    m_runnerProc = new QProcess(this);
    m_runnerProc->setProcessEnvironment(runEnv);
    m_runnerProc->setWorkingDirectory(runWorkDir);
    m_runnerProc->setProgram(runProgram);
    m_runnerProc->setArguments(runArgs);

    connect(m_runnerProc, &QProcess::readyReadStandardOutput, this, [this]() {
        drainProcessStream(m_runnerProc, false);
    });
    connect(m_runnerProc, &QProcess::readyReadStandardError, this, [this]() {
        drainProcessStream(m_runnerProc, true);
    });
    connect(m_runnerProc, &QProcess::finished, this, &ToolchainRunner::onRunnerFinished);
    connect(m_runnerProc, &QProcess::errorOccurred, this, &ToolchainRunner::onRunnerError);

    m_runnerProc->start();

    if (m_activeRequest.mode == BuildMode::Debug) {
        // Locate <gameName>.yydebug generated alongside data file
        QString yydebugFile = QFileInfo(dataFile).dir().filePath(
            QFileInfo(dataFile).completeBaseName() + QStringLiteral(".yydebug"));
        if (!QFileInfo::exists(yydebugFile)) {
            const QStringList dbgs = QDir(m_buildOutputDir).entryList({QStringLiteral("*.yydebug")}, QDir::Files);
            if (!dbgs.isEmpty()) {
                yydebugFile = QDir(m_buildOutputDir).filePath(dbgs.first());
            }
        }

        emit outputLine(tr("Attaching built-in GameMaker: Studio Debugger on 127.0.0.1:%1...").arg(dbgPort));
        emit debugSessionReady(QStringLiteral("127.0.0.1"), dbgPort, yydebugFile, gameName);
    }
}

void ToolchainRunner::packageGmsExecutable() {
    const QString destPath = m_activeRequest.outputTargetPath;
    if (destPath.isEmpty()) {
        emit outputLine(tr("Compiled assets ready in: %1").arg(QDir::toNativeSeparators(m_buildOutputDir)));
        emit statusChanged(tr("Build Succeeded"));
        finishSession(true, 0, tr("Export finished."));
        return;
    }

    const GmsTargetSpec spec = targetSpecForName(m_activeRequest.targetName);
    const QString gameName = sanitizeGameName(m_activeRequest.projectName);
    const QFileInfo destInfo(destPath);

    auto normalizeDataFile = [&](const QString& dirPath) -> bool {
        const QString named = QDir(dirPath).filePath(gameName + spec.dataExt);
        const QString stdFile = QDir(dirPath).filePath(spec.standaloneDataName);
        if (QFileInfo::exists(named) && named != stdFile) {
            if (QFile::exists(stdFile)) QFile::remove(stdFile);
            QFile::rename(named, stdFile);
        } else if (!QFileInfo::exists(stdFile)) {
            const QStringList found = QDir(dirPath).entryList({QStringLiteral("*") + spec.dataExt}, QDir::Files);
            if (!found.isEmpty()) {
                QFile::rename(QDir(dirPath).filePath(found.first()), stdFile);
            }
        }
        return QFileInfo::exists(stdFile);
    };

    // --- 1. Windows target export (Single runtime executable / Compressed zip / Unpacked folder) ---
    if (spec.machine == QStringLiteral("win")) {
        const WindowsPackageFormat pkgFmt = m_activeRequest.windowsPackageFormat;
        const bool isLooseDir = (pkgFmt == WindowsPackageFormat::LooseExecutable) &&
                                (destInfo.suffix().compare(QStringLiteral("exe"), Qt::CaseInsensitive) != 0);

        if (!isLooseDir && (m_resolvedRunner.isEmpty() || !QFileInfo::exists(m_resolvedRunner))) {
            const QString msg = tr("Cannot create Windows executable: Runner.exe not found in runtime/gms/windows/.");
            emit outputLine(msg);
            emit statusChanged(tr("Export Failed"));
            finishSession(false, -1, msg);
            return;
        }

        // Prepare clean staging directory containing all runtime files
        const QString stageDir = QDir(m_buildTempDir).filePath(QStringLiteral("pkg_stage"));
        if (QDir(stageDir).exists()) {
            QDir(stageDir).removeRecursively();
        }
        QDir().mkpath(stageDir);
        struct StageCleanup {
            QString dir;
            ~StageCleanup() {
                if (!dir.isEmpty()) QDir(dir).removeRecursively();
            }
        } stageGuard{stageDir};

        QString copyErr;
        if (!copyDirectoryContents(m_buildOutputDir, stageDir, &copyErr)) {
            emit outputLine(tr("Error copying build artifacts: %1").arg(copyErr));
            emit statusChanged(tr("Export Failed"));
            finishSession(false, -1, copyErr);
            return;
        }
        // Never ship stale debug symbol files in packaged executables
        for (const QString& dbgFile : QDir(stageDir).entryList({QStringLiteral("*.yydebug")}, QDir::Files)) {
            QFile::remove(QDir(stageDir).filePath(dbgFile));
        }

        if (!normalizeDataFile(stageDir)) {
            const QString msg = tr("Compiler succeeded, but no .win data package was produced in: %1")
                                    .arg(QDir::toNativeSeparators(m_buildOutputDir));
            emit outputLine(msg);
            emit statusChanged(tr("Export Failed"));
            finishSession(false, -1, msg);
            return;
        }

        const GmsWindowsPackageMeta meta = extractGmsWindowsMetadata(m_activeRequest, gameName);

        // Copy splash.png when configured & enabled
        if (meta.useSplash && !meta.splashPath.isEmpty() && QFileInfo::exists(meta.splashPath)) {
            const QString splashDst = QDir(stageDir).filePath(QStringLiteral("splash.png"));
            if (QFile::exists(splashDst)) QFile::remove(splashDst);
            if (QFile::copy(meta.splashPath, splashDst)) {
                stripZoneIdentifier(splashDst);
            }
        }

        // Copy D3DX9_43.dll alongside Runner.exe when present
        if (!m_resolvedRunner.isEmpty()) {
            const QString runnerDir = QFileInfo(m_resolvedRunner).absolutePath();
            QString d3dxSrc = QDir(runnerDir).filePath(QStringLiteral("D3DX9_43.dll"));
            if (!QFileInfo::exists(d3dxSrc)) {
                d3dxSrc = QDir(runnerDir).filePath(QStringLiteral("d3dx9_43.dll"));
            }
            if (QFileInfo::exists(d3dxSrc)) {
                const QString d3dxDst = QDir(stageDir).filePath(QStringLiteral("D3DX9_43.dll"));
                if (!QFileInfo::exists(d3dxDst) && QFile::copy(d3dxSrc, d3dxDst)) {
                    stripZoneIdentifier(d3dxDst);
                }
            }
        }

        const QString innerExeName =
            (pkgFmt == WindowsPackageFormat::LooseExecutable && !isLooseDir)
                ? destInfo.fileName()
                : (gameName + QStringLiteral(".exe"));

        if (!isLooseDir) {
            const QString innerExePath = QDir(stageDir).filePath(innerExeName);
            if (QFile::exists(innerExePath)) QFile::remove(innerExePath);
            if (!QFile::copy(m_resolvedRunner, innerExePath)) {
                const QString msg = tr("Failed to copy Runner executable to staging path: %1")
                                        .arg(QDir::toNativeSeparators(innerExePath));
                emit outputLine(msg);
                emit statusChanged(tr("Export Failed"));
                finishSession(false, -1, msg);
                return;
            }
            stripZoneIdentifier(innerExePath);
#ifdef Q_OS_WIN
            patchPeIconAndVersionWin(innerExePath, meta, gameName, innerExeName);
#endif
        }

        if (pkgFmt == WindowsPackageFormat::SingleExecutable) {
#ifdef Q_OS_WIN
            QString sfxErr;
            auto logFn = [this](const QString& line) { emit outputLine(line); };
            if (!buildIExpressSingleExe(stageDir, innerExeName, destPath, gameName, meta, logFn, &sfxErr)) {
                emit outputLine(sfxErr);
                emit statusChanged(tr("Export Failed"));
                finishSession(false, -1, sfxErr);
                return;
            }
            emit outputLine(tr("Created Windows single runtime executable: %1 (%2 bytes)")
                                .arg(QDir::toNativeSeparators(destPath))
                                .arg(QFileInfo(destPath).size()));
#else
            const QString msg = tr("Single runtime executable (*.exe) uses Windows IExpress and is only supported on Windows hosts. "
                                   "Choose 'Compressed Applications zip (*.zip)' instead.");
            emit outputLine(msg);
            emit statusChanged(tr("Export Failed"));
            finishSession(false, -1, msg);
            return;
#endif
        } else if (pkgFmt == WindowsPackageFormat::CompressedZip) {
            emit outputLine(tr("Compressing application archive: %1").arg(QDir::toNativeSeparators(destPath)));
            QString zipErr;
            if (!ArchiveExtractor::createZipFromDirectory(stageDir, destPath, &zipErr)) {
                emit outputLine(tr("ZIP packaging failed: %1").arg(zipErr));
                emit statusChanged(tr("Export Failed"));
                finishSession(false, -1, zipErr);
                return;
            }
            stripZoneIdentifier(destPath);
            emit outputLine(tr("Created compressed Windows application archive: %1 (%2 bytes)")
                                .arg(QDir::toNativeSeparators(destPath))
                                .arg(QFileInfo(destPath).size()));
        } else {
            const QString targetDir = isLooseDir ? destPath : destInfo.absolutePath();
            QDir().mkpath(targetDir);
            if (!copyDirectoryContents(stageDir, targetDir, &copyErr)) {
                emit outputLine(tr("Error exporting Windows files: %1").arg(copyErr));
                emit statusChanged(tr("Export Failed"));
                finishSession(false, -1, copyErr);
                return;
            }
            if (!isLooseDir) {
                emit outputLine(tr("Created unpacked Windows executable package: %1")
                                    .arg(QDir::toNativeSeparators(destPath)));
            } else {
                emit outputLine(tr("Exported build folder: %1").arg(QDir::toNativeSeparators(targetDir)));
            }
        }
    }
    // --- 2. Ubuntu (Linux) target export (<gameName> ELF + assets/game.unx) ---
    else if (spec.machine == QStringLiteral("ubuntu")) {
        const QString targetDir = destPath;
        const QString assetsDir = QDir(targetDir).filePath(QStringLiteral("assets"));
        QDir().mkpath(assetsDir);

        QString copyErr;
        if (!copyDirectoryContents(m_buildOutputDir, assetsDir, &copyErr)) {
            emit outputLine(tr("Error copying Linux assets: %1").arg(copyErr));
            emit statusChanged(tr("Export Failed"));
            finishSession(false, -1, copyErr);
            return;
        }
        if (!normalizeDataFile(assetsDir)) {
            const QString msg = tr("Compiler succeeded, but no .unx data package was produced in: %1")
                                    .arg(QDir::toNativeSeparators(assetsDir));
            emit outputLine(msg);
            emit statusChanged(tr("Export Failed"));
            finishSession(false, -1, msg);
            return;
        }
        if (!m_resolvedRunner.isEmpty() && QFileInfo::exists(m_resolvedRunner)) {
            const QString runnerDst = QDir(targetDir).filePath(gameName);
            if (QFile::exists(runnerDst)) QFile::remove(runnerDst);
            if (!QFile::copy(m_resolvedRunner, runnerDst)) {
                const QString msg = tr("Failed to copy Linux runner to: %1").arg(QDir::toNativeSeparators(runnerDst));
                emit outputLine(msg);
                emit statusChanged(tr("Export Failed"));
                finishSession(false, -1, msg);
                return;
            }
            ensureExecutablePermissions(runnerDst);
            const QString runnerLibSrc = QDir(QFileInfo(m_resolvedRunner).absolutePath()).filePath(QStringLiteral("lib"));
            bool copiedLib = false;
            if (QDir(runnerLibSrc).exists()) {
                copiedLib = copyDirectoryContents(runnerLibSrc, QDir(targetDir).filePath(QStringLiteral("lib")), nullptr);
            }
            if (copiedLib) {
                emit outputLine(tr("Created Linux package: %1 (with assets/game.unx and lib/; launch via LD_LIBRARY_PATH=./lib ./%2)")
                                    .arg(QDir::toNativeSeparators(runnerDst), gameName));
            } else {
                emit outputLine(tr("Created Linux package: %1 (with assets/game.unx)")
                                    .arg(QDir::toNativeSeparators(runnerDst)));
            }
        } else {
            emit outputLine(tr("Exported Linux assets to %1 (Linux runner not found in runtime/gms/linux/).")
                                .arg(QDir::toNativeSeparators(assetsDir)));
        }
    }
    // --- 3. Mac OS X target export (<gameName>.app bundle + Contents/Resources/game.ios) ---
    else if (spec.machine == QStringLiteral("mac")) {
        QString appDst = destPath;
        if (!appDst.endsWith(QStringLiteral(".app"), Qt::CaseInsensitive)) {
            appDst = QDir(destPath).filePath(gameName + QStringLiteral(".app"));
        }

        // Locate YoYoRunner.app template directory from m_resolvedRunner (.../YoYoRunner.app/Contents/MacOS/Mac_Runner)
        QString templateAppDir;
        if (!m_resolvedRunner.isEmpty()) {
            QDir d(QFileInfo(m_resolvedRunner).absolutePath());
            for (int up = 0; up < 3; ++up) {
                if (d.dirName().endsWith(QStringLiteral(".app"), Qt::CaseInsensitive)) {
                    templateAppDir = d.absolutePath();
                    break;
                }
                if (!d.cdUp()) break;
            }
        }

        QString copyErr;
        if (!templateAppDir.isEmpty() && QDir(templateAppDir).exists()) {
            QDir().mkpath(appDst);
            if (!copyDirectoryContents(templateAppDir, appDst, &copyErr)) {
                emit outputLine(tr("Error copying macOS runner bundle: %1").arg(copyErr));
                emit statusChanged(tr("Export Failed"));
                finishSession(false, -1, copyErr);
                return;
            }
            const QString resDir = QDir(appDst).filePath(QStringLiteral("Contents/Resources"));
            QDir().mkpath(resDir);
            if (!copyDirectoryContents(m_buildOutputDir, resDir, &copyErr)) {
                emit outputLine(tr("Error copying macOS game assets: %1").arg(copyErr));
                emit statusChanged(tr("Export Failed"));
                finishSession(false, -1, copyErr);
                return;
            }
            if (!normalizeDataFile(resDir)) {
                const QString msg = tr("Compiler succeeded, but no .ios data package was produced in: %1")
                                        .arg(QDir::toNativeSeparators(resDir));
                emit outputLine(msg);
                emit statusChanged(tr("Export Failed"));
                finishSession(false, -1, msg);
                return;
            }
            ensureExecutablePermissions(QDir(appDst).filePath(QStringLiteral("Contents/MacOS/Mac_Runner")));
            emit outputLine(tr("Created macOS application bundle: %1").arg(QDir::toNativeSeparators(appDst)));
        } else {
            QDir().mkpath(destPath);
            if (!copyDirectoryContents(m_buildOutputDir, destPath, &copyErr)) {
                emit outputLine(tr("Error copying macOS game assets: %1").arg(copyErr));
                emit statusChanged(tr("Export Failed"));
                finishSession(false, -1, copyErr);
                return;
            }
            normalizeDataFile(destPath);
            emit outputLine(tr("Exported macOS assets to %1 (YoYoRunner.app not found in runtime/gms/macos/).")
                                .arg(QDir::toNativeSeparators(destPath)));
        }
    }

    emit statusChanged(tr("Build Succeeded"));
    finishSession(true, 0, tr("Export completed successfully."));
}

void ToolchainRunner::onRunnerFinished(int exitCode, QProcess::ExitStatus /*exitStatus*/) {
    if (m_runnerProc) {
        drainProcessStream(m_runnerProc, false);
        drainProcessStream(m_runnerProc, true);
        flushRemainingBuffers();
        m_runnerProc->deleteLater();
        m_runnerProc = nullptr;
    }
    if (m_activeRequest.mode == BuildMode::Debug) {
        emit debugSessionEnded();
    }

    if (m_stopping) {
        emit outputLine(tr("Game execution stopped."));
        emit statusChanged(tr("Stopped"));
        finishSession(false, exitCode, tr("Stopped by user."));
    } else {
        emit outputLine(tr("Game exited with code %1.").arg(exitCode));
        emit statusChanged(tr("Finished"));
        finishSession(exitCode == 0, exitCode, tr("Game exited with code %1.").arg(exitCode));
    }
}

void ToolchainRunner::onRunnerError(QProcess::ProcessError error) {
    if (m_stopping) {
        return;
    }
    const QString errText = m_runnerProc ? m_runnerProc->errorString() : tr("Unknown runner error");
    emit outputLine(tr("Runner process error (%1): %2").arg(int(error)).arg(errText));
    if (m_runnerProc && m_runnerProc->state() == QProcess::NotRunning) {
        m_runnerProc->deleteLater();
        m_runnerProc = nullptr;
        emit statusChanged(tr("Run Failed"));
        finishSession(false, -1, errText);
    }
}

void ToolchainRunner::stop() {
    if (!isBusy() && !m_runnerProc) {
        return;
    }
    m_stopping = true;
    ++m_buildGen;
    if (m_cancelFlag) {
        m_cancelFlag->store(true, std::memory_order_relaxed);
        m_cancelFlag.reset();
    }
    emit outputLine(tr("Stopping active build/run process..."));

    auto stopAndRelease = [this](QProcess*& proc) {
        if (!proc) return;
        QProcess* p = proc;
        proc = nullptr;
        p->disconnect(this);
        terminateProcessTree(p);
        p->deleteLater();
    };

    stopAndRelease(m_runnerProc);
    if (m_activeRequest.mode == BuildMode::Debug) {
        emit debugSessionEnded();
    }

    flushRemainingBuffers();
    emit statusChanged(tr("Stopped"));
    finishSession(false, -1, tr("Stopped by user."));
}

bool ToolchainRunner::cleanCache(const BuildRequest& request) {
    if (isBusy()) {
        emit outputLine(tr("Cannot clean cache while a build or game session is running."));
        return false;
    }

    const QString gameName = sanitizeGameName(request.projectName);
    const QString baseTemp = request.settings.tempDirectory.isEmpty()
                                 ? QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                                 : request.settings.tempDirectory;
    const QString baseCache = request.settings.assetCacheDirectory.isEmpty()
                                  ? QDir(baseTemp).filePath(QStringLiteral("gm_qt_cache"))
                                  : request.settings.assetCacheDirectory;

    const QStringList dirsToClean = {
        QDir(baseTemp).filePath(QStringLiteral("gm_qt_build_%1").arg(gameName)),
        QDir(baseTemp).filePath(QStringLiteral("gm_qt_gm8_%1").arg(gameName)),
        QDir(baseTemp).filePath(QStringLiteral("gm_qt_stage_%1").arg(gameName)),
        QDir(baseCache).filePath(QStringLiteral("cache_%1").arg(gameName)),
    };

    int totalFiles = 0;
    for (const QString& d : dirsToClean) {
        if (QDir(d).exists()) {
            const int removed = removeDirContentsCount(d);
            totalFiles += removed;
            emit outputLine(tr("Cleaned %1 (%2 file(s))").arg(QDir::toNativeSeparators(d)).arg(removed));
        }
    }

    emit outputLine(tr("Clean completed (%1 file(s) removed).").arg(totalFiles));
    emit statusChanged(tr("Clean Completed"));
    emit finished(true, 0, tr("Clean completed."));
    return true;
}

void ToolchainRunner::drainProcessStream(QProcess* proc, bool isStderr) {
    if (!proc) {
        return;
    }
    QByteArray& buf = isStderr ? m_stderrPending : m_stdoutPending;
    buf.append(isStderr ? proc->readAllStandardError() : proc->readAllStandardOutput());

    int nl = -1;
    while ((nl = buf.indexOf('\n')) >= 0) {
        QByteArray rawLine = buf.left(nl);
        buf.remove(0, nl + 1);
        if (rawLine.endsWith('\r')) {
            rawLine.chop(1);
        }
        emit outputLine(decodeOutputLine(rawLine));
    }
}

void ToolchainRunner::flushRemainingBuffers() {
    auto flushOne = [this](QByteArray& buf) {
        if (!buf.isEmpty()) {
            if (buf.endsWith('\r')) buf.chop(1);
            emit outputLine(decodeOutputLine(buf));
            buf.clear();
        }
    };
    flushOne(m_stdoutPending);
    flushOne(m_stderrPending);
}

void ToolchainRunner::terminateProcessTree(QProcess* proc) {
    if (!proc || proc->state() == QProcess::NotRunning) {
        return;
    }
    const qint64 pid = proc->processId();
#ifdef Q_OS_WIN
    if (pid > 0) {
        QProcess killer;
        killer.setStandardOutputFile(QProcess::nullDevice());
        killer.setStandardErrorFile(QProcess::nullDevice());
        killer.start(QStringLiteral("taskkill"),
                     {QStringLiteral("/PID"), QString::number(pid), QStringLiteral("/T"), QStringLiteral("/F")});
        killer.waitForFinished(3000);
    }
#else
    Q_UNUSED(pid);
#endif
    if (proc->state() != QProcess::NotRunning) {
        proc->terminate();
        if (!proc->waitForFinished(1200)) {
            proc->kill();
            proc->waitForFinished(1000);
        }
    }
}

void ToolchainRunner::finishSession(bool success, int exitCode, const QString& summary) {
    const bool wasBusy = (m_stage != Stage::Idle);
    m_stage = Stage::Idle;
    m_stopping = false;
    if (wasBusy) {
        emit busyChanged(false);
    }
    emit finished(success, exitCode, summary);
}

QString ToolchainRunner::decodeOutputLine(const QByteArray& bytes) {
    auto toUtf8 = QStringDecoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString u = toUtf8.decode(bytes);
    if (!toUtf8.hasError()) {
        return u;
    }
    return QString::fromLocal8Bit(bytes);
}

QString ToolchainRunner::formatCommandLine(const QString& exe, const QStringList& args) {
    auto quoteIfNeeded = [](const QString& s) {
        if (s.contains(QLatin1Char(' ')) && !(s.startsWith(QLatin1Char('"')) && s.endsWith(QLatin1Char('"')))) {
            return QStringLiteral("\"%1\"").arg(s);
        }
        return s;
    };
    QStringList parts;
    parts.append(quoteIfNeeded(exe));
    for (const QString& a : args) {
        parts.append(quoteIfNeeded(a));
    }
    return parts.join(QLatin1Char(' '));
}

bool ToolchainRunner::copyDirectoryContents(const QString& srcDir, const QString& dstDir, QString* errorOut) {
    QDir src(srcDir);
    if (!src.exists()) {
        if (errorOut) *errorOut = QStringLiteral("Source directory does not exist: %1").arg(srcDir);
        return false;
    }
    QDir().mkpath(dstDir);
    const QFileInfoList entries = src.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot);
    for (const QFileInfo& e : entries) {
        const QString target = QDir(dstDir).filePath(e.fileName());
        if (e.isDir()) {
            if (!copyDirectoryContents(e.absoluteFilePath(), target, errorOut)) {
                return false;
            }
        } else {
            if (QFile::exists(target)) {
                QFile::remove(target);
            }
            if (!QFile::copy(e.absoluteFilePath(), target)) {
                if (errorOut) {
                    *errorOut = QStringLiteral("Failed to copy %1 -> %2").arg(e.absoluteFilePath(), target);
                }
                return false;
            }
            stripZoneIdentifier(target);
        }
    }
    return true;
}

} // namespace gmide

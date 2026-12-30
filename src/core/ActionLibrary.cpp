#include "core/ActionLibrary.h"
#include "core/Gm8ExtensionManager.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <cstring>

namespace gmide {

namespace {

class BinReader {
public:
    explicit BinReader(const QByteArray& data) : m_data(data) {}

    bool canRead(int n) const { return m_pos >= 0 && n >= 0 && m_pos + n <= m_data.size(); }
    int remaining() const { return m_data.size() - m_pos; }

    quint32 u32() {
        if (!canRead(4)) {
            m_ok = false;
            return 0;
        }
        quint32 v = 0;
        std::memcpy(&v, m_data.constData() + m_pos, 4);
        m_pos += 4;
        return v;
    }

    qint32 i32() { return static_cast<qint32>(u32()); }

    double f64() {
        if (!canRead(8)) {
            m_ok = false;
            return 0.0;
        }
        double v = 0.0;
        std::memcpy(&v, m_data.constData() + m_pos, 8);
        m_pos += 8;
        return v;
    }

    QByteArray readBytes(int n) {
        if (!canRead(n)) {
            m_ok = false;
            return {};
        }
        QByteArray out = m_data.mid(m_pos, n);
        m_pos += n;
        return out;
    }

    QString readStr() {
        const quint32 len = u32();
        if (!m_ok || len > 16u * 1024u * 1024u) {
            m_ok = false;
            return {};
        }
        const QByteArray raw = readBytes(static_cast<int>(len));
        return QString::fromLatin1(raw);
    }

    bool ok() const { return m_ok; }

private:
    const QByteArray& m_data;
    int m_pos = 0;
    bool m_ok = true;
};

quint64 makeActionKey(int libId, int actionId) {
    return (static_cast<quint64>(static_cast<quint32>(libId)) << 32) |
           static_cast<quint64>(static_cast<quint32>(actionId));
}

QImage decodeLibIconBmp(const QByteArray& bmpBytes) {
    if (bmpBytes.isEmpty()) {
        return {};
    }
    QImage img = QImage::fromData(bmpBytes, "BMP");
    if (img.isNull()) {
        img = QImage::fromData(bmpBytes);
    }
    if (img.isNull()) {
        return {};
    }
    // GM .lib action bitmaps are stored as 32x32 BMPs where the actual 24x24 artwork
    // occupies (0..23, 0..23) and the remaining area (x>=24 or y>=24) is filled with
    // transparent key #FF00FF (magenta), or bottom-left #C0C0C0 in some legacy libs.
    img = img.convertToFormat(QImage::Format_ARGB32);
    if (img.width() > 0 && img.height() > 0) {
        const QRgb blKey = img.pixel(0, img.height() - 1);
        const bool blIsSilver = (qRed(blKey) == 192 && qGreen(blKey) == 192 && qBlue(blKey) == 192);
        for (int y = 0; y < img.height(); ++y) {
            auto* scan = reinterpret_cast<QRgb*>(img.scanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                const QRgb px = scan[x];
                const int r = qRed(px);
                const int g = qGreen(px);
                const int b = qBlue(px);
                if ((r == 255 && g == 0 && b == 255) ||
                    (blIsSilver && r == 192 && g == 192 && b == 192)) {
                    scan[x] = 0x00000000u;
                }
            }
        }

        // Crop 32x32 padded canvas to exact native 24x24 action artwork when outer margin is transparent
        if (img.width() == 32 && img.height() == 32) {
            bool outerAllTransparent = true;
            for (int y = 0; y < 32 && outerAllTransparent; ++y) {
                const auto* scan = reinterpret_cast<const QRgb*>(img.constScanLine(y));
                const int xStart = (y < 24) ? 24 : 0;
                for (int x = xStart; x < 32; ++x) {
                    if (qAlpha(scan[x]) != 0) {
                        outerAllTransparent = false;
                        break;
                    }
                }
            }
            if (outerAllTransparent) {
                img = img.copy(0, 0, 24, 24);
            }
        }
    }
    return img;
}

QString findResourcesLibDir(const QString& sub) {
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        appDir + QStringLiteral("/resources/lib/") + sub,
        appDir + QStringLiteral("/../Resources/resources/lib/") + sub,
        appDir + QStringLiteral("/../resources/lib/") + sub,
        QDir::currentPath() + QStringLiteral("/resources/lib/") + sub,
    };
    for (const QString& c : candidates) {
        if (QDir(c).exists()) {
            return c;
        }
    }
    return candidates.first();
}

} // namespace

ActionLibraryRegistry& ActionLibraryRegistry::instance() {
    static ActionLibraryRegistry reg;
    return reg;
}

ActionLibraryRegistry::DialectSet& ActionLibraryRegistry::setFor(ProjectDialect dialect) {
    return (dialect == ProjectDialect::GMS14) ? m_gms : m_gm8;
}

void ActionLibraryRegistry::ensureLoaded(ProjectDialect dialect) {
    DialectSet& ds = setFor(dialect);
    if (ds.loaded) {
        return;
    }
    ds.loaded = true;
    const QString sub = (dialect == ProjectDialect::GMS14) ? QStringLiteral("gms") : QStringLiteral("gm8");
    loadDirectory(findResourcesLibDir(sub), ds);
    if (dialect != ProjectDialect::GMS14) {
        loadDirectory(Gm8ExtensionManager::ideExtensionsDir(), ds);
    }
}

const QVector<ActionTab>& ActionLibraryRegistry::tabs(ProjectDialect dialect) {
    ensureLoaded(dialect);
    return setFor(dialect).tabs;
}

const ActionDef* ActionLibraryRegistry::findAction(ProjectDialect dialect, int libId, int actionId) {
    ensureLoaded(dialect);
    DialectSet& ds = setFor(dialect);
    const auto it = ds.index.constFind(makeActionKey(libId, actionId));
    if (it == ds.index.constEnd()) {
        // Fallback: check the other dialect set so GM8 actions remain recognized in GMS imports and vice versa
        DialectSet& other = (dialect == ProjectDialect::GMS14) ? m_gm8 : m_gms;
        if (!other.loaded) {
            other.loaded = true;
            const QString sub = (dialect == ProjectDialect::GMS14) ? QStringLiteral("gm8") : QStringLiteral("gms");
            loadDirectory(findResourcesLibDir(sub), other);
        }
        const auto oit = other.index.constFind(makeActionKey(libId, actionId));
        if (oit == other.index.constEnd()) {
            return nullptr;
        }
        return &other.tabs[oit->first].actions[oit->second];
    }
    return &ds.tabs[it->first].actions[it->second];
}

void ActionLibraryRegistry::loadDirectory(const QString& dirPath, DialectSet& dst) {
    QDir dir(dirPath);
    if (!dir.exists()) {
        return;
    }
    const QStringList files = dir.entryList({QStringLiteral("*.lib")}, QDir::Files, QDir::Name);
    for (const QString& fn : files) {
        ActionTab tab;
        if (loadLibFile(dir.filePath(fn), tab)) {
            const int tabIdx = dst.tabs.size();
            dst.tabs.append(std::move(tab));
            const ActionTab& stored = dst.tabs.last();
            for (int i = 0; i < stored.actions.size(); ++i) {
                const ActionDef& a = stored.actions[i];
                dst.index.insert(makeActionKey(a.libraryId, a.actionId), {tabIdx, i});
            }
        }
    }
}

bool ActionLibraryRegistry::loadLibFile(const QString& filePath, ActionTab& outTab, QString* outError) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (outError) {
            *outError = QStringLiteral("Cannot open library file: %1").arg(filePath);
        }
        return false;
    }
    const QByteArray bytes = f.readAll();
    BinReader r(bytes);

    const quint32 libVer = r.u32();
    if (libVer != 500 && libVer != 520) {
        if (outError) {
            *outError = QStringLiteral("Unsupported .lib version %1 in %2").arg(libVer).arg(filePath);
        }
        return false;
    }

    outTab = ActionTab{};
    outTab.caption = r.readStr();
    outTab.libraryId = r.i32();
    outTab.author = r.readStr();
    outTab.version = r.i32();
    outTab.lastChanged = r.f64();
    outTab.info = r.readStr();
    outTab.initCode = r.readStr();
    outTab.advanced = (r.u32() != 0);
    (void)r.u32(); // Reserved / no_of_actions_hint (always 0 in ver 520)
    const quint32 actCount = r.u32();

    if (!r.ok() || actCount > 4096) {
        if (outError) {
            *outError = QStringLiteral("Corrupt .lib header in %1").arg(filePath);
        }
        return false;
    }

    outTab.actions.reserve(static_cast<int>(actCount));
    for (quint32 i = 0; i < actCount; ++i) {
        const quint32 actVer = r.u32();
        if (actVer != 500 && actVer != 520) {
            if (outError) {
                *outError = QStringLiteral("Unsupported action version %1 in %2").arg(actVer).arg(filePath);
            }
            return false;
        }
        ActionDef a;
        a.libraryId = outTab.libraryId;
        a.name = r.readStr();
        a.actionId = r.i32();
        const quint32 bmpLen = r.u32();
        const QByteArray bmpBytes = r.readBytes(static_cast<int>(bmpLen));
        a.iconImage = decodeLibIconBmp(bmpBytes);
        a.hidden = (r.u32() != 0);
        a.advanced = (r.u32() != 0);
        if (actVer >= 520) {
            a.registeredOnly = (r.u32() != 0);
        }
        a.description = r.readStr();
        a.listText = r.readStr();
        a.hintText = r.readStr();
        a.kind = r.i32();
        a.interfaceKind = r.i32();
        a.isQuestion = (r.u32() != 0);
        a.showApplyTo = (r.u32() != 0);
        a.showRelative = (r.u32() != 0);
        a.argCount = r.i32();
        const quint32 slotCount = r.u32();
        a.args.reserve(static_cast<int>(slotCount));
        for (quint32 s = 0; s < slotCount; ++s) {
            ActionArgDef arg;
            arg.caption = r.readStr();
            arg.type = r.i32();
            arg.defaultValue = r.readStr();
            arg.menuOptions = r.readStr();
            a.args.append(std::move(arg));
        }
        a.execType = r.i32();
        a.execFunction = r.readStr();
        a.execCode = r.readStr();

        if (!r.ok()) {
            if (outError) {
                *outError = QStringLiteral("Unexpected EOF parsing action %1 in %2").arg(i).arg(filePath);
            }
            return false;
        }
        outTab.actions.append(std::move(a));
    }

    return true;
}

} // namespace gmide

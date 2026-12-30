#include "compiler/backends/gm8/Gm8ExeBackend.h"
#include "compiler/assets/BinaryBuffer.h"
#include "core/Gm8ExtensionManager.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QImage>
#include <QMetaObject>
#include <QPainter>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QThread>
#include <QUuid>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <random>
#include <thread>
#include <vector>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace gmide::compiler {

namespace {

// ============================================================================
// Zlib raw RFC-1950 compression / decompression via Qt6 qCompress/qUncompress
// ============================================================================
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
    QByteArray out = qUncompress(wrapped);
    if (okOut) {
        *okOut = !out.isEmpty() || compressed.size() <= 16;
    }
    return out;
}

QByteArray zlibCompressRaw(const uint8_t* data, size_t len, int level = 4) {
    if (len == 0) {
        static const char kEmptyZlib[] = {0x78, char(0x9c), 0x03, 0x00, 0x00, 0x00, 0x00, 0x01};
        return QByteArray(kEmptyZlib, sizeof(kEmptyZlib));
    }
    const QByteArray wrapped = qCompress(data, static_cast<int>(len), level);
    if (wrapped.size() <= 4) {
        return {};
    }
    return wrapped.mid(4);
}

QByteArray zlibCompressRaw(const QByteArray& raw, int level = 4) {
    return zlibCompressRaw(reinterpret_cast<const uint8_t*>(raw.constData()),
                           static_cast<size_t>(raw.size()), level);
}

// ============================================================================
// Little-endian GM 8.1 stream writer (UTF-8 strings)
// ============================================================================
class Gm8Writer {
public:
    explicit Gm8Writer(size_t reserveBytes = 256) : m_buf(reserveBytes) {}

    const BinaryBuffer& buffer() const { return m_buf; }
    BinaryBuffer& buffer() { return m_buf; }
    size_t size() const { return m_buf.size(); }

    void u32(uint32_t v) { m_buf.writeU32(v); }
    void i32(int32_t v) { m_buf.writeI32(v); }
    void b32(bool v) { m_buf.writeU32(v ? 1u : 0u); }
    void f64(double v) { m_buf.writeF64(v); }

    void bytes(const void* data, size_t len) {
        if (len > 0) m_buf.writeRaw(data, len);
    }

    void bytes(const QByteArray& b) {
        if (!b.isEmpty()) m_buf.writeRaw(b.constData(), static_cast<size_t>(b.size()));
    }

    void lenBytes(const void* data, size_t len) {
        u32(static_cast<uint32_t>(len));
        bytes(data, len);
    }

    void lenBytes(const QByteArray& b) {
        lenBytes(b.constData(), static_cast<size_t>(b.size()));
    }

    void str(const QString& s) {
        const QByteArray utf8 = s.toUtf8();
        lenBytes(utf8);
    }

    void zlibBlock(const BinaryBuffer& raw, int level = 4) {
        lenBytes(zlibCompressRaw(raw.data(), raw.size(), level));
    }

    void zlibBlock(const QByteArray& raw, int level = 4) {
        lenBytes(zlibCompressRaw(raw, level));
    }

private:
    BinaryBuffer m_buf;
};

// ============================================================================
// GM 8.1 CRC-32 (IEEE 0xEDB88320, init 0xFFFFFFFF, NO final XOR!)
// Matches CStream.InitFastCRC / CStream.CalcCRC in GM 8.1 GameMaker.exe.
// ============================================================================
uint32_t calcGm8Crc32(const uint8_t* data, size_t len) {
    static const std::array<uint32_t, 256> kTable = []() {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int b = 0; b < 8; ++b) {
                c = (c & 1u) ? ((c >> 1) ^ 0xEDB88320u) : (c >> 1);
            }
            t[i] = c;
        }
        return t;
    }();

    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc = kTable[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc;
}

// ============================================================================
// GM 8.1 CStream.WriteStreamE (256-byte permutation + swap + diffusion)
// ============================================================================
void writeStreamE(Gm8Writer& out, std::vector<uint8_t>& payload, std::mt19937& rng) {
    std::array<uint8_t, 256> table{};
    for (int i = 0; i < 256; ++i) {
        table[static_cast<size_t>(i)] = static_cast<uint8_t>(i);
    }
    for (int i = 0; i < 256; ++i) {
        const size_t j = rng() % 256u;
        std::swap(table[static_cast<size_t>(i)], table[j]);
    }

    const uint32_t junk1 = 100u + (rng() % 100u);
    const uint32_t junk2 = 100u + (rng() % 100u);
    out.u32(junk1);
    out.u32(junk2);
    for (uint32_t i = 0; i < junk1; ++i) {
        out.u32(rng());
    }
    out.bytes(table.data(), table.size());
    for (uint32_t i = 0; i < junk2; ++i) {
        out.u32(rng());
    }

    const size_t n = payload.size();
    for (size_t i = 0; i < n; ++i) {
        const size_t step = table[i & 255u];
        const size_t j = (i >= step) ? (i - step) : 0;
        std::swap(payload[i], payload[j]);
    }
    for (size_t i = 1; i < n; ++i) {
        payload[i] = table[(i + payload[i - 1] + payload[i]) & 255u];
    }

    out.u32(static_cast<uint32_t>(n));
    out.bytes(payload.data(), n);
}

// ============================================================================
// GM 8.1 CStream.DecryptWad (symmetric Marsaglia MWC XOR cipher)
// ============================================================================
void applyDecryptWad(uint8_t* exeBuf, size_t exeSize, size_t wadPos) {
    if (wadPos + 12 > exeSize) {
        return;
    }
    uint8_t* hdr = exeBuf + wadPos;
    const uint32_t gameId = static_cast<uint32_t>(hdr[0]) |
                            (static_cast<uint32_t>(hdr[1]) << 8) |
                            (static_cast<uint32_t>(hdr[2]) << 16) |
                            (static_cast<uint32_t>(hdr[3]) << 24);
    uint32_t seed2 = static_cast<uint32_t>(hdr[4]) |
                     (static_cast<uint32_t>(hdr[5]) << 8) |
                     (static_cast<uint32_t>(hdr[6]) << 16) |
                     (static_cast<uint32_t>(hdr[7]) << 24);

    // Delphi IntToStr(signed int32 gameId) wrapped with "_MJD" + str + "#RWK" in UTF-16LE
    const QString keyStr = QStringLiteral("_MJD%1#RWK").arg(static_cast<qint32>(gameId));
    uint32_t seed1 = calcGm8Crc32(reinterpret_cast<const uint8_t*>(keyStr.utf16()),
                                  static_cast<size_t>(keyStr.size()) * 2u);

    uint8_t* p = hdr + 12;
    const int64_t len = static_cast<int64_t>(exeSize - (wadPos + 12));
    for (int64_t i = static_cast<int64_t>(seed1 & 0xFFu) + 6; i < len - 5; i += 4) {
        seed2 = (seed2 >> 16) + 36969u * (seed2 & 0xFFFFu);
        seed1 = (seed1 >> 16) + 18000u * (seed1 & 0xFFFFu);
        const uint32_t key = (seed1 & 0xFFFFu) + (seed2 << 16);

        uint32_t v = 0;
        std::memcpy(&v, p + i, 4);
        v = qFromLittleEndian(v) ^ key;
        const uint32_t le = qToLittleEndian(v);
        std::memcpy(p + i, &le, 4);
    }
}

// ============================================================================
// Alpha-edge color bleeding for sprites & backgrounds (exact port of sub_5B0C74)
// Prevents dark halo fringing under Direct3D8 bilinear texture filtering.
// ============================================================================
void writeGm8ExeBitmap(Gm8Writer& w, const QImage& src) {
    w.u32(800);
    if (src.isNull() || src.width() <= 0 || src.height() <= 0) {
        w.u32(0);
        w.u32(0);
        return;
    }

    const QImage img = (src.format() == QImage::Format_ARGB32)
                           ? src
                           : src.convertToFormat(QImage::Format_ARGB32);
    const int width = img.width();
    const int height = img.height();
    w.u32(static_cast<uint32_t>(width));
    w.u32(static_cast<uint32_t>(height));

    const size_t rowBytes = static_cast<size_t>(width) * 4u;
    std::vector<uint8_t> raw(rowBytes * static_cast<size_t>(height));
    for (int y = 0; y < height; ++y) {
        std::memcpy(raw.data() + static_cast<size_t>(y) * rowBytes,
                    img.constScanLine(y), rowBytes);
    }

    // Bleed RGB from adjacent opaque pixels into alpha==0 pixels (exact GM 8.1 order: L, R, U, D)
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4u;
            if (raw[idx + 3] == 0) {
                if (x > 0 && raw[idx - 1] != 0) {
                    std::memcpy(&raw[idx], &raw[idx - 4], 4);
                } else if (x < width - 1 && raw[idx + 7] != 0) {
                    std::memcpy(&raw[idx], &raw[idx + 4], 4);
                } else if (y > 0 && raw[idx - rowBytes + 3] != 0) {
                    std::memcpy(&raw[idx], &raw[idx - rowBytes], 4);
                } else if (y < height - 1 && raw[idx + rowBytes + 3] != 0) {
                    std::memcpy(&raw[idx], &raw[idx + rowBytes], 4);
                }
                raw[idx + 3] = 0;
            }
        }
    }

    w.lenBytes(raw.data(), raw.size());
}

// ============================================================================
// Sprite Collision Mask baking (exact port of TMask.Create / Merge / WriteToStream)
// ============================================================================
struct Gm8CollisionMask {
    int width = 0;
    int height = 0;
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
    std::vector<uint8_t> solid; // row-major [y * width + x]
};

void fillShapeMask(Gm8CollisionMask& m, int colKind) {
    std::fill(m.solid.begin(), m.solid.end(), uint8_t(0));
    if (m.width <= 0 || m.height <= 0 || m.right < m.left || m.bottom < m.top) {
        return;
    }
    const int y0 = std::max(0, m.top);
    const int y1 = std::min(m.height - 1, m.bottom);
    const int x0 = std::max(0, m.left);
    const int x1 = std::min(m.width - 1, m.right);

    if (colKind == 1) {
        // Rectangle
        for (int y = y0; y <= y1; ++y) {
            uint8_t* row = m.solid.data() + static_cast<size_t>(y) * static_cast<size_t>(m.width);
            for (int x = x0; x <= x1; ++x) {
                row[x] = 1;
            }
        }
    } else if (colKind == 2 || colKind == 3) {
        // Disk (Ellipse) or Diamond
        const double cx = static_cast<double>(m.left + m.right) / 2.0;
        const double rx = cx - static_cast<double>(m.left) + 0.5;
        const double cy = static_cast<double>(m.top + m.bottom) / 2.0;
        const double ry = cy - static_cast<double>(m.top) + 0.5;
        if (rx > 0.0 && ry > 0.0) {
            for (int y = y0; y <= y1; ++y) {
                uint8_t* row = m.solid.data() + static_cast<size_t>(y) * static_cast<size_t>(m.width);
                const double dy = (static_cast<double>(y) - cy) / ry;
                for (int x = x0; x <= x1; ++x) {
                    const double dx = (static_cast<double>(x) - cx) / rx;
                    if (colKind == 2) {
                        row[x] = (dx * dx + dy * dy <= 1.0) ? 1 : 0;
                    } else {
                        row[x] = (std::fabs(dx) + std::fabs(dy) <= 1.0) ? 1 : 0;
                    }
                }
            }
        }
    }
}

Gm8CollisionMask createFrameMask(const QImage& src, const SpriteResource& spr) {
    Gm8CollisionMask m;
    if (src.isNull() || src.width() <= 0 || src.height() <= 0) {
        return m;
    }
    const QImage img = (src.format() == QImage::Format_ARGB32)
                           ? src
                           : src.convertToFormat(QImage::Format_ARGB32);
    m.width = img.width();
    m.height = img.height();
    m.solid.assign(static_cast<size_t>(m.width) * static_cast<size_t>(m.height), uint8_t(0));

    const int tol = qBound(0, spr.alphaTolerance, 255);
    if (spr.bboxMode == 1) {
        // Full image
        m.left = 0;
        m.top = 0;
        m.right = m.width - 1;
        m.bottom = m.height - 1;
    } else if (spr.bboxMode == 2) {
        // Manual
        m.left = qBound(0, spr.bboxLeft, m.width - 1);
        m.top = qBound(0, spr.bboxTop, m.height - 1);
        m.right = qBound(0, spr.bboxRight, m.width - 1);
        m.bottom = qBound(0, spr.bboxBottom, m.height - 1);
    } else {
        // Automatic (exact sub_7039E0)
        int minX = m.width;
        int minY = m.height;
        int maxX = -1;
        int maxY = -1;
        for (int y = 0; y < m.height; ++y) {
            const auto* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            for (int x = 0; x < m.width; ++x) {
                if (qAlpha(row[x]) > tol) {
                    if (x < minX) minX = x;
                    if (x > maxX) maxX = x;
                    if (y < minY) minY = y;
                    if (y > maxY) maxY = y;
                }
            }
        }
        if (maxX >= minX && maxY >= minY) {
            m.left = minX;
            m.top = minY;
            m.right = maxX;
            m.bottom = maxY;
        } else {
            m.left = 0;
            m.top = 0;
            m.right = 0;
            m.bottom = 0;
        }
    }

    if (spr.colKind == 0) {
        // Precise
        const int y0 = std::max(0, m.top);
        const int y1 = std::min(m.height - 1, m.bottom);
        const int x0 = std::max(0, m.left);
        const int x1 = std::min(m.width - 1, m.right);
        for (int y = y0; y <= y1; ++y) {
            const auto* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            uint8_t* dst = m.solid.data() + static_cast<size_t>(y) * static_cast<size_t>(m.width);
            for (int x = x0; x <= x1; ++x) {
                dst[x] = (qAlpha(row[x]) > tol) ? 1 : 0;
            }
        }
    } else {
        fillShapeMask(m, spr.colKind);
    }

    return m;
}

Gm8CollisionMask mergeMasks(const QVector<QImage>& frames, const SpriteResource& spr) {
    if (frames.isEmpty()) {
        return {};
    }
    Gm8CollisionMask merged = createFrameMask(frames[0], spr);
    for (int i = 1; i < frames.size(); ++i) {
        const Gm8CollisionMask next = createFrameMask(frames[i], spr);
        merged.left = std::min(merged.left, next.left);
        merged.top = std::min(merged.top, next.top);
        merged.right = std::max(merged.right, next.right);
        merged.bottom = std::max(merged.bottom, next.bottom);
        if (spr.colKind == 0) {
            const int h = std::min(merged.height, next.height);
            const int w = std::min(merged.width, next.width);
            for (int y = 0; y < h; ++y) {
                uint8_t* dst = merged.solid.data() + static_cast<size_t>(y) * static_cast<size_t>(merged.width);
                const uint8_t* src = next.solid.data() + static_cast<size_t>(y) * static_cast<size_t>(next.width);
                for (int x = 0; x < w; ++x) {
                    if (src[x]) dst[x] = 1;
                }
            }
        }
    }
    if (spr.colKind != 0) {
        fillShapeMask(merged, spr.colKind);
    }
    return merged;
}

void writeMask(Gm8Writer& w, const Gm8CollisionMask& m) {
    w.u32(800);
    w.i32(m.width);
    w.i32(m.height);
    w.i32(m.left);
    w.i32(m.right);
    w.i32(m.bottom);
    w.i32(m.top);
    for (int y = 0; y < m.height; ++y) {
        const uint8_t* row = m.solid.data() + static_cast<size_t>(y) * static_cast<size_t>(m.width);
        for (int x = 0; x < m.width; ++x) {
            w.b32(row[x] != 0);
        }
    }
}

// ============================================================================
// Loading bar / splash BMP normalization (CStream.WriteBitmap)
// Supports already zlib-compressed BMP (.gmk/.gm81), raw BMP, or PNG (.gm82).
// Also resolves authentic extracted GM 8.1 TOptionForm default assets.
// ============================================================================
QByteArray loadGm8DefaultAssetBytes(const QString& relResourcePath) {
    const QString appDir = QCoreApplication::applicationDirPath();
    const QString cwd = QDir::currentPath();
    const QStringList candidates = {
        QDir(appDir).filePath(QStringLiteral("resources/") + relResourcePath),
        QDir(appDir).filePath(QStringLiteral("../Resources/resources/") + relResourcePath),
        QDir(appDir).filePath(QStringLiteral("../resources/") + relResourcePath),
        QDir(cwd).filePath(QStringLiteral("resources/") + relResourcePath),
    };
    for (const QString& path : candidates) {
        QFile f(path);
        if (f.exists() && f.open(QIODevice::ReadOnly)) {
            return f.readAll();
        }
    }
    return {};
}

QByteArray makeGradientBarBmp(int width, int height, QRgb edgeColor, QRgb midColor) {
    QImage img(width, height, QImage::Format_RGB888);
    QPainter p(&img);
    QLinearGradient grad(0, 0, 0, height);
    grad.setColorAt(0.0, QColor::fromRgb(edgeColor));
    grad.setColorAt(0.5, QColor::fromRgb(midColor));
    grad.setColorAt(1.0, QColor::fromRgb(edgeColor));
    p.fillRect(img.rect(), grad);
    p.end();
    QByteArray bmp;
    QBuffer buf(&bmp);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "BMP");
    return bmp;
}

void writeSettingsBitmap(Gm8Writer& w, const QByteArray& rawBytes, int zlibLevel) {
    if (rawBytes.isEmpty()) {
        w.b32(false);
        return;
    }

    // Already a zlib-compressed BMP stream from .gmk/.gm81?
    if (rawBytes.size() >= 6 && static_cast<uint8_t>(rawBytes[0]) == 0x78) {
        bool ok = false;
        const QByteArray dec = zlibDecompressRaw(rawBytes, &ok);
        if (ok && dec.size() >= 2 && dec[0] == 'B' && dec[1] == 'M') {
            w.b32(true);
            w.lenBytes(rawBytes);
            return;
        }
    }

    // Raw uncompressed BMP?
    if (rawBytes.size() >= 2 && rawBytes[0] == 'B' && rawBytes[1] == 'M') {
        w.b32(true);
        w.zlibBlock(rawBytes, zlibLevel);
        return;
    }

    // PNG or other image format (e.g. .gm82 loading.png / back.png / front.png)
    QImage img;
    if (img.loadFromData(rawBytes)) {
        const QImage rgb = (img.format() == QImage::Format_RGB888)
                               ? img
                               : img.convertToFormat(QImage::Format_RGB888);
        QByteArray bmp;
        QBuffer buf(&bmp);
        buf.open(QIODevice::WriteOnly);
        if (rgb.save(&buf, "BMP") && !bmp.isEmpty()) {
            w.b32(true);
            w.zlibBlock(bmp, zlibLevel);
            return;
        }
    }

    w.b32(false);
}

// ============================================================================
// GM 8.1 Font Atlas Baker (256-glyph table + 1-byte alpha bitmap)
// Must run on GUI thread (uses QFont / QPainter).
// ============================================================================
struct BakedGm8Font {
    struct Glyph {
        int32_t x = 0;
        int32_t y = 0;
        int32_t w = 0;
        int32_t h = 0;
        int32_t shift = 0;
        int32_t offset = 0;
    };
    std::array<Glyph, 256> glyphs{};
    int32_t atlasW = 16;
    int32_t atlasH = 16;
    std::vector<uint8_t> alphaPixels;
};

int nextPow2Clamped(int v, int minVal = 32, int maxVal = 2048) {
    int p = minVal;
    while (p < v && p < maxVal) {
        p <<= 1;
    }
    return std::min(p, maxVal);
}

BakedGm8Font bakeGm8Font(const FontResource& f) {
    BakedGm8Font out;

    const int rStart = qBound(0, f.ranges.isEmpty() ? 32 : f.ranges.first().start, 255);
    const int rEnd = qBound(rStart, f.ranges.isEmpty() ? 127 : f.ranges.first().end, 255);

    QFont qf(f.fontName.isEmpty() ? QStringLiteral("Arial") : f.fontName);
    qf.setPointSize(qMax(4, f.size));
    qf.setBold(f.bold);
    qf.setItalic(f.italic);
    qf.setStyleStrategy(f.aa > 0 ? QFont::PreferAntialias : QFont::NoAntialias);

    QFontMetrics fm(qf);
    const int lineHeight = qMax(1, fm.height());
    const int ascent = fm.ascent();

    struct RasterChar {
        int code = 0;
        QImage img;
        int shift = 0;
        int offset = 0;
        int px = 0;
        int py = 0;
    };

    std::vector<RasterChar> chars;
    chars.reserve(static_cast<size_t>(rEnd - rStart + 1));

    for (int c = rStart; c <= rEnd; ++c) {
        const QChar ch(static_cast<char16_t>(c));
        const int adv = qMax(1, fm.horizontalAdvance(ch));
        if (c == 32) {
            RasterChar rc;
            rc.code = 32;
            rc.img = QImage(adv, lineHeight, QImage::Format_ARGB32);
            rc.img.fill(Qt::transparent);
            rc.shift = adv;
            rc.offset = 0;
            chars.push_back(std::move(rc));
            continue;
        }

        const QRect br = fm.boundingRect(ch);
        const int lb = fm.leftBearing(ch);
        const int canvasW = qMax(1, qMax(br.width(), adv) + 4);
        const int canvasH = qMax(1, lineHeight + 2);

        QImage img(canvasW, canvasH, QImage::Format_ARGB32);
        img.fill(Qt::transparent);

        QPainter p(&img);
        p.setFont(qf);
        p.setRenderHint(QPainter::TextAntialiasing, f.aa > 0);
        p.setPen(Qt::white);
        const int drawX = (lb < 0) ? -lb : 0;
        p.drawText(drawX, ascent, QString(ch));
        p.end();

        int minX = canvasW;
        int maxX = -1;
        for (int y = 0; y < lineHeight; ++y) {
            const auto* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            for (int x = 0; x < canvasW; ++x) {
                if (qAlpha(row[x]) > 0) {
                    if (x < minX) minX = x;
                    if (x > maxX) maxX = x;
                }
            }
        }

        RasterChar rc;
        rc.code = c;
        rc.shift = adv;
        if (maxX >= minX) {
            const int cropW = maxX - minX + 1;
            rc.img = img.copy(minX, 0, cropW, lineHeight);
            rc.offset = minX - drawX;
        } else {
            rc.img = QImage(1, lineHeight, QImage::Format_ARGB32);
            rc.img.fill(Qt::transparent);
            rc.offset = 0;
        }
        chars.push_back(std::move(rc));
    }

    // Shelf pack into <= 2048x2048 power-of-2 atlas
    constexpr int kPad = 2;
    int64_t totalArea = 0;
    int maxGlyphW = 16;
    for (const auto& rc : chars) {
        totalArea += static_cast<int64_t>(rc.img.width() + kPad) * (rc.img.height() + kPad);
        maxGlyphW = qMax(maxGlyphW, rc.img.width() + kPad * 2);
    }

    int atlasW = nextPow2Clamped(qMax(maxGlyphW, static_cast<int>(std::sqrt(static_cast<double>(totalArea)) * 1.25)));
    int atlasH = 32;

    for (int attempt = 0; attempt < 8; ++attempt) {
        int curX = 0;
        int curY = 0;
        int rowH = 0;
        for (auto& rc : chars) {
            if (curX + rc.img.width() >= atlasW) {
                curX = 0;
                curY += rowH + kPad;
                rowH = 0;
            }
            rc.px = curX;
            rc.py = curY;
            curX += rc.img.width() + kPad;
            rowH = qMax(rowH, rc.img.height());
        }
        atlasH = nextPow2Clamped(curY + rowH + kPad);
        if (atlasH <= atlasW * 2 || atlasW >= 2048) {
            break;
        }
        atlasW = std::min(2048, atlasW * 2);
    }

    out.atlasW = atlasW;
    out.atlasH = atlasH;
    out.alphaPixels.assign(static_cast<size_t>(atlasW) * static_cast<size_t>(atlasH), uint8_t(0));

    for (const auto& rc : chars) {
        if (rc.code < 0 || rc.code >= 256) continue;
        auto& g = out.glyphs[static_cast<size_t>(rc.code)];
        g.x = rc.px;
        g.y = rc.py;
        g.w = rc.img.width();
        g.h = rc.img.height();
        g.shift = rc.shift;
        g.offset = rc.offset;

        if (rc.code == 32) {
            continue;
        }
        for (int y = 0; y < rc.img.height(); ++y) {
            const int dy = rc.py + y;
            if (dy < 0 || dy >= atlasH) continue;
            const auto* srcRow = reinterpret_cast<const QRgb*>(rc.img.constScanLine(y));
            uint8_t* dstRow = out.alphaPixels.data() + static_cast<size_t>(dy) * static_cast<size_t>(atlasW);
            for (int x = 0; x < rc.img.width(); ++x) {
                const int dx = rc.px + x;
                if (dx >= 0 && dx < atlasW) {
                    dstRow[dx] = static_cast<uint8_t>(qAlpha(srcRow[x]));
                }
            }
        }
    }

    return out;
}

// ============================================================================
// Action serialization (exact match for sub_710918 / GmkBackend::writeAction)
// ============================================================================
bool isResourceArgKind(int k) {
    return (k >= 5 && k <= 12) || k == 14;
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

void writeAction(Gm8Writer& w, const Project& p, const ActionData& a) {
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
    w.u32(8);
    for (int i = 0; i < 8; ++i) {
        w.i32(i < a.arguments.size() ? a.arguments[i].kind : 0);
    }

    int32_t who = -1;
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
    w.u32(8);
    for (int i = 0; i < 8; ++i) {
        if (i < a.arguments.size()) {
            const ActionArgument& arg = a.arguments[i];
            if (isResourceArgKind(arg.kind)) {
                w.str(QString::number(resolveSlotIndexByKind(p, arg.kind, arg.value)));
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
// GM 8.x Extension Package (.ged + .dat) forExe serializer (uses Gm8ExtensionManager)
// ============================================================================
struct ResolvedExeExtension {
    Gm8ExtensionPackage pkg;
    QByteArray datBytes;
};

void writeGedPackageExe(Gm8Writer& w, const ResolvedExeExtension& ext) {
    const auto& pkg = ext.pkg;
    w.u32(700);
    w.str(pkg.name);
    w.str(pkg.folderName);
    w.u32(static_cast<uint32_t>(pkg.files.size()));
    for (const auto& f : pkg.files) {
        w.u32(700);
        w.str(f.filename);
        w.i32(f.kind);
        w.str(f.initFunc);
        w.str(f.finalFunc);
        w.u32(static_cast<uint32_t>(f.functions.size()));
        for (const auto& fn : f.functions) {
            w.u32(700);
            w.str(fn.name);
            w.str(fn.externalName);
            w.i32(fn.callConv);
            w.i32(fn.id);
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
        }
    }
    w.lenBytes(ext.datBytes);
}

// ============================================================================
// PE VS_VERSION_INFO in-place UTF-16LE patching (exact port of sub_6CD410)
// ============================================================================
int64_t findUtf16InBuffer(const uint8_t* buf, size_t bufLen, const QString& needle, size_t startPos) {
    const size_t nBytes = static_cast<size_t>(needle.size()) * 2u;
    if (nBytes == 0 || startPos + nBytes > bufLen) {
        return -1;
    }
    const auto* pat = reinterpret_cast<const uint8_t*>(needle.utf16());
    const size_t limit = bufLen - nBytes;
    for (size_t i = startPos; i <= limit; ++i) {
        if (buf[i] == pat[0] && std::memcmp(buf + i, pat, nBytes) == 0) {
            return static_cast<int64_t>(i);
        }
    }
    return -1;
}

void writeUtf16FixedField(uint8_t* buf, size_t bufLen, size_t offset, const QString& text, int maxChars) {
    if (offset + static_cast<size_t>(maxChars) * 2u >= bufLen) {
        return;
    }
    for (int i = 0; i < maxChars; ++i) {
        if (i < text.size()) {
            const uint16_t ch = text[i].unicode();
            buf[offset + static_cast<size_t>(i) * 2u] = static_cast<uint8_t>(ch & 0xFFu);
            buf[offset + static_cast<size_t>(i) * 2u + 1u] = static_cast<uint8_t>((ch >> 8) & 0xFFu);
        } else {
            buf[offset + static_cast<size_t>(i) * 2u] = 0;
            buf[offset + static_cast<size_t>(i) * 2u + 1u] = 0;
        }
    }
}

void patchPeVersionInfo(std::vector<uint8_t>& pe, const Gm8GameSettings& gs) {
    size_t searchPos = 0;
    while (searchPos < pe.size()) {
        const int64_t v6 = findUtf16InBuffer(pe.data(), pe.size(), QStringLiteral("VS_VERSION_INFO"), searchPos);
        if (v6 < 0) break;
        const size_t off = static_cast<size_t>(v6);
        if (off + 58 < pe.size() &&
            pe[off + 42] == 99 && pe[off + 44] == 99 && pe[off + 46] == 99 && pe[off + 48] == 99 &&
            pe[off + 50] == 99 && pe[off + 52] == 99 && pe[off + 54] == 99 && pe[off + 56] == 99) {
            const uint8_t maj = static_cast<uint8_t>(gs.versionMajor & 0xFFu);
            const uint8_t min = static_cast<uint8_t>(gs.versionMinor & 0xFFu);
            const uint8_t rel = static_cast<uint8_t>(gs.versionRelease & 0xFFu);
            const uint8_t bld = static_cast<uint8_t>(gs.versionBuild & 0xFFu);
            pe[off + 42] = maj;
            pe[off + 44] = min;
            pe[off + 46] = rel;
            pe[off + 48] = bld;
            pe[off + 50] = maj;
            pe[off + 52] = min;
            pe[off + 54] = rel;
            pe[off + 56] = bld;

            const QString verStr = QStringLiteral("%1.%2.%3.%4")
                                       .arg(gs.versionMajor)
                                       .arg(gs.versionMinor)
                                       .arg(gs.versionRelease)
                                       .arg(gs.versionBuild);

            auto patchField = [&](const QString& marker, const QString& val, int maxChars, size_t from) -> int64_t {
                const int64_t p = findUtf16InBuffer(pe.data(), pe.size(), marker, from);
                if (p > 0) {
                    writeUtf16FixedField(pe.data(), pe.size(), static_cast<size_t>(p), val, maxChars);
                }
                return p;
            };

            patchField(QStringLiteral("XXXXXXXXXXCOMPANYXXXXXXXXXXXXXX"), gs.company, 64, off);
            patchField(QStringLiteral("XXXXXXXXXXDESCRIPXXXXXXXXXXXXXX"), gs.description, 64, off);
            patchField(QStringLiteral("XXXXXXXXXXCOPYRIGXXXXXXXXXXXXXX"), gs.copyright, 64, off);
            patchField(QStringLiteral("XXXXXXXXXXPRODUCTXXXXXXXXXXXXXX"), gs.product, 64, off);
            const int64_t v1 = patchField(QStringLiteral("99.99.99.99"), verStr, 11, off);
            if (v1 > 0) {
                patchField(QStringLiteral("99.99.99.99"), verStr, 11, static_cast<size_t>(v1) + 10u);
            }
            break;
        }
        searchPos = off + 1;
    }
}

// ============================================================================
// Auto-detect GM 8.1 / 8.2 runner scan start offset inside decompressed PE
// Official GM 8.1 rundata -> 3,800,004 (0x0039FBC4)
// Official GM 8.2 rundata -> 3,174,000 (0x00306E70)
// ============================================================================
size_t detectRunnerScanStart(const std::vector<uint8_t>& pe) {
    static const uint8_t kSig[] = {0xE8, 0x80, 0xF2, 0xDD, 0xFF, 0xC7, 0x45, 0xF0};
    if (pe.size() >= sizeof(kSig) + 4) {
        const size_t limit = pe.size() - sizeof(kSig) - 4;
        for (size_t i = 0; i <= limit; ++i) {
            if (pe[i] == kSig[0] && std::memcmp(pe.data() + i, kSig, sizeof(kSig)) == 0) {
                uint32_t offset = 0;
                std::memcpy(&offset, pe.data() + i + sizeof(kSig), 4);
                offset = qFromLittleEndian(offset);
                if (offset >= pe.size() && offset <= pe.size() + 2 * 1024 * 1024) {
                    return static_cast<size_t>(offset);
                }
            }
        }
    }
    // Safe fallback matching GM 8.1 sub_6CDC54 (max(peSize, 3800000) + 4)
    return std::max<size_t>(pe.size(), 3800000u) + 4u;
}

// ============================================================================
// Optional Windows PE Icon replacement (safe, best-effort, never aborts build)
// ============================================================================
#ifdef Q_OS_WIN
#pragma pack(push, 1)
struct IcoFileHeader {
    uint16_t reserved;
    uint16_t type;
    uint16_t count;
};
struct IcoDirEntry {
    uint8_t width;
    uint8_t height;
    uint8_t colorCount;
    uint8_t reserved;
    uint16_t planes;
    uint16_t bitCount;
    uint32_t bytesInRes;
    uint32_t imageOffset;
};
struct GrpIconDirEntry {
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

// Encode a QImage into a standard 32x32 + 16x16 32bpp DIB .ico when user picked a non-.ico image
QByteArray encodeImageToIco(const QImage& src) {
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
        const int xorRowBytes = sz * 4;
        const int andRowBytes = ((sz + 31) / 32) * 4;
        QByteArray dib(40 + xorRowBytes * sz + andRowBytes * sz, '\0');
        auto* d = reinterpret_cast<uint8_t*>(dib.data());
        auto putU32 = [&](int off, uint32_t v) {
            const uint32_t le = qToLittleEndian(v);
            std::memcpy(d + off, &le, 4);
        };
        auto putU16 = [&](int off, uint16_t v) {
            const uint16_t le = qToLittleEndian(v);
            std::memcpy(d + off, &le, 2);
        };
        putU32(0, 40);
        putU32(4, static_cast<uint32_t>(sz));
        putU32(8, static_cast<uint32_t>(sz * 2));
        putU16(12, 1);
        putU16(14, 32);
        putU32(20, static_cast<uint32_t>(xorRowBytes * sz + andRowBytes * sz));
        // Bottom-up BGRA XOR bitmap
        for (int y = 0; y < sz; ++y) {
            const uchar* srcLine = canvas.constScanLine(sz - 1 - y);
            std::memcpy(d + 40 + y * xorRowBytes, srcLine, static_cast<size_t>(xorRowBytes));
        }
        // Bottom-up 1bpp AND transparency mask
        uint8_t* maskBase = d + 40 + xorRowBytes * sz;
        for (int y = 0; y < sz; ++y) {
            const auto* px = reinterpret_cast<const QRgb*>(canvas.constScanLine(sz - 1 - y));
            uint8_t* mrow = maskBase + y * andRowBytes;
            for (int x = 0; x < sz; ++x) {
                if (qAlpha(px[x]) < 128) {
                    mrow[x >> 3] |= static_cast<uint8_t>(0x80u >> (x & 7));
                }
            }
        }
        dibs.push_back(std::move(dib));
    }

    QByteArray ico;
    const size_t headerBytes = sizeof(IcoFileHeader) + dibs.size() * sizeof(IcoDirEntry);
    size_t totalBytes = headerBytes;
    for (const auto& dib : dibs) totalBytes += static_cast<size_t>(dib.size());
    ico.resize(static_cast<qsizetype>(totalBytes));

    IcoFileHeader hdr{0, 1, static_cast<uint16_t>(dibs.size())};
    std::memcpy(ico.data(), &hdr, sizeof(hdr));
    size_t curOff = headerBytes;
    for (size_t i = 0; i < dibs.size(); ++i) {
        IcoDirEntry ent{};
        ent.width = static_cast<uint8_t>(sizes[i]);
        ent.height = static_cast<uint8_t>(sizes[i]);
        ent.planes = 1;
        ent.bitCount = 32;
        ent.bytesInRes = static_cast<uint32_t>(dibs[i].size());
        ent.imageOffset = static_cast<uint32_t>(curOff);
        std::memcpy(ico.data() + sizeof(IcoFileHeader) + i * sizeof(IcoDirEntry), &ent, sizeof(ent));
        std::memcpy(ico.data() + curOff, dibs[i].constData(), static_cast<size_t>(dibs[i].size()));
        curOff += static_cast<size_t>(dibs[i].size());
    }
    return ico;
}

struct EnumIconLangCtx {
    std::vector<WORD> langs;
};

BOOL CALLBACK enumLangProc(HMODULE /*hMod*/, LPCWSTR /*type*/, LPCWSTR /*name*/, WORD lang, LONG_PTR lParam) {
    auto* ctx = reinterpret_cast<EnumIconLangCtx*>(lParam);
    ctx->langs.push_back(lang);
    return TRUE;
}

struct EnumIconResEntry {
    bool isInt = true;
    WORD intId = 0;
    std::wstring strName;
    std::vector<WORD> langs;
};

BOOL CALLBACK enumIconNameProc(HMODULE hMod, LPCWSTR type, LPWSTR name, LONG_PTR lParam) {
    auto* out = reinterpret_cast<std::vector<EnumIconResEntry>*>(lParam);
    EnumIconResEntry entry;
    if (IS_INTRESOURCE(name)) {
        entry.isInt = true;
        entry.intId = static_cast<WORD>(reinterpret_cast<uintptr_t>(name));
    } else {
        entry.isInt = false;
        entry.strName = name;
    }
    EnumIconLangCtx lctx;
    EnumResourceLanguagesW(hMod, type, name, enumLangProc, reinterpret_cast<LONG_PTR>(&lctx));
    entry.langs = std::move(lctx.langs);
    out->push_back(std::move(entry));
    return TRUE;
}

void tryPatchPeIconWin(std::vector<uint8_t>& pe, const QByteArray& rawIcoBytes) {
    QByteArray icoBytes = rawIcoBytes;
    if (icoBytes.size() < static_cast<int>(sizeof(IcoFileHeader) + sizeof(IcoDirEntry))) {
        return;
    }
    IcoFileHeader hdr{};
    std::memcpy(&hdr, icoBytes.constData(), sizeof(hdr));
    if (hdr.reserved != 0 || hdr.type != 1 || hdr.count == 0 || hdr.count > 32) {
        // Fallback: if user provided a PNG/BMP image, convert it to a valid .ico
        QImage img;
        if (!img.loadFromData(rawIcoBytes)) return;
        icoBytes = encodeImageToIco(img);
        if (icoBytes.size() < static_cast<int>(sizeof(IcoFileHeader) + sizeof(IcoDirEntry))) return;
        std::memcpy(&hdr, icoBytes.constData(), sizeof(hdr));
    }
    const size_t dirEnd = sizeof(IcoFileHeader) + static_cast<size_t>(hdr.count) * sizeof(IcoDirEntry);
    if (static_cast<size_t>(icoBytes.size()) < dirEnd) {
        return;
    }

    // Use a regular scoped QFile (NOT QTemporaryFile, which keeps its Win32 HANDLE open after close()
    // and causes EndUpdateResourceW to fail with ERROR_SHARING_VIOLATION!).
    const QString tmpPath = QDir::toNativeSeparators(
        QDir::tempPath() + QStringLiteral("/gm8_ico_%1.exe")
                               .arg(QUuid::createUuid().toString(QUuid::Id128)));
    struct TempFileGuard {
        QString path;
        ~TempFileGuard() {
            if (!path.isEmpty()) QFile::remove(path);
        }
    } guard{tmpPath};

    {
        QFile out(tmpPath);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
        const qint64 n = out.write(reinterpret_cast<const char*>(pe.data()), static_cast<qint64>(pe.size()));
        if (n != static_cast<qint64>(pe.size())) return;
    }

    const std::wstring wpath = tmpPath.toStdWString();

    // 1. Inspect & collect ALL existing MAINICON and RT_ICON entries (e.g. LangID 2057 UK English in rundata!)
    //    Then immediately FreeLibrary before BeginUpdateResourceW so there is zero file-handle lock contention.
    std::vector<WORD> existingGroupLangs;
    std::vector<EnumIconResEntry> existingIcons;
    if (HMODULE hMod = LoadLibraryExW(wpath.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE)) {
        EnumIconLangCtx grpCtx;
        EnumResourceLanguagesW(hMod, RT_GROUP_ICON, L"MAINICON", enumLangProc, reinterpret_cast<LONG_PTR>(&grpCtx));
        existingGroupLangs = std::move(grpCtx.langs);
        EnumResourceNamesW(hMod, RT_ICON, enumIconNameProc, reinterpret_cast<LONG_PTR>(&existingIcons));
        FreeLibrary(hMod);
    }

    HANDLE hUpd = BeginUpdateResourceW(wpath.c_str(), FALSE);
    if (!hUpd) return;

    // 2. Delete existing MAINICON & RT_ICON entries across their original language IDs (exact match to GM 8.1 sub_6CCBA0)
    for (WORD lang : existingGroupLangs) {
        UpdateResourceW(hUpd, RT_GROUP_ICON, L"MAINICON", lang, nullptr, 0);
    }
    for (const auto& entry : existingIcons) {
        LPCWSTR resName = entry.isInt ? MAKEINTRESOURCEW(entry.intId) : entry.strName.c_str();
        for (WORD lang : entry.langs) {
            UpdateResourceW(hUpd, RT_ICON, resName, lang, nullptr, 0);
        }
    }

    // 3. Write new RT_ICON entries (IDs 1..count) and RT_GROUP_ICON "MAINICON" with LangID 0x0409 (exact sub_6CCBA0)
    constexpr WORD kIconLang = MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US);
    std::vector<uint8_t> grpBuf(sizeof(IcoFileHeader) + static_cast<size_t>(hdr.count) * sizeof(GrpIconDirEntry));
    std::memcpy(grpBuf.data(), &hdr, sizeof(hdr));

    bool ok = true;
    for (uint16_t i = 0; i < hdr.count; ++i) {
        IcoDirEntry entry{};
        std::memcpy(&entry, icoBytes.constData() + sizeof(IcoFileHeader) + i * sizeof(IcoDirEntry), sizeof(entry));
        if (entry.imageOffset + entry.bytesInRes > static_cast<uint32_t>(icoBytes.size())) {
            ok = false;
            break;
        }
        const uint16_t resId = static_cast<uint16_t>(1 + i);
        GrpIconDirEntry ge{};
        ge.width = entry.width;
        ge.height = entry.height;
        ge.colorCount = entry.colorCount;
        ge.reserved = 0;
        ge.planes = entry.planes ? entry.planes : 1;
        ge.bitCount = entry.bitCount ? entry.bitCount : 32;
        ge.bytesInRes = entry.bytesInRes;
        ge.id = resId;
        std::memcpy(grpBuf.data() + sizeof(IcoFileHeader) + i * sizeof(GrpIconDirEntry), &ge, sizeof(ge));

        if (!UpdateResourceW(hUpd, RT_ICON, MAKEINTRESOURCEW(resId), kIconLang,
                             const_cast<char*>(icoBytes.constData() + entry.imageOffset),
                             entry.bytesInRes)) {
            ok = false;
            break;
        }
    }

    if (ok) {
        ok = UpdateResourceW(hUpd, RT_GROUP_ICON, L"MAINICON", kIconLang,
                             grpBuf.data(), static_cast<DWORD>(grpBuf.size())) != FALSE;
    }

    if (EndUpdateResourceW(hUpd, ok ? FALSE : TRUE) && ok) {
        QFile patched(tmpPath);
        if (patched.open(QIODevice::ReadOnly)) {
            const QByteArray bytes = patched.readAll();
            if (bytes.size() >= 1024 * 1024) {
                pe.assign(reinterpret_cast<const uint8_t*>(bytes.constData()),
                          reinterpret_cast<const uint8_t*>(bytes.constData()) + bytes.size());
            }
        }
    }
}
#endif

// ============================================================================
// Resolve self-contained rundata + dxdata paths (no external GM directory dependencies)
// ============================================================================
struct RunnerFiles {
    QString rundataPath;
    QString dxdataPath;
    QString runnerDir;
    bool isExplicitOverride = false;
};

bool resolveRunnerFiles(const CompileOptions& options, RunnerFiles& out, QString& errOut) {
    auto tryDir = [&](const QString& dirPath, bool explicitOverride) -> bool {
        if (dirPath.isEmpty()) return false;
        const QDir d(dirPath);
        const QString rd = d.filePath(QStringLiteral("rundata"));
        const QString dx = options.gm8DxDataPath.isEmpty()
                               ? d.filePath(QStringLiteral("dxdata"))
                               : options.gm8DxDataPath;
        if (QFileInfo::exists(rd) && QFileInfo::exists(dx)) {
            out.rundataPath = QFileInfo(rd).absoluteFilePath();
            out.dxdataPath = QFileInfo(dx).absoluteFilePath();
            out.runnerDir = QFileInfo(rd).absolutePath();
            out.isExplicitOverride = explicitOverride;
            return true;
        }
        return false;
    };

    // 1. Explicit path from options (/rd=... or IDE Preferences override)
    if (!options.gm8RunnerDataPath.isEmpty()) {
        const QFileInfo fi(options.gm8RunnerDataPath);
        if (fi.isFile()) {
            const QString dx = options.gm8DxDataPath.isEmpty()
                                   ? fi.dir().filePath(QStringLiteral("dxdata"))
                                   : options.gm8DxDataPath;
            if (QFileInfo::exists(dx)) {
                out.rundataPath = fi.absoluteFilePath();
                out.dxdataPath = QFileInfo(dx).absoluteFilePath();
                out.runnerDir = fi.absolutePath();
                out.isExplicitOverride = true;
                return true;
            }
            errOut = QStringLiteral("Found rundata at '%1', but sibling 'dxdata' was not found at '%2'.")
                         .arg(fi.absoluteFilePath(), dx);
            return false;
        }
        if (fi.isDir() && tryDir(fi.absoluteFilePath(), true)) {
            return true;
        }
    }

    // 2. Self-contained portable EXE-adjacent locations (unified GM 8.2 runner in runtime/gm8/windows/)
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList searchDirs = {
        Gm8ExtensionManager::ideGm8RuntimeDir(),
        QDir(appDir).filePath(QStringLiteral("runtime/gm8")),
        QDir(appDir).filePath(QStringLiteral("../runtime/gm8/windows")),
        QDir(appDir).filePath(QStringLiteral("gm8_runtime")),
        appDir,
    };

    for (const QString& d : searchDirs) {
        if (tryDir(d, false)) {
            return true;
        }
    }

    errOut = QStringLiteral("Unable to locate GM 8.x runner files ('rundata' and 'dxdata'). "
                            "Place them in '%1' or configure a custom path in File -> Preferences -> Runtime.")
                 .arg(QDir::toNativeSeparators(Gm8ExtensionManager::ideGm8RuntimeDir()));
    return false;
}

bool loadDecompressedRunnerPe(const QString& rundataPath,
                              const QString& cacheDir,
                              std::vector<uint8_t>& outPe,
                              QString& errOut) {
    const QFileInfo fi(rundataPath);
    QString cacheFilePath;
    if (!cacheDir.isEmpty()) {
        QDir().mkpath(cacheDir);
        const qint64 mtime = fi.lastModified().toMSecsSinceEpoch();
        cacheFilePath = QDir(cacheDir).filePath(
            QStringLiteral("gm8_pe_%1_%2.bin").arg(fi.size()).arg(mtime));
        QFile cf(cacheFilePath);
        if (cf.exists() && cf.size() >= 1024 * 1024 && cf.open(QIODevice::ReadOnly)) {
            const QByteArray cached = cf.readAll();
            if (cached.size() >= 2 && cached[0] == 'M' && cached[1] == 'Z') {
                outPe.assign(reinterpret_cast<const uint8_t*>(cached.constData()),
                             reinterpret_cast<const uint8_t*>(cached.constData()) + cached.size());
                return true;
            }
        }
    }

    QFile rf(rundataPath);
    if (!rf.open(QIODevice::ReadOnly)) {
        errOut = QStringLiteral("Failed to open rundata file: %1").arg(rundataPath);
        return false;
    }
    const QByteArray rdBytes = rf.readAll();
    if (rdBytes.size() < 16) {
        errOut = QStringLiteral("rundata file is truncated: %1").arg(rundataPath);
        return false;
    }

    uint32_t compLen = 0;
    std::memcpy(&compLen, rdBytes.constData(), 4);
    compLen = qFromLittleEndian(compLen);
    if (static_cast<qint64>(4 + compLen) > rdBytes.size()) {
        errOut = QStringLiteral("Invalid rundata compressed length (%1 > %2).").arg(compLen).arg(rdBytes.size() - 4);
        return false;
    }

    bool zok = false;
    const QByteArray peBytes = zlibDecompressRaw(rdBytes.mid(4, static_cast<int>(compLen)), &zok);
    if (!zok || peBytes.size() < 1024 * 1024 || peBytes[0] != 'M' || peBytes[1] != 'Z') {
        errOut = QStringLiteral("Failed to decompress valid PE runner from rundata: %1").arg(rundataPath);
        return false;
    }

    outPe.assign(reinterpret_cast<const uint8_t*>(peBytes.constData()),
                 reinterpret_cast<const uint8_t*>(peBytes.constData()) + peBytes.size());

    if (!cacheFilePath.isEmpty()) {
        QSaveFile sf(cacheFilePath);
        if (sf.open(QIODevice::WriteOnly)) {
            sf.write(peBytes);
            sf.commit();
        }
    }
    return true;
}

// ============================================================================
// Parallel worker helper
// ============================================================================
template <typename Fn>
void parallelForSlots(int count, int maxThreads, Fn&& fn) {
    if (count <= 0) return;
    int workers = (maxThreads > 0) ? maxThreads : static_cast<int>(std::thread::hardware_concurrency());
    if (workers <= 1 || count < 4) {
        for (int i = 0; i < count; ++i) fn(i);
        return;
    }
    workers = std::min(workers, count);
    std::atomic<int> nextIdx{0};
    std::vector<std::thread> pool;
    pool.reserve(static_cast<size_t>(workers));
    for (int t = 0; t < workers; ++t) {
        pool.emplace_back([&]() {
            for (;;) {
                const int i = nextIdx.fetch_add(1, std::memory_order_relaxed);
                if (i >= count) break;
                fn(i);
            }
        });
    }
    for (auto& th : pool) th.join();
}

} // namespace

// ============================================================================
// Gm8ExeBackend::compile
// ============================================================================
CompileResult Gm8ExeBackend::compile(const Project& project, const CompileOptions& options) {
    QElapsedTimer totalTimer;
    totalTimer.start();

    CompileResult res;
    auto log = [&](const QString& msg) {
        if (options.onLog) options.onLog(msg);
    };

    const int zlibLevel = options.debugMode ? 1 : 4;
    const QString gameName = options.gameName.isEmpty()
                                 ? (project.projectName.isEmpty() ? QStringLiteral("Untitled") : project.projectName)
                                 : options.gameName;

    // Resolve output .exe path
    QString outExePath;
    if (options.outputDir.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) {
        outExePath = QFileInfo(options.outputDir).absoluteFilePath();
        QDir().mkpath(QFileInfo(outExePath).absolutePath());
    } else {
        const QString dirPath = options.outputDir.isEmpty()
                                    ? QFileInfo(options.projectPath).absolutePath()
                                    : options.outputDir;
        QDir().mkpath(dirPath);
        outExePath = QDir(dirPath).filePath(gameName + QStringLiteral(".exe"));
    }

    // 1. Locate & load rundata + dxdata
    RunnerFiles runner;
    QString runnerErr;
    if (!resolveRunnerFiles(options, runner, runnerErr)) {
        res.diagnostics.append({DiagnosticSeverity::Error, QString(), 0, 0, runnerErr});
        return res;
    }

    std::vector<uint8_t> pe;
    if (!loadDecompressedRunnerPe(runner.rundataPath, options.cacheDir, pe, runnerErr)) {
        res.diagnostics.append({DiagnosticSeverity::Error, QString(), 0, 0, runnerErr});
        return res;
    }

    QFile dxf(runner.dxdataPath);
    if (!dxf.open(QIODevice::ReadOnly)) {
        res.diagnostics.append({DiagnosticSeverity::Error, QString(), 0, 0,
                                QStringLiteral("Failed to open dxdata file: %1").arg(runner.dxdataPath)});
        return res;
    }
    const QByteArray dxdataBytes = dxf.readAll();

    const size_t scanStart = detectRunnerScanStart(pe);
    const bool isGm82Runner = (scanStart < 3500000u);
    if (options.verbose) {
        log(QStringLiteral("Using GM 8.x runner: %1 (PE %2 bytes, scanStart=%3, roomVer=%4)")
                .arg(QDir::toNativeSeparators(runner.rundataPath))
                .arg(pe.size())
                .arg(scanStart)
                .arg(isGm82Runner ? 811 : 541));
    }

    // PE icon & VS_VERSION_INFO patching (falls back to authentic GM8 default red-ball icon if project has none)
#ifdef Q_OS_WIN
    {
        QByteArray icoBytes = project.gm8Settings.iconBytes;
        if (icoBytes.isEmpty()) {
            icoBytes = loadGm8DefaultAssetBytes(QStringLiteral("icons/app_gm8.ico"));
        }
        if (!icoBytes.isEmpty()) {
            tryPatchPeIconWin(pe, icoBytes);
        }
    }
#endif
    patchPeVersionInfo(pe, project.gm8Settings);

    auto isCancelled = [&]() -> bool {
        return options.cancelRequested && options.cancelRequested->load(std::memory_order_relaxed);
    };

    // 2. Bake fonts on GUI thread before parallel asset compression
    QElapsedTimer assetTimer;
    assetTimer.start();

    const int fontSlotCount = project.fonts.slotCount();
    std::vector<BakedGm8Font> bakedFonts(static_cast<size_t>(fontSlotCount));
    auto bakeAllFonts = [&]() {
        for (int i = 0; i < fontSlotCount; ++i) {
            if (const auto* f = project.fonts.atSlot(i)) {
                bakedFonts[static_cast<size_t>(i)] = bakeGm8Font(*f);
            }
        }
    };
    if (fontSlotCount > 0) {
        if (qApp && QThread::currentThread() != qApp->thread()) {
            if (!isCancelled()) {
                QMetaObject::invokeMethod(qApp, bakeAllFonts, Qt::BlockingQueuedConnection);
            }
        } else {
            bakeAllFonts();
        }
    }
    if (isCancelled()) {
        res.diagnostics.append({DiagnosticSeverity::Info, QString(), 0, 0, QStringLiteral("Build cancelled.")});
        res.elapsedMs = totalTimer.elapsed();
        return res;
    }

    // 3. Resolve GM 8.x extension packages (.ged + .dat) recursively from portable IDE / project extensions
    QVector<ResolvedExeExtension> resolvedExtensions;
    if (!project.gm8ExtensionPackages.isEmpty()) {
        QVector<Gm8ExtensionPackage> pkgs;
        QString extErr;
        QString missingPkg;
        const QString explicitRunnerDir = runner.isExplicitOverride ? runner.runnerDir : QString();
        if (!Gm8ExtensionManager::resolveRecursive(project.gm8ExtensionPackages,
                                                   project.filePath,
                                                   explicitRunnerDir,
                                                   pkgs,
                                                   &extErr,
                                                   &missingPkg)) {
            res.diagnostics.append({DiagnosticSeverity::Error, missingPkg, 0, 0, extErr});
            return res;
        }
        resolvedExtensions.reserve(pkgs.size());
        for (auto& pkg : pkgs) {
            QFile df(pkg.datPath);
            if (!df.open(QIODevice::ReadOnly)) {
                res.diagnostics.append({DiagnosticSeverity::Error, pkg.name, 0, 0,
                                        QStringLiteral("Failed to read extension payload: %1").arg(pkg.datPath)});
                return res;
            }
            ResolvedExeExtension re;
            re.datBytes = df.readAll();
            re.pkg = std::move(pkg);
            resolvedExtensions.append(std::move(re));
        }
    }

    // 4. Compress independent per-slot resource blocks in parallel
    auto emptySlotZlib = [&]() -> QByteArray {
        Gm8Writer w(8);
        w.b32(false);
        return zlibCompressRaw(w.buffer().data(), w.buffer().size(), zlibLevel);
    }();

    // Sounds
    const int soundSlots = project.sounds.slotCount();
    std::vector<QByteArray> soundBlobs(static_cast<size_t>(soundSlots));
    parallelForSlots(soundSlots, options.maxThreads, [&](int i) {
        const auto* s = project.sounds.atSlot(i);
        if (!s) { soundBlobs[static_cast<size_t>(i)] = emptySlotZlib; return; }
        Gm8Writer bw(static_cast<size_t>(s->data.size()) + 128u);
        bw.b32(true);
        bw.str(s->name);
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
        soundBlobs[static_cast<size_t>(i)] = zlibCompressRaw(bw.buffer().data(), bw.buffer().size(), zlibLevel);
    });

    // Sprites (alpha-bleed + collision mask baking + zlib)
    const int spriteSlots = project.sprites.slotCount();
    std::vector<QByteArray> spriteBlobs(static_cast<size_t>(spriteSlots));
    parallelForSlots(spriteSlots, options.maxThreads, [&](int i) {
        const auto* s = project.sprites.atSlot(i);
        if (!s) { spriteBlobs[static_cast<size_t>(i)] = emptySlotZlib; return; }
        Gm8Writer bw(4096);
        bw.b32(true);
        bw.str(s->name);
        bw.u32(800);
        bw.i32(s->originX);
        bw.i32(s->originY);
        bw.u32(static_cast<uint32_t>(s->frames.size()));
        for (const QImage& frame : s->frames) {
            writeGm8ExeBitmap(bw, frame);
        }
        bw.b32(s->separateMasks);
        if (!s->frames.isEmpty()) {
            if (s->separateMasks) {
                for (const QImage& frame : s->frames) {
                    writeMask(bw, createFrameMask(frame, *s));
                }
            } else {
                writeMask(bw, mergeMasks(s->frames, *s));
            }
        }
        spriteBlobs[static_cast<size_t>(i)] = zlibCompressRaw(bw.buffer().data(), bw.buffer().size(), zlibLevel);
    });

    // Backgrounds (alpha-bleed + zlib)
    const int bgSlots = project.backgrounds.slotCount();
    std::vector<QByteArray> bgBlobs(static_cast<size_t>(bgSlots));
    parallelForSlots(bgSlots, options.maxThreads, [&](int i) {
        const auto* bg = project.backgrounds.atSlot(i);
        if (!bg) { bgBlobs[static_cast<size_t>(i)] = emptySlotZlib; return; }
        Gm8Writer bw(4096);
        bw.b32(true);
        bw.str(bg->name);
        bw.u32(710);
        writeGm8ExeBitmap(bw, bg->image);
        bgBlobs[static_cast<size_t>(i)] = zlibCompressRaw(bw.buffer().data(), bw.buffer().size(), zlibLevel);
    });

    // Objects
    const int objSlots = project.objects.slotCount();
    std::vector<QByteArray> objBlobs(static_cast<size_t>(objSlots));
    parallelForSlots(objSlots, options.maxThreads, [&](int i) {
        const auto* obj = project.objects.atSlot(i);
        if (!obj) { objBlobs[static_cast<size_t>(i)] = emptySlotZlib; return; }
        Gm8Writer bw(1024);
        bw.b32(true);
        bw.str(obj->name);
        bw.u32(430);
        bw.i32(obj->spriteName.isEmpty() ? -1 : project.sprites.indexOfName(obj->spriteName));
        bw.b32(obj->solid);
        bw.b32(obj->visible);
        bw.i32(obj->depth);
        bw.b32(obj->persistent);
        const int parIdx = obj->parentName.isEmpty() ? -100 : project.objects.indexOfName(obj->parentName);
        bw.i32(parIdx < 0 ? -100 : parIdx);
        bw.i32(obj->maskName.isEmpty() ? -1 : project.sprites.indexOfName(obj->maskName));
        bw.u32(11);
        for (int et = 0; et <= 11; ++et) {
            for (const auto& ev : obj->events) {
                if (ev.eventType != et || ev.actions.isEmpty()) continue;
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
                bw.u32(static_cast<uint32_t>(ev.actions.size()));
                for (const auto& act : ev.actions) {
                    writeAction(bw, project, act);
                }
            }
            bw.i32(-1);
        }
        objBlobs[static_cast<size_t>(i)] = zlibCompressRaw(bw.buffer().data(), bw.buffer().size(), zlibLevel);
    });

    // Rooms
    const int roomSlots = project.rooms.slotCount();
    std::vector<QByteArray> roomBlobs(static_cast<size_t>(roomSlots));
    uint32_t maxInstId = std::max<uint32_t>(100000u, project.lastInstanceId);
    uint32_t maxTileId = std::max<uint32_t>(10000000u, project.lastTileId);
    for (int i = 0; i < roomSlots; ++i) {
        if (const auto* rm = project.rooms.atSlot(i)) {
            for (const auto& inst : rm->instances) {
                if (inst.id > maxInstId) maxInstId = inst.id;
            }
            for (const auto& tile : rm->tiles) {
                if (tile.id > maxTileId) maxTileId = tile.id;
            }
        }
    }

    parallelForSlots(roomSlots, options.maxThreads, [&](int i) {
        const auto* rm = project.rooms.atSlot(i);
        if (!rm) { roomBlobs[static_cast<size_t>(i)] = emptySlotZlib; return; }
        Gm8Writer bw(2048);
        bw.b32(true);
        bw.str(rm->name);
        bw.u32(isGm82Runner ? 811u : 541u);
        bw.str(rm->caption);
        bw.i32(rm->width);
        bw.i32(rm->height);
        // forExe=1 skips hSnap, vSnap, isometric
        bw.i32(rm->speed);
        bw.b32(rm->persistent);
        bw.u32(rm->bgColor);
        // bit 0 = showBgColor; bit 1 = !clearViewBackground
        uint32_t bgFlags = rm->showBgColor ? 1u : 0u;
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

        bw.u32(static_cast<uint32_t>(rm->instances.size()));
        for (const auto& inst : rm->instances) {
            bw.i32(inst.x);
            bw.i32(inst.y);
            bw.i32(project.objects.indexOfName(inst.objName));
            bw.u32(inst.id);
            bw.str(inst.creationCode);
            if (isGm82Runner) {
                bw.f64(inst.scaleX);
                bw.f64(inst.scaleY);
                bw.u32(inst.colour);
                bw.f64(inst.rotation);
            }
            // forExe=1 skips locked
        }

        bw.u32(static_cast<uint32_t>(rm->tiles.size()));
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
            if (isGm82Runner) {
                bw.f64(tile.scaleX);
                bw.f64(tile.scaleY);
                bw.u32(tile.colour);
            }
            // forExe=1 skips locked
        }
        // forExe=1 skips makerSettings
        roomBlobs[static_cast<size_t>(i)] = zlibCompressRaw(bw.buffer().data(), bw.buffer().size(), zlibLevel);
    });

    res.assetPackMs = assetTimer.elapsed();
    if (isCancelled()) {
        res.diagnostics.append({DiagnosticSeverity::Info, QString(), 0, 0, QStringLiteral("Build cancelled.")});
        res.elapsedMs = totalTimer.elapsed();
        return res;
    }

    // 5. Assemble inner game data stream (sub_6CDB40 + sub_6CD8AC!)
    QElapsedTimer writeTimer;
    writeTimer.start();

    Gm8Writer inner(64 * 1024);

    // sub_6CDB40 prefix inside WriteStreamE payload: preJunk count + junk ints + proFlag
    const uint32_t preJunk = 0u;
    inner.u32(preJunk);
    inner.u32(1u); // Pro edition flag

    // Header: gameId + 16-byte GUID
    inner.u32(project.gameId);
    QByteArray guid = project.guid;
    if (guid.size() != 16) {
        guid.resize(16);
    }
    inner.bytes(guid);

    // 5.1 Extensions (sub_712FD4, forExe=1)
    inner.u32(700);
    inner.u32(static_cast<uint32_t>(resolvedExtensions.size()));
    for (const auto& pkg : resolvedExtensions) {
        writeGedPackageExe(inner, pkg);
    }

    // 5.2 Triggers (sub_6BCA8C, forExe=1)
    inner.u32(800);
    inner.u32(static_cast<uint32_t>(project.triggers.slotCount()));
    for (int i = 0; i < project.triggers.slotCount(); ++i) {
        if (const auto* t = project.triggers.atSlot(i)) {
            Gm8Writer tw(256);
            tw.b32(true);
            tw.u32(800);
            tw.str(t->name);
            tw.str(t->condition);
            tw.i32(t->momentKind);
            tw.str(t->constantName);
            inner.zlibBlock(tw.buffer(), zlibLevel);
        } else {
            inner.lenBytes(emptySlotZlib);
        }
    }

    // 5.3 Constants (sub_696744, forExe=1)
    // In GM 8.2 projects, also synthesize <roomName>_<HEXHASH> = <instId> constants
    // for any room instance hash names referenced in GML code (exact match to gm82save/src/compiler.rs).
    QVector<MacroEntry> compiledConstants;
    if (project.dialect == ProjectDialect::GM82 || isGm82Runner) {
        static const QRegularExpression kInstHashRx(QStringLiteral("[A-Za-z0-9_]+_([0-9A-F]{8})"));
        QSet<QString> referencedHashes;
        auto scanText = [&](const QString& text) {
            if (text.size() < 10 || !text.contains(QLatin1Char('_'))) return;
            auto it = kInstHashRx.globalMatch(text);
            while (it.hasNext()) {
                referencedHashes.insert(it.next().captured(1));
            }
        };

        for (int i = 0; i < roomSlots; ++i) {
            if (const auto* rm = project.rooms.atSlot(i)) {
                scanText(rm->creationCode);
                for (const auto& inst : rm->instances) {
                    scanText(inst.creationCode);
                }
            }
        }
        for (int i = 0; i < objSlots; ++i) {
            if (const auto* obj = project.objects.atSlot(i)) {
                for (const auto& ev : obj->events) {
                    for (const auto& act : ev.actions) {
                        for (const auto& arg : act.arguments) {
                            scanText(arg.value);
                        }
                    }
                }
            }
        }
        for (int i = 0; i < project.timelines.slotCount(); ++i) {
            if (const auto* tl = project.timelines.atSlot(i)) {
                for (const auto& m : tl->moments) {
                    for (const auto& act : m.actions) {
                        for (const auto& arg : act.arguments) {
                            scanText(arg.value);
                        }
                    }
                }
            }
        }
        for (int i = 0; i < project.scripts.slotCount(); ++i) {
            if (const auto* sc = project.scripts.atSlot(i)) {
                scanText(sc->code);
            }
        }
        for (int i = 0; i < project.triggers.slotCount(); ++i) {
            if (const auto* tr = project.triggers.atSlot(i)) {
                scanText(tr->condition);
            }
        }
        for (const auto& m : project.macros) {
            scanText(m.value);
        }

        if (!referencedHashes.isEmpty()) {
            for (int i = 0; i < roomSlots; ++i) {
                const auto* rm = project.rooms.atSlot(i);
                if (!rm) continue;
                for (const auto& inst : rm->instances) {
                    if (inst.id == 0) continue;
                    QString hex = inst.name;
                    if (hex.startsWith(QStringLiteral("inst_"), Qt::CaseInsensitive)) {
                        hex = hex.mid(5);
                    }
                    hex = hex.toUpper();
                    if (hex.size() == 8 && referencedHashes.contains(hex)) {
                        compiledConstants.append({rm->name + QLatin1Char('_') + hex, QString::number(inst.id)});
                    }
                }
            }
        }
    }
    compiledConstants.reserve(compiledConstants.size() + project.macros.size());
    for (const auto& m : project.macros) {
        compiledConstants.append(m);
    }

    inner.u32(800);
    inner.u32(static_cast<uint32_t>(compiledConstants.size()));
    for (const auto& m : compiledConstants) {
        inner.str(m.name);
        inner.str(m.value);
    }

    // 5.4 Sounds (sub_651FE4, forExe=1)
    inner.u32(800);
    inner.u32(static_cast<uint32_t>(soundSlots));
    for (const auto& blob : soundBlobs) {
        inner.lenBytes(blob);
    }

    // 5.5 Sprites (sub_6F55C4, forExe=1)
    inner.u32(800);
    inner.u32(static_cast<uint32_t>(spriteSlots));
    for (const auto& blob : spriteBlobs) {
        inner.lenBytes(blob);
    }

    // 5.6 Backgrounds (sub_64DAD4, forExe=1)
    inner.u32(800);
    inner.u32(static_cast<uint32_t>(bgSlots));
    for (const auto& blob : bgBlobs) {
        inner.lenBytes(blob);
    }

    // 5.7 Paths (sub_722558, forExe=1)
    inner.u32(800);
    inner.u32(static_cast<uint32_t>(project.paths.slotCount()));
    for (int i = 0; i < project.paths.slotCount(); ++i) {
        if (const auto* pt = project.paths.atSlot(i)) {
            Gm8Writer bw(256);
            bw.b32(true);
            bw.str(pt->name);
            bw.u32(530);
            bw.i32(pt->kind);
            bw.b32(pt->closed);
            bw.i32(pt->precision);
            // forExe=1 skips backRoomIndex, hSnap, vSnap
            bw.u32(static_cast<uint32_t>(pt->points.size()));
            for (const auto& pp : pt->points) {
                bw.f64(pp.x);
                bw.f64(pp.y);
                bw.f64(pp.speed);
            }
            inner.zlibBlock(bw.buffer(), zlibLevel);
        } else {
            inner.lenBytes(emptySlotZlib);
        }
    }

    // 5.8 Scripts (sub_655858, forExe=1)
    inner.u32(800);
    inner.u32(static_cast<uint32_t>(project.scripts.slotCount()));
    for (int i = 0; i < project.scripts.slotCount(); ++i) {
        if (const auto* sc = project.scripts.atSlot(i)) {
            Gm8Writer bw(static_cast<size_t>(sc->code.size()) + 64u);
            bw.b32(true);
            bw.str(sc->name);
            bw.u32(800);
            bw.str(sc->code);
            inner.zlibBlock(bw.buffer(), zlibLevel);
        } else {
            inner.lenBytes(emptySlotZlib);
        }
    }

    // 5.9 Fonts (sub_6FC974, forExe=1 — with pre-baked 256-glyph table & alpha atlas)
    inner.u32(800);
    inner.u32(static_cast<uint32_t>(fontSlotCount));
    for (int i = 0; i < fontSlotCount; ++i) {
        if (const auto* f = project.fonts.atSlot(i)) {
            const auto& baked = bakedFonts[static_cast<size_t>(i)];
            Gm8Writer bw(8192 + baked.alphaPixels.size());
            bw.b32(true);
            bw.str(f->name);
            bw.u32(800);
            bw.str(f->fontName);
            bw.i32(f->size);
            bw.b32(f->bold);
            bw.b32(f->italic);

            const int rStart = qBound(0, f->ranges.isEmpty() ? 32 : f->ranges.first().start, 255);
            const int rEnd = qBound(rStart, f->ranges.isEmpty() ? 127 : f->ranges.first().end, 255);
            const uint32_t cs = (f->charset == 1) ? 0u : static_cast<uint32_t>(f->charset & 0xFF);
            const uint32_t aaEnc = static_cast<uint32_t>(qBound(0, f->aa, 3) + 1);
            const uint32_t packedStart = (aaEnc << 24) | (cs << 16) | static_cast<uint32_t>(rStart & 0xFFFF);
            bw.u32(packedStart);
            bw.u32(static_cast<uint32_t>(rEnd & 0xFFFF));

            for (int c = 0; c < 256; ++c) {
                const auto& g = baked.glyphs[static_cast<size_t>(c)];
                bw.i32(g.x);
                bw.i32(g.y);
                bw.i32(g.w);
                bw.i32(g.h);
                bw.i32(g.shift);
                bw.i32(g.offset);
            }
            bw.i32(baked.atlasW);
            bw.i32(baked.atlasH);
            bw.lenBytes(baked.alphaPixels.data(), baked.alphaPixels.size());
            inner.zlibBlock(bw.buffer(), zlibLevel);
        } else {
            inner.lenBytes(emptySlotZlib);
        }
    }

    // 5.10 Timelines (sub_6FA324, forExe=1)
    inner.u32(800);
    inner.u32(static_cast<uint32_t>(project.timelines.slotCount()));
    for (int i = 0; i < project.timelines.slotCount(); ++i) {
        if (const auto* tl = project.timelines.atSlot(i)) {
            Gm8Writer bw(512);
            bw.b32(true);
            bw.str(tl->name);
            bw.u32(500);
            bw.u32(static_cast<uint32_t>(tl->moments.size()));
            for (const auto& m : tl->moments) {
                bw.i32(m.step);
                bw.u32(400);
                bw.u32(static_cast<uint32_t>(m.actions.size()));
                for (const auto& act : m.actions) {
                    writeAction(bw, project, act);
                }
            }
            inner.zlibBlock(bw.buffer(), zlibLevel);
        } else {
            inner.lenBytes(emptySlotZlib);
        }
    }

    // 5.11 Objects (sub_62C7AC, forExe=1)
    inner.u32(800);
    inner.u32(static_cast<uint32_t>(objSlots));
    for (const auto& blob : objBlobs) {
        inner.lenBytes(blob);
    }

    // 5.12 Rooms + lastInstanceId + lastTileId (sub_692C24, forExe=1)
    inner.u32(800);
    inner.u32(static_cast<uint32_t>(roomSlots));
    for (const auto& blob : roomBlobs) {
        inner.lenBytes(blob);
    }
    inner.u32(maxInstId);
    inner.u32(maxTileId);

    // 5.13 Included Files (sub_6CC648, forExe=1)
    const QString projectDir = QFileInfo(project.filePath).absolutePath();
    inner.u32(800);
    inner.u32(static_cast<uint32_t>(project.includedFiles.size()));
    for (const auto& inc : project.includedFiles) {
        QByteArray fileData = inc.data;
        if (fileData.isEmpty() && inc.isOriginal) {
            QStringList candidates;
            if (!inc.filePath.isEmpty()) {
                candidates << inc.filePath
                           << QDir(projectDir).filePath(inc.filePath);
            }
            if (!inc.name.isEmpty()) {
                candidates << QDir(projectDir).filePath(QStringLiteral("datafiles/%1").arg(inc.name))
                           << QDir(projectDir).filePath(inc.name);
            }
            for (const QString& cand : candidates) {
                QFile f(cand);
                if (f.exists() && f.open(QIODevice::ReadOnly)) {
                    fileData = f.readAll();
                    break;
                }
            }
        }

        Gm8Writer iw(static_cast<size_t>(fileData.size()) + 128u);
        // forExe=1 skips lastChanged
        iw.u32(800);
        iw.str(inc.name);
        iw.str(inc.filePath.isEmpty() ? inc.name : inc.filePath);
        iw.b32(inc.isOriginal);
        iw.u32(fileData.isEmpty() ? inc.size : static_cast<uint32_t>(fileData.size()));
        const bool embedData = inc.isOriginal && !fileData.isEmpty();
        iw.b32(embedData);
        if (embedData) {
            iw.lenBytes(fileData);
        }
        iw.i32(inc.exportAction);
        iw.str(inc.exportDir);
        iw.b32(inc.overwrite);
        iw.b32(inc.freeData);
        iw.b32(inc.removeEnd);
        inner.zlibBlock(iw.buffer(), zlibLevel);
    }

    // 5.14 Game Information (sub_533734, forExe=1)
    {
        inner.u32(800);
        Gm8Writer gw(static_cast<size_t>(project.gameInfo.rtfText.size()) + 128u);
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
        // forExe=1 skips lastChanged
        gw.str(gi.rtfText);
        inner.zlibBlock(gw.buffer(), zlibLevel);
    }

    // 5.15 Library Creation Codes (sub_714F10)
    inner.u32(500);
    inner.u32(static_cast<uint32_t>(project.libCreationCodes.size()));
    for (const QString& code : project.libCreationCodes) {
        inner.str(code);
    }

    // 5.16 Room Execution Order (sub_71DE7C, forExe=1 — skips 12 resource trees)
    QVector<int> roomOrder = project.roomOrder;
    if (roomOrder.isEmpty()) {
        for (int i = 0; i < roomSlots; ++i) {
            if (project.rooms.hasSlot(i)) roomOrder.append(i);
        }
    }
    inner.u32(700);
    inner.u32(static_cast<uint32_t>(roomOrder.size()));
    for (int idx : roomOrder) {
        inner.i32(idx);
    }

    // 5.17 GM 8.2 runner pre-computed object event & collision dispatch table
    std::mt19937 rng(static_cast<uint32_t>(QDateTime::currentMSecsSinceEpoch() ^ (project.gameId * 2654435761u)));
    if (isGm82Runner) {
        // Resolve parent chains for all object slots
        std::vector<int> parentSlot(static_cast<size_t>(objSlots), -1);
        for (int i = 0; i < objSlots; ++i) {
            if (const auto* obj = project.objects.atSlot(i)) {
                if (!obj->parentName.isEmpty()) {
                    const int pIdx = project.objects.indexOfName(obj->parentName);
                    if (pIdx >= 0 && pIdx != i) {
                        parentSlot[static_cast<size_t>(i)] = pIdx;
                    }
                }
            }
        }

        // Collect inherited effective events per object slot (exact match to gm82save/src/save_exe.rs)
        std::array<int, 12> subCounts = {
            1, 1, 13, 17, 0, 129, 129, 129, 1, 129, 129, project.triggers.slotCount()
        };
        std::array<QMap<int, QVector<int>>, 12> eventObjs;
        std::vector<QSet<int>> directCollisions(static_cast<size_t>(objSlots));

        for (int oi = 0; oi < objSlots; ++oi) {
            if (!project.objects.hasSlot(oi)) continue;
            if (const auto* obj = project.objects.atSlot(oi)) {
                for (const auto& ev : obj->events) {
                    if (ev.eventType == 4 && !ev.actions.isEmpty()) {
                        const int targetIdx = project.objects.indexOfName(ev.eventObjName);
                        if (targetIdx >= 0) {
                            directCollisions[static_cast<size_t>(oi)].insert(targetIdx);
                        }
                    }
                }
            }
            // Walk self + ancestor chain for non-collision events
            QSet<quint64> evSeen;
            int cur = oi;
            int guard = 0;
            while (cur >= 0 && cur < objSlots && guard++ < objSlots) {
                if (const auto* curObj = project.objects.atSlot(cur)) {
                    for (const auto& ev : curObj->events) {
                        if (ev.actions.isEmpty() || ev.eventType < 0 || ev.eventType > 11 || ev.eventType == 4) continue;
                        int sub = ev.eventNumb;
                        if (ev.eventType == 11) {
                            sub = project.triggers.indexOfName(ev.triggerName);
                        }
                        if (sub < 0) continue;
                        const quint64 key = (static_cast<quint64>(ev.eventType) << 32) | static_cast<quint32>(sub);
                        if (evSeen.contains(key)) continue;
                        evSeen.insert(key);
                        if (sub + 1 > subCounts[static_cast<size_t>(ev.eventType)]) {
                            subCounts[static_cast<size_t>(ev.eventType)] = sub + 1;
                        }
                        eventObjs[static_cast<size_t>(ev.eventType)][sub].append(oi);
                    }
                }
                cur = parentSlot[static_cast<size_t>(cur)];
            }
        }

        auto objHasInheritedCollisionWith = [&](int objIdx, int targetIdx) -> bool {
            int curTarget = targetIdx;
            int tGuard = 0;
            while (curTarget >= 0 && curTarget < objSlots && tGuard++ < objSlots) {
                int curObj = objIdx;
                int oGuard = 0;
                while (curObj >= 0 && curObj < objSlots && oGuard++ < objSlots) {
                    if (directCollisions[static_cast<size_t>(curObj)].contains(curTarget)) {
                        return true;
                    }
                    curObj = parentSlot[static_cast<size_t>(curObj)];
                }
                curTarget = parentSlot[static_cast<size_t>(curTarget)];
            }
            return false;
        };

        QVector<QPair<int, int>> collisionPairs;
        for (int oi = 0; oi < objSlots; ++oi) {
            if (!project.objects.hasSlot(oi)) continue;
            for (int other = oi; other < objSlots; ++other) {
                if (!project.objects.hasSlot(other)) continue;
                if (objHasInheritedCollisionWith(oi, other) || objHasInheritedCollisionWith(other, oi)) {
                    collisionPairs.append({oi, other});
                }
            }
        }

        Gm8Writer evTbl(4096);
        for (int et = 0; et < 12; ++et) {
            const int sc = subCounts[static_cast<size_t>(et)];
            evTbl.u32(static_cast<uint32_t>(sc));
            for (int sub = 0; sub < sc; ++sub) {
                const auto it = eventObjs[static_cast<size_t>(et)].constFind(sub);
                if (it == eventObjs[static_cast<size_t>(et)].constEnd()) {
                    evTbl.u32(0);
                } else {
                    evTbl.u32(static_cast<uint32_t>(it->size()));
                    for (int oi : *it) {
                        evTbl.i32(oi);
                    }
                }
            }
        }
        evTbl.u32(static_cast<uint32_t>(collisionPairs.size()));
        for (const auto& pr : collisionPairs) {
            evTbl.i32(pr.first);
            evTbl.i32(pr.second);
        }
        inner.zlibBlock(evTbl.buffer(), zlibLevel);
        inner.buffer().writeZeros(16);
    } else {
        // GM 8.1 trailing random padding inside encrypted inner stream (matches sub_6CDB40)
        const uint32_t postJunk = 16u;
        for (uint32_t i = 0; i < postJunk; ++i) {
            inner.u32(rng());
        }
    }

    // 6. Assemble outer standalone PE + WAD container (exact sub_6CDC54)
    Gm8Writer exe(pe.size() + dxdataBytes.size() + inner.size() + 262144u);
    exe.bytes(pe.data(), pe.size());

    // Pad with zeros up to runner's scan start offset (3,800,004 for GM 8.1; 3,174,000 for GM 8.2)
    const size_t padTarget = std::max<size_t>(scanStart, (pe.size() + 3u) & ~size_t(3u));
    if (exe.size() < padTarget) {
        exe.buffer().writeZeros(padTarget - exe.size());
    }

    // GM 8.1 marker junk + 2 magic seed dwords
    const uint32_t v75 = 13u + (rng() % 240u);
    for (uint32_t i = 0; i <= v75; ++i) {
        uint32_t j = rng();
        if ((j & 0xFF000000u) == 0xF7000000u) {
            j ^= 0x01000000u; // Never collide with marker prefix
        }
        exe.u32(j);
    }
    exe.u32((v75 & 0x00FF00FFu) | 0xF7000000u);
    exe.u32((v75 & 0xFF00FF00u) | 0x00140067u);

    // WAD header (12 bytes)
    const size_t wadPos = exe.size();
    exe.u32(project.gameId);
    exe.u32(0); // CRC32 placeholder
    exe.u32(v75 ^ 0x32Au);

    // WAD payload: debug/timestamp triplet
    exe.i32(0);
    exe.b32(options.debugMode);
    exe.i32(0);

    // WAD payload: Global Game Settings (sub_709974 + gm82save/src/compiler.rs, forExe=1)
    {
        const auto& gs = project.gm8Settings;
        // GM 8.2 runner checks settings version >= 820 (gm82save writes 825) to read trailing
        // [webgl=0, swap_creation_events=true] right after uninitBits, and expects vsync as a boolean.
        const bool writeGm82SwapCreation = isGm82Runner && gs.swapCreationEvents;
        exe.u32(writeGm82SwapCreation ? 825u : 800u);
        Gm8Writer sw(512);
        sw.b32(options.noFullscreen ? false : gs.fullscreen);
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
        sw.b32(gs.vsync);
        sw.b32(gs.disableScreensaver);
        sw.b32(gs.f4FullscreenToggle);
        sw.b32(gs.f1HelpMenu);
        sw.b32(gs.escCloseGame);
        sw.b32(gs.f5SaveF6Load);
        sw.b32(gs.f9Screenshot);
        sw.b32(gs.treatCloseAsEsc);
        sw.i32(gs.priority);
        sw.b32(gs.freezeOnLoseFocus);

        // Progress bar & splash image (exact sub_709974 forExe=1 layout)
        const bool showProgress = (gs.loadingBarMode > 0);
        sw.b32(showProgress);
        if (gs.loadingBarMode == 1) {
            // Exact authentic GM 8.1 TOptionForm DefaultBackImage & DefaultFrontImage
            QByteArray backImg = loadGm8DefaultAssetBytes(QStringLiteral(
                "imagelists/gm81/_pictures/TOptionForm_OptionForm_TPageControl_PageControl1_TTabSheet_TabSheet4_TGroupBox_GroupBox2_TGroupBox_GroupBox4_TImage_DefaultBackImage_Picture_Data.png"));
            QByteArray frontImg = loadGm8DefaultAssetBytes(QStringLiteral(
                "imagelists/gm81/_pictures/TOptionForm_OptionForm_TPageControl_PageControl1_TTabSheet_TabSheet4_TGroupBox_GroupBox2_TGroupBox_GroupBox4_TImage_DefaultFrontImage_Picture_Data.png"));
            if (backImg.isEmpty()) {
                backImg = makeGradientBarBmp(100, 20, qRgb(92, 92, 92), qRgb(255, 255, 255));
            }
            if (frontImg.isEmpty()) {
                frontImg = makeGradientBarBmp(100, 20, qRgb(204, 0, 0), qRgb(255, 232, 232));
            }
            writeSettingsBitmap(sw, backImg, zlibLevel);
            writeSettingsBitmap(sw, frontImg, zlibLevel);
        } else if (gs.loadingBarMode == 2) {
            writeSettingsBitmap(sw, gs.loadingBarBackPng, zlibLevel);
            writeSettingsBitmap(sw, gs.loadingBarFrontPng, zlibLevel);
        }

        if (gs.customLoadImage && !gs.loadImageBytes.isEmpty()) {
            writeSettingsBitmap(sw, gs.loadImageBytes, zlibLevel);
        } else {
            // Exact GM 8.1 sub_709974 behavior: when customLoadImage==false, embed DefaultLoadImage ("loading... please wait")
            const QByteArray defLoadImg = loadGm8DefaultAssetBytes(QStringLiteral(
                "imagelists/gm81/_pictures/TOptionForm_OptionForm_TPageControl_PageControl1_TTabSheet_TabSheet4_TGroupBox_GroupBox2_TImage_DefaultLoadImage_Picture_Data.png"));
            writeSettingsBitmap(sw, defLoadImg, zlibLevel);
        }

        sw.b32(gs.loadTransparent);
        sw.i32(gs.loadAlpha);
        sw.b32(gs.scaleProgressBar);
        // forExe=1 skips iconBytes
        sw.b32(gs.showErrorMessages);
        sw.b32(gs.logErrors);
        sw.b32(gs.alwaysAbort);
        uint32_t uninitBits = 0;
        if (gs.zeroUninitializedVars) uninitBits |= 1u;
        if (gs.errorOnUninitializedArgs) uninitBits |= 2u;
        sw.u32(uninitBits);
        if (writeGm82SwapCreation) {
            sw.u32(0u);   // webgl (0)
            sw.b32(true); // swap_creation_events: run instance Creation Code after Create events
        }
        // forExe=1 skips author, version, info, version quad, company..description, buildTimestamp
        exe.zlibBlock(sw.buffer(), zlibLevel);
    }

    // WAD payload: D3DX8.dll (sub_6CDA50)
    exe.str(QStringLiteral("D3DX8.dll"));
    exe.bytes(dxdataBytes);

    // WAD payload: Main Game Data (sub_6CDB40 -> CStream.WriteStreamE)
    std::vector<uint8_t> innerPayload(inner.buffer().data(), inner.buffer().data() + inner.size());
    writeStreamE(exe, innerPayload, rng);

    // Compute & patch CRC-32 over [wadPos + 12 .. end), then encrypt WAD in place
    uint8_t* exeData = exe.buffer().mutableData();
    const size_t exeSize = exe.size();
    const uint32_t crc = calcGm8Crc32(exeData + wadPos + 12, exeSize - (wadPos + 12));
    exe.buffer().patchU32(static_cast<uint32_t>(wadPos + 4), crc);
    applyDecryptWad(exeData, exeSize, wadPos);

    // Atomic commit to target executable file
    QSaveFile outFile(outExePath);
    if (!outFile.open(QIODevice::WriteOnly)) {
        res.diagnostics.append({DiagnosticSeverity::Error, QString(), 0, 0,
                                QStringLiteral("Failed to open output executable for writing: %1").arg(outExePath)});
        return res;
    }
    const qint64 written = outFile.write(reinterpret_cast<const char*>(exeData), static_cast<qint64>(exeSize));
    if (written != static_cast<qint64>(exeSize) || !outFile.commit()) {
        res.diagnostics.append({DiagnosticSeverity::Error, QString(), 0, 0,
                                QStringLiteral("Failed to write output executable: %1").arg(outExePath)});
        return res;
    }

    res.iffWriteMs = writeTimer.elapsed();
    res.elapsedMs = totalTimer.elapsed();
    res.outputDataPath = outExePath;
    res.outputBytes = static_cast<qint64>(exeSize);
    res.ok = true;

    log(QStringLiteral("Built %1 (%2 KB) in %3 ms (assets: %4 ms, pack+encrypt: %5 ms)")
            .arg(QDir::toNativeSeparators(outExePath))
            .arg(exeSize / 1024)
            .arg(res.elapsedMs)
            .arg(res.assetPackMs)
            .arg(res.iffWriteMs));

    return res;
}

} // namespace gmide::compiler

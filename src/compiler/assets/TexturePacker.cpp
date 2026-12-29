#include "compiler/assets/TexturePacker.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <limits>
#include <thread>
#include <unordered_map>
#include <vector>

namespace gmide::compiler {

namespace {

struct RectI {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

// MaxRects Best Short Side Fit bin packer for a single texture page
class MaxRectsBin {
public:
    MaxRectsBin(int maxW, int maxH) : m_maxW(maxW), m_maxH(maxH) {
        m_freeRects.reserve(256);
        m_freeRects.push_back({0, 0, maxW, maxH});
    }

    bool insert(int rw, int rh, int& outX, int& outY) {
        int bestShortSide = std::numeric_limits<int>::max();
        int bestLongSide = std::numeric_limits<int>::max();
        int bestIdx = -1;

        for (int i = 0; i < static_cast<int>(m_freeRects.size()); ++i) {
            const RectI& fr = m_freeRects[i];
            if (rw <= fr.w && rh <= fr.h) {
                const int leftH = fr.w - rw;
                const int leftV = fr.h - rh;
                const int shortSide = std::min(leftH, leftV);
                const int longSide = std::max(leftH, leftV);
                if (shortSide < bestShortSide ||
                    (shortSide == bestShortSide && longSide < bestLongSide)) {
                    bestShortSide = shortSide;
                    bestLongSide = longSide;
                    bestIdx = i;
                }
            }
        }

        if (bestIdx < 0) {
            return false;
        }

        const RectI placed{m_freeRects[bestIdx].x, m_freeRects[bestIdx].y, rw, rh};
        outX = placed.x;
        outY = placed.y;
        m_usedW = std::max(m_usedW, placed.x + placed.w);
        m_usedH = std::max(m_usedH, placed.y + placed.h);

        // Split intersecting free rectangles
        const size_t n = m_freeRects.size();
        for (size_t i = 0; i < n;) {
            const RectI fr = m_freeRects[i];
            if (placed.x >= fr.x + fr.w || placed.x + placed.w <= fr.x ||
                placed.y >= fr.y + fr.h || placed.y + placed.h <= fr.y) {
                ++i;
                continue;
            }
            // Remove fr by swap-pop on original slice
            if (placed.x > fr.x) {
                m_freeRects.push_back({fr.x, fr.y, placed.x - fr.x, fr.h});
            }
            if (placed.x + placed.w < fr.x + fr.w) {
                m_freeRects.push_back({placed.x + placed.w, fr.y,
                                       (fr.x + fr.w) - (placed.x + placed.w), fr.h});
            }
            if (placed.y > fr.y) {
                m_freeRects.push_back({fr.x, fr.y, fr.w, placed.y - fr.y});
            }
            if (placed.y + placed.h < fr.y + fr.h) {
                m_freeRects.push_back({fr.x, placed.y + placed.h,
                                       fr.w, (fr.y + fr.h) - (placed.y + placed.h)});
            }
            m_freeRects.erase(m_freeRects.begin() + static_cast<ptrdiff_t>(i));
            break; // Continue pruning below cleanly
        }

        // Complete full split pass across all remaining intersecting free rects
        for (size_t i = 0; i < m_freeRects.size();) {
            const RectI fr = m_freeRects[i];
            if (placed.x >= fr.x + fr.w || placed.x + placed.w <= fr.x ||
                placed.y >= fr.y + fr.h || placed.y + placed.h <= fr.y) {
                ++i;
                continue;
            }
            m_freeRects.erase(m_freeRects.begin() + static_cast<ptrdiff_t>(i));
            if (placed.x > fr.x) {
                m_freeRects.push_back({fr.x, fr.y, placed.x - fr.x, fr.h});
            }
            if (placed.x + placed.w < fr.x + fr.w) {
                m_freeRects.push_back({placed.x + placed.w, fr.y,
                                       (fr.x + fr.w) - (placed.x + placed.w), fr.h});
            }
            if (placed.y > fr.y) {
                m_freeRects.push_back({fr.x, fr.y, fr.w, placed.y - fr.y});
            }
            if (placed.y + placed.h < fr.y + fr.h) {
                m_freeRects.push_back({fr.x, placed.y + placed.h,
                                       fr.w, (fr.y + fr.h) - (placed.y + placed.h)});
            }
        }

        pruneContained();
        return true;
    }

    int usedW() const noexcept { return m_usedW; }
    int usedH() const noexcept { return m_usedH; }

private:
    static bool isContainedIn(const RectI& a, const RectI& b) noexcept {
        return a.x >= b.x && a.y >= b.y &&
               a.x + a.w <= b.x + b.w &&
               a.y + a.h <= b.y + b.h;
    }

    void pruneContained() {
        for (size_t i = 0; i < m_freeRects.size(); ++i) {
            for (size_t j = i + 1; j < m_freeRects.size();) {
                if (isContainedIn(m_freeRects[i], m_freeRects[j])) {
                    m_freeRects.erase(m_freeRects.begin() + static_cast<ptrdiff_t>(i));
                    --i;
                    break;
                }
                if (isContainedIn(m_freeRects[j], m_freeRects[i])) {
                    m_freeRects.erase(m_freeRects.begin() + static_cast<ptrdiff_t>(j));
                } else {
                    ++j;
                }
            }
        }
    }

    int m_maxW = 2048;
    int m_maxH = 2048;
    int m_usedW = 0;
    int m_usedH = 0;
    std::vector<RectI> m_freeRects;
};

void blitWithBorder(QImage& dst, const QImage& src, int dstX, int dstY,
                    int bh, int bv, bool repeatBorder, bool tileH, bool tileV) {
    const int sw = src.width();
    const int sh = src.height();
    const int dw = dst.width();
    const int dh = dst.height();
    if (sw <= 0 || sh <= 0) return;

    // Fast row-by-row memcpy of core sprite pixels
    for (int y = 0; y < sh; ++y) {
        const int ty = dstY + y;
        if (ty < 0 || ty >= dh) continue;
        const auto* srow = reinterpret_cast<const uint32_t*>(src.constScanLine(y));
        auto* drow = reinterpret_cast<uint32_t*>(dst.scanLine(ty));
        std::memcpy(drow + dstX, srow, static_cast<size_t>(sw) * sizeof(uint32_t));
    }

    if (!repeatBorder || (bh <= 0 && bv <= 0)) {
        return;
    }

    auto sampleSrc = [&](int sx, int sy) -> uint32_t {
        if (tileH) {
            sx %= sw;
            if (sx < 0) sx += sw;
        } else {
            sx = std::clamp(sx, 0, sw - 1);
        }
        if (tileV) {
            sy %= sh;
            if (sy < 0) sy += sh;
        } else {
            sy = std::clamp(sy, 0, sh - 1);
        }
        return reinterpret_cast<const uint32_t*>(src.constScanLine(sy))[sx];
    };

    // Left and right borders (including corners)
    for (int y = -bv; y < sh + bv; ++y) {
        const int ty = dstY + y;
        if (ty < 0 || ty >= dh) continue;
        auto* drow = reinterpret_cast<uint32_t*>(dst.scanLine(ty));
        if (y < 0 || y >= sh) {
            for (int x = -bh; x < sw + bh; ++x) {
                const int tx = dstX + x;
                if (tx >= 0 && tx < dw) {
                    drow[tx] = sampleSrc(x, y);
                }
            }
        } else {
            for (int x = -bh; x < 0; ++x) {
                const int tx = dstX + x;
                if (tx >= 0 && tx < dw) drow[tx] = sampleSrc(x, y);
            }
            for (int x = sw; x < sw + bh; ++x) {
                const int tx = dstX + x;
                if (tx >= 0 && tx < dw) drow[tx] = sampleSrc(x, y);
            }
        }
    }
}

} // namespace

int TexturePacker::nextPow2(int v) {
    if (v <= 1) return 1;
    int p = 1;
    while (p < v && p < 16384) p <<= 1;
    return p;
}

uint64_t TexturePacker::hashCroppedItem(const QImage& img, const TextureItemOptions& opts) {
    // 64-bit FNV-1a over metadata + raw pixel bytes
    uint64_t h = 14695981039346656037ull;
    auto mix = [&](uint64_t v) {
        h ^= v;
        h *= 1099511628211ull;
    };
    mix(static_cast<uint64_t>(img.width()));
    mix(static_cast<uint64_t>(img.height()));
    mix(static_cast<uint64_t>(opts.textureGroup));
    mix(static_cast<uint64_t>((opts.borderH & 0xFF) | ((opts.borderV & 0xFF) << 8) |
                              (opts.repeatBorder ? 1u << 16 : 0u) |
                              (opts.tileH ? 1u << 17 : 0u) |
                              (opts.tileV ? 1u << 18 : 0u) |
                              (opts.separatePage ? 1u << 19 : 0u)));

    const int w = img.width();
    const int hgt = img.height();
    for (int y = 0; y < hgt; ++y) {
        const auto* row = reinterpret_cast<const uint8_t*>(img.constScanLine(y));
        const size_t nbytes = static_cast<size_t>(w) * 4;
        for (size_t i = 0; i < nbytes; ++i) {
            h ^= row[i];
            h *= 1099511628211ull;
        }
    }
    return h;
}

bool TexturePacker::imagesEqual(const QImage& a, const QImage& b) {
    if (a.width() != b.width() || a.height() != b.height()) {
        return false;
    }
    const size_t rowBytes = static_cast<size_t>(a.width()) * 4;
    for (int y = 0; y < a.height(); ++y) {
        if (std::memcmp(a.constScanLine(y), b.constScanLine(y), rowBytes) != 0) {
            return false;
        }
    }
    return true;
}

int TexturePacker::addImage(const QImage& image, const TextureItemOptions& opts) {
    if (image.isNull() || image.width() <= 0 || image.height() <= 0) {
        return -1;
    }

    const QImage argb = (image.format() == QImage::Format_ARGB32)
                            ? image
                            : image.convertToFormat(QImage::Format_ARGB32);
    const int origW = argb.width();
    const int origH = argb.height();

    int trimX = 0;
    int trimY = 0;
    int trimW = origW;
    int trimH = origH;

    if (opts.cropTransparent) {
        int minX = origW;
        int minY = origH;
        int maxX = -1;
        int maxY = -1;
        for (int y = 0; y < origH; ++y) {
            const auto* row = reinterpret_cast<const uint32_t*>(argb.constScanLine(y));
            for (int x = 0; x < origW; ++x) {
                if ((row[x] >> 24) != 0u) {
                    if (x < minX) minX = x;
                    if (x > maxX) maxX = x;
                    if (y < minY) minY = y;
                    if (y > maxY) maxY = y;
                }
            }
        }
        if (maxX >= minX && maxY >= minY) {
            trimX = minX;
            trimY = minY;
            trimW = maxX - minX + 1;
            trimH = maxY - minY + 1;
        } else {
            // Fully transparent image -> compact 1x1 transparent placeholder
            trimX = 0;
            trimY = 0;
            trimW = 1;
            trimH = 1;
        }
    }

    QImage cropped = (trimX == 0 && trimY == 0 && trimW == origW && trimH == origH)
                         ? argb
                         : argb.copy(trimX, trimY, trimW, trimH);

    const uint64_t h = hashCroppedItem(cropped, opts);

    // Check deduplication across existing unique rects (unless separatePage forced)
    int uniqueIdx = -1;
    if (!opts.separatePage) {
        for (int i = 0; i < m_uniqueRects.size(); ++i) {
            const auto& u = m_uniqueRects[i];
            if (u.hash == h &&
                u.opts.textureGroup == opts.textureGroup &&
                !u.opts.separatePage &&
                u.opts.borderH == opts.borderH &&
                u.opts.borderV == opts.borderV &&
                u.opts.repeatBorder == opts.repeatBorder &&
                u.opts.tileH == opts.tileH &&
                u.opts.tileV == opts.tileV &&
                imagesEqual(u.cropped, cropped)) {
                uniqueIdx = i;
                break;
            }
        }
    }

    if (uniqueIdx < 0) {
        UniqueRect ur;
        ur.cropped = std::move(cropped);
        ur.origW = origW;
        ur.origH = origH;
        ur.trimX = trimX;
        ur.trimY = trimY;
        ur.hash = h;
        ur.opts = opts;
        uniqueIdx = m_uniqueRects.size();
        m_uniqueRects.append(std::move(ur));
    }

    // Check if an identical TPAG entry already exists
    for (int i = 0; i < m_bindings.size(); ++i) {
        const auto& b = m_bindings[i];
        if (b.uniqueIndex == uniqueIdx &&
            b.origW == origW && b.origH == origH &&
            b.trimX == trimX && b.trimY == trimY &&
            b.cropW == trimW && b.cropH == trimH) {
            return i;
        }
    }

    TpagBinding bind;
    bind.uniqueIndex = uniqueIdx;
    bind.origW = origW;
    bind.origH = origH;
    bind.trimX = trimX;
    bind.trimY = trimY;
    bind.cropW = trimW;
    bind.cropH = trimH;
    const int tpagIdx = m_bindings.size();
    m_bindings.append(bind);
    return tpagIdx;
}

uint64_t TexturePacker::computePackHash(int pageLimit) const noexcept {
    constexpr uint64_t kPrime = 1099511628211ull;
    uint64_t h = 14695981039346656037ull;
    auto mix = [&](uint64_t v) {
        h ^= v;
        h *= kPrime;
    };
    mix(1ull); // Cache format version
    mix(static_cast<uint64_t>(pageLimit));
    mix(static_cast<uint64_t>(m_uniqueRects.size()));
    for (const auto& u : m_uniqueRects) {
        mix(u.hash);
        mix(static_cast<uint64_t>(u.origW));
        mix(static_cast<uint64_t>(u.origH));
        mix(static_cast<uint64_t>(u.trimX));
        mix(static_cast<uint64_t>(u.trimY));
        mix(static_cast<uint64_t>(u.opts.textureGroup));
        mix(static_cast<uint64_t>(u.opts.separatePage ? 1 : 0));
    }
    mix(static_cast<uint64_t>(m_bindings.size()));
    for (const auto& b : m_bindings) {
        mix(static_cast<uint64_t>(b.uniqueIndex));
        mix(static_cast<uint64_t>(b.origW));
        mix(static_cast<uint64_t>(b.origH));
        mix(static_cast<uint64_t>(b.trimX));
        mix(static_cast<uint64_t>(b.trimY));
        mix(static_cast<uint64_t>(b.cropW));
        mix(static_cast<uint64_t>(b.cropH));
    }
    return h;
}

bool TexturePacker::tryLoadCache(const QString& cachePath, uint64_t expectedHash) {
    QFile f(cachePath);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QByteArray raw = f.readAll();
    const uint8_t* p = reinterpret_cast<const uint8_t*>(raw.constData());
    const size_t total = static_cast<size_t>(raw.size());
    size_t pos = 0;

    auto readPod = [&](auto& dst) -> bool {
        if (pos + sizeof(dst) > total) return false;
        std::memcpy(&dst, p + pos, sizeof(dst));
        pos += sizeof(dst);
        return true;
    };

    uint32_t magic = 0, version = 0, tpagCount = 0, pageCount = 0;
    uint64_t storedHash = 0;
    if (!readPod(magic) || !readPod(version) || !readPod(storedHash) || !readPod(tpagCount)) return false;
    if (magic != 0x43544D47u || version != 1u || storedHash != expectedHash) return false;
    if (static_cast<int>(tpagCount) != m_bindings.size()) return false;

    const size_t tpagBytes = static_cast<size_t>(tpagCount) * sizeof(TpagEntry);
    if (pos + tpagBytes > total) return false;
    QVector<TpagEntry> loadedTpags(static_cast<int>(tpagCount));
    if (tpagBytes > 0) {
        std::memcpy(loadedTpags.data(), p + pos, tpagBytes);
        pos += tpagBytes;
    }

    if (!readPod(pageCount) || pageCount > 256u) return false;
    QVector<PackedTexturePage> loadedPages(static_cast<int>(pageCount));
    for (uint32_t i = 0; i < pageCount; ++i) {
        uint32_t pngLen = 0;
        if (!readPod(loadedPages[static_cast<int>(i)].width) ||
            !readPod(loadedPages[static_cast<int>(i)].height) ||
            !readPod(loadedPages[static_cast<int>(i)].textureGroup) ||
            !readPod(loadedPages[static_cast<int>(i)].scaled) ||
            !readPod(pngLen)) {
            return false;
        }
        if (pos + pngLen > total) return false;
        loadedPages[static_cast<int>(i)].pngBytes = QByteArray(reinterpret_cast<const char*>(p + pos), static_cast<qsizetype>(pngLen));
        pos += pngLen;
    }

    m_tpagEntries = std::move(loadedTpags);
    m_pages = std::move(loadedPages);
    m_cacheHit = true;
    return true;
}

void TexturePacker::saveCache(const QString& cachePath, uint64_t packHash) const {
    QDir().mkpath(QFileInfo(cachePath).absolutePath());
    QSaveFile f(cachePath);
    if (!f.open(QIODevice::WriteOnly)) return;

    auto writePod = [&](const auto& v) {
        f.write(reinterpret_cast<const char*>(&v), static_cast<qint64>(sizeof(v)));
    };
    const uint32_t magic = 0x43544D47u; // "GMTC"
    const uint32_t version = 1u;
    const uint32_t tpagCount = static_cast<uint32_t>(m_tpagEntries.size());
    const uint32_t pageCount = static_cast<uint32_t>(m_pages.size());

    writePod(magic);
    writePod(version);
    writePod(packHash);
    writePod(tpagCount);
    if (!m_tpagEntries.isEmpty()) {
        f.write(reinterpret_cast<const char*>(m_tpagEntries.constData()),
                static_cast<qint64>(m_tpagEntries.size() * sizeof(TpagEntry)));
    }
    writePod(pageCount);
    for (const auto& pg : m_pages) {
        writePod(pg.width);
        writePod(pg.height);
        writePod(pg.textureGroup);
        writePod(pg.scaled);
        const uint32_t pngLen = static_cast<uint32_t>(pg.pngBytes.size());
        writePod(pngLen);
        if (pngLen > 0) {
            f.write(pg.pngBytes.constData(), static_cast<qint64>(pngLen));
        }
    }
    f.commit();
}

bool TexturePacker::pack(int maxPageSize, int maxThreads, const QString& cacheDir) {
    m_pages.clear();
    m_tpagEntries.clear();
    m_cacheHit = false;
    if (m_bindings.isEmpty()) {
        return true;
    }

    const int pageLimit = std::clamp(nextPow2(maxPageSize), 256, 8192);
    uint64_t packHash = 0;
    QString cachePath;
    if (!cacheDir.isEmpty()) {
        packHash = computePackHash(pageLimit);
        cachePath = QDir(cacheDir).filePath(
            QStringLiteral("gm_texcache_%1.bin").arg(packHash, 16, 16, QLatin1Char('0')));
        if (tryLoadCache(cachePath, packHash)) {
            return true;
        }
    }

    // Partition unique rects into independent packing buckets:
    //   key = (textureGroup << 32) | (separatePage ? uniqueIdx + 1 : 0)
    std::unordered_map<uint64_t, std::vector<int>> buckets;
    for (int i = 0; i < m_uniqueRects.size(); ++i) {
        const auto& ur = m_uniqueRects[i];
        const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(ur.opts.textureGroup)) << 32) |
                             (ur.opts.separatePage ? static_cast<uint64_t>(i + 1) : 0ull);
        buckets[key].push_back(i);
    }

    struct PageWork {
        int textureGroup = 0;
        int usedW = 0;
        int usedH = 0;
        int finalW = 0;
        int finalH = 0;
        std::vector<int> rectIndices;
    };
    std::vector<PageWork> pageWorks;

    // Sort buckets deterministically by key
    std::vector<uint64_t> bucketKeys;
    bucketKeys.reserve(buckets.size());
    for (const auto& kv : buckets) bucketKeys.push_back(kv.first);
    std::sort(bucketKeys.begin(), bucketKeys.end());

    for (uint64_t bk : bucketKeys) {
        auto& indices = buckets[bk];
        // Sort largest-side-first (standard heuristic for tightest MaxRects packing)
        std::sort(indices.begin(), indices.end(), [&](int a, int b) {
            const auto& ra = m_uniqueRects[a];
            const auto& rb = m_uniqueRects[b];
            const int wa = ra.cropped.width() + 2 * ra.opts.borderH;
            const int ha = ra.cropped.height() + 2 * ra.opts.borderV;
            const int wb = rb.cropped.width() + 2 * rb.opts.borderH;
            const int hb = rb.cropped.height() + 2 * rb.opts.borderV;
            const int ma = std::max(wa, ha);
            const int mb = std::max(wb, hb);
            if (ma != mb) return ma > mb;
            return (wa * ha) > (wb * hb);
        });

        std::vector<MaxRectsBin> bins;
        std::vector<int> binToPageIdx;

        for (int idx : indices) {
            auto& ur = m_uniqueRects[idx];
            const int bh = ur.opts.borderH;
            const int bv = ur.opts.borderV;

            // Clamp oversized images cleanly so packing never fails
            const int maxContentW = std::max(1, pageLimit - 2 * bh);
            const int maxContentH = std::max(1, pageLimit - 2 * bv);
            if (ur.cropped.width() > maxContentW || ur.cropped.height() > maxContentH) {
                ur.cropped = ur.cropped.scaled(maxContentW, maxContentH, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                                 .convertToFormat(QImage::Format_ARGB32);
            }

            const int pw = ur.cropped.width() + 2 * bh;
            const int ph = ur.cropped.height() + 2 * bv;

            int px = 0, py = 0;
            int chosenBin = -1;
            for (int b = 0; b < static_cast<int>(bins.size()); ++b) {
                if (bins[b].insert(pw, ph, px, py)) {
                    chosenBin = b;
                    break;
                }
            }
            if (chosenBin < 0) {
                bins.emplace_back(pageLimit, pageLimit);
                PageWork work;
                work.textureGroup = ur.opts.textureGroup;
                const int pageIdx = static_cast<int>(pageWorks.size());
                pageWorks.push_back(std::move(work));
                binToPageIdx.push_back(pageIdx);
                chosenBin = static_cast<int>(bins.size()) - 1;
                if (!bins[chosenBin].insert(pw, ph, px, py)) {
                    return false;
                }
            }

            const int pageIdx = binToPageIdx[chosenBin];
            ur.pageIndex = pageIdx;
            ur.placedX = px + bh;
            ur.placedY = py + bv;
            ur.placedW = ur.cropped.width();
            ur.placedH = ur.cropped.height();

            pageWorks[pageIdx].rectIndices.push_back(idx);
            pageWorks[pageIdx].usedW = bins[chosenBin].usedW();
            pageWorks[pageIdx].usedH = bins[chosenBin].usedH();
        }
    }

    // Determine tight power-of-two dimensions per page
    const int numPages = static_cast<int>(pageWorks.size());
    m_pages.resize(numPages);
    for (int p = 0; p < numPages; ++p) {
        pageWorks[p].finalW = std::min(pageLimit, std::max(16, nextPow2(pageWorks[p].usedW)));
        pageWorks[p].finalH = std::min(pageLimit, std::max(16, nextPow2(pageWorks[p].usedH)));
    }

    // Composite & PNG-encode all texture pages in parallel across CPU cores
    auto encodePage = [&](int p) {
        const auto& work = pageWorks[p];
        QImage canvas(work.finalW, work.finalH, QImage::Format_ARGB32);
        canvas.fill(Qt::transparent);

        for (int idx : work.rectIndices) {
            const auto& ur = m_uniqueRects[idx];
            blitWithBorder(canvas, ur.cropped, ur.placedX, ur.placedY,
                           ur.opts.borderH, ur.opts.borderV,
                           ur.opts.repeatBorder, ur.opts.tileH, ur.opts.tileV);
        }

        QByteArray pngBytes;
        QBuffer buf(&pngBytes);
        buf.open(QIODevice::WriteOnly);
        // Fast lossless PNG encoding (zlib level ~2-3 via Qt quality 85 -> ~3x faster than default)
        canvas.save(&buf, "PNG", 85);

        m_pages[p].width = work.finalW;
        m_pages[p].height = work.finalH;
        m_pages[p].textureGroup = work.textureGroup;
        m_pages[p].scaled = 1;
        m_pages[p].pngBytes = std::move(pngBytes);
    };

    const int hw = std::max(1, static_cast<int>(std::thread::hardware_concurrency()));
    const int workers = std::min(numPages, maxThreads > 0 ? maxThreads : hw);
    if (workers <= 1) {
        for (int p = 0; p < numPages; ++p) {
            encodePage(p);
        }
    } else {
        std::atomic<int> nextPage{0};
        std::vector<std::thread> threads;
        threads.reserve(static_cast<size_t>(workers));
        for (int t = 0; t < workers; ++t) {
            threads.emplace_back([&]() {
                while (true) {
                    const int p = nextPage.fetch_add(1, std::memory_order_relaxed);
                    if (p >= numPages) break;
                    encodePage(p);
                }
            });
        }
        for (auto& th : threads) {
            th.join();
        }
    }

    // Populate final TPAG entries in exact registration order
    m_tpagEntries.resize(m_bindings.size());
    for (int i = 0; i < m_bindings.size(); ++i) {
        const auto& b = m_bindings[i];
        const auto& ur = m_uniqueRects[b.uniqueIndex];
        TpagEntry e;
        e.sourceX = static_cast<int16_t>(ur.placedX);
        e.sourceY = static_cast<int16_t>(ur.placedY);
        e.sourceW = static_cast<int16_t>(ur.placedW);
        e.sourceH = static_cast<int16_t>(ur.placedH);
        e.targetX = static_cast<int16_t>(b.trimX);
        e.targetY = static_cast<int16_t>(b.trimY);
        e.targetW = static_cast<int16_t>(b.cropW);
        e.targetH = static_cast<int16_t>(b.cropH);
        e.boundingW = static_cast<int16_t>(b.origW);
        e.boundingH = static_cast<int16_t>(b.origH);
        e.texturePageIndex = static_cast<int16_t>(ur.pageIndex);
        m_tpagEntries[i] = e;
    }

    if (!cachePath.isEmpty()) {
        saveCache(cachePath, packHash);
    }

    return true;
}

} // namespace gmide::compiler

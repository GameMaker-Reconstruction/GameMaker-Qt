#pragma once

#include <QByteArray>
#include <QImage>
#include <QString>
#include <QVector>
#include <cstdint>

namespace gmide::compiler {

struct TextureItemOptions {
    int textureGroup = 0;
    bool cropTransparent = true;
    int borderH = 2;
    int borderV = 2;
    bool repeatBorder = true;
    bool tileH = false;
    bool tileV = false;
    bool separatePage = false;
};

// Matches GMS 1.4 TPAG entry (11 x int16 = 22 bytes)
struct TpagEntry {
    int16_t sourceX = 0;
    int16_t sourceY = 0;
    int16_t sourceW = 0;
    int16_t sourceH = 0;
    int16_t targetX = 0;
    int16_t targetY = 0;
    int16_t targetW = 0;
    int16_t targetH = 0;
    int16_t boundingW = 0;
    int16_t boundingH = 0;
    int16_t texturePageIndex = 0;
};

struct PackedTexturePage {
    int width = 0;
    int height = 0;
    int textureGroup = 0;
    int scaled = 1;
    QByteArray pngBytes;
};

// High-performance MaxRects-BSSF texture atlas packer:
//   - Tight raw-scanline transparent border cropping
//   - 64-bit FNV-1a pixel content deduplication
//   - Automatic power-of-two page shrinking
//   - Direct scanline memcpy compositing + edge extrusion/wrapping
//   - Multi-threaded PNG encoding across CPU cores
class TexturePacker {
public:
    // Registers an image and returns its 0-based TPAG entry index (or -1 if image is null/empty).
    int addImage(const QImage& image, const TextureItemOptions& opts = {});

    // Packs all registered images into texture pages and encodes PNG buffers in parallel.
    // When cacheDir is non-empty, loads/stores packed TPAG + PNG pages by content hash.
    bool pack(int maxPageSize = 2048, int maxThreads = 0, const QString& cacheDir = {});

    const QVector<TpagEntry>& tpagEntries() const noexcept { return m_tpagEntries; }
    const QVector<PackedTexturePage>& pages() const noexcept { return m_pages; }
    int uniqueRectCount() const noexcept { return m_uniqueRects.size(); }
    bool wasCacheHit() const noexcept { return m_cacheHit; }

private:
    struct UniqueRect {
        QImage cropped; // Format_ARGB32
        int origW = 0;
        int origH = 0;
        int trimX = 0;
        int trimY = 0;
        uint64_t hash = 0;
        TextureItemOptions opts;

        // Assigned during pack()
        int pageIndex = -1;
        int placedX = 0;
        int placedY = 0;
        int placedW = 0;
        int placedH = 0;
    };

    struct TpagBinding {
        int uniqueIndex = -1;
        int origW = 0;
        int origH = 0;
        int trimX = 0;
        int trimY = 0;
        int cropW = 0;
        int cropH = 0;
    };

    static uint64_t hashCroppedItem(const QImage& img, const TextureItemOptions& opts);
    static bool imagesEqual(const QImage& a, const QImage& b);
    static int nextPow2(int v);

    uint64_t computePackHash(int pageLimit) const noexcept;
    bool tryLoadCache(const QString& cachePath, uint64_t expectedHash);
    void saveCache(const QString& cachePath, uint64_t packHash) const;

    QVector<UniqueRect> m_uniqueRects;
    QVector<TpagBinding> m_bindings;
    QVector<TpagEntry> m_tpagEntries;
    QVector<PackedTexturePage> m_pages;
    bool m_cacheHit = false;
};

} // namespace gmide::compiler

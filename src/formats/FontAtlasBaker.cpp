#include "formats/FontAtlasBaker.h"

#include <QFont>
#include <QFontMetrics>
#include <QPainter>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace gmide {

namespace {

struct RasterGlyph {
    int codePoint = 0;
    QImage bitmap;
    int shift = 0;
    int offset = 0;
    int packedX = 0;
    int packedY = 0;
};

int nextPow2(int v) {
    int p = 64;
    while (p < v && p < 4096) {
        p <<= 1;
    }
    return p;
}

} // namespace

bool FontAtlasBaker::bake(FontResource& font) {
    QFont qf(font.fontName.isEmpty() ? QStringLiteral("Arial") : font.fontName);
    qf.setPointSize(qMax(4, font.size));
    qf.setBold(font.bold);
    qf.setItalic(font.italic);
    qf.setStyleStrategy(font.aa > 0 ? QFont::PreferAntialias : QFont::NoAntialias);

    QFontMetrics fm(qf);
    const int lineHeight = qMax(1, fm.height());
    const int ascent = fm.ascent();

    // Collect unique sorted code points across all configured ranges
    QVector<int> codePoints;
    QSet<int> seen;
    const QVector<FontRange> ranges = font.ranges.isEmpty()
                                          ? QVector<FontRange>{{32, 127}}
                                          : font.ranges;
    for (const auto& r : ranges) {
        const int lo = qBound(0, r.start, 0xFFFF);
        const int hi = qBound(lo, r.end, 0xFFFF);
        for (int cp = lo; cp <= hi; ++cp) {
            if (!seen.contains(cp)) {
                seen.insert(cp);
                codePoints.append(cp);
            }
        }
    }
    std::sort(codePoints.begin(), codePoints.end());

    // Rasterize each glyph cleanly in white-on-transparent ARGB32
    QVector<RasterGlyph> glyphs;
    glyphs.reserve(codePoints.size());

    for (int cp : codePoints) {
        const QChar ch(static_cast<char16_t>(cp));
        const QString s(ch);
        const QRect br = fm.boundingRect(ch);
        const int adv = qMax(1, fm.horizontalAdvance(ch));
        const int leftBearing = fm.leftBearing(ch);
        const int w = qMax(1, qMax(br.width(), adv) + 2);
        const int h = qMax(1, lineHeight + 2);

        QImage img(w, h, QImage::Format_ARGB32);
        img.fill(Qt::transparent);

        QPainter p(&img);
        p.setFont(qf);
        p.setRenderHint(QPainter::TextAntialiasing, font.aa > 0);
        p.setPen(Qt::white);
        const int drawX = (leftBearing < 0) ? -leftBearing : 0;
        p.drawText(drawX, ascent + 1, s);
        p.end();

        // Trim transparent columns/rows while preserving space width
        int minX = w, maxX = -1, minY = h, maxY = -1;
        for (int y = 0; y < h; ++y) {
            const auto* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            for (int x = 0; x < w; ++x) {
                if (qAlpha(row[x]) > 0) {
                    minX = qMin(minX, x);
                    maxX = qMax(maxX, x);
                    minY = qMin(minY, y);
                    maxY = qMax(maxY, y);
                }
            }
        }

        RasterGlyph rg;
        rg.codePoint = cp;
        rg.shift = adv;
        if (maxX >= minX && maxY >= minY) {
            // Keep consistent baseline alignment using full lineHeight vertically
            const int cropW = maxX - minX + 1;
            rg.bitmap = img.copy(minX, 0, cropW, lineHeight);
            rg.offset = minX - drawX;
        } else {
            // Whitespace glyph
            rg.bitmap = QImage(qMax(1, adv), lineHeight, QImage::Format_ARGB32);
            rg.bitmap.fill(Qt::transparent);
            rg.offset = 0;
        }
        glyphs.append(std::move(rg));
    }

    // Sort indices by height descending for tight shelf packing
    QVector<int> order(glyphs.size());
    for (int i = 0; i < glyphs.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        if (glyphs[a].bitmap.height() != glyphs[b].bitmap.height()) {
            return glyphs[a].bitmap.height() > glyphs[b].bitmap.height();
        }
        return glyphs[a].bitmap.width() > glyphs[b].bitmap.width();
    });

    constexpr int kPad = 2;
    qint64 totalArea = 0;
    int maxGlyphW = 16;
    for (const auto& g : glyphs) {
        totalArea += static_cast<qint64>(g.bitmap.width() + kPad) * (g.bitmap.height() + kPad);
        maxGlyphW = qMax(maxGlyphW, g.bitmap.width() + kPad * 2);
    }

    int atlasW = nextPow2(qMax(maxGlyphW, static_cast<int>(std::sqrt(static_cast<double>(totalArea)) * 1.25)));
    int atlasH = 64;

    // Shelf pack and grow atlas dimensions until everything fits
    for (int attempt = 0; attempt < 8; ++attempt) {
        int curX = kPad;
        int curY = kPad;
        int rowH = 0;
        for (int idx : order) {
            auto& g = glyphs[idx];
            if (curX + g.bitmap.width() + kPad > atlasW) {
                curX = kPad;
                curY += rowH + kPad;
                rowH = 0;
            }
            g.packedX = curX;
            g.packedY = curY;
            curX += g.bitmap.width() + kPad;
            rowH = qMax(rowH, g.bitmap.height());
        }
        const int neededH = curY + rowH + kPad;
        atlasH = nextPow2(neededH);
        if (atlasH <= atlasW * 2 || atlasW >= 2048) {
            break;
        }
        atlasW = qMin(4096, atlasW * 2);
    }

    QImage atlas(atlasW, atlasH, QImage::Format_ARGB32);
    atlas.fill(Qt::transparent);

    QPainter ap(&atlas);
    ap.setCompositionMode(QPainter::CompositionMode_Source);
    font.glyphs.clear();
    font.glyphs.reserve(glyphs.size());

    for (const auto& g : glyphs) {
        ap.drawImage(g.packedX, g.packedY, g.bitmap);
        FontGlyph fg;
        fg.character = g.codePoint;
        fg.x = g.packedX;
        fg.y = g.packedY;
        fg.w = g.bitmap.width();
        fg.h = g.bitmap.height();
        fg.shift = g.shift;
        fg.offset = g.offset;
        font.glyphs.append(fg);
    }
    ap.end();

    font.atlasImage = std::move(atlas);
    font.atlasDirty = false;
    return true;
}

} // namespace gmide

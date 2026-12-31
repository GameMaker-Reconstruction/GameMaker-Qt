#include "formats/FontAtlasBaker.h"

#include <QFont>
#include <QFontMetrics>
#include <QImage>
#include <QPainter>
#include <QSet>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace gmide {

namespace {

enum class BakeMode {
    Gms14, // Unicode BMP ranges (0..0xFFFF), shift = cellIncX, 2px outer border, max 4096
    Gm8    // Single-byte 0..255 with charset codepage, shift = cellIncX - min(0, offset), max 2048
};

struct BakedGlyphEntry {
    int codePoint = 0;
    int32_t x = 0;
    int32_t y = 0;
    int32_t w = 0;
    int32_t h = 0;
    int32_t shift = 0;
    int32_t offset = 0;
};

struct BakedAtlas {
    int32_t width = 16;
    int32_t height = 16;
    std::vector<uint8_t> alphaPixels;
    std::vector<BakedGlyphEntry> glyphs;
    BakedGlyphEntry spaceFallback{};
    bool hasSpaceFallback = false;
};

// Shelf-packing layout solver matching GM 8.x / GMS 1.4 smallest power-of-2 atlas sizing
void computeAtlasSize(const std::vector<BakedGlyphEntry>& entries,
                      const std::vector<size_t>& order,
                      BakeMode mode,
                      int32_t& outW,
                      int32_t& outH) {
    const int32_t outerPad = (mode == BakeMode::Gms14) ? 2 : 0;
    const int32_t spacing = 2;
    const int32_t maxDim = (mode == BakeMode::Gms14) ? 4096 : 2048;
    const int32_t minDim = (mode == BakeMode::Gms14) ? 64 : 16;

    outW = maxDim;
    outH = maxDim;

    int32_t width = maxDim;
    int32_t height = maxDim;
    bool shrinkH = false;

    while (width >= minDim && height >= minDim) {
        int32_t x = outerPad;
        int32_t y = outerPad;
        int32_t rowH = 0;
        bool fits = true;
        for (size_t idx : order) {
            const auto& g = entries[idx];
            if (outerPad == 0) {
                if (g.w >= width) {
                    fits = false;
                    break;
                }
                if (x + g.w >= width) {
                    x = 0;
                    y += rowH + spacing;
                    rowH = 0;
                }
            } else {
                if (outerPad * 2 + g.w > width) {
                    fits = false;
                    break;
                }
                if (x + g.w + outerPad > width && x > outerPad) {
                    x = outerPad;
                    y += rowH + spacing;
                    rowH = 0;
                }
            }
            rowH = std::max(rowH, g.h);
            x += g.w + spacing;
        }
        if (!fits || (y + rowH + outerPad > height)) {
            break;
        }
        outW = width;
        outH = height;
        shrinkH = !shrinkH;
        if (shrinkH) {
            height >>= 1;
        } else {
            width >>= 1;
        }
    }
}

#ifdef Q_OS_WIN
UINT charsetToCodePage(int charset) {
    switch (charset & 0xFF) {
        case 0xA1: return 1253; // GREEK_CHARSET
        case 0x80: return 932;  // SHIFTJIS_CHARSET
        case 0x00: return 1252; // ANSI_CHARSET
        case 0x81: return 949;  // HANGUL_CHARSET
        case 0x82: return 1361; // JOHAB_CHARSET
        case 0x86: return 936;  // GB2312_CHARSET
        case 0x88: return 950;  // CHINESEBIG5_CHARSET
        case 0xBA: return 1257; // BALTIC_CHARSET
        case 0xA2: return 1254; // TURKISH_CHARSET
        case 0xA3: return 1258; // VIETNAMESE_CHARSET
        case 0xB1: return 1255; // HEBREW_CHARSET
        case 0xB2: return 1256; // ARABIC_CHARSET
        case 0xCC: return 1251; // RUSSIAN_CHARSET
        case 0xDE: return 874;  // THAI_CHARSET
        case 0xEE: return 1250; // EASTEUROPE_CHARSET
        default:   return GetACP();
    }
}

// Exact Win32 GDI 96-DPI font atlas baker matching GM 8.1 (sub_5A809C/sub_5A7B54),
// GM 8.2 (gm82save/src/font_render.rs), and GMS 1.4 (.font.gmx) glyph baking.
bool bakeCoreWin32Gdi(const FontResource& f,
                      const QVector<int>& codePoints,
                      BakeMode mode,
                      BakedAtlas& out) {
    HDC hdc = CreateCompatibleDC(nullptr);
    if (!hdc) {
        return false;
    }

    LOGFONTW lf{};
    lf.lfHeight = -MulDiv(qMax(1, f.size), 96, 72);
    lf.lfWeight = f.bold ? FW_BOLD : FW_NORMAL;
    lf.lfItalic = f.italic ? TRUE : FALSE;
    lf.lfCharSet = static_cast<BYTE>(f.charset & 0xFF);
    lf.lfOutPrecision = OUT_DEFAULT_PRECIS;
    lf.lfClipPrecision = CLIP_DEFAULT_PRECIS;
    lf.lfQuality = DEFAULT_QUALITY;
    lf.lfPitchAndFamily = DEFAULT_PITCH | FF_DONTCARE;
    const QString faceName = f.fontName.isEmpty() ? QStringLiteral("Arial") : f.fontName;
    wcsncpy_s(lf.lfFaceName, LF_FACESIZE,
              reinterpret_cast<const wchar_t*>(faceName.utf16()), _TRUNCATE);

    HFONT hFont = CreateFontIndirectW(&lf);
    if (!hFont) {
        DeleteDC(hdc);
        return false;
    }

    HGDIOBJ oldFont = SelectObject(hdc, hFont);
    TEXTMETRICW tm{};
    if (!GetTextMetricsW(hdc, &tm)) {
        SelectObject(hdc, oldFont);
        DeleteObject(hFont);
        DeleteDC(hdc);
        return false;
    }

    const bool vectorFont = (tm.tmPitchAndFamily & TMPF_TRUETYPE) != 0;
    static constexpr UINT kGgoFormats[4] = {
        GGO_BITMAP,       // aa == 0 (1)
        GGO_GRAY2_BITMAP, // aa == 1 (4)
        GGO_GRAY4_BITMAP, // aa == 2 (5)
        GGO_GRAY8_BITMAP  // aa == 3 (6)
    };
    const UINT fuFormat = kGgoFormats[qBound(0, f.aa, 3)];
    const UINT codePage = charsetToCodePage(f.charset);

    MAT2 mat2{};
    mat2.eM11.value = 1;
    mat2.eM22.value = 1;

    SIZE szW{};
    const int32_t wHeight = (GetTextExtentPoint32W(hdc, L"W", 1, &szW) && szW.cy > 0)
                                ? static_cast<int32_t>(szW.cy)
                                : static_cast<int32_t>(tm.tmHeight);

    auto measureSpaceAdvance = [&]() -> int32_t {
        if (vectorFont) {
            GLYPHMETRICS gm{};
            const DWORD res = GetGlyphOutlineW(hdc, 0x20u, fuFormat, &gm, 0, nullptr, &mat2);
            if (res != GDI_ERROR && gm.gmCellIncX != 0) {
                return static_cast<int32_t>(gm.gmCellIncX);
            }
        } else {
            const WCHAR sp = 0x20;
            SIZE sz{};
            if (GetTextExtentPoint32W(hdc, &sp, 1, &sz) && sz.cx > 0) {
                return static_cast<int32_t>(sz.cx);
            }
        }
        return static_cast<int32_t>(std::min(tm.tmAveCharWidth, tm.tmMaxCharWidth));
    };

    const size_t count = static_cast<size_t>(codePoints.size());
    out.glyphs.assign(count, {});
    std::vector<WCHAR> wideChars(count, 0);
    std::vector<bool> hasAbc(count, false);
    std::vector<int32_t> abcA(count, 0);
    DWORD maxBufSize = 0;

    for (size_t i = 0; i < count; ++i) {
        const int cp = codePoints[static_cast<int>(i)];
        WCHAR wch = 0;
        if (mode == BakeMode::Gms14) {
            wch = static_cast<WCHAR>(cp & 0xFFFF);
        } else if (cp != 0) {
            const char mb = static_cast<char>(static_cast<uint8_t>(cp));
            WCHAR wc = static_cast<WCHAR>(cp);
            wch = (MultiByteToWideChar(codePage, 0, &mb, 1, &wc, 1) > 0) ? wc : static_cast<WCHAR>(cp);
        }
        wideChars[i] = wch;

        auto& g = out.glyphs[i];
        g.codePoint = cp;

        if (vectorFont) {
            if (mode == BakeMode::Gms14 && cp == 0x20) {
                const int32_t adv = measureSpaceAdvance();
                g.w = adv;
                g.h = static_cast<int32_t>(tm.tmHeight);
                g.shift = adv;
                g.offset = 0;
                continue;
            }
            GLYPHMETRICS gm{};
            const DWORD needed = GetGlyphOutlineW(hdc, wch, fuFormat, &gm, 0, nullptr, &mat2);
            if (needed != GDI_ERROR) {
                if (needed > maxBufSize) {
                    maxBufSize = needed;
                }
                g.w = static_cast<int32_t>(gm.gmBlackBoxX);
                g.h = std::max<int32_t>(
                    0, static_cast<int32_t>(tm.tmAscent) + static_cast<int32_t>(gm.gmBlackBoxY) - gm.gmptGlyphOrigin.y);
                g.offset = gm.gmptGlyphOrigin.x;
                g.shift = (mode == BakeMode::Gm8)
                              ? (static_cast<int32_t>(gm.gmCellIncX) - std::min<int32_t>(0, gm.gmptGlyphOrigin.x))
                              : static_cast<int32_t>(gm.gmCellIncX);
            }
        } else {
            ABC abc{};
            if (GetCharABCWidthsW(hdc, wch, wch, &abc) != 0) {
                hasAbc[i] = true;
                abcA[i] = abc.abcA;
                g.w = static_cast<int32_t>(abc.abcB) + 1;
                g.shift = abc.abcA + static_cast<int32_t>(abc.abcB) + abc.abcC;
                g.offset = abc.abcA;
            } else {
                const WCHAR drawCh = static_cast<WCHAR>(cp & 0xFFFF);
                SIZE sz{};
                const int32_t width = GetTextExtentPoint32W(hdc, &drawCh, 1, &sz) ? static_cast<int32_t>(sz.cx) : 0;
                g.shift = width;
                g.w = width + 1 + (f.italic ? (wHeight / 2 + 1) : 0);
                g.offset = 0;
            }
            g.h = wHeight;
        }
    }

    // Ensure GM 8.x space (0x20) fallback metrics are populated even if space isn't in ranges
    if (mode == BakeMode::Gm8) {
        const int32_t spAdv = measureSpaceAdvance();
        out.hasSpaceFallback = true;
        out.spaceFallback.codePoint = 0x20;
        out.spaceFallback.w = spAdv;
        out.spaceFallback.h = static_cast<int32_t>(tm.tmHeight);
        out.spaceFallback.shift = spAdv;
        out.spaceFallback.offset = 0;
        for (auto& g : out.glyphs) {
            if (g.codePoint == 0x20) {
                if (g.h == 0) g.h = static_cast<int32_t>(tm.tmHeight);
                if (g.w == 0) {
                    g.w = spAdv;
                    g.shift = spAdv;
                }
                break;
            }
        }
    }

    std::vector<size_t> order(count);
    for (size_t i = 0; i < count; ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        const int64_t areaA = static_cast<int64_t>(out.glyphs[a].w) * out.glyphs[a].h;
        const int64_t areaB = static_cast<int64_t>(out.glyphs[b].w) * out.glyphs[b].h;
        if (areaA != areaB) return areaA > areaB;
        return out.glyphs[a].h > out.glyphs[b].h;
    });

    int32_t atlasW = 0;
    int32_t atlasH = 0;
    computeAtlasSize(out.glyphs, order, mode, atlasW, atlasH);
    out.width = atlasW;
    out.height = atlasH;
    out.alphaPixels.assign(static_cast<size_t>(atlasW) * static_cast<size_t>(atlasH), uint8_t(0));

    HBITMAP hDib = nullptr;
    HGDIOBJ oldBmp = nullptr;
    uint8_t* dibBits = nullptr;
    if (!vectorFont) {
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = atlasW;
        bmi.bmiHeader.biHeight = -atlasH; // top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void* rawBits = nullptr;
        hDib = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &rawBits, nullptr, 0);
        if (!hDib || !rawBits) {
            if (hDib) DeleteObject(hDib);
            SelectObject(hdc, oldFont);
            DeleteObject(hFont);
            DeleteDC(hdc);
            return false;
        }
        dibBits = static_cast<uint8_t*>(rawBits);
        std::memset(dibBits, 0, static_cast<size_t>(atlasW) * static_cast<size_t>(atlasH) * 4u);
        oldBmp = SelectObject(hdc, hDib);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, RGB(255, 255, 255));
    }

    const int32_t outerPad = (mode == BakeMode::Gms14) ? 2 : 0;
    constexpr int32_t kSpacing = 2;
    std::vector<uint8_t> glyphBuf(maxBufSize);
    int32_t curX = outerPad;
    int32_t curY = outerPad;
    int32_t rowH = 0;

    for (size_t idx : order) {
        auto& g = out.glyphs[idx];
        const bool wrap = (outerPad == 0)
                              ? (curX + g.w >= atlasW)
                              : (curX + g.w + outerPad > atlasW && curX > outerPad);
        if (wrap) {
            curX = outerPad;
            curY += rowH + kSpacing;
            rowH = 0;
        }
        rowH = std::max(rowH, g.h);
        g.x = curX;
        g.y = curY;

        if (g.codePoint != 0x20 && g.w > 0 && g.h > 0 && curY < atlasH) {
            if (vectorFont) {
                if (maxBufSize > 0) {
                    std::fill(glyphBuf.begin(), glyphBuf.end(), uint8_t(0));
                }
                GLYPHMETRICS gm{};
                const DWORD bytes = GetGlyphOutlineW(
                    hdc, wideChars[idx], fuFormat, &gm,
                    maxBufSize, maxBufSize > 0 ? glyphBuf.data() : nullptr, &mat2);
                if (bytes != GDI_ERROR && bytes > 0 && gm.gmBlackBoxX > 0 && gm.gmBlackBoxY > 0) {
                    const int32_t bbW = static_cast<int32_t>(gm.gmBlackBoxX);
                    const int32_t bbH = static_cast<int32_t>(gm.gmBlackBoxY);
                    const int32_t dstY0 = g.y + static_cast<int32_t>(tm.tmAscent) - gm.gmptGlyphOrigin.y;
                    const int32_t dstX0 = g.x;
                    if (fuFormat == GGO_BITMAP) {
                        const uint32_t srcStride = ((static_cast<uint32_t>(bbW) + 31u) & ~31u) >> 3u;
                        for (int32_t row = 0; row < bbH; ++row) {
                            const int32_t dy = dstY0 + row;
                            if (dy < 0 || dy >= atlasH) continue;
                            const size_t srcOff = static_cast<size_t>(row) * srcStride;
                            if (srcOff + srcStride > glyphBuf.size()) break;
                            uint8_t* dstRow = out.alphaPixels.data() + static_cast<size_t>(dy) * static_cast<size_t>(atlasW);
                            const uint8_t* srcRow = glyphBuf.data() + srcOff;
                            for (int32_t col = 0; col < bbW; ++col) {
                                const int32_t dx = dstX0 + col;
                                if (dx < 0 || dx >= atlasW) continue;
                                const uint8_t bit = static_cast<uint8_t>(0x80u >> (col & 7));
                                dstRow[dx] = (srcRow[col >> 3] & bit) ? uint8_t(255) : uint8_t(0);
                            }
                        }
                    } else {
                        const int mult = (fuFormat == GGO_GRAY2_BITMAP) ? 64
                                       : (fuFormat == GGO_GRAY4_BITMAP) ? 16
                                                                        : 4;
                        const uint32_t srcStride = (static_cast<uint32_t>(bbW) + 3u) & ~3u;
                        for (int32_t row = 0; row < bbH; ++row) {
                            const int32_t dy = dstY0 + row;
                            if (dy < 0 || dy >= atlasH) continue;
                            const size_t srcOff = static_cast<size_t>(row) * srcStride;
                            if (srcOff + srcStride > glyphBuf.size()) break;
                            uint8_t* dstRow = out.alphaPixels.data() + static_cast<size_t>(dy) * static_cast<size_t>(atlasW);
                            const uint8_t* srcRow = glyphBuf.data() + srcOff;
                            for (int32_t col = 0; col < bbW; ++col) {
                                const int32_t dx = dstX0 + col;
                                if (dx < 0 || dx >= atlasW) continue;
                                const int val = static_cast<int>(srcRow[col]) * mult;
                                dstRow[dx] = static_cast<uint8_t>(val > 255 ? 255 : val);
                            }
                        }
                    }
                }
            } else {
                const WCHAR drawCh = static_cast<WCHAR>(g.codePoint & 0xFFFF);
                const int32_t drawX = hasAbc[idx] ? (g.x - abcA[idx]) : g.x;
                TextOutW(hdc, drawX, g.y, &drawCh, 1);
            }
        }

        curX += g.w + kSpacing;
    }

    if (!vectorFont) {
        GdiFlush();
        const size_t pixelCount = static_cast<size_t>(atlasW) * static_cast<size_t>(atlasH);
        for (size_t i = 0; i < pixelCount; ++i) {
            const uint8_t* px = dibBits + i * 4u;
            out.alphaPixels[i] = static_cast<uint8_t>(
                (static_cast<uint32_t>(px[0]) + static_cast<uint32_t>(px[1]) + static_cast<uint32_t>(px[2])) / 3u);
        }
        SelectObject(hdc, oldBmp);
        DeleteObject(hDib);
    }

    SelectObject(hdc, oldFont);
    DeleteObject(hFont);
    DeleteDC(hdc);
    return true;
}
#endif

// Windows-1252 0x80..0x9F Unicode mapping for non-Windows GM 8.x font baking
char16_t cp1252ToUnicode(int byteVal) {
    static constexpr char16_t kCp1252[32] = {
        0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
        0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
        0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
        0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178
    };
    if (byteVal >= 0x80 && byteVal <= 0x9F) {
        return kCp1252[byteVal - 0x80];
    }
    return static_cast<char16_t>(byteVal & 0xFFFF);
}

// Unified Qt 96-DPI baker used on Linux/macOS (and as fallback if GDI ever fails on Windows).
// Locks pixel size to MulDiv(size, 96, 72) so macOS (72 DPI) and HiDPI Linux match Windows 96 DPI.
void bakeCoreQt(const FontResource& f,
                const QVector<int>& codePoints,
                BakeMode mode,
                BakedAtlas& out) {
    QFont qf(f.fontName.isEmpty() ? QStringLiteral("Arial") : f.fontName);
    const int pxSize = qMax(1, static_cast<int>(std::lround(qMax(1, f.size) * 96.0 / 72.0)));
    qf.setPixelSize(pxSize);
    qf.setBold(f.bold);
    qf.setItalic(f.italic);
    qf.setHintingPreference(QFont::PreferFullHinting);
    qf.setStyleStrategy(f.aa > 0 ? QFont::PreferAntialias : QFont::NoAntialias);

    QFontMetrics fm(qf);
    const int lineHeight = qMax(1, fm.height());
    const int ascent = fm.ascent();
    const int aaLevel = qBound(0, f.aa, 3);

    auto quantizeAlpha = [aaLevel](uint8_t a) -> uint8_t {
        if (aaLevel == 0) {
            return a >= 128 ? uint8_t(255) : uint8_t(0);
        }
        if (aaLevel == 1) {
            const int q = (static_cast<int>(a) * 4 + 127) / 255;
            return static_cast<uint8_t>(std::min(255, q * 64));
        }
        if (aaLevel == 2) {
            const int q = (static_cast<int>(a) * 16 + 127) / 255;
            return static_cast<uint8_t>(std::min(255, q * 16));
        }
        return a;
    };

    const size_t count = static_cast<size_t>(codePoints.size());
    out.glyphs.assign(count, {});
    std::vector<std::vector<uint8_t>> glyphBitmaps(count);

    const int spaceAdv = qMax(1, fm.horizontalAdvance(QLatin1Char(' ')));

    for (size_t i = 0; i < count; ++i) {
        const int cp = codePoints[static_cast<int>(i)];
        auto& g = out.glyphs[i];
        g.codePoint = cp;

        const QChar ch((mode == BakeMode::Gm8) ? cp1252ToUnicode(cp) : static_cast<char16_t>(cp & 0xFFFF));
        const int adv = qMax(1, fm.horizontalAdvance(ch));

        if (cp == 0x20) {
            g.w = spaceAdv;
            g.h = lineHeight;
            g.shift = spaceAdv;
            g.offset = 0;
            continue;
        }

        const QRect br = fm.boundingRect(ch);
        const int lb = fm.leftBearing(ch);
        const int drawX = (lb < 0) ? (-lb + 2) : 2;
        const int canvasW = qMax(1, qMax(br.width(), adv) + drawX + 4);
        const int canvasH = qMax(lineHeight, lineHeight + qMax(4, lineHeight / 2));

        QImage img(canvasW, canvasH, QImage::Format_ARGB32);
        img.fill(Qt::transparent);

        QPainter p(&img);
        p.setFont(qf);
        p.setRenderHint(QPainter::TextAntialiasing, aaLevel > 0);
        p.setPen(Qt::white);
        p.drawText(drawX, ascent, QString(ch));
        p.end();

        int minX = canvasW;
        int maxX = -1;
        int maxY = -1;
        for (int y = 0; y < canvasH; ++y) {
            const auto* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            for (int x = 0; x < canvasW; ++x) {
                if (quantizeAlpha(static_cast<uint8_t>(qAlpha(row[x]))) > 0) {
                    if (x < minX) minX = x;
                    if (x > maxX) maxX = x;
                    if (y > maxY) maxY = y;
                }
            }
        }

        if (maxX >= minX && maxY >= 0) {
            const int cropW = maxX - minX + 1;
            const int cropH = maxY + 1;
            g.w = cropW;
            g.h = cropH;
            g.offset = minX - drawX;
            g.shift = (mode == BakeMode::Gm8) ? (adv - std::min(0, g.offset)) : adv;

            auto& bmp = glyphBitmaps[i];
            bmp.resize(static_cast<size_t>(cropW) * static_cast<size_t>(cropH));
            for (int y = 0; y < cropH; ++y) {
                const auto* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
                uint8_t* dst = bmp.data() + static_cast<size_t>(y) * static_cast<size_t>(cropW);
                for (int x = 0; x < cropW; ++x) {
                    dst[x] = quantizeAlpha(static_cast<uint8_t>(qAlpha(row[minX + x])));
                }
            }
        } else if (cp == 0xA0) {
            // Non-breaking space
            g.w = adv;
            g.h = lineHeight;
            g.shift = adv;
            g.offset = 0;
        } else {
            g.w = 0;
            g.h = 0;
            g.shift = 0;
            g.offset = 0;
        }
    }

    if (mode == BakeMode::Gm8) {
        out.hasSpaceFallback = true;
        out.spaceFallback.codePoint = 0x20;
        out.spaceFallback.w = spaceAdv;
        out.spaceFallback.h = lineHeight;
        out.spaceFallback.shift = spaceAdv;
        out.spaceFallback.offset = 0;
    }

    std::vector<size_t> order(count);
    for (size_t i = 0; i < count; ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        const int64_t areaA = static_cast<int64_t>(out.glyphs[a].w) * out.glyphs[a].h;
        const int64_t areaB = static_cast<int64_t>(out.glyphs[b].w) * out.glyphs[b].h;
        if (areaA != areaB) return areaA > areaB;
        return out.glyphs[a].h > out.glyphs[b].h;
    });

    int32_t atlasW = 0;
    int32_t atlasH = 0;
    computeAtlasSize(out.glyphs, order, mode, atlasW, atlasH);
    out.width = atlasW;
    out.height = atlasH;
    out.alphaPixels.assign(static_cast<size_t>(atlasW) * static_cast<size_t>(atlasH), uint8_t(0));

    const int32_t outerPad = (mode == BakeMode::Gms14) ? 2 : 0;
    constexpr int32_t kSpacing = 2;
    int32_t curX = outerPad;
    int32_t curY = outerPad;
    int32_t rowH = 0;

    for (size_t idx : order) {
        auto& g = out.glyphs[idx];
        const bool wrap = (outerPad == 0)
                              ? (curX + g.w >= atlasW)
                              : (curX + g.w + outerPad > atlasW && curX > outerPad);
        if (wrap) {
            curX = outerPad;
            curY += rowH + kSpacing;
            rowH = 0;
        }
        rowH = std::max(rowH, g.h);
        g.x = curX;
        g.y = curY;

        const auto& bmp = glyphBitmaps[idx];
        if (!bmp.empty() && g.w > 0 && g.h > 0) {
            for (int32_t y = 0; y < g.h; ++y) {
                const int32_t dy = g.y + y;
                if (dy < 0 || dy >= atlasH) continue;
                uint8_t* dstRow = out.alphaPixels.data() + static_cast<size_t>(dy) * static_cast<size_t>(atlasW);
                const uint8_t* srcRow = bmp.data() + static_cast<size_t>(y) * static_cast<size_t>(g.w);
                for (int32_t x = 0; x < g.w; ++x) {
                    const int32_t dx = g.x + x;
                    if (dx >= 0 && dx < atlasW) {
                        dstRow[dx] = srcRow[x];
                    }
                }
            }
        }

        curX += g.w + kSpacing;
    }
}

void bakeCore(const FontResource& f,
              const QVector<int>& codePoints,
              BakeMode mode,
              BakedAtlas& out) {
#ifdef Q_OS_WIN
    if (bakeCoreWin32Gdi(f, codePoints, mode, out)) {
        return;
    }
    out = {};
#endif
    bakeCoreQt(f, codePoints, mode, out);
}

} // namespace

bool FontAtlasBaker::bake(FontResource& font) {
    // Collect unique sorted BMP Unicode code points across all configured ranges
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

    BakedAtlas baked;
    bakeCore(font, codePoints, BakeMode::Gms14, baked);

    // GMS 1.4 font PNGs store white RGB (255,255,255) everywhere with baked alpha,
    // avoiding dark halo artifacts under GPU linear texture filtering.
    QImage atlas(baked.width, baked.height, QImage::Format_ARGB32);
    for (int y = 0; y < baked.height; ++y) {
        auto* dstRow = reinterpret_cast<QRgb*>(atlas.scanLine(y));
        const uint8_t* srcRow = baked.alphaPixels.data() + static_cast<size_t>(y) * static_cast<size_t>(baked.width);
        for (int x = 0; x < baked.width; ++x) {
            dstRow[x] = qRgba(255, 255, 255, srcRow[x]);
        }
    }

    font.glyphs.clear();
    font.glyphs.reserve(static_cast<int>(baked.glyphs.size()));
    for (const auto& g : baked.glyphs) {
        FontGlyph fg;
        fg.character = g.codePoint;
        fg.x = g.x;
        fg.y = g.y;
        fg.w = g.w;
        fg.h = g.h;
        fg.shift = g.shift;
        fg.offset = g.offset;
        font.glyphs.append(fg);
    }

    font.atlasImage = std::move(atlas);
    font.atlasDirty = false;
    return true;
}

BakedGm8Font FontAtlasBaker::bakeGm8(const FontResource& font) {
    const int rStart = qBound(0, font.ranges.isEmpty() ? 32 : font.ranges.first().start, 255);
    const int rEnd = qBound(rStart, font.ranges.isEmpty() ? 127 : font.ranges.first().end, 255);

    QVector<int> codePoints;
    codePoints.reserve(rEnd - rStart + 1);
    for (int c = rStart; c <= rEnd; ++c) {
        codePoints.append(c);
    }

    BakedAtlas baked;
    bakeCore(font, codePoints, BakeMode::Gm8, baked);

    BakedGm8Font out;
    out.atlasW = baked.width;
    out.atlasH = baked.height;
    out.alphaPixels = std::move(baked.alphaPixels);

    for (const auto& g : baked.glyphs) {
        if (g.codePoint < 0 || g.codePoint >= 256) continue;
        auto& dst = out.glyphs[static_cast<size_t>(g.codePoint)];
        dst.x = g.x;
        dst.y = g.y;
        dst.w = g.w;
        dst.h = g.h;
        dst.shift = g.shift;
        dst.offset = g.offset;
    }

    if (baked.hasSpaceFallback) {
        auto& sp = out.glyphs[0x20];
        if (sp.h == 0) sp.h = baked.spaceFallback.h;
        if (sp.w == 0) {
            sp.w = baked.spaceFallback.w;
            sp.shift = baked.spaceFallback.shift;
        }
    }

    return out;
}

} // namespace gmide

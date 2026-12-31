#pragma once

#include "core/ProjectModel.h"

#include <array>
#include <cstdint>
#include <vector>

namespace gmide {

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

// Unified cross-platform font atlas baker shared by GMS 1.4 (.font.gmx / data.win)
// and GM 8.x (.gmk / .gm81 / .gm82 standalone EXE):
// - Windows: exact Win32 GDI 96-DPI pipeline (GetGlyphOutlineW for TrueType/OpenType
//   with 4 AA levels, and GDI integer-scaled DIB TextOutW for raster .fon fonts).
// - Linux / macOS: Qt 96-DPI pixel-size pipeline with PreferFullHinting and AA levels.
class FontAtlasBaker {
public:
    // Renders and packs a GMS 1.4 white-with-alpha PNG atlas into font.atlasImage & font.glyphs.
    static bool bake(FontResource& font);

    // Renders and packs a GM 8.1/8.2 256-glyph table + 1-byte alpha atlas.
    static BakedGm8Font bakeGm8(const FontResource& font);
};

} // namespace gmide

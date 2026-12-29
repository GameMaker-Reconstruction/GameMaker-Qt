#pragma once

#include "core/ProjectModel.h"

namespace gmide {

// Renders and packs a GMS 1.4 compatible white-with-alpha font PNG atlas and
// populates FontResource::glyphs and FontResource::atlasImage.
class FontAtlasBaker {
public:
    static bool bake(FontResource& font);
};

} // namespace gmide

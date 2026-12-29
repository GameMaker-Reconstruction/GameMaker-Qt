#pragma once

#include "formats/IProjectBackend.h"

namespace gmide {

// Full lossless directory reader and writer for GameMaker 8.2 (.gm82, gm82_version=5).
// Supports:
//   - index.yyd slot ordering with blank-line tombstones
//   - tree.yyd tab-indented group/resource trees
//   - YYD ACTION .gml parsing & emission (enriched via ActionLibraryRegistry)
//   - Rooms with per-depth tile files, hex instance IDs & per-instance .gml code,
//     plus scaleX/scaleY/blend/rotation transforms
//   - Triggers, Datafiles (include/), Fonts, Sounds, Sprites, Backgrounds, Paths, Settings
class Gm82Backend final : public IProjectBackend {
public:
    bool canHandlePath(const QString& path) const override;
    ProjectIoResult load(const QString& path, Project& outProject, const ProjectIoOptions& options = {}) override;
    ProjectIoResult save(const QString& path, const Project& project, const ProjectIoOptions& options = {}) override;
};

} // namespace gmide

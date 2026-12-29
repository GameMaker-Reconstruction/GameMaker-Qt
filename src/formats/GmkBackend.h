#pragma once

#include "formats/IProjectBackend.h"

namespace gmide {

// Full lossless binary reader and writer for Game Maker 8.0 (.gmk, ver 800)
// and GameMaker 8.1 (.gm81, ver 810).
// Handles:
//   - Per-block raw zlib decompression/compression via Qt6 (no external zlib needed)
//   - Legacy codepage conversion for .gmk vs UTF-8 for .gm81
//   - GM 8.1 font range_start bit-packing (charset bits 16..23, AA bits 24..31)
//   - Tombstone slot preservation across all 9 resource sections and triggers
//   - Resolution between slot indices and canonical resource names in Actions/Objects/Rooms/Paths
class GmkBackend final : public IProjectBackend {
public:
    bool canHandlePath(const QString& path) const override;
    ProjectIoResult load(const QString& path, Project& outProject, const ProjectIoOptions& options = {}) override;
    ProjectIoResult save(const QString& path, const Project& project, const ProjectIoOptions& options = {}) override;
};

} // namespace gmide

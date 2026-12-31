#pragma once

#include "formats/IProjectBackend.h"

namespace gmide {

// Full lossless XML directory reader and writer for GameMaker: Studio 1.4 (.project.gmx).
// Preserves:
//   - Nested resource folder trees in <assets>
//   - All 675 platform/global options in Configs/<Name>.config.gmx + platform asset directories
//   - Sprites, Sounds, Backgrounds, Paths, Scripts, Shaders (GLSLES/GLSL/HLSL9/HLSL11),
//     Fonts (preserves pre-baked PNG atlas & <glyphs> or auto-bakes via FontAtlasBaker),
//     Timelines, Objects (including Box2D physics & typed action arguments), Rooms
//     (including makerSettings, transforms, physics world), Included Files, Extensions,
//     Macros, Help RTF, and TutorialState.
class GmxBackend final : public IProjectBackend {
public:
    bool canHandlePath(const QString& path) const override;
    ProjectIoResult load(const QString& path, Project& outProject, const ProjectIoOptions& options = {}) override;
    ProjectIoResult save(const QString& path, const Project& project, const ProjectIoOptions& options = {}) override;

    // Single-resource .XXX.gmx importers (shared by full project load, Add Existing, and drag-and-drop).
    static bool loadSpriteFile(const QString& xmlPath, SpriteResource& outSprite, QString* errorOut = nullptr);
    static bool loadSoundFile(const QString& xmlPath, SoundResource& outSound, QString* errorOut = nullptr);
    static bool loadBackgroundFile(const QString& xmlPath, BackgroundResource& outBg, QString* errorOut = nullptr);
    static bool loadPathFile(const QString& xmlPath, PathResource& outPath, QString* errorOut = nullptr);
    static bool loadFontFile(const QString& xmlPath, FontResource& outFont, QString* errorOut = nullptr);
    static bool loadTimelineFile(const QString& xmlPath, TimelineResource& outTimeline, QString* errorOut = nullptr);
    static bool loadObjectFile(const QString& xmlPath, ObjectResource& outObject, QString* errorOut = nullptr);
    static bool loadRoomFile(const QString& xmlPath, RoomResource& outRoom, QString* errorOut = nullptr);
    static bool loadExtensionFile(const QString& xmlPath, ExtensionResource& outExt, QString* errorOut = nullptr);
    static bool importGexExtension(const QString& gexPath,
                                   const QString& payloadStagingDir,
                                   const QString& activeConfigName,
                                   ExtensionResource& outExt,
                                   QString* errorOut = nullptr);
};

} // namespace gmide

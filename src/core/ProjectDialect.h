#pragma once

#include <QString>

namespace gmide {

enum class ProjectDialect {
    GM80,  // Game Maker 8.0 (.gmk, version 800, ANSI/local codepage)
    GM81,  // Game Maker 8.1 (.gm81, version 810, UTF-8 + font bitpack)
    GM82,  // Game Maker 8.2 (.gm82 text directory format)
    GMS14  // GameMaker: Studio 1.4 (.project.gmx XML directory format)
};

// Feature capability profile derived from the currently opened project dialect.
// Controls which menus, toolbars, resource tree nodes, and editor sections are visible.
struct DialectFeatureProfile {
    ProjectDialect dialect = ProjectDialect::GMS14;

    bool hasShaders = true;
    bool hasTriggers = false;
    bool hasMacros = true;           // GMS 1.4 Macros vs GM 8.x Constants
    bool hasIncludedFilesTree = true;// Tree node in GMS/GM8.2 vs menu-only in GM8.0/8.1
    bool hasEmbeddedExtensions = true;// GMS project-embedded extensions vs GM8 global .ged packages
    bool hasConfigsAndTargets = true;// GMS Target / Configuration / Manage toolbar & multi-config
    bool hasPhysics = true;          // Box2D physics in Object & Room editors
    bool hasAsyncEvents = true;      // GMS Async events vs GM8 Trigger events
    bool hasRoomInstanceTransforms = true; // Scale/Rotation/Colour/Alpha in Room (GMS 1.4 & GM 8.2)
    bool hasSpriteTextureSettings = true;  // Texture Groups / HTile / VTile / Used for 3D
    bool hasNewAudioEngine = true;   // Audio Groups / SampleRate / BitRate / Compressed / Streamed
    bool hasMultiRangeFonts = true;  // GMS multi-range fonts & TTF include
    bool hasCompileDock = true;      // CompileForm dockable output panel

    static DialectFeatureProfile forDialect(ProjectDialect d);
    static QString displayName(ProjectDialect d);
};

} // namespace gmide

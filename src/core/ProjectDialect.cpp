#include "core/ProjectDialect.h"

#include <QCoreApplication>

namespace gmide {

DialectFeatureProfile DialectFeatureProfile::forDialect(ProjectDialect d) {
    DialectFeatureProfile p;
    p.dialect = d;

    switch (d) {
    case ProjectDialect::GM80:
    case ProjectDialect::GM81:
        p.hasShaders = false;
        p.hasTriggers = true;
        p.hasMacros = false;
        p.hasIncludedFilesTree = false;
        p.hasEmbeddedExtensions = false;
        p.hasConfigsAndTargets = false;
        p.hasPhysics = false;
        p.hasAsyncEvents = false;
        p.hasRoomInstanceTransforms = false;
        p.hasSpriteTextureSettings = false;
        p.hasNewAudioEngine = false;
        p.hasMultiRangeFonts = false;
        p.hasCompileDock = false;
        break;

    case ProjectDialect::GM82:
        p.hasShaders = false;
        p.hasTriggers = true;
        p.hasMacros = false;
        p.hasIncludedFilesTree = true;
        p.hasEmbeddedExtensions = false;
        p.hasConfigsAndTargets = false;
        p.hasPhysics = false;
        p.hasAsyncEvents = false;
        p.hasRoomInstanceTransforms = true;
        p.hasSpriteTextureSettings = false;
        p.hasNewAudioEngine = false;
        p.hasMultiRangeFonts = false;
        p.hasCompileDock = true;
        break;

    case ProjectDialect::GMS14:
        // Defaults already represent full GMS 1.4 feature set
        break;
    }

    return p;
}

QString DialectFeatureProfile::displayName(ProjectDialect d) {
    switch (d) {
    case ProjectDialect::GM80:
        return QCoreApplication::translate("ProjectDialect", "Game Maker 8.0 (.gmk)");
    case ProjectDialect::GM81:
        return QCoreApplication::translate("ProjectDialect", "GameMaker 8.1 (.gm81)");
    case ProjectDialect::GM82:
        return QCoreApplication::translate("ProjectDialect", "GameMaker 8.2 (.gm82)");
    case ProjectDialect::GMS14:
        return QCoreApplication::translate("ProjectDialect", "GameMaker: Studio 1.4 (.project.gmx)");
    }
    return {};
}

} // namespace gmide

#pragma once

#include "formats/IProjectBackend.h"

namespace gmide {

// Unified project persistence facade auto-dispatching .gmk, .gm81, .gm82, and .project.gmx.
class ProjectIO {
public:
    static bool detectDialectFromPath(const QString& path, ProjectDialect& outDialect);
    static ProjectIoResult loadProject(const QString& path, Project& outProject, const ProjectIoOptions& options = {});
    static ProjectIoResult saveProject(const QString& path, const Project& project, const ProjectIoOptions& options = {});
};

} // namespace gmide

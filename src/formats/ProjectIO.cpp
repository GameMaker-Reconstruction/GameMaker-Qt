#include "formats/ProjectIO.h"
#include "formats/Gm82Backend.h"
#include "formats/GmkBackend.h"
#include "formats/GmxBackend.h"

#include <memory>

namespace gmide {

namespace {

std::unique_ptr<IProjectBackend> createBackendForPath(const QString& path) {
    const QString lower = path.toLower();
    if (lower.endsWith(QStringLiteral(".project.gmx"))) {
        return std::make_unique<GmxBackend>();
    }
    if (lower.endsWith(QStringLiteral(".gm82"))) {
        return std::make_unique<Gm82Backend>();
    }
    if (lower.endsWith(QStringLiteral(".gmk")) || lower.endsWith(QStringLiteral(".gm81"))) {
        return std::make_unique<GmkBackend>();
    }
    return nullptr;
}

} // namespace

bool ProjectIO::detectDialectFromPath(const QString& path, ProjectDialect& outDialect) {
    const QString lower = path.toLower();
    if (lower.endsWith(QStringLiteral(".project.gmx"))) {
        outDialect = ProjectDialect::GMS14;
        return true;
    }
    if (lower.endsWith(QStringLiteral(".gm82"))) {
        outDialect = ProjectDialect::GM82;
        return true;
    }
    if (lower.endsWith(QStringLiteral(".gm81"))) {
        outDialect = ProjectDialect::GM81;
        return true;
    }
    if (lower.endsWith(QStringLiteral(".gmk"))) {
        outDialect = ProjectDialect::GM80;
        return true;
    }
    return false;
}

ProjectIoResult ProjectIO::loadProject(const QString& path, Project& outProject, const ProjectIoOptions& options) {
    auto backend = createBackendForPath(path);
    if (!backend) {
        ProjectIoResult r;
        r.errorMessage = QStringLiteral("Unsupported project format: %1").arg(path);
        return r;
    }
    return backend->load(path, outProject, options);
}

ProjectIoResult ProjectIO::saveProject(const QString& path, const Project& project, const ProjectIoOptions& options) {
    auto backend = createBackendForPath(path);
    if (!backend) {
        ProjectIoResult r;
        r.errorMessage = QStringLiteral("Unsupported target project format: %1").arg(path);
        return r;
    }
    ProjectIoOptions eff = options;
    detectDialectFromPath(path, eff.targetDialect);
    return backend->save(path, project, eff);
}

} // namespace gmide

#pragma once

#include "core/ProjectModel.h"

#include <QString>
#include <QStringList>
#include <functional>

namespace gmide {

struct ProjectIoOptions {
    // Legacy encoding name for GM 8.0 (.gmk) files:
    // "System", "UTF-8", "Windows-1252", "GBK", "Shift-JIS", "EUC-KR", "Big5", "Latin1"
    QString gmkLegacyEncoding = QStringLiteral("System");
    // Override dialect on save (optional; backends use project.dialect by default)
    ProjectDialect targetDialect = ProjectDialect::GMS14;
    // When true on directory-based formats (.project.gmx, .gm82), only write resources
    // marked dirty in project.dirtyState and clean up deleted/renamed resource files.
    bool incremental = false;
    // Optional progress callback invoked during load/save (percent 0..100, current resource label)
    std::function<void(int percent, const QString& label)> onProgress;
};

struct ProjectIoResult {
    bool ok = false;
    QString errorMessage;
    QStringList warnings;
};

// Abstract persistence backend for a GameMaker project format family.
class IProjectBackend {
public:
    virtual ~IProjectBackend() = default;

    virtual bool canHandlePath(const QString& path) const = 0;
    virtual ProjectIoResult load(const QString& path, Project& outProject, const ProjectIoOptions& options = {}) = 0;
    virtual ProjectIoResult save(const QString& path, const Project& project, const ProjectIoOptions& options = {}) = 0;
};

} // namespace gmide

#include "compiler/CompilerDriver.h"
#include "compiler/backends/gm8/Gm8ExeBackend.h"
#include "compiler/backends/gms14/Gms14IffBackend.h"
#include "formats/ProjectIO.h"

#include <QElapsedTimer>
#include <QFileInfo>

namespace gmide::compiler {

CompileResult CompilerDriver::compileProjectFile(const CompileOptions& options) {
    QElapsedTimer totalTimer;
    totalTimer.start();

    CompileResult res;
    auto log = [&](const QString& msg) {
        if (options.onLog) options.onLog(msg);
    };

    if (options.projectPath.isEmpty() || !QFileInfo::exists(options.projectPath)) {
        res.diagnostics.append({DiagnosticSeverity::Error, QString(), 0, 0,
                                QStringLiteral("Project file not found: %1").arg(options.projectPath)});
        return res;
    }

    QElapsedTimer loadTimer;
    loadTimer.start();
    Project project;
    ProjectIoOptions ioOpts;
    ioOpts.gmkLegacyEncoding = options.gmkLegacyEncoding;
    const ProjectIoResult loadRes = ProjectIO::loadProject(options.projectPath, project, ioOpts);
    if (!loadRes.ok) {
        res.diagnostics.append({DiagnosticSeverity::Error, QString(), 0, 0,
                                QStringLiteral("Failed to load project: %1").arg(loadRes.errorMessage)});
        return res;
    }
    if (options.verbose) {
        log(QStringLiteral("Loaded project '%1' in %2 ms.").arg(project.projectName).arg(loadTimer.elapsed()));
    }

    CompileOptions resolved = options;
    if (resolved.gameName.isEmpty()) {
        resolved.gameName = project.projectName;
    }
    res = compileProject(project, resolved);
    res.elapsedMs = totalTimer.elapsed();
    return res;
}

CompileResult CompilerDriver::compileProject(const Project& project, const CompileOptions& options) {
    Gms14IffBackend gms14;
    if (gms14.supportsDialect(project.dialect)) {
        return gms14.compile(project, options);
    }

    Gm8ExeBackend gm8;
    if (gm8.supportsDialect(project.dialect)) {
        return gm8.compile(project, options);
    }

    CompileResult res;
    res.diagnostics.append({DiagnosticSeverity::Error, QString(), 0, 0,
                            QStringLiteral("No built-in compiler backend available for project dialect '%1'.")
                                .arg(DialectFeatureProfile::displayName(project.dialect))});
    return res;
}

} // namespace gmide::compiler

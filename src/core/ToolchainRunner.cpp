#include "core/ToolchainRunner.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStringConverter>

namespace gmide {

namespace {

struct GmsTargetSpec {
    QString machine;       // /m=...
    qint64 targetMask = 64;
    bool isYyc = false;
    bool isDesktopRun = false;
};

GmsTargetSpec targetSpecForName(const QString& targetName) {
    const QString t = targetName.trimmed().toLower();
    if (t.contains(QStringLiteral("yyc")) && t.contains(QStringLiteral("windows"))) {
        return {QStringLiteral("win"), 64, true, true};
    }
    if (t.contains(QStringLiteral("mac"))) {
        return {QStringLiteral("mac"), 2, t.contains(QStringLiteral("yyc")), false};
    }
    if (t.contains(QStringLiteral("linux")) || t.contains(QStringLiteral("ubuntu"))) {
        return {QStringLiteral("ubuntu"), 128, t.contains(QStringLiteral("yyc")), false};
    }
    if (t.contains(QStringLiteral("html5"))) {
        return {QStringLiteral("html5"), 32, false, false};
    }
    if (t.contains(QStringLiteral("android"))) {
        return {QStringLiteral("android"), 8, t.contains(QStringLiteral("yyc")), false};
    }
    if (t.contains(QStringLiteral("ios"))) {
        return {QStringLiteral("ios"), 4, t.contains(QStringLiteral("yyc")), false};
    }
    return {QStringLiteral("win"), 64, false, true};
}

void parseVersionQuad(const QString& ver, int& mv, int& iv, int& rv, int& bv) {
    mv = 1;
    iv = 0;
    rv = 0;
    bv = 0;
    const QStringList parts = ver.split(QLatin1Char('.'));
    if (parts.size() > 0) mv = parts[0].toInt();
    if (parts.size() > 1) iv = parts[1].toInt();
    if (parts.size() > 2) rv = parts[2].toInt();
    if (parts.size() > 3) bv = parts[3].toInt();
}

int removeDirContentsCount(const QString& dirPath) {
    QDir d(dirPath);
    if (!d.exists()) {
        return 0;
    }
    int count = 0;
    QDirIterator it(dirPath, QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        ++count;
    }
    d.removeRecursively();
    return count;
}

} // namespace

ToolchainRunner::ToolchainRunner(QObject* parent) : QObject(parent) {}

ToolchainRunner::~ToolchainRunner() {
    stop();
}

bool ToolchainRunner::isBusy() const {
    return m_stage != Stage::Idle;
}

QString ToolchainRunner::sanitizeGameName(const QString& rawName) {
    QString out;
    out.reserve(rawName.size());
    for (const QChar ch : rawName) {
        if (ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('-')) {
            out.append(ch);
        } else if (ch.isSpace()) {
            out.append(QLatin1Char('_'));
        }
    }
    if (out.isEmpty()) {
        return QStringLiteral("Untitled");
    }
    return out;
}

QStringList ToolchainRunner::splitCommandArgs(const QString& raw) {
    QStringList args;
    QString cur;
    bool inQuotes = false;
    QChar quoteChar;
    for (int i = 0; i < raw.size(); ++i) {
        const QChar ch = raw[i];
        if (inQuotes) {
            if (ch == quoteChar) {
                inQuotes = false;
            } else if (ch == QLatin1Char('\\') && i + 1 < raw.size() && raw[i + 1] == quoteChar) {
                cur.append(quoteChar);
                ++i;
            } else {
                cur.append(ch);
            }
        } else if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
            inQuotes = true;
            quoteChar = ch;
        } else if (ch.isSpace()) {
            if (!cur.isEmpty()) {
                args.append(cur);
                cur.clear();
            }
        } else {
            cur.append(ch);
        }
    }
    if (!cur.isEmpty()) {
        args.append(cur);
    }
    return args;
}

QString ToolchainRunner::resolveBuiltInCompiler() {
#ifdef Q_OS_WIN
    const QString exeName = QStringLiteral("gm-compiler.exe");
#else
    const QString exeName = QStringLiteral("gm-compiler");
#endif
    const QStringList searchDirs = {
        QCoreApplication::applicationDirPath(),
        QDir::currentPath(),
        QDir(QDir::currentPath()).filePath(QStringLiteral("build")),
    };
    for (const QString& dir : searchDirs) {
        if (dir.isEmpty()) continue;
        const QString cand = QDir(dir).filePath(exeName);
        if (QFileInfo::exists(cand)) {
            return QDir::toNativeSeparators(QFileInfo(cand).absoluteFilePath());
        }
    }
    return {};
}

QString ToolchainRunner::resolveGmsCompiler(const AppSettings& settings) {
    if (settings.useBuiltInGmsCompiler) {
        const QString builtIn = resolveBuiltInCompiler();
        if (!builtIn.isEmpty()) {
            return builtIn;
        }
    }
    const QString configured = settings.gmsAssetCompilerPath.trimmed();
    if (!configured.isEmpty() && QFileInfo::exists(configured)) {
        return QDir::toNativeSeparators(QFileInfo(configured).absoluteFilePath());
    }
    return {};
}

QString ToolchainRunner::resolveGmsRunner(const AppSettings& settings, const QString& compilerPath) {
    const QString configured = settings.gmsRunnerPath.trimmed();
    if (!configured.isEmpty() && QFileInfo::exists(configured)) {
        return QDir::toNativeSeparators(QFileInfo(configured).absoluteFilePath());
    }
    QStringList searchDirs;
    const QString extCompiler = settings.gmsAssetCompilerPath.trimmed();
    if (!extCompiler.isEmpty()) {
        searchDirs << QFileInfo(extCompiler).absolutePath();
    }
    if (!compilerPath.isEmpty()) {
        searchDirs << QFileInfo(compilerPath).absolutePath();
    }
#ifdef Q_OS_WIN
    const QStringList candidates = {QStringLiteral("Runner.exe")};
#else
    const QStringList candidates = {QStringLiteral("Runner"), QStringLiteral("Runner.exe")};
#endif
    for (const QString& dirPath : searchDirs) {
        if (dirPath.isEmpty()) continue;
        const QDir dir(dirPath);
        for (const QString& name : candidates) {
            const QString cand = dir.filePath(name);
            if (QFileInfo::exists(cand)) {
                return QDir::toNativeSeparators(cand);
            }
        }
    }
    return {};
}

QString ToolchainRunner::resolveGmsDebugger(const AppSettings& settings, const QString& compilerPath) {
    const QString configured = settings.gmsDebuggerPath.trimmed();
    if (!configured.isEmpty() && QFileInfo::exists(configured)) {
        return QDir::toNativeSeparators(QFileInfo(configured).absoluteFilePath());
    }
    QStringList searchDirs;
    const QString extCompiler = settings.gmsAssetCompilerPath.trimmed();
    if (!extCompiler.isEmpty()) {
        searchDirs << QFileInfo(extCompiler).absolutePath();
    }
    if (!compilerPath.isEmpty()) {
        searchDirs << QFileInfo(compilerPath).absolutePath();
    }
    const QStringList candidates = {
        QStringLiteral("GMDebug/GMDebug.exe"),
        QStringLiteral("GMDebug.exe"),
        QStringLiteral("GMDebug/GMDebug"),
    };
    for (const QString& dirPath : searchDirs) {
        if (dirPath.isEmpty()) continue;
        const QDir dir(dirPath);
        for (const QString& rel : candidates) {
            const QString cand = dir.filePath(rel);
            if (QFileInfo::exists(cand)) {
                return QDir::toNativeSeparators(cand);
            }
        }
    }
    return {};
}

QString ToolchainRunner::resolveGm8RunnerDataPath(ProjectDialect dialect, const AppSettings& settings) {
    auto tryPath = [](const QString& raw) -> QString {
        const QString p = raw.trimmed();
        if (p.isEmpty()) return {};
        const QFileInfo fi(p);
        if (fi.isFile() && fi.fileName().compare(QStringLiteral("rundata"), Qt::CaseInsensitive) == 0) {
            return QDir::toNativeSeparators(fi.absoluteFilePath());
        }
        const QDir dir = fi.isDir() ? QDir(fi.absoluteFilePath()) : fi.dir();
        const QString rd = dir.filePath(QStringLiteral("rundata"));
        if (QFileInfo::exists(rd) && QFileInfo::exists(dir.filePath(QStringLiteral("dxdata")))) {
            return QDir::toNativeSeparators(QFileInfo(rd).absoluteFilePath());
        }
        return {};
    };

    if (const QString r = tryPath(settings.gm8RunnerPath); !r.isEmpty()) return r;
    if (dialect == ProjectDialect::GM82) {
        if (const QString r = tryPath(settings.gm82CompilerPath); !r.isEmpty()) return r;
        if (const QString r = tryPath(settings.gm8CompilerPath); !r.isEmpty()) return r;
    } else {
        if (const QString r = tryPath(settings.gm8CompilerPath); !r.isEmpty()) return r;
        if (const QString r = tryPath(settings.gm82CompilerPath); !r.isEmpty()) return r;
    }
    return {};
}

QString ToolchainRunner::resolveGm8Compiler(ProjectDialect dialect, const AppSettings& settings) {
    if (settings.useBuiltInGm8Compiler) {
        const QString builtIn = resolveBuiltInCompiler();
        if (!builtIn.isEmpty()) {
            return builtIn;
        }
    }
    const QString gm82 = settings.gm82CompilerPath.trimmed();
    const QString gm8 = settings.gm8CompilerPath.trimmed();
    if (dialect == ProjectDialect::GM82) {
        if (!gm82.isEmpty() && QFileInfo::exists(gm82)) {
            return QDir::toNativeSeparators(QFileInfo(gm82).absoluteFilePath());
        }
        if (!gm8.isEmpty() && QFileInfo::exists(gm8)) {
            return QDir::toNativeSeparators(QFileInfo(gm8).absoluteFilePath());
        }
    } else {
        if (!gm8.isEmpty() && QFileInfo::exists(gm8)) {
            return QDir::toNativeSeparators(QFileInfo(gm8).absoluteFilePath());
        }
        // GM 8.2's GameMaker.exe --build natively compiles .gmk and .gm81 projects as well
        if (!gm82.isEmpty() && QFileInfo::exists(gm82)) {
            return QDir::toNativeSeparators(QFileInfo(gm82).absoluteFilePath());
        }
    }
    return {};
}

QStringList ToolchainRunner::buildGmsCompilerArgs(const BuildRequest& req,
                                                  const QString& tempDir,
                                                  const QString& cacheDir,
                                                  const QString& outDir,
                                                  const QString& compilerDir) {
    const GmsTargetSpec spec = targetSpecForName(req.targetName);
    const QString gameName = sanitizeGameName(req.projectName);
    const QString cfgName = req.configName.isEmpty() ? QStringLiteral("Default") : req.configName;

    int mv = 1, iv = 0, rv = 0, bv = 0;
    parseVersionQuad(req.versionString, mv, iv, rv, bv);

    QStringList args;
    args << QStringLiteral("/c")
         << QStringLiteral("/m=%1").arg(spec.machine)
         << QStringLiteral("/config=%1").arg(cfgName)
         << QStringLiteral("/tgt=%1").arg(spec.targetMask)
         << QStringLiteral("/obob=True")
         << QStringLiteral("/obpp=False")
         << QStringLiteral("/obru=True")
         << QStringLiteral("/obes=False")
         << QStringLiteral("/i=3")
         << QStringLiteral("/j=%1").arg(qBound(1, req.settings.maxParallelJobs, 32));

    if (spec.isYyc) {
        const QString yycDir = QDir(compilerDir).filePath(QStringLiteral("YYC"));
        if (QDir(yycDir).exists()) {
            args << QStringLiteral("/llS=%1").arg(QDir::toNativeSeparators(yycDir));
        }
    } else {
        args << QStringLiteral("/cvm");
    }

    args << QStringLiteral("/tp=%1").arg(qMax(256, req.texturePageSize))
         << QStringLiteral("/mv=%1").arg(mv)
         << QStringLiteral("/iv=%1").arg(iv)
         << QStringLiteral("/rv=%1").arg(rv)
         << QStringLiteral("/bv=%1").arg(bv)
         << QStringLiteral("/gn=%1").arg(gameName)
         << QStringLiteral("/td=%1").arg(QDir::toNativeSeparators(tempDir))
         << QStringLiteral("/cd=%1").arg(QDir::toNativeSeparators(cacheDir))
         << QStringLiteral("/sh=%1").arg(req.shortCircuit ? QStringLiteral("True") : QStringLiteral("False"));

    if (req.settings.verboseCompileCommands) {
        args << QStringLiteral("/v");
    }
    if (req.mode == BuildMode::Run || req.mode == BuildMode::Debug) {
        args << QStringLiteral("/trun");
    }
    if (req.mode == BuildMode::Debug) {
        args << QStringLiteral("/dbg")
             << QStringLiteral("/dbgp=%1").arg(qBound(1024, req.settings.debuggerPort, 65535));
    }
    if (req.settings.neverLaunchFullscreen && (req.mode == BuildMode::Run || req.mode == BuildMode::Debug)) {
        args << QStringLiteral("/nofs");
    }
    args << QStringLiteral("/hip=127.0.0.1")
         << QStringLiteral("/hprt=%1").arg(qBound(1024, req.settings.webServerPortFrom, 65535))
         << QStringLiteral("/o=%1").arg(QDir::toNativeSeparators(outDir));

    if (!req.settings.gmsExtraCompilerArgs.trimmed().isEmpty()) {
        args << splitCommandArgs(req.settings.gmsExtraCompilerArgs);
    }

    args << QDir::toNativeSeparators(req.projectPath);
    return args;
}

bool ToolchainRunner::start(const BuildRequest& request) {
    if (isBusy()) {
        emit outputLine(tr("A build or running session is already active. Stop it before starting a new one."));
        return false;
    }

    m_activeRequest = request;
    m_stopping = false;
    m_stdoutPending.clear();
    m_stderrPending.clear();

    if (request.mode == BuildMode::Clean) {
        return cleanCache(request);
    }

    if (request.projectPath.isEmpty() || !QFileInfo::exists(request.projectPath)) {
        emit outputLine(tr("Error: Project file does not exist: %1").arg(request.projectPath));
        emit statusChanged(tr("Build Failed"));
        emit finished(false, -1, tr("Project file missing."));
        return false;
    }

    if (request.dialect == ProjectDialect::GMS14) {
        startGmsBuild();
    } else {
        startGm8Build();
    }
    return isBusy();
}

void ToolchainRunner::startGmsBuild() {
    m_resolvedCompiler = resolveGmsCompiler(m_activeRequest.settings);
    if (m_resolvedCompiler.isEmpty()) {
        const QString msg = tr("GMS 1.4 Asset Compiler (GMAssetCompiler) is not configured or cannot be found. "
                               "Configure it under File -> Preferences -> GMS 1.4 Toolchain.");
        emit outputLine(msg);
        emit statusChanged(tr("Toolchain Not Configured"));
        emit toolchainMissing(ProjectDialect::GMS14, msg);
        emit finished(false, -1, msg);
        return;
    }

    m_resolvedRunner = resolveGmsRunner(m_activeRequest.settings, m_resolvedCompiler);
    m_resolvedDebugger = resolveGmsDebugger(m_activeRequest.settings, m_resolvedCompiler);

    const QString gameName = sanitizeGameName(m_activeRequest.projectName);
    const QString baseTemp = m_activeRequest.settings.tempDirectory.isEmpty()
                                 ? QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                                 : m_activeRequest.settings.tempDirectory;
    const QString baseCache = m_activeRequest.settings.assetCacheDirectory.isEmpty()
                                  ? QDir(baseTemp).filePath(QStringLiteral("gm_qt_cache"))
                                  : m_activeRequest.settings.assetCacheDirectory;

    m_buildTempDir = QDir(baseTemp).filePath(QStringLiteral("gm_qt_build_%1").arg(gameName));
    m_buildCacheDir = QDir(baseCache).filePath(QStringLiteral("cache_%1").arg(gameName));
    m_buildOutputDir = QDir(m_buildTempDir).filePath(QStringLiteral("out"));

    QDir().mkpath(m_buildTempDir);
    QDir().mkpath(m_buildCacheDir);
    QDir().mkpath(m_buildOutputDir);

    const QString compilerDir = QFileInfo(m_resolvedCompiler).absolutePath();
    const QStringList args = buildGmsCompilerArgs(m_activeRequest, m_buildTempDir, m_buildCacheDir,
                                                  m_buildOutputDir, compilerDir);

    if (m_activeRequest.settings.showCommandsInCompile) {
        emit outputLine(formatCommandLine(m_resolvedCompiler, args));
    }

    m_stage = Stage::Compiling;
    emit busyChanged(true);
    emit statusChanged(tr("Compiling..."));

    m_compilerProc = new QProcess(this);
    m_compilerProc->setWorkingDirectory(compilerDir);
    m_compilerProc->setProgram(m_resolvedCompiler);
    m_compilerProc->setArguments(args);

    connect(m_compilerProc, &QProcess::readyReadStandardOutput, this, [this]() {
        drainProcessStream(m_compilerProc, false);
    });
    connect(m_compilerProc, &QProcess::readyReadStandardError, this, [this]() {
        drainProcessStream(m_compilerProc, true);
    });
    connect(m_compilerProc, &QProcess::finished, this, &ToolchainRunner::onCompilerFinished);
    connect(m_compilerProc, &QProcess::errorOccurred, this, &ToolchainRunner::onCompilerError);

    m_compilerProc->start();
}

void ToolchainRunner::startGm8Build() {
    m_resolvedCompiler = resolveGm8Compiler(m_activeRequest.dialect, m_activeRequest.settings);
    m_resolvedRunner = m_activeRequest.settings.gm8RunnerPath.trimmed();

    if (m_resolvedCompiler.isEmpty()) {
        const QString label = (m_activeRequest.dialect == ProjectDialect::GM82)
                                  ? tr("GM 8.2 Compiler")
                                  : tr("GM 8.0 / 8.1 Compiler / IDE");
        const QString msg = tr("%1 is not configured or cannot be found. "
                               "Configure it under File -> Preferences -> GM 8.x Toolchain.")
                                .arg(label);
        emit outputLine(msg);
        emit statusChanged(tr("Toolchain Not Configured"));
        emit toolchainMissing(m_activeRequest.dialect, msg);
        emit finished(false, -1, msg);
        return;
    }

    const QString gameName = sanitizeGameName(m_activeRequest.projectName);
    const QString baseTemp = m_activeRequest.settings.tempDirectory.isEmpty()
                                 ? QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                                 : m_activeRequest.settings.tempDirectory;
    const QString baseCache = m_activeRequest.settings.assetCacheDirectory.isEmpty()
                                  ? QDir(baseTemp).filePath(QStringLiteral("gm_qt_cache"))
                                  : m_activeRequest.settings.assetCacheDirectory;
    m_buildTempDir = QDir(baseTemp).filePath(QStringLiteral("gm_qt_gm8_%1").arg(gameName));
    m_buildCacheDir = QDir(baseCache).filePath(QStringLiteral("cache_%1").arg(gameName));
    m_buildOutputDir = m_activeRequest.outputTargetPath.isEmpty()
                           ? QDir(m_buildTempDir).filePath(gameName + QStringLiteral(".exe"))
                           : m_activeRequest.outputTargetPath;
    QDir().mkpath(m_buildTempDir);

    const QString modeStr = (m_activeRequest.mode == BuildMode::Debug)
                                ? QStringLiteral("debug")
                                : (m_activeRequest.mode == BuildMode::CreateExecutable
                                       ? QStringLiteral("build")
                                       : QStringLiteral("run"));

    const bool isBuiltInGm8 =
        m_activeRequest.settings.useBuiltInGm8Compiler &&
        QFileInfo(m_resolvedCompiler).fileName().startsWith(QStringLiteral("gm-compiler"), Qt::CaseInsensitive);
    const bool isGm82Cli = !isBuiltInGm8 &&
                           QFileInfo::exists(QFileInfo(m_resolvedCompiler).dir().filePath(QStringLiteral("gm82save.dll")));
    if ((isBuiltInGm8 || isGm82Cli) && QFile::exists(m_buildOutputDir)) {
        QFile::remove(m_buildOutputDir);
    }

    const QString rawExtra = m_activeRequest.settings.gm8ExtraCompilerArgs.trimmed();
    QStringList args;
    bool hasProjectPlaceholder = false;
    if (isBuiltInGm8) {
        QDir().mkpath(QFileInfo(m_buildOutputDir).absolutePath());
        QDir().mkpath(m_buildCacheDir);
        args << QStringLiteral("/o=%1").arg(QDir::toNativeSeparators(m_buildOutputDir))
             << QStringLiteral("/gn=%1").arg(gameName)
             << QStringLiteral("/cd=%1").arg(QDir::toNativeSeparators(m_buildCacheDir))
             << QStringLiteral("/j=%1").arg(qBound(1, m_activeRequest.settings.maxParallelJobs, 32))
             << QStringLiteral("/enc=%1").arg(m_activeRequest.settings.gmkLegacyEncoding);
        const QString rdPath = resolveGm8RunnerDataPath(m_activeRequest.dialect, m_activeRequest.settings);
        if (!rdPath.isEmpty()) {
            args << QStringLiteral("/rd=%1").arg(rdPath);
        }
        if (m_activeRequest.settings.verboseCompileCommands) {
            args << QStringLiteral("/v");
        }
        if (m_activeRequest.mode == BuildMode::Debug) {
            args << QStringLiteral("/dbg");
        }
        if (m_activeRequest.settings.neverLaunchFullscreen &&
            (m_activeRequest.mode == BuildMode::Run || m_activeRequest.mode == BuildMode::Debug)) {
            args << QStringLiteral("/nofs");
        }
        if (!rawExtra.isEmpty()) {
            args << splitCommandArgs(rawExtra);
        }
        args << QDir::toNativeSeparators(m_activeRequest.projectPath);
    } else if (!rawExtra.isEmpty()) {
        for (QString tok : splitCommandArgs(rawExtra)) {
            if (tok.contains(QStringLiteral("{project}"))) {
                hasProjectPlaceholder = true;
            }
            tok.replace(QStringLiteral("{project}"), QDir::toNativeSeparators(m_activeRequest.projectPath));
            tok.replace(QStringLiteral("{output}"), QDir::toNativeSeparators(m_buildOutputDir));
            tok.replace(QStringLiteral("{runner}"), QDir::toNativeSeparators(m_resolvedRunner));
            tok.replace(QStringLiteral("{temp}"), QDir::toNativeSeparators(m_buildTempDir));
            tok.replace(QStringLiteral("{cache}"), QDir::toNativeSeparators(m_buildCacheDir));
            tok.replace(QStringLiteral("{mode}"), modeStr);
            args.append(tok);
        }
        if (!hasProjectPlaceholder) {
            args.append(QDir::toNativeSeparators(m_activeRequest.projectPath));
        }
    } else if (isGm82Cli) {
        // Official GM 8.2 CLI: GameMaker.exe <project> --build <output.exe>
        QDir().mkpath(QFileInfo(m_buildOutputDir).absolutePath());
        args << QDir::toNativeSeparators(m_activeRequest.projectPath)
             << QStringLiteral("--build")
             << QDir::toNativeSeparators(m_buildOutputDir);
    } else {
        args.append(QDir::toNativeSeparators(m_activeRequest.projectPath));
    }

    if (m_activeRequest.settings.showCommandsInCompile) {
        emit outputLine(formatCommandLine(m_resolvedCompiler, args));
    }

    m_stage = Stage::Compiling;
    emit busyChanged(true);
    emit statusChanged(isBuiltInGm8 || isGm82Cli || m_activeRequest.mode == BuildMode::CreateExecutable
                           ? tr("Compiling...")
                           : tr("Running..."));

    m_compilerProc = new QProcess(this);
    m_compilerProc->setWorkingDirectory(QFileInfo(m_activeRequest.projectPath).absolutePath());
    m_compilerProc->setProgram(m_resolvedCompiler);
    m_compilerProc->setArguments(args);

    connect(m_compilerProc, &QProcess::readyReadStandardOutput, this, [this]() {
        drainProcessStream(m_compilerProc, false);
    });
    connect(m_compilerProc, &QProcess::readyReadStandardError, this, [this]() {
        drainProcessStream(m_compilerProc, true);
    });
    connect(m_compilerProc, &QProcess::finished, this, &ToolchainRunner::onCompilerFinished);
    connect(m_compilerProc, &QProcess::errorOccurred, this, &ToolchainRunner::onCompilerError);

    m_compilerProc->start();
}

void ToolchainRunner::onCompilerFinished(int exitCode, QProcess::ExitStatus exitStatus) {
    if (m_compilerProc) {
        drainProcessStream(m_compilerProc, false);
        drainProcessStream(m_compilerProc, true);
        flushRemainingBuffers();
        m_compilerProc->deleteLater();
        m_compilerProc = nullptr;
    }

    if (m_stopping) {
        finishSession(false, exitCode, tr("Build stopped by user."));
        return;
    }

    if (exitStatus != QProcess::NormalExit || exitCode != 0) {
        emit outputLine(tr("Compile finished with error (exit code %1).").arg(exitCode));
        emit statusChanged(tr("Build Failed"));
        finishSession(false, exitCode, tr("Compile failed (exit code %1).").arg(exitCode));
        return;
    }

    if (m_activeRequest.dialect != ProjectDialect::GMS14) {
        // GM 8.x external toolchain finished cleanly.
        const bool builtExeExists = QFileInfo::exists(m_buildOutputDir) &&
                                    QFileInfo(m_buildOutputDir).isFile() &&
                                    QFileInfo(m_buildOutputDir).canonicalFilePath() != QFileInfo(m_resolvedCompiler).canonicalFilePath();

        if (m_activeRequest.mode == BuildMode::CreateExecutable) {
            if (builtExeExists) {
                emit outputLine(tr("Created executable: %1 (%2 bytes)")
                                    .arg(QDir::toNativeSeparators(m_buildOutputDir))
                                    .arg(QFileInfo(m_buildOutputDir).size()));
                emit statusChanged(tr("Build Succeeded"));
                finishSession(true, 0, tr("Export completed successfully."));
            } else {
                emit outputLine(tr("GM 8.x toolchain finished (no output file verified at %1).")
                                    .arg(QDir::toNativeSeparators(m_buildOutputDir)));
                emit statusChanged(tr("Done"));
                finishSession(true, 0, tr("GM 8.x toolchain completed."));
            }
            return;
        }

        // Run / Debug: launch built standalone executable (or external runner wrapper if configured)
        if (builtExeExists) {
            QString execProgram = m_buildOutputDir;
            QStringList runArgs;
            const bool runnerIsExe =
                !m_resolvedRunner.isEmpty() && QFileInfo::exists(m_resolvedRunner) &&
                QFileInfo(m_resolvedRunner).fileName().compare(QStringLiteral("rundata"), Qt::CaseInsensitive) != 0 &&
                !QFileInfo(m_resolvedRunner).isDir();
            if (runnerIsExe) {
                execProgram = m_resolvedRunner;
                runArgs << QDir::toNativeSeparators(m_buildOutputDir);
            } else if (m_activeRequest.mode == BuildMode::Debug && !m_activeRequest.settings.useBuiltInGm8Compiler) {
                runArgs << QStringLiteral("--YYTrace");
            }
            if (m_activeRequest.settings.showCommandsInCompile) {
                emit outputLine(formatCommandLine(execProgram, runArgs));
            }
            m_stage = Stage::Running;
            emit statusChanged(m_activeRequest.mode == BuildMode::Debug ? tr("Debugging...") : tr("Running..."));
            m_runnerProc = new QProcess(this);
            m_runnerProc->setWorkingDirectory(QFileInfo(m_buildOutputDir).absolutePath());
            m_runnerProc->setProgram(execProgram);
            m_runnerProc->setArguments(runArgs);
            connect(m_runnerProc, &QProcess::readyReadStandardOutput, this, [this]() {
                drainProcessStream(m_runnerProc, false);
            });
            connect(m_runnerProc, &QProcess::readyReadStandardError, this, [this]() {
                drainProcessStream(m_runnerProc, true);
            });
            connect(m_runnerProc, &QProcess::finished, this, &ToolchainRunner::onRunnerFinished);
            connect(m_runnerProc, &QProcess::errorOccurred, this, &ToolchainRunner::onRunnerError);
            m_runnerProc->start();
            return;
        }
        emit outputLine(tr("GM 8.x toolchain completed successfully."));
        emit statusChanged(tr("Done"));
        finishSession(true, 0, tr("GM 8.x toolchain completed successfully."));
        return;
    }

    // --- GMS 1.4 post-compile step ---
    if (m_activeRequest.mode == BuildMode::CreateExecutable) {
        packageGmsExecutable();
    } else {
        launchGmsRunner();
    }
}

void ToolchainRunner::onCompilerError(QProcess::ProcessError error) {
    if (m_stopping) {
        return;
    }
    const QString errText = m_compilerProc ? m_compilerProc->errorString() : tr("Unknown process error");
    emit outputLine(tr("Compiler process error (%1): %2").arg(int(error)).arg(errText));
    if (m_compilerProc && m_compilerProc->state() == QProcess::NotRunning) {
        m_compilerProc->deleteLater();
        m_compilerProc = nullptr;
        emit statusChanged(tr("Build Failed"));
        finishSession(false, -1, errText);
    }
}

void ToolchainRunner::launchGmsRunner() {
    const GmsTargetSpec spec = targetSpecForName(m_activeRequest.targetName);
    if (!spec.isDesktopRun) {
        emit outputLine(tr("Compiled assets for target '%1' in: %2")
                            .arg(m_activeRequest.targetName, QDir::toNativeSeparators(m_buildOutputDir)));
        emit statusChanged(tr("Compile Succeeded"));
        finishSession(true, 0, tr("Compiled assets for %1.").arg(m_activeRequest.targetName));
        return;
    }

    if (m_resolvedRunner.isEmpty() || !QFileInfo::exists(m_resolvedRunner)) {
        const QString msg = tr("GMS Runner executable (Runner.exe) was not found. "
                               "Configure it under File -> Preferences -> GMS 1.4 Toolchain.");
        emit outputLine(msg);
        emit statusChanged(tr("Runner Missing"));
        emit toolchainMissing(ProjectDialect::GMS14, msg);
        finishSession(false, -1, msg);
        return;
    }

    const QString gameName = sanitizeGameName(m_activeRequest.projectName);
    QString winFile = QDir(m_buildOutputDir).filePath(gameName + QStringLiteral(".win"));
    if (!QFileInfo::exists(winFile)) {
        const QString dataWin = QDir(m_buildOutputDir).filePath(QStringLiteral("data.win"));
        if (QFileInfo::exists(dataWin)) {
            winFile = dataWin;
        } else {
            const QStringList wins = QDir(m_buildOutputDir).entryList({QStringLiteral("*.win")}, QDir::Files);
            if (!wins.isEmpty()) {
                winFile = QDir(m_buildOutputDir).filePath(wins.first());
            }
        }
    }

    if (!QFileInfo::exists(winFile)) {
        const QString msg = tr("Compile succeeded, but no .win game data file was found in: %1")
                                .arg(QDir::toNativeSeparators(m_buildOutputDir));
        emit outputLine(msg);
        emit statusChanged(tr("Build Failed"));
        finishSession(false, -1, msg);
        return;
    }

    QStringList runArgs;
    runArgs << QStringLiteral("-game") << QDir::toNativeSeparators(winFile);
    if (m_activeRequest.mode == BuildMode::Debug) {
        runArgs << QStringLiteral("-debug");
    }

    if (m_activeRequest.mode == BuildMode::Debug) {
        if (!m_resolvedDebugger.isEmpty() && QFileInfo::exists(m_resolvedDebugger)) {
            QStringList dbgArgs;
            dbgArgs << QStringLiteral("-d=%1").arg(QDir::toNativeSeparators(m_buildOutputDir))
                    << QStringLiteral("-p=%1").arg(qBound(1024, m_activeRequest.settings.debuggerPort, 65535));
            if (m_activeRequest.settings.showCommandsInCompile) {
                emit outputLine(formatCommandLine(m_resolvedDebugger, dbgArgs));
            }
            m_debuggerProc = new QProcess(this);
            m_debuggerProc->setWorkingDirectory(QFileInfo(m_resolvedDebugger).absolutePath());
            m_debuggerProc->start(m_resolvedDebugger, dbgArgs);
        } else {
            emit outputLine(tr("Note: GMS Debugger (GMDebug) not configured; launching Runner in debug output mode."));
        }
    }

    if (m_activeRequest.settings.showCommandsInCompile) {
        emit outputLine(formatCommandLine(m_resolvedRunner, runArgs));
    }

    m_stage = Stage::Running;
    emit statusChanged(m_activeRequest.mode == BuildMode::Debug ? tr("Debugging...") : tr("Running..."));

    m_runnerProc = new QProcess(this);
    m_runnerProc->setWorkingDirectory(m_buildOutputDir);
    m_runnerProc->setProgram(m_resolvedRunner);
    m_runnerProc->setArguments(runArgs);

    connect(m_runnerProc, &QProcess::readyReadStandardOutput, this, [this]() {
        drainProcessStream(m_runnerProc, false);
    });
    connect(m_runnerProc, &QProcess::readyReadStandardError, this, [this]() {
        drainProcessStream(m_runnerProc, true);
    });
    connect(m_runnerProc, &QProcess::finished, this, &ToolchainRunner::onRunnerFinished);
    connect(m_runnerProc, &QProcess::errorOccurred, this, &ToolchainRunner::onRunnerError);

    m_runnerProc->start();
}

void ToolchainRunner::packageGmsExecutable() {
    const QString destPath = m_activeRequest.outputTargetPath;
    if (destPath.isEmpty()) {
        emit outputLine(tr("Compiled assets ready in: %1").arg(QDir::toNativeSeparators(m_buildOutputDir)));
        emit statusChanged(tr("Build Succeeded"));
        finishSession(true, 0, tr("Export finished."));
        return;
    }

    const QFileInfo destInfo(destPath);
    const bool wantsExe = destInfo.suffix().compare(QStringLiteral("exe"), Qt::CaseInsensitive) == 0;
    const QString targetDir = wantsExe ? destInfo.absolutePath() : destPath;
    QDir().mkpath(targetDir);

    QString copyErr;
    if (!copyDirectoryContents(m_buildOutputDir, targetDir, &copyErr)) {
        emit outputLine(tr("Error copying build artifacts: %1").arg(copyErr));
        emit statusChanged(tr("Export Failed"));
        finishSession(false, -1, copyErr);
        return;
    }

    if (wantsExe) {
        if (m_resolvedRunner.isEmpty() || !QFileInfo::exists(m_resolvedRunner)) {
            const QString msg = tr("Cannot create executable: Runner.exe not configured.");
            emit outputLine(msg);
            emit statusChanged(tr("Export Failed"));
            finishSession(false, -1, msg);
            return;
        }
        if (QFile::exists(destPath)) {
            QFile::remove(destPath);
        }
        if (!QFile::copy(m_resolvedRunner, destPath)) {
            const QString msg = tr("Failed to copy Runner executable to: %1").arg(QDir::toNativeSeparators(destPath));
            emit outputLine(msg);
            emit statusChanged(tr("Export Failed"));
            finishSession(false, -1, msg);
            return;
        }
        // Standard GMS 1.4 standalone Windows layout expects data.win next to <Game>.exe
        const QString gameName = sanitizeGameName(m_activeRequest.projectName);
        const QString namedWin = QDir(targetDir).filePath(gameName + QStringLiteral(".win"));
        const QString dataWin = QDir(targetDir).filePath(QStringLiteral("data.win"));
        if (QFileInfo::exists(namedWin) && namedWin != dataWin) {
            if (QFile::exists(dataWin)) QFile::remove(dataWin);
            QFile::rename(namedWin, dataWin);
        } else if (!QFileInfo::exists(dataWin)) {
            const QStringList wins = QDir(targetDir).entryList({QStringLiteral("*.win")}, QDir::Files);
            if (!wins.isEmpty()) {
                QFile::rename(QDir(targetDir).filePath(wins.first()), dataWin);
            }
        }
        if (!QFileInfo::exists(dataWin)) {
            const QString msg = tr("Compiler succeeded, but no .win data package was produced in: %1")
                                    .arg(QDir::toNativeSeparators(targetDir));
            emit outputLine(msg);
            emit statusChanged(tr("Export Failed"));
            finishSession(false, -1, msg);
            return;
        }
        emit outputLine(tr("Created executable package: %1").arg(QDir::toNativeSeparators(destPath)));
    } else {
        emit outputLine(tr("Exported build folder: %1").arg(QDir::toNativeSeparators(targetDir)));
    }

    emit statusChanged(tr("Build Succeeded"));
    finishSession(true, 0, tr("Export completed successfully."));
}

void ToolchainRunner::onRunnerFinished(int exitCode, QProcess::ExitStatus /*exitStatus*/) {
    if (m_runnerProc) {
        drainProcessStream(m_runnerProc, false);
        drainProcessStream(m_runnerProc, true);
        flushRemainingBuffers();
        m_runnerProc->deleteLater();
        m_runnerProc = nullptr;
    }
    if (m_debuggerProc) {
        terminateProcessTree(m_debuggerProc);
        m_debuggerProc->deleteLater();
        m_debuggerProc = nullptr;
    }

    if (m_stopping) {
        emit outputLine(tr("Game execution stopped."));
        emit statusChanged(tr("Stopped"));
        finishSession(false, exitCode, tr("Stopped by user."));
    } else {
        emit outputLine(tr("Game exited with code %1.").arg(exitCode));
        emit statusChanged(tr("Finished"));
        finishSession(exitCode == 0, exitCode, tr("Game exited with code %1.").arg(exitCode));
    }
}

void ToolchainRunner::onRunnerError(QProcess::ProcessError error) {
    if (m_stopping) {
        return;
    }
    const QString errText = m_runnerProc ? m_runnerProc->errorString() : tr("Unknown runner error");
    emit outputLine(tr("Runner process error (%1): %2").arg(int(error)).arg(errText));
    if (m_runnerProc && m_runnerProc->state() == QProcess::NotRunning) {
        m_runnerProc->deleteLater();
        m_runnerProc = nullptr;
        emit statusChanged(tr("Run Failed"));
        finishSession(false, -1, errText);
    }
}

void ToolchainRunner::stop() {
    if (!isBusy() && !m_compilerProc && !m_runnerProc && !m_debuggerProc) {
        return;
    }
    m_stopping = true;
    emit outputLine(tr("Stopping active build/run process..."));

    auto stopAndRelease = [this](QProcess*& proc) {
        if (!proc) return;
        QProcess* p = proc;
        proc = nullptr;
        p->disconnect(this);
        terminateProcessTree(p);
        p->deleteLater();
    };

    stopAndRelease(m_compilerProc);
    stopAndRelease(m_runnerProc);
    stopAndRelease(m_debuggerProc);

    flushRemainingBuffers();
    emit statusChanged(tr("Stopped"));
    finishSession(false, -1, tr("Stopped by user."));
}

bool ToolchainRunner::cleanCache(const BuildRequest& request) {
    if (isBusy()) {
        emit outputLine(tr("Cannot clean cache while a build or game session is running."));
        return false;
    }

    const QString gameName = sanitizeGameName(request.projectName);
    const QString baseTemp = request.settings.tempDirectory.isEmpty()
                                 ? QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                                 : request.settings.tempDirectory;
    const QString baseCache = request.settings.assetCacheDirectory.isEmpty()
                                  ? QDir(baseTemp).filePath(QStringLiteral("gm_qt_cache"))
                                  : request.settings.assetCacheDirectory;

    const QStringList dirsToClean = {
        QDir(baseTemp).filePath(QStringLiteral("gm_qt_build_%1").arg(gameName)),
        QDir(baseTemp).filePath(QStringLiteral("gm_qt_gm8_%1").arg(gameName)),
        QDir(baseTemp).filePath(QStringLiteral("gm_qt_stage_%1").arg(gameName)),
        QDir(baseCache).filePath(QStringLiteral("cache_%1").arg(gameName)),
    };

    int totalFiles = 0;
    for (const QString& d : dirsToClean) {
        if (QDir(d).exists()) {
            const int removed = removeDirContentsCount(d);
            totalFiles += removed;
            emit outputLine(tr("Cleaned %1 (%2 file(s))").arg(QDir::toNativeSeparators(d)).arg(removed));
        }
    }

    emit outputLine(tr("Clean completed (%1 file(s) removed).").arg(totalFiles));
    emit statusChanged(tr("Clean Completed"));
    emit finished(true, 0, tr("Clean completed."));
    return true;
}

void ToolchainRunner::drainProcessStream(QProcess* proc, bool isStderr) {
    if (!proc) {
        return;
    }
    QByteArray& buf = isStderr ? m_stderrPending : m_stdoutPending;
    buf.append(isStderr ? proc->readAllStandardError() : proc->readAllStandardOutput());

    int nl = -1;
    while ((nl = buf.indexOf('\n')) >= 0) {
        QByteArray rawLine = buf.left(nl);
        buf.remove(0, nl + 1);
        if (rawLine.endsWith('\r')) {
            rawLine.chop(1);
        }
        emit outputLine(decodeOutputLine(rawLine));
    }
}

void ToolchainRunner::flushRemainingBuffers() {
    auto flushOne = [this](QByteArray& buf) {
        if (!buf.isEmpty()) {
            if (buf.endsWith('\r')) buf.chop(1);
            emit outputLine(decodeOutputLine(buf));
            buf.clear();
        }
    };
    flushOne(m_stdoutPending);
    flushOne(m_stderrPending);
}

void ToolchainRunner::terminateProcessTree(QProcess* proc) {
    if (!proc || proc->state() == QProcess::NotRunning) {
        return;
    }
    const qint64 pid = proc->processId();
#ifdef Q_OS_WIN
    if (pid > 0) {
        QProcess killer;
        killer.setStandardOutputFile(QProcess::nullDevice());
        killer.setStandardErrorFile(QProcess::nullDevice());
        killer.start(QStringLiteral("taskkill"),
                     {QStringLiteral("/PID"), QString::number(pid), QStringLiteral("/T"), QStringLiteral("/F")});
        killer.waitForFinished(3000);
    }
#else
    Q_UNUSED(pid);
#endif
    if (proc->state() != QProcess::NotRunning) {
        proc->terminate();
        if (!proc->waitForFinished(1200)) {
            proc->kill();
            proc->waitForFinished(1000);
        }
    }
}

void ToolchainRunner::finishSession(bool success, int exitCode, const QString& summary) {
    const bool wasBusy = (m_stage != Stage::Idle);
    m_stage = Stage::Idle;
    m_stopping = false;
    if (wasBusy) {
        emit busyChanged(false);
    }
    emit finished(success, exitCode, summary);
}

QString ToolchainRunner::decodeOutputLine(const QByteArray& bytes) {
    auto toUtf8 = QStringDecoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString u = toUtf8.decode(bytes);
    if (!toUtf8.hasError()) {
        return u;
    }
    return QString::fromLocal8Bit(bytes);
}

QString ToolchainRunner::formatCommandLine(const QString& exe, const QStringList& args) {
    auto quoteIfNeeded = [](const QString& s) {
        if (s.contains(QLatin1Char(' ')) && !(s.startsWith(QLatin1Char('"')) && s.endsWith(QLatin1Char('"')))) {
            return QStringLiteral("\"%1\"").arg(s);
        }
        return s;
    };
    QStringList parts;
    parts.append(quoteIfNeeded(exe));
    for (const QString& a : args) {
        parts.append(quoteIfNeeded(a));
    }
    return parts.join(QLatin1Char(' '));
}

bool ToolchainRunner::copyDirectoryContents(const QString& srcDir, const QString& dstDir, QString* errorOut) {
    QDir src(srcDir);
    if (!src.exists()) {
        if (errorOut) *errorOut = QStringLiteral("Source directory does not exist: %1").arg(srcDir);
        return false;
    }
    QDir().mkpath(dstDir);
    const QFileInfoList entries = src.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot);
    for (const QFileInfo& e : entries) {
        const QString target = QDir(dstDir).filePath(e.fileName());
        if (e.isDir()) {
            if (!copyDirectoryContents(e.absoluteFilePath(), target, errorOut)) {
                return false;
            }
        } else {
            if (QFile::exists(target)) {
                QFile::remove(target);
            }
            if (!QFile::copy(e.absoluteFilePath(), target)) {
                if (errorOut) {
                    *errorOut = QStringLiteral("Failed to copy %1 -> %2").arg(e.absoluteFilePath(), target);
                }
                return false;
            }
        }
    }
    return true;
}

} // namespace gmide

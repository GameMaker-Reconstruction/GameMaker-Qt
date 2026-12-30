#include "core/ToolchainRunner.h"
#include "core/Gm8ExtensionManager.h"
#include "compiler/CompilerDriver.h"
#include "formats/FontAtlasBaker.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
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
    // Wait cleanly for any cancelled background compile thread while pumping events
    // so GUI-thread font bake dispatches (if any) cannot deadlock on shutdown.
    for (const auto& t : m_compileThreads) {
        while (t && t->isRunning()) {
            QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 10);
            t->wait(10);
        }
    }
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

QString ToolchainRunner::resolveGmsRunner(const AppSettings& settings, const QString& compilerPath) {
    const QString configured = settings.gmsRunnerPath.trimmed();
    if (!configured.isEmpty() && QFileInfo::exists(configured)) {
        return QDir::toNativeSeparators(QFileInfo(configured).absoluteFilePath());
    }
    QStringList searchDirs;
    searchDirs << Gm8ExtensionManager::ideGmsRuntimeDir();
    if (!compilerPath.isEmpty()) {
        searchDirs << QFileInfo(compilerPath).absolutePath();
    }
    searchDirs << QCoreApplication::applicationDirPath();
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
    const QString runner = settings.gmsRunnerPath.trimmed();
    if (!runner.isEmpty()) {
        searchDirs << QFileInfo(runner).absolutePath();
    }
    searchDirs << Gm8ExtensionManager::ideGmsRuntimeDir();
    if (!compilerPath.isEmpty()) {
        searchDirs << QFileInfo(compilerPath).absolutePath();
    }
    searchDirs << QCoreApplication::applicationDirPath();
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

QString ToolchainRunner::resolveGm8RunnerDataPath(const AppSettings& settings) {
    const QString p = settings.gm8RunnerPath.trimmed();
    if (p.isEmpty()) {
        return {};
    }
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

    if (!request.projectSnapshot && (request.projectPath.isEmpty() || !QFileInfo::exists(request.projectPath))) {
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

namespace {

void applyExtraCompilerArgs(const QString& rawExtra, compiler::CompileOptions& opts) {
    if (rawExtra.trimmed().isEmpty()) {
        return;
    }
    for (const QString& a : ToolchainRunner::splitCommandArgs(rawExtra)) {
        if (a == QStringLiteral("/v") || a == QStringLiteral("-v") || a == QStringLiteral("--verbose")) {
            opts.verbose = true;
            continue;
        }
        if (a == QStringLiteral("/dbg") || a == QStringLiteral("--dbg") || a == QStringLiteral("--debug")) {
            opts.debugMode = true;
            continue;
        }
        if (a == QStringLiteral("/nofs") || a == QStringLiteral("--nofs")) {
            opts.noFullscreen = true;
            continue;
        }
        const int eq = a.indexOf(QLatin1Char('='));
        if (eq > 0 && (a.startsWith(QLatin1Char('/')) || a.startsWith(QLatin1Char('-')))) {
            QString key = a.left(eq).toLower();
            while (key.startsWith(QLatin1Char('/')) || key.startsWith(QLatin1Char('-'))) key.remove(0, 1);
            const QString val = a.mid(eq + 1);
            if (key == QStringLiteral("tp") || key == QStringLiteral("texturepage")) opts.texturePageSize = val.toInt();
            else if (key == QStringLiteral("j") || key == QStringLiteral("jobs")) opts.maxThreads = val.toInt();
            else if (key == QStringLiteral("rd") || key == QStringLiteral("rundata")) opts.gm8RunnerDataPath = val;
            else if (key == QStringLiteral("dx") || key == QStringLiteral("dxdata")) opts.gm8DxDataPath = val;
            else if (key == QStringLiteral("enc") || key == QStringLiteral("encoding")) opts.gmkLegacyEncoding = val;
            else if (key == QStringLiteral("sh") || key == QStringLiteral("shortcircuit")) {
                opts.shortCircuit = (val.toLower() != QStringLiteral("false") && val != QStringLiteral("0"));
            }
        }
    }
}

} // namespace

void ToolchainRunner::startGmsBuild() {
    m_resolvedCompiler = resolveBuiltInCompiler();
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

    const GmsTargetSpec spec = targetSpecForName(m_activeRequest.targetName);
    const QString cfgName = m_activeRequest.configName.isEmpty() ? QStringLiteral("Default") : m_activeRequest.configName;
    int mv = 1, iv = 0, rv = 0, bv = 0;
    parseVersionQuad(m_activeRequest.versionString, mv, iv, rv, bv);

    compiler::CompileOptions compileOpts;
    compileOpts.projectPath = m_activeRequest.projectPath;
    compileOpts.outputDir = m_buildOutputDir;
    compileOpts.cacheDir = m_buildCacheDir;
    compileOpts.gameName = gameName;
    compileOpts.configName = cfgName;
    compileOpts.targetMachine = spec.machine;
    compileOpts.targetMask = spec.targetMask;
    compileOpts.texturePageSize = qMax(256, m_activeRequest.texturePageSize);
    compileOpts.maxThreads = qBound(1, m_activeRequest.settings.maxParallelJobs, 32);
    compileOpts.debugMode = (m_activeRequest.mode == BuildMode::Debug);
    compileOpts.verbose = m_activeRequest.settings.verboseCompileCommands;
    compileOpts.noFullscreen = m_activeRequest.settings.neverLaunchFullscreen &&
                               (m_activeRequest.mode == BuildMode::Run || m_activeRequest.mode == BuildMode::Debug);
    compileOpts.shortCircuit = m_activeRequest.shortCircuit;
    compileOpts.debuggerPort = qBound(1024, m_activeRequest.settings.debuggerPort, 65535);
    compileOpts.versionMajor = mv;
    compileOpts.versionMinor = iv;
    compileOpts.versionRelease = rv;
    compileOpts.versionBuild = bv;
    applyExtraCompilerArgs(m_activeRequest.settings.gmsExtraCompilerArgs, compileOpts);

    // Pre-bake any dirty/unbaked font atlases on the GUI thread before spawning the worker thread
    if (m_activeRequest.projectSnapshot) {
        for (int i = 0; i < m_activeRequest.projectSnapshot->fonts.slotCount(); ++i) {
            if (auto* f = m_activeRequest.projectSnapshot->fonts.atSlot(i)) {
                if (f->atlasDirty || f->atlasImage.isNull() || f->glyphs.isEmpty()) {
                    FontAtlasBaker::bake(*f);
                }
            }
        }
    }

    if (m_activeRequest.settings.showCommandsInCompile) {
        emit outputLine(tr("In-process compile (GMS 1.4): %1 [config=%2, target=%3, tp=%4]")
                            .arg(gameName, cfgName, m_activeRequest.targetName)
                            .arg(compileOpts.texturePageSize));
    }

    startInProcessCompile(compileOpts);
}

void ToolchainRunner::startGm8Build() {
    m_resolvedCompiler = resolveBuiltInCompiler();
    m_resolvedRunner = m_activeRequest.settings.gm8RunnerPath.trimmed();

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
    QDir().mkpath(QFileInfo(m_buildOutputDir).absolutePath());
    QDir().mkpath(m_buildCacheDir);

    if (QFile::exists(m_buildOutputDir)) {
        QFile::remove(m_buildOutputDir);
    }

    compiler::CompileOptions compileOpts;
    compileOpts.projectPath = m_activeRequest.projectPath;
    compileOpts.outputDir = m_buildOutputDir;
    compileOpts.cacheDir = m_buildCacheDir;
    compileOpts.gameName = gameName;
    compileOpts.maxThreads = qBound(1, m_activeRequest.settings.maxParallelJobs, 32);
    compileOpts.gmkLegacyEncoding = m_activeRequest.settings.gmkLegacyEncoding;
    compileOpts.gm8RunnerDataPath = resolveGm8RunnerDataPath(m_activeRequest.settings);
    compileOpts.verbose = m_activeRequest.settings.verboseCompileCommands;
    compileOpts.debugMode = (m_activeRequest.mode == BuildMode::Debug);
    compileOpts.noFullscreen = m_activeRequest.settings.neverLaunchFullscreen &&
                               (m_activeRequest.mode == BuildMode::Run || m_activeRequest.mode == BuildMode::Debug);
    applyExtraCompilerArgs(m_activeRequest.settings.gm8ExtraCompilerArgs, compileOpts);

    if (m_activeRequest.settings.showCommandsInCompile) {
        emit outputLine(tr("In-process compile (%1): %2 -> %3")
                            .arg(DialectFeatureProfile::displayName(m_activeRequest.dialect),
                                 gameName,
                                 QDir::toNativeSeparators(m_buildOutputDir)));
    }

    startInProcessCompile(compileOpts);
}

void ToolchainRunner::startInProcessCompile(const compiler::CompileOptions& baseOpts) {
    m_stage = Stage::Compiling;
    emit busyChanged(true);
    emit statusChanged(tr("Compiling..."));

    const quint64 gen = ++m_buildGen;
    auto cancelFlag = std::make_shared<std::atomic<bool>>(false);
    m_cancelFlag = cancelFlag;

    QPointer<ToolchainRunner> self(this);
    compiler::CompileOptions opts = baseOpts;
    opts.cancelRequested = cancelFlag.get();
    opts.onLog = [self, gen](const QString& line) {
        if (!self) return;
        QMetaObject::invokeMethod(self, [self, gen, line]() {
            if (self && self->m_buildGen == gen) {
                emit self->outputLine(line);
            }
        }, Qt::QueuedConnection);
    };

    const std::shared_ptr<Project> snapshot = m_activeRequest.projectSnapshot;

    // Prune finished thread pointers
    m_compileThreads.erase(
        std::remove_if(m_compileThreads.begin(), m_compileThreads.end(),
                       [](const QPointer<QThread>& t) { return t.isNull() || t->isFinished(); }),
        m_compileThreads.end());

    QThread* thread = QThread::create([self, gen, snapshot, opts, cancelFlag]() {
        compiler::CompileResult res;
        if (snapshot) {
            res = compiler::CompilerDriver::compileProject(*snapshot, opts);
        } else {
            res = compiler::CompilerDriver::compileProjectFile(opts);
        }
        if (self) {
            QMetaObject::invokeMethod(self, [self, gen, res = std::move(res)]() {
                if (self) {
                    self->onInProcessCompileFinished(gen, res);
                }
            }, Qt::QueuedConnection);
        }
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    m_compileThreads.append(thread);
    thread->start();
}

void ToolchainRunner::onInProcessCompileFinished(quint64 generation, const compiler::CompileResult& result) {
    if (generation != m_buildGen) {
        return; // Stale callback from a stopped/superseded build
    }
    m_cancelFlag.reset();

    if (m_stopping) {
        finishSession(false, -1, tr("Build stopped by user."));
        return;
    }

    for (const auto& diag : result.diagnostics) {
        const QString sev = (diag.severity == compiler::DiagnosticSeverity::Error)
                                ? QStringLiteral("ERROR")
                                : (diag.severity == compiler::DiagnosticSeverity::Warning
                                       ? QStringLiteral("WARNING")
                                       : QStringLiteral("INFO"));
        if (!diag.resourceName.isEmpty()) {
            emit outputLine(QStringLiteral("%1 [%2:%3:%4]: %5")
                                .arg(sev, diag.resourceName)
                                .arg(diag.line)
                                .arg(diag.column)
                                .arg(diag.message));
        } else {
            emit outputLine(QStringLiteral("%1: %2").arg(sev, diag.message));
        }
    }

    if (!result.ok) {
        emit outputLine(tr("Compile failed (%1 ms).").arg(result.elapsedMs));
        emit statusChanged(tr("Build Failed"));
        finishSession(false, 1, tr("Compile failed."));
        return;
    }

    if (m_activeRequest.dialect != ProjectDialect::GMS14) {
        const bool builtExeExists = QFileInfo::exists(m_buildOutputDir) && QFileInfo(m_buildOutputDir).isFile();

        if (m_activeRequest.mode == BuildMode::CreateExecutable) {
            if (builtExeExists) {
                emit outputLine(tr("Created executable: %1 (%2 bytes)")
                                    .arg(QDir::toNativeSeparators(m_buildOutputDir))
                                    .arg(QFileInfo(m_buildOutputDir).size()));
                emit statusChanged(tr("Build Succeeded"));
                finishSession(true, 0, tr("Export completed successfully."));
            } else {
                emit outputLine(tr("GM 8.x build finished (no output file verified at %1).")
                                    .arg(QDir::toNativeSeparators(m_buildOutputDir)));
                emit statusChanged(tr("Done"));
                finishSession(true, 0, tr("GM 8.x build completed."));
            }
            return;
        }

        if (builtExeExists) {
            const QString execProgram = m_buildOutputDir;
            const QStringList runArgs;
            if (m_activeRequest.settings.showCommandsInCompile) {
                emit outputLine(formatCommandLine(execProgram, runArgs));
            }
            m_stage = Stage::Running;
            emit statusChanged(m_activeRequest.mode == BuildMode::Debug ? tr("Debugging...") : tr("Running..."));
            m_runnerProc = new QProcess(this);
            // Match official GM 8.0/8.1/8.2 IDE (sub_6D8984): run temp exe with working directory
            // set to the project's folder so relative external data paths (e.g. data/) resolve cleanly.
            QString runWorkDir;
            if (!m_activeRequest.projectPath.isEmpty()) {
                const QString projDir = QFileInfo(m_activeRequest.projectPath).absolutePath();
                if (QDir(projDir).exists()) {
                    runWorkDir = projDir;
                }
            }
            if (runWorkDir.isEmpty()) {
                runWorkDir = QFileInfo(m_buildOutputDir).absolutePath();
            }
            m_runnerProc->setWorkingDirectory(runWorkDir);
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
        emit outputLine(tr("GM 8.x build completed successfully."));
        emit statusChanged(tr("Done"));
        finishSession(true, 0, tr("GM 8.x build completed successfully."));
        return;
    }

    // --- GMS 1.4 post-compile step ---
    if (m_activeRequest.mode == BuildMode::CreateExecutable) {
        packageGmsExecutable();
    } else {
        launchGmsRunner();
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
                               "Configure it under File -> Preferences -> Runtime.");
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
    if (!isBusy() && !m_runnerProc && !m_debuggerProc) {
        return;
    }
    m_stopping = true;
    ++m_buildGen;
    if (m_cancelFlag) {
        m_cancelFlag->store(true, std::memory_order_relaxed);
        m_cancelFlag.reset();
    }
    emit outputLine(tr("Stopping active build/run process..."));

    auto stopAndRelease = [this](QProcess*& proc) {
        if (!proc) return;
        QProcess* p = proc;
        proc = nullptr;
        p->disconnect(this);
        terminateProcessTree(p);
        p->deleteLater();
    };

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

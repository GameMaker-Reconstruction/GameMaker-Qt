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
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStringConverter>

namespace gmide {

namespace {

struct GmsTargetSpec {
    QString machine;            // /m=... ("win", "mac", "ubuntu")
    QString runtimeSubdir;      // runtime/gms/<subdir> ("windows", "macos", "linux")
    QString dataExt;            // ".win", ".ios", ".unx"
    QString standaloneDataName; // "data.win", "game.ios", "game.unx"
    qint64 targetMask = 64;
    bool isYyc = false;
    bool isHostRunnable = false;
};

GmsTargetSpec targetSpecForName(const QString& targetName) {
    const QString t = targetName.trimmed().toLower();
#if defined(Q_OS_WIN)
    constexpr bool kWinHost = true;
    constexpr bool kMacHost = false;
    constexpr bool kLinuxHost = false;
#elif defined(Q_OS_MACOS)
    constexpr bool kWinHost = false;
    constexpr bool kMacHost = true;
    constexpr bool kLinuxHost = false;
#else
    constexpr bool kWinHost = false;
    constexpr bool kMacHost = false;
    constexpr bool kLinuxHost = true;
#endif
    if (t.contains(QStringLiteral("mac")) || t.contains(QStringLiteral("osx"))) {
        return {QStringLiteral("mac"), QStringLiteral("macos"), QStringLiteral(".ios"),
                QStringLiteral("game.ios"), 2, false, kMacHost};
    }
    if (t.contains(QStringLiteral("linux")) || t.contains(QStringLiteral("ubuntu"))) {
        return {QStringLiteral("ubuntu"), QStringLiteral("linux"), QStringLiteral(".unx"),
                QStringLiteral("game.unx"), 128, false, kLinuxHost};
    }
    return {QStringLiteral("win"), QStringLiteral("windows"), QStringLiteral(".win"),
            QStringLiteral("data.win"), 64, false, kWinHost};
}

void ensureExecutablePermissions(const QString& filePath) {
#ifndef Q_OS_WIN
    QFile f(filePath);
    if (f.exists()) {
        f.setPermissions(f.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther);
    }
#else
    Q_UNUSED(filePath);
#endif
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
    return resolveGmsRunnerForTarget(settings, compilerPath, Gm8ExtensionManager::hostPlatformName());
}

QString ToolchainRunner::resolveGmsRunnerForTarget(const AppSettings& settings,
                                                   const QString& compilerPath,
                                                   const QString& targetPlatformDir) {
    const QString plat = targetPlatformDir.trimmed().toLower();
    const bool isHostTarget = (plat == Gm8ExtensionManager::hostPlatformName());
    if (isHostTarget) {
        const QString configured = settings.gmsRunnerPath.trimmed();
        if (!configured.isEmpty() && QFileInfo::exists(configured)) {
            return QDir::toNativeSeparators(QFileInfo(configured).absoluteFilePath());
        }
    }

    const QString appDir = QCoreApplication::applicationDirPath();
    QStringList searchDirs;
    searchDirs << QDir(appDir).filePath(QStringLiteral("runtime/gms/%1").arg(plat));
    searchDirs << QDir(appDir).filePath(QStringLiteral("../Resources/runtime/gms/%1").arg(plat));
    searchDirs << QDir(appDir).filePath(QStringLiteral("../runtime/gms/%1").arg(plat));
    searchDirs << QDir(QDir::currentPath()).filePath(QStringLiteral("runtime/gms/%1").arg(plat));
    if (isHostTarget) {
        searchDirs << Gm8ExtensionManager::ideGmsRuntimeDir();
        searchDirs << QDir(appDir).filePath(QStringLiteral("runtime/gms"));
        if (!compilerPath.isEmpty()) {
            searchDirs << QFileInfo(compilerPath).absolutePath();
        }
        searchDirs << appDir;
    }

    QStringList candidates;
    if (plat == QStringLiteral("windows")) {
        candidates = {QStringLiteral("Runner.exe")};
    } else if (plat == QStringLiteral("macos")) {
        candidates = {
            QStringLiteral("YoYoRunner.app/Contents/MacOS/Mac_Runner"),
            QStringLiteral("YoYo Runner.app/Contents/MacOS/Mac_Runner"),
            QStringLiteral("Mac_Runner"),
            QStringLiteral("runner"),
        };
    } else {
        candidates = {QStringLiteral("runner"), QStringLiteral("Runner")};
    }

    for (const QString& dirPath : searchDirs) {
        if (dirPath.isEmpty()) continue;
        const QDir dir(dirPath);
        for (const QString& name : candidates) {
            const QString cand = dir.filePath(name);
            if (QFileInfo::exists(cand)) {
                return QDir::toNativeSeparators(QFileInfo(cand).absoluteFilePath());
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
    const GmsTargetSpec spec = targetSpecForName(m_activeRequest.targetName);
    m_resolvedCompiler = resolveBuiltInCompiler();
    m_resolvedRunner = resolveGmsRunnerForTarget(m_activeRequest.settings, m_resolvedCompiler, spec.runtimeSubdir);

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

    // Purge any stale .yydebug files left over from prior Debug (F6) runs so Runner.exe
    // never auto-loads mismatched debug symbols on a subsequent Run (F5) or Export build.
    {
        QDir outDirObj(m_buildOutputDir);
        for (const QString& dbgName : outDirObj.entryList({QStringLiteral("*.yydebug")}, QDir::Files)) {
            outDirObj.remove(dbgName);
        }
    }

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
#ifdef Q_OS_WIN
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
#else
            emit outputLine(tr("Compiled GM 8.x Windows executable: %1")
                                .arg(QDir::toNativeSeparators(m_buildOutputDir)));
            emit outputLine(tr("Note: Direct execution of GM 8.x Win32 executables is only supported on Windows. "
                               "Use File -> Create Application to export the .exe."));
            emit statusChanged(tr("Compile Succeeded"));
            finishSession(true, 0, tr("GM 8.x Windows executable compiled."));
            return;
#endif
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
    if (!spec.isHostRunnable) {
        emit outputLine(tr("Compiled assets for target '%1' in: %2")
                            .arg(m_activeRequest.targetName, QDir::toNativeSeparators(m_buildOutputDir)));
        emit outputLine(tr("Note: Direct execution for '%1' is only supported on native %1 hosts. "
                           "Use File -> Create Application to export.")
                            .arg(m_activeRequest.targetName));
        emit statusChanged(tr("Compile Succeeded"));
        finishSession(true, 0, tr("Compiled assets for %1.").arg(m_activeRequest.targetName));
        return;
    }

    if (m_resolvedRunner.isEmpty() || !QFileInfo::exists(m_resolvedRunner)) {
        const QString msg = tr("GMS Runner executable for '%1' was not found. "
                               "Configure it under File -> Preferences -> Runtime.")
                                .arg(m_activeRequest.targetName);
        emit outputLine(msg);
        emit statusChanged(tr("Runner Missing"));
        emit toolchainMissing(ProjectDialect::GMS14, msg);
        finishSession(false, -1, msg);
        return;
    }

    const QString gameName = sanitizeGameName(m_activeRequest.projectName);
    QString dataFile = QDir(m_buildOutputDir).filePath(gameName + spec.dataExt);
    if (!QFileInfo::exists(dataFile)) {
        const QString stdFile = QDir(m_buildOutputDir).filePath(spec.standaloneDataName);
        if (QFileInfo::exists(stdFile)) {
            dataFile = stdFile;
        } else {
            const QStringList matches = QDir(m_buildOutputDir).entryList(
                {QStringLiteral("*") + spec.dataExt, QStringLiteral("*.win"), QStringLiteral("*.unx"), QStringLiteral("*.ios")},
                QDir::Files);
            if (!matches.isEmpty()) {
                dataFile = QDir(m_buildOutputDir).filePath(matches.first());
            }
        }
    }

    if (!QFileInfo::exists(dataFile)) {
        const QString msg = tr("Compile succeeded, but no %1 game data file was found in: %2")
                                .arg(spec.dataExt, QDir::toNativeSeparators(m_buildOutputDir));
        emit outputLine(msg);
        emit statusChanged(tr("Build Failed"));
        finishSession(false, -1, msg);
        return;
    }

    ensureExecutablePermissions(m_resolvedRunner);

    const int dbgPort = qBound(1024, m_activeRequest.settings.debuggerPort, 65535);
    QString runProgram = m_resolvedRunner;
    QString runWorkDir = m_buildOutputDir;
    QStringList runArgs;
    QProcessEnvironment runEnv = QProcessEnvironment::systemEnvironment();

    if (spec.machine == QStringLiteral("ubuntu")) {
        // YoYo Games Linux Runner V1.3 ignores external -game paths and always loads
        // <exeDir>/assets/game.unx and <exeDir>/assets/options.ini relative to /proc/self/exe.
        const QString runDir = QDir(m_buildTempDir).filePath(QStringLiteral("run"));
        const QString assetsDir = QDir(runDir).filePath(QStringLiteral("assets"));
        QDir(assetsDir).removeRecursively();
        QDir().mkpath(assetsDir);

        QString copyErr;
        if (!copyDirectoryContents(m_buildOutputDir, assetsDir, &copyErr)) {
            const QString msg = tr("Failed to stage Linux runner assets: %1").arg(copyErr);
            emit outputLine(msg);
            emit statusChanged(tr("Run Failed"));
            finishSession(false, -1, msg);
            return;
        }

        const QString stagedData = QDir(assetsDir).filePath(QFileInfo(dataFile).fileName());
        const QString stdUnx = QDir(assetsDir).filePath(spec.standaloneDataName);
        if (QFileInfo::exists(stagedData) && stagedData != stdUnx) {
            if (QFile::exists(stdUnx)) QFile::remove(stdUnx);
            QFile::rename(stagedData, stdUnx);
        }

        const QString stagedRunner = QDir(runDir).filePath(QStringLiteral("runner"));
        const QFileInfo srcRunnerInfo(m_resolvedRunner);
        const QFileInfo dstRunnerInfo(stagedRunner);
        const bool needCopyRunner = !dstRunnerInfo.exists() ||
                                    dstRunnerInfo.size() != srcRunnerInfo.size() ||
                                    dstRunnerInfo.lastModified() < srcRunnerInfo.lastModified();
        if (needCopyRunner) {
            if (QFile::exists(stagedRunner)) QFile::remove(stagedRunner);
            if (!QFile::copy(m_resolvedRunner, stagedRunner)) {
                const QString msg = tr("Failed to stage Linux runner binary to: %1")
                                        .arg(QDir::toNativeSeparators(stagedRunner));
                emit outputLine(msg);
                emit statusChanged(tr("Run Failed"));
                finishSession(false, -1, msg);
                return;
            }
        }
        ensureExecutablePermissions(stagedRunner);

        // Prepend bundled Linux compatibility libraries (e.g. libssl.so.1.0.0 / libcrypto.so.1.0.0)
        // when present beside the runner executable.
        const QString runnerLibDir = QDir(srcRunnerInfo.absolutePath()).filePath(QStringLiteral("lib"));
        if (QDir(runnerLibDir).exists()) {
            const QString existingLd = runEnv.value(QStringLiteral("LD_LIBRARY_PATH"));
            runEnv.insert(QStringLiteral("LD_LIBRARY_PATH"),
                          existingLd.isEmpty() ? runnerLibDir : (runnerLibDir + QLatin1Char(':') + existingLd));
        }

        runProgram = stagedRunner;
        runWorkDir = runDir;
        if (m_activeRequest.mode == BuildMode::Debug) {
            runArgs << QStringLiteral("-debug");
        }
    } else {
        runArgs << QStringLiteral("-game") << QDir::toNativeSeparators(dataFile);
        if (m_activeRequest.mode == BuildMode::Debug) {
            runArgs << QStringLiteral("-debug");
        }
    }

    if (m_activeRequest.settings.showCommandsInCompile) {
        emit outputLine(formatCommandLine(runProgram, runArgs));
    }

    m_stage = Stage::Running;
    emit statusChanged(m_activeRequest.mode == BuildMode::Debug ? tr("Debugging...") : tr("Running..."));

    m_runnerProc = new QProcess(this);
    m_runnerProc->setProcessEnvironment(runEnv);
    m_runnerProc->setWorkingDirectory(runWorkDir);
    m_runnerProc->setProgram(runProgram);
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

    if (m_activeRequest.mode == BuildMode::Debug) {
        // Locate <gameName>.yydebug generated alongside data file
        QString yydebugFile = QFileInfo(dataFile).dir().filePath(
            QFileInfo(dataFile).completeBaseName() + QStringLiteral(".yydebug"));
        if (!QFileInfo::exists(yydebugFile)) {
            const QStringList dbgs = QDir(m_buildOutputDir).entryList({QStringLiteral("*.yydebug")}, QDir::Files);
            if (!dbgs.isEmpty()) {
                yydebugFile = QDir(m_buildOutputDir).filePath(dbgs.first());
            }
        }

        emit outputLine(tr("Attaching built-in GameMaker: Studio Debugger on 127.0.0.1:%1...").arg(dbgPort));
        emit debugSessionReady(QStringLiteral("127.0.0.1"), dbgPort, yydebugFile, gameName);
    }
}

void ToolchainRunner::packageGmsExecutable() {
    const QString destPath = m_activeRequest.outputTargetPath;
    if (destPath.isEmpty()) {
        emit outputLine(tr("Compiled assets ready in: %1").arg(QDir::toNativeSeparators(m_buildOutputDir)));
        emit statusChanged(tr("Build Succeeded"));
        finishSession(true, 0, tr("Export finished."));
        return;
    }

    const GmsTargetSpec spec = targetSpecForName(m_activeRequest.targetName);
    const QString gameName = sanitizeGameName(m_activeRequest.projectName);
    const QFileInfo destInfo(destPath);

    auto normalizeDataFile = [&](const QString& dirPath) -> bool {
        const QString named = QDir(dirPath).filePath(gameName + spec.dataExt);
        const QString stdFile = QDir(dirPath).filePath(spec.standaloneDataName);
        if (QFileInfo::exists(named) && named != stdFile) {
            if (QFile::exists(stdFile)) QFile::remove(stdFile);
            QFile::rename(named, stdFile);
        } else if (!QFileInfo::exists(stdFile)) {
            const QStringList found = QDir(dirPath).entryList({QStringLiteral("*") + spec.dataExt}, QDir::Files);
            if (!found.isEmpty()) {
                QFile::rename(QDir(dirPath).filePath(found.first()), stdFile);
            }
        }
        return QFileInfo::exists(stdFile);
    };

    // --- 1. Windows target export (.exe + data.win + d3dx9_43.dll) ---
    if (spec.machine == QStringLiteral("win")) {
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
                const QString msg = tr("Cannot create Windows executable: Runner.exe not found in runtime/gms/windows/.");
                emit outputLine(msg);
                emit statusChanged(tr("Export Failed"));
                finishSession(false, -1, msg);
                return;
            }
            if (QFile::exists(destPath)) QFile::remove(destPath);
            if (!QFile::copy(m_resolvedRunner, destPath)) {
                const QString msg = tr("Failed to copy Runner executable to: %1").arg(QDir::toNativeSeparators(destPath));
                emit outputLine(msg);
                emit statusChanged(tr("Export Failed"));
                finishSession(false, -1, msg);
                return;
            }
            const QString d3dxSrc = QDir(QFileInfo(m_resolvedRunner).absolutePath()).filePath(QStringLiteral("d3dx9_43.dll"));
            const QString d3dxDst = QDir(targetDir).filePath(QStringLiteral("d3dx9_43.dll"));
            if (QFileInfo::exists(d3dxSrc) && !QFileInfo::exists(d3dxDst)) {
                QFile::copy(d3dxSrc, d3dxDst);
            }
            if (!normalizeDataFile(targetDir)) {
                const QString msg = tr("Compiler succeeded, but no .win data package was produced in: %1")
                                        .arg(QDir::toNativeSeparators(targetDir));
                emit outputLine(msg);
                emit statusChanged(tr("Export Failed"));
                finishSession(false, -1, msg);
                return;
            }
            emit outputLine(tr("Created Windows executable package: %1").arg(QDir::toNativeSeparators(destPath)));
        } else {
            emit outputLine(tr("Exported build folder: %1").arg(QDir::toNativeSeparators(targetDir)));
        }
    }
    // --- 2. Ubuntu (Linux) target export (<gameName> ELF + assets/game.unx) ---
    else if (spec.machine == QStringLiteral("ubuntu")) {
        const QString targetDir = destPath;
        const QString assetsDir = QDir(targetDir).filePath(QStringLiteral("assets"));
        QDir().mkpath(assetsDir);

        QString copyErr;
        if (!copyDirectoryContents(m_buildOutputDir, assetsDir, &copyErr)) {
            emit outputLine(tr("Error copying Linux assets: %1").arg(copyErr));
            emit statusChanged(tr("Export Failed"));
            finishSession(false, -1, copyErr);
            return;
        }
        if (!normalizeDataFile(assetsDir)) {
            const QString msg = tr("Compiler succeeded, but no .unx data package was produced in: %1")
                                    .arg(QDir::toNativeSeparators(assetsDir));
            emit outputLine(msg);
            emit statusChanged(tr("Export Failed"));
            finishSession(false, -1, msg);
            return;
        }
        if (!m_resolvedRunner.isEmpty() && QFileInfo::exists(m_resolvedRunner)) {
            const QString runnerDst = QDir(targetDir).filePath(gameName);
            if (QFile::exists(runnerDst)) QFile::remove(runnerDst);
            if (!QFile::copy(m_resolvedRunner, runnerDst)) {
                const QString msg = tr("Failed to copy Linux runner to: %1").arg(QDir::toNativeSeparators(runnerDst));
                emit outputLine(msg);
                emit statusChanged(tr("Export Failed"));
                finishSession(false, -1, msg);
                return;
            }
            ensureExecutablePermissions(runnerDst);
            const QString runnerLibSrc = QDir(QFileInfo(m_resolvedRunner).absolutePath()).filePath(QStringLiteral("lib"));
            bool copiedLib = false;
            if (QDir(runnerLibSrc).exists()) {
                copiedLib = copyDirectoryContents(runnerLibSrc, QDir(targetDir).filePath(QStringLiteral("lib")), nullptr);
            }
            if (copiedLib) {
                emit outputLine(tr("Created Linux package: %1 (with assets/game.unx and lib/; launch via LD_LIBRARY_PATH=./lib ./%2)")
                                    .arg(QDir::toNativeSeparators(runnerDst), gameName));
            } else {
                emit outputLine(tr("Created Linux package: %1 (with assets/game.unx)")
                                    .arg(QDir::toNativeSeparators(runnerDst)));
            }
        } else {
            emit outputLine(tr("Exported Linux assets to %1 (Linux runner not found in runtime/gms/linux/).")
                                .arg(QDir::toNativeSeparators(assetsDir)));
        }
    }
    // --- 3. Mac OS X target export (<gameName>.app bundle + Contents/Resources/game.ios) ---
    else if (spec.machine == QStringLiteral("mac")) {
        QString appDst = destPath;
        if (!appDst.endsWith(QStringLiteral(".app"), Qt::CaseInsensitive)) {
            appDst = QDir(destPath).filePath(gameName + QStringLiteral(".app"));
        }

        // Locate YoYoRunner.app template directory from m_resolvedRunner (.../YoYoRunner.app/Contents/MacOS/Mac_Runner)
        QString templateAppDir;
        if (!m_resolvedRunner.isEmpty()) {
            QDir d(QFileInfo(m_resolvedRunner).absolutePath());
            for (int up = 0; up < 3; ++up) {
                if (d.dirName().endsWith(QStringLiteral(".app"), Qt::CaseInsensitive)) {
                    templateAppDir = d.absolutePath();
                    break;
                }
                if (!d.cdUp()) break;
            }
        }

        QString copyErr;
        if (!templateAppDir.isEmpty() && QDir(templateAppDir).exists()) {
            QDir().mkpath(appDst);
            if (!copyDirectoryContents(templateAppDir, appDst, &copyErr)) {
                emit outputLine(tr("Error copying macOS runner bundle: %1").arg(copyErr));
                emit statusChanged(tr("Export Failed"));
                finishSession(false, -1, copyErr);
                return;
            }
            const QString resDir = QDir(appDst).filePath(QStringLiteral("Contents/Resources"));
            QDir().mkpath(resDir);
            if (!copyDirectoryContents(m_buildOutputDir, resDir, &copyErr)) {
                emit outputLine(tr("Error copying macOS game assets: %1").arg(copyErr));
                emit statusChanged(tr("Export Failed"));
                finishSession(false, -1, copyErr);
                return;
            }
            if (!normalizeDataFile(resDir)) {
                const QString msg = tr("Compiler succeeded, but no .ios data package was produced in: %1")
                                        .arg(QDir::toNativeSeparators(resDir));
                emit outputLine(msg);
                emit statusChanged(tr("Export Failed"));
                finishSession(false, -1, msg);
                return;
            }
            ensureExecutablePermissions(QDir(appDst).filePath(QStringLiteral("Contents/MacOS/Mac_Runner")));
            emit outputLine(tr("Created macOS application bundle: %1").arg(QDir::toNativeSeparators(appDst)));
        } else {
            QDir().mkpath(destPath);
            if (!copyDirectoryContents(m_buildOutputDir, destPath, &copyErr)) {
                emit outputLine(tr("Error copying macOS game assets: %1").arg(copyErr));
                emit statusChanged(tr("Export Failed"));
                finishSession(false, -1, copyErr);
                return;
            }
            normalizeDataFile(destPath);
            emit outputLine(tr("Exported macOS assets to %1 (YoYoRunner.app not found in runtime/gms/macos/).")
                                .arg(QDir::toNativeSeparators(destPath)));
        }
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
    if (m_activeRequest.mode == BuildMode::Debug) {
        emit debugSessionEnded();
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
    if (!isBusy() && !m_runnerProc) {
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
    if (m_activeRequest.mode == BuildMode::Debug) {
        emit debugSessionEnded();
    }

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

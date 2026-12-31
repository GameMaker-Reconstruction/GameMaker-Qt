#pragma once

#include "compiler/CompilerTypes.h"
#include "core/AppSettings.h"
#include "core/ProjectDialect.h"
#include "core/ProjectModel.h"

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QThread>
#include <QVector>
#include <atomic>
#include <memory>

namespace gmide {

enum class BuildMode {
    Run,
    Debug,
    CreateExecutable,
    Clean
};

enum class WindowsPackageFormat {
    SingleExecutable, // GMS 1.4 IExpress self-extracting single runtime executable (*.exe)
    CompressedZip,    // Compressed Applications zip (*.zip)
    LooseExecutable   // Unpacked Windows runtime folder (<game>.exe + data.win + DLLs)
};

struct BuildRequest {
    ProjectDialect dialect = ProjectDialect::GMS14;
    BuildMode mode = BuildMode::Run;
    WindowsPackageFormat windowsPackageFormat = WindowsPackageFormat::SingleExecutable;
    QString projectPath;        // On-disk saved or staged project path
    QString projectName;        // Sanitized game/project identifier
    QString targetName;         // Toolbar Target combo text ("Windows", "Windows (YYC)", "Ubuntu (Linux)", etc.)
    QString configName;         // Active GMS configuration ("Default", etc.)
    QString outputTargetPath;   // Destination path chosen for CreateExecutable
    QString versionString;      // e.g. "1.0.0.0"
    int texturePageSize = 2048; // From active GMS config
    bool shortCircuit = true;   // From option_shortcircuit
    AppSettings settings;
    // Optional in-memory Project snapshot (with uncommitted editor overlays applied).
    // When provided, compilation runs directly in-process on a background thread without re-reading disk.
    std::shared_ptr<Project> projectSnapshot;
};

// Cross-platform built-in compiler (gm-compiler) & runtime orchestrator for GMS 1.4 and GM 8.0/8.1/8.2.
// Streams compiler/runner stdout & stderr live into CompileForm and manages compile -> run/debug lifecycles.
class ToolchainRunner : public QObject {
    Q_OBJECT
public:
    explicit ToolchainRunner(QObject* parent = nullptr);
    ~ToolchainRunner() override;

    bool isBusy() const;
    BuildMode activeMode() const { return m_activeRequest.mode; }

    bool start(const BuildRequest& request);
    void stop();
    bool cleanCache(const BuildRequest& request);

    // Built-in compiler & runtime path / argument helpers
    static QString resolveBuiltInCompiler();
    static QString resolveGmsRunner(const AppSettings& settings, const QString& compilerPath);
    static QString resolveGmsRunnerForTarget(const AppSettings& settings,
                                             const QString& compilerPath,
                                             const QString& targetPlatformDir);
    static QString resolveGm8RunnerDataPath(const AppSettings& settings);
    static QString sanitizeGameName(const QString& rawName);
    static QStringList splitCommandArgs(const QString& raw);
    static QStringList buildGmsCompilerArgs(const BuildRequest& req,
                                            const QString& tempDir,
                                            const QString& cacheDir,
                                            const QString& outDir,
                                            const QString& compilerDir);

signals:
    void outputLine(const QString& line);
    void statusChanged(const QString& status);
    void busyChanged(bool busy);
    void finished(bool success, int exitCode, const QString& summary);
    void toolchainMissing(ProjectDialect dialect, const QString& detail);
    void debugSessionReady(const QString& host, int port, const QString& yydebugPath, const QString& projectName);
    void debugSessionEnded();

private:
    enum class Stage {
        Idle,
        Compiling,
        Running
    };

    void startGmsBuild();
    void startGm8Build();
    void startInProcessCompile(const compiler::CompileOptions& compileOpts);
    void onInProcessCompileFinished(quint64 generation, const compiler::CompileResult& result);
    void onRunnerFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void onRunnerError(QProcess::ProcessError error);

    void launchGmsRunner();
    void packageGmsExecutable();
    void drainProcessStream(QProcess* proc, bool isStderr);
    void flushRemainingBuffers();
    void terminateProcessTree(QProcess* proc);
    void finishSession(bool success, int exitCode, const QString& summary);

    static QString decodeOutputLine(const QByteArray& bytes);
    static QString formatCommandLine(const QString& exe, const QStringList& args);
    static bool copyDirectoryContents(const QString& srcDir, const QString& dstDir, QString* errorOut = nullptr);

    Stage m_stage = Stage::Idle;
    bool m_stopping = false;
    BuildRequest m_activeRequest;

    QString m_resolvedCompiler;
    QString m_resolvedRunner;
    QString m_buildTempDir;
    QString m_buildCacheDir;
    QString m_buildOutputDir;

    QProcess* m_runnerProc = nullptr;
    QVector<QPointer<QThread>> m_compileThreads;
    std::shared_ptr<std::atomic<bool>> m_cancelFlag;
    quint64 m_buildGen = 0;

    QByteArray m_stdoutPending;
    QByteArray m_stderrPending;
};

} // namespace gmide

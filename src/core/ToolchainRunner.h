#pragma once

#include "core/AppSettings.h"
#include "core/ProjectDialect.h"

#include <QByteArray>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>

namespace gmide {

enum class BuildMode {
    Run,
    Debug,
    CreateExecutable,
    Clean
};

struct BuildRequest {
    ProjectDialect dialect = ProjectDialect::GMS14;
    BuildMode mode = BuildMode::Run;
    QString projectPath;        // On-disk saved or staged project path
    QString projectName;        // Sanitized game/project identifier
    QString targetName;         // Toolbar Target combo text ("Windows", "Windows (YYC)", "Ubuntu (Linux)", etc.)
    QString configName;         // Active GMS configuration ("Default", etc.)
    QString outputTargetPath;   // Destination path chosen for CreateExecutable
    QString versionString;      // e.g. "1.0.0.0"
    int texturePageSize = 2048; // From active GMS config
    bool shortCircuit = true;   // From option_shortcircuit
    AppSettings settings;
};

// Cross-platform external compiler & runner orchestrator for GMS 1.4 and GM 8.0/8.1/8.2.
// Phase 1 invokes the user-configured original/external toolchains via QProcess, streaming
// stdout/stderr live into CompileForm and managing compiler -> runner/debugger lifecycles.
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

    // Toolchain path & argument helpers
    static QString resolveBuiltInCompiler();
    static QString resolveGmsCompiler(const AppSettings& settings);
    static QString resolveGmsRunner(const AppSettings& settings, const QString& compilerPath);
    static QString resolveGmsDebugger(const AppSettings& settings, const QString& compilerPath);
    static QString resolveGm8Compiler(ProjectDialect dialect, const AppSettings& settings);
    static QString resolveGm8RunnerDataPath(ProjectDialect dialect, const AppSettings& settings);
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

private:
    enum class Stage {
        Idle,
        Compiling,
        Running
    };

    void startGmsBuild();
    void startGm8Build();
    void onCompilerFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void onCompilerError(QProcess::ProcessError error);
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
    QString m_resolvedDebugger;
    QString m_buildTempDir;
    QString m_buildCacheDir;
    QString m_buildOutputDir;

    QProcess* m_compilerProc = nullptr;
    QProcess* m_runnerProc = nullptr;
    QProcess* m_debuggerProc = nullptr;

    QByteArray m_stdoutPending;
    QByteArray m_stderrPending;
};

} // namespace gmide

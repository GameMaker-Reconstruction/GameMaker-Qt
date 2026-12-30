#pragma once

#include "core/ProjectDialect.h"

#include <QString>
#include <QStringList>
#include <QVector>
#include <atomic>
#include <cstdint>
#include <functional>

namespace gmide::compiler {

enum class DiagnosticSeverity {
    Info,
    Warning,
    Error
};

struct CompileDiagnostic {
    DiagnosticSeverity severity = DiagnosticSeverity::Error;
    QString resourceName;
    int line = 0;
    int column = 0;
    QString message;
};

struct CompileOptions {
    QString projectPath;
    QString outputDir;
    QString cacheDir;
    QString gameName;
    QString configName = QStringLiteral("Default");
    QString targetMachine = QStringLiteral("win"); // win, ubuntu, mac, html5
    qint64 targetMask = 64;                        // 64 = Windows
    int texturePageSize = 2048;
    int maxThreads = 0;                            // 0 = auto hardware_concurrency
    bool debugMode = false;
    bool verbose = false;
    bool noFullscreen = false;
    bool shortCircuit = true;
    int debuggerPort = 6509;
    int versionMajor = 1;
    int versionMinor = 0;
    int versionRelease = 0;
    int versionBuild = 0;
    QString gmkLegacyEncoding = QStringLiteral("System");
    QString gm8RunnerDataPath; // Path to GM 8.x rundata file or directory containing rundata & dxdata
    QString gm8DxDataPath;     // Optional explicit path to GM 8.x dxdata (defaults to sibling of rundata)

    std::atomic<bool>* cancelRequested = nullptr; // Optional cooperative cancellation flag
    std::function<void(const QString&)> onLog;
};

struct CompileResult {
    bool ok = false;
    QString outputDataPath; // Path to generated data.win (or GM8 exe)
    QVector<CompileDiagnostic> diagnostics;
    qint64 elapsedMs = 0;
    qint64 assetPackMs = 0;
    qint64 texturePackMs = 0;
    qint64 codeCompileMs = 0;
    qint64 iffWriteMs = 0;
    int texturePageCount = 0;
    int tpagEntryCount = 0;
    qint64 outputBytes = 0;
};

} // namespace gmide::compiler

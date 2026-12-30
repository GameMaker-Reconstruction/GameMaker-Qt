#include "compiler/CompilerDriver.h"

#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <cstdio>

namespace {

void printUsage() {
    std::fprintf(stdout,
        "GameMaker-Qt Native C++ Compiler (gm-compiler)\n"
        "Usage: gm-compiler [options] <project (.project.gmx | .gmk | .gm81 | .gm82)>\n"
        "Options:\n"
        "  /o=<path>, --output=<path>       Output directory (GMS1.4) or output .exe/dir (GM8.x)\n"
        "  /gn=<str>, --gamename=<str>      Output game name (default: project name)\n"
        "  /config=<name>, --config=<name>  Configuration name (default: Default)\n"
        "  /m=<tgt>,  --machine=<tgt>       Target platform (win, ubuntu, mac, html5)\n"
        "  /tgt=<mask>                      Target platform bitmask (default: 64)\n"
        "  /tp=<px>,  --texturepage=<px>    Max texture page dimension (default: 2048)\n"
        "  /j=<n>,    --jobs=<n>            Worker threads for asset encoding (default: auto)\n"
        "  /cd=<dir>, --cachedir=<dir>      Asset cache directory\n"
        "  /rd=<path>, --rundata=<path>     GM 8.x rundata file or directory (with sibling dxdata)\n"
        "  /dx=<path>, --dxdata=<path>      Optional explicit GM 8.x dxdata file\n"
        "  /enc=<name>, --encoding=<name>   Legacy .gmk (v800) text encoding (default: System)\n"
        "  /mv=<n> /iv=<n> /rv=<n> /bv=<n>  Version quad (Major.Minor.Release.Build)\n"
        "  /dbg,      --debug               Enable debug metadata\n"
        "  /dbgp=<n>                        Debugger port (default: 6509)\n"
        "  /nofs                            Disable start fullscreen\n"
        "  /v,        --verbose             Verbose timing and asset logs\n"
        "  -h, --help, /?                   Display this help message\n");
}

QString stripQuotes(const QString& s) {
    if (s.size() >= 2 &&
        ((s.front() == QLatin1Char('"') && s.back() == QLatin1Char('"')) ||
         (s.front() == QLatin1Char('\'') && s.back() == QLatin1Char('\'')))) {
        return s.mid(1, s.size() - 2);
    }
    return s;
}

} // namespace

int main(int argc, char* argv[]) {
    // QGuiApplication is required by QFont / FontAtlasBaker for unbaked fonts.
    // On Linux/Unix, default to the offscreen QPA plugin so the CLI compiler never
    // attempts to connect to Wayland/X11 (works cleanly in WSL, SSH, Docker, and CI).
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("offscreen"));
    }
#endif
    QGuiApplication app(argc, argv);

    gmide::compiler::CompileOptions opts;
    bool explicitTargetMask = false;
    opts.onLog = [](const QString& line) {
        const QByteArray utf8 = line.toUtf8();
        std::fwrite(utf8.constData(), 1, static_cast<size_t>(utf8.size()), stdout);
        std::fputc('\n', stdout);
        std::fflush(stdout);
    };

    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString a = args[i];
        if (a == QStringLiteral("-h") || a == QStringLiteral("--help") || a == QStringLiteral("/?")) {
            printUsage();
            return 0;
        }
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

        // Key=Value flags (/key=val or --key=val), while avoiding Unix absolute paths (which contain '/' after index 0)
        const int eq = a.indexOf(QLatin1Char('='));
        const bool isSlashFlag = a.startsWith(QLatin1Char('/')) && (eq < 0 ? (a.indexOf(QLatin1Char('/'), 1) < 0) : (a.indexOf(QLatin1Char('/'), 1) < 0 || a.indexOf(QLatin1Char('/'), 1) > eq));
        if (eq > 0 && (isSlashFlag || a.startsWith(QLatin1Char('-')))) {
            QString key = a.left(eq).toLower();
            while (key.startsWith(QLatin1Char('/')) || key.startsWith(QLatin1Char('-'))) {
                key.remove(0, 1);
            }
            const QString val = stripQuotes(a.mid(eq + 1));

            if (key == QStringLiteral("o") || key == QStringLiteral("output") || key == QStringLiteral("outputdir")) {
                opts.outputDir = val;
            } else if (key == QStringLiteral("gn") || key == QStringLiteral("gamename")) {
                opts.gameName = val;
            } else if (key == QStringLiteral("config") || key == QStringLiteral("cfg")) {
                opts.configName = val;
            } else if (key == QStringLiteral("m") || key == QStringLiteral("machine")) {
                opts.targetMachine = val;
            } else if (key == QStringLiteral("tgt") || key == QStringLiteral("target")) {
                opts.targetMask = val.toLongLong();
                explicitTargetMask = true;
            } else if (key == QStringLiteral("tp") || key == QStringLiteral("texturepage")) {
                opts.texturePageSize = val.toInt();
            } else if (key == QStringLiteral("j") || key == QStringLiteral("jobs") || key == QStringLiteral("numprocessors")) {
                opts.maxThreads = val.toInt();
            } else if (key == QStringLiteral("cd") || key == QStringLiteral("cachedir")) {
                opts.cacheDir = val;
            } else if (key == QStringLiteral("mv") || key == QStringLiteral("majorv")) {
                opts.versionMajor = val.toInt();
            } else if (key == QStringLiteral("iv") || key == QStringLiteral("minorv")) {
                opts.versionMinor = val.toInt();
            } else if (key == QStringLiteral("rv") || key == QStringLiteral("releasev")) {
                opts.versionRelease = val.toInt();
            } else if (key == QStringLiteral("bv") || key == QStringLiteral("buildv")) {
                opts.versionBuild = val.toInt();
            } else if (key == QStringLiteral("sh") || key == QStringLiteral("shortcircuit")) {
                opts.shortCircuit = (val.toLower() != QStringLiteral("false") && val != QStringLiteral("0"));
            } else if (key == QStringLiteral("dbgp") || key == QStringLiteral("debuggerport")) {
                opts.debuggerPort = val.toInt();
            } else if (key == QStringLiteral("rd") || key == QStringLiteral("rundata") || key == QStringLiteral("runner")) {
                opts.gm8RunnerDataPath = val;
            } else if (key == QStringLiteral("dx") || key == QStringLiteral("dxdata")) {
                opts.gm8DxDataPath = val;
            } else if (key == QStringLiteral("enc") || key == QStringLiteral("encoding")) {
                opts.gmkLegacyEncoding = val;
            }
            continue;
        }

        // Ignore known GMAssetCompiler switch-only flags (/c, /cvm, /trun, etc.),
        // without swallowing Unix absolute file paths (e.g. /home/user/game.project.gmx).
        if (a.startsWith(QLatin1Char('-')) ||
            (a.startsWith(QLatin1Char('/')) && a.indexOf(QLatin1Char('/'), 1) < 0 && !QFileInfo::exists(a))) {
            continue;
        }

        if (!explicitTargetMask) {
        const QString m = opts.targetMachine.trimmed().toLower();
        if (m == QStringLiteral("ubuntu") || m == QStringLiteral("linux")) {
            opts.targetMask = 128;
        } else if (m == QStringLiteral("mac") || m == QStringLiteral("macos") || m == QStringLiteral("osx")) {
            opts.targetMask = 2;
        }
    }

    if (opts.projectPath.isEmpty()) {
            opts.projectPath = stripQuotes(a);
        }
    }

    if (!explicitTargetMask) {
        const QString m = opts.targetMachine.trimmed().toLower();
        if (m == QStringLiteral("ubuntu") || m == QStringLiteral("linux")) {
            opts.targetMask = 128;
        } else if (m == QStringLiteral("mac") || m == QStringLiteral("macos") || m == QStringLiteral("osx")) {
            opts.targetMask = 2;
        }
    }

    if (opts.projectPath.isEmpty()) {
        std::fprintf(stderr, "Error: No project file specified.\n");
        printUsage();
        return 1;
    }

    if (opts.outputDir.isEmpty()) {
        opts.outputDir = QFileInfo(opts.projectPath).absolutePath();
    }

    const gmide::compiler::CompileResult res = gmide::compiler::CompilerDriver::compileProjectFile(opts);
    for (const auto& diag : res.diagnostics) {
        const char* sev = (diag.severity == gmide::compiler::DiagnosticSeverity::Error)
                              ? "ERROR"
                              : (diag.severity == gmide::compiler::DiagnosticSeverity::Warning ? "WARNING" : "INFO");
        if (!diag.resourceName.isEmpty()) {
            std::fprintf(stderr, "%s [%s:%d:%d]: %s\n", sev,
                         qPrintable(diag.resourceName), diag.line, diag.column, qPrintable(diag.message));
        } else {
            std::fprintf(stderr, "%s: %s\n", sev, qPrintable(diag.message));
        }
    }

    return res.ok ? 0 : 1;
}

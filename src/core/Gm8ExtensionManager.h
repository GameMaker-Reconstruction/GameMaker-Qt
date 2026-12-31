#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

#include <array>
#include <cstdint>

namespace gmide {

struct Gm8ExtensionFunction {
    QString name;
    QString externalName;
    int32_t callConv = 2; // 1=stdcall, 2=cdecl, 11=gml, 12=cdecl_dll? (exact .ged value)
    QString helpLine;
    bool hidden = false;
    int32_t id = 0;
    int32_t argCount = 0;
    std::array<int32_t, 17> argTypes{};
    int32_t retType = 2; // 1=string, 2=real
};

struct Gm8ExtensionConstant {
    QString name;
    QString value;
    bool hidden = false;
};

struct Gm8ExtensionFile {
    QString filename;
    QString origFilename;
    int32_t kind = 1; // 1=DLL, 2=GML, 3=Action Library (.lib), 4=Other
    QString initFunc;
    QString finalFunc;
    QVector<Gm8ExtensionFunction> functions;
    QVector<Gm8ExtensionConstant> constants;
};

struct Gm8ExtensionPackage {
    bool editable = false;
    QString name;
    QString folderName;
    QString version;
    QString author;
    QString date;
    QString license;
    QString info;
    QString helpfile;
    bool includeHelp = false;
    QStringList uses;
    QVector<Gm8ExtensionFile> files;

    // Resolved on-disk locations (not serialized into .ged)
    QString gedPath;
    QString datPath;
    QString sourceDir;
    bool fromProjectDir = false;
};

struct Gm8ExtensionSymbols {
    struct Func {
        QString name;
        QString helpLine;
        int argCount = 0;
    };
    QVector<Func> functions;
    QStringList constants;
};

struct UnpackedGexPackage {
    Gm8ExtensionPackage package;
    QByteArray helpFileBytes;
    QVector<QByteArray> fileBytes; // Decompressed raw file payloads aligned 1:1 with package.files
};

// ============================================================================
// Self-contained portable runtime & GM 8.x extension repository manager.
// All IDE-managed assets live alongside the executable:
//   <AppDir>/extensions/              (.ged + .dat + optional help/.lib files)
//   <AppDir>/runtime/gm8/windows/     (rundata + dxdata)
//   <AppDir>/runtime/gms/<platform>/  (Runner.exe / runner / Mac-YoYoRunner)
// ============================================================================
class Gm8ExtensionManager {
public:
    static QString hostPlatformName(); // "windows", "linux", or "macos"
    static QString ideExtensionsDir();
    static QString ideGm8RuntimeDir();
    static QString ideGmsRuntimeDir(const QString& platform = {});

    // Ordered, deduplicated extension search paths:
    //   1. <projectDir>/extensions (project-local, if projectFilePath is non-empty)
    //   2. <AppDir>/extensions     (IDE-managed portable repository)
    //   3. <explicitRunnerDir>/extensions (only when user explicitly configured a runner dir)
    static QStringList extensionSearchDirs(const QString& projectFilePath = {},
                                           const QString& explicitRunnerDir = {});

    // .ged binary read/write (exact GM 8.1 CExtensionPackage ver 700 format)
    static bool parseGedBytes(const QByteArray& bytes, Gm8ExtensionPackage& out, QString* errOut = nullptr);
    static bool parseGedFile(const QString& gedPath, Gm8ExtensionPackage& out, QString* errOut = nullptr);
    static bool writeGedFile(const QString& gedPath, const Gm8ExtensionPackage& pkg, QString* errOut = nullptr);

    // Discovery & dependency resolution
    static QVector<Gm8ExtensionPackage> listAvailablePackages(const QString& projectFilePath = {});
    static bool findPackage(const QString& packageName,
                            const QString& projectFilePath,
                            const QString& explicitRunnerDir,
                            Gm8ExtensionPackage& out);
    static bool resolveRecursive(const QStringList& requestedNames,
                                 const QString& projectFilePath,
                                 const QString& explicitRunnerDir,
                                 QVector<Gm8ExtensionPackage>& outPackages,
                                 QString* errOut = nullptr,
                                 QString* missingPkgOut = nullptr);

    // Unpack a legacy .gex package in memory (metadata + decompressed file payloads)
    static bool unpackGexFile(const QString& gexPath,
                              UnpackedGexPackage& out,
                              QString* errOut = nullptr);

    // Install / import / uninstall in <AppDir>/extensions/
    static bool installGexFile(const QString& gexPath,
                               QString* installedNameOut = nullptr,
                               QString* errOut = nullptr,
                               bool overwrite = true);
    static bool installGedFile(const QString& gedPath,
                               QString* installedNameOut = nullptr,
                               QString* errOut = nullptr,
                               bool overwrite = true);
    static int importFromDirectory(const QString& srcDir,
                                   QStringList* importedNamesOut = nullptr,
                                   QStringList* errorsOut = nullptr,
                                   bool overwrite = true);
    static bool uninstallPackage(const QString& packageName, QString* errOut = nullptr);

    // Locate help file on disk next to .ged (e.g. <pkgName><helpExt>)
    static QString resolveHelpFilePath(const Gm8ExtensionPackage& pkg);

    // Collect non-hidden functions & constants from active GM 8.x extensions (cached by mtime)
    static Gm8ExtensionSymbols collectActiveSymbols(const QStringList& activePackages,
                                                    const QString& projectFilePath = {});
    static void clearSymbolCache();
};

} // namespace gmide

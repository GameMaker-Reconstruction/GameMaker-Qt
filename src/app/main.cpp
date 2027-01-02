#include "core/AppSettings.h"
#include "core/KeyBindingsManager.h"
#include "core/LocalizationManager.h"
#include "skin/SkinManager.h"
#include "ui/dialogs/KeyBindingsRuntime.h"
#include "ui/main/MainWindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>

namespace {

QString locateResourcesDirectory() {
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QDir(appDir).filePath(QStringLiteral("resources")),
        QDir(appDir).filePath(QStringLiteral("../Resources/resources")),
        QDir(appDir).filePath(QStringLiteral("../resources")),
        QDir(appDir).filePath(QStringLiteral("../../resources")),
        QDir::current().filePath(QStringLiteral("resources")),
    };
    for (const QString& c : candidates) {
        if (QDir(c).exists(QStringLiteral("skins"))) {
            return QDir(c).absolutePath();
        }
    }
    return QDir(appDir).filePath(QStringLiteral("resources"));
}

} // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("GameMakerQt"));
    app.setApplicationName(QStringLiteral("GameMaker-Qt"));
    app.setApplicationVersion(QStringLiteral("0.1.0"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("GameMaker-Qt IDE"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption skinOpt(QStringLiteral("skin"), QStringLiteral("Override skin (GMGreen, GMHTML5, GM8)."), QStringLiteral("name"));
    QCommandLineOption dialectOpt(QStringLiteral("dialect"), QStringLiteral("Initial project dialect (gm80, gm81, gm82, gms14)."), QStringLiteral("dialect"));
    QCommandLineOption openOpt(QStringLiteral("open"), QStringLiteral("Open a project file (.gmk, .gm81, .gm82, .project.gmx) on startup."), QStringLiteral("path"));
    parser.addOption(skinOpt);
    parser.addOption(dialectOpt);
    parser.addOption(openOpt);
    parser.addPositionalArgument(QStringLiteral("project"), QStringLiteral("Optional project file to open on startup."));
    parser.process(app);

    const QString resDir = locateResourcesDirectory();

    gmide::AppSettings settings = gmide::AppSettings::load();
    if (parser.isSet(skinOpt)) {
        settings.skinName = parser.value(skinOpt);
    }

    // Initialize localization subsystem (reserved for multi-language .qm packs)
    auto& i18n = gmide::LocalizationManager::instance();
    i18n.initialize(QDir(resDir).filePath(QStringLiteral("translations")));
    if (!settings.languageCode.isEmpty()) {
        i18n.applyLanguage(settings.languageCode);
    }

    // Initialize skin engine and apply saved GMS/GM8 skin (GMGreen / GMHTML5 / GM8)
    auto& skin = gmide::SkinManager::instance();
    skin.initialize(resDir);
    skin.applySkin(settings.skinName, &app);

    // Initialize GMS 1.4-compatible Key Bindings & global bare-key Anchor dispatcher
    gmide::KeyBindingsManager::instance().initialize(resDir);
    gmide::KeyBindingsRuntime::instance().installApplicationFilter(&app);

    gmide::MainWindow mainWindow(settings);
    if (parser.isSet(dialectOpt)) {
        const QString d = parser.value(dialectOpt).toLower();
        if (d == QStringLiteral("gm80")) {
            mainWindow.setProjectDialect(gmide::ProjectDialect::GM80);
        } else if (d == QStringLiteral("gm81")) {
            mainWindow.setProjectDialect(gmide::ProjectDialect::GM81);
        } else if (d == QStringLiteral("gm82")) {
            mainWindow.setProjectDialect(gmide::ProjectDialect::GM82);
        } else if (d == QStringLiteral("gms14")) {
            mainWindow.setProjectDialect(gmide::ProjectDialect::GMS14);
        }
    }

    QString initialProject = parser.value(openOpt);
    if (initialProject.isEmpty() && !parser.positionalArguments().isEmpty()) {
        initialProject = parser.positionalArguments().first();
    }
    if (!initialProject.isEmpty()) {
        mainWindow.openProjectFile(initialProject);
    }

    mainWindow.show();

    return app.exec();
}

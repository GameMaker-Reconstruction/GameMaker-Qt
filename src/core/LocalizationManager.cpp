#include "core/LocalizationManager.h"

#include <QCoreApplication>
#include <QDir>
#include <QLibraryInfo>
#include <QLocale>

namespace gmide {

LocalizationManager& LocalizationManager::instance() {
    static LocalizationManager mgr;
    return mgr;
}

LocalizationManager::LocalizationManager(QObject* parent) : QObject(parent) {}

void LocalizationManager::initialize(const QString& translationsDir) {
    m_translationsDir = translationsDir;
}

QList<LanguageEntry> LocalizationManager::availableLanguages() const {
    QList<LanguageEntry> list;
    list.append({QString(), QStringLiteral("English (Default)")});

    if (m_translationsDir.isEmpty()) {
        return list;
    }

    QDir dir(m_translationsDir);
    const QStringList files = dir.entryList({QStringLiteral("gamemakerqt_*.qm")}, QDir::Files, QDir::Name);
    for (const QString& file : files) {
        QString code = file.mid(QStringLiteral("gamemakerqt_").size());
        code.chop(3); // strip ".qm"
        if (code.isEmpty()) {
            continue;
        }
        QLocale loc(code);
        QString label = loc.nativeLanguageName();
        if (label.isEmpty()) {
            label = code;
        } else {
            label[0] = label[0].toUpper();
            label = QStringLiteral("%1 (%2)").arg(label, code);
        }
        list.append({code, label});
    }
    return list;
}

bool LocalizationManager::applyLanguage(const QString& languageCode) {
    QCoreApplication::removeTranslator(&m_appTranslator);
    QCoreApplication::removeTranslator(&m_qtTranslator);
    m_currentCode = languageCode;

    bool ok = true;
    if (!languageCode.isEmpty()) {
        const QString appQm = QDir(m_translationsDir).filePath(
            QStringLiteral("gamemakerqt_%1.qm").arg(languageCode));
        ok = m_appTranslator.load(appQm);
        if (ok) {
            QCoreApplication::installTranslator(&m_appTranslator);
        }
        const QString qtTransDir = QLibraryInfo::path(QLibraryInfo::TranslationsPath);
        if (m_qtTranslator.load(QStringLiteral("qtbase_%1").arg(languageCode), qtTransDir)) {
            QCoreApplication::installTranslator(&m_qtTranslator);
        }
    }

    emit languageChanged(m_currentCode);
    return ok;
}

} // namespace gmide

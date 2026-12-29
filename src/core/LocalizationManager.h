#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTranslator>

namespace gmide {

struct LanguageEntry {
    QString code;        // e.g. "" (English built-in), "zh_CN", "ja_JP"
    QString displayName; // Native display name
};

// Manages Qt .qm translations from resources/translations/ so future
// multi-language packs drop in without code changes.
class LocalizationManager : public QObject {
    Q_OBJECT
public:
    static LocalizationManager& instance();

    void initialize(const QString& translationsDir);
    QList<LanguageEntry> availableLanguages() const;
    bool applyLanguage(const QString& languageCode);
    QString currentLanguage() const { return m_currentCode; }

signals:
    void languageChanged(const QString& languageCode);

private:
    explicit LocalizationManager(QObject* parent = nullptr);

    QString m_translationsDir;
    QString m_currentCode;
    QTranslator m_appTranslator;
    QTranslator m_qtTranslator;
};

} // namespace gmide

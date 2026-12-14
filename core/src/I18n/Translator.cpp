#include "Translator.h"

#include <QCoreApplication>
#include <QLibraryInfo>
#include <QLocale>
#include <QLoggingCategory>

#include "Languages.h"

namespace I18n {

namespace {

Q_LOGGING_CATEGORY(lcI18n, "cloudmus.i18n")

} // namespace

QString Catalog::translate(const char* /*context*/, const char* text, const char* disambiguation, int n) const
{
    // The name core/tools/update-translations.py gives them all.
    return QTranslator::translate("CloudMus", text, disambiguation, n);
}

Translator::Translator(QString resourcePrefix, QObject* parent)
    : QObject(parent)
    , resourcePrefix_(std::move(resourcePrefix))
{
}

void Translator::setLanguage(const QString& setting)
{
    setting_ = setting;
    const QString code
        = resolveLanguage(setting, systemLanguages_.isEmpty() ? QLocale::system().uiLanguages() : systemLanguages_);
    if (code == language_)
        return;

    QCoreApplication::removeTranslator(&appTranslator_);
    QCoreApplication::removeTranslator(&qtTranslator_);
    // English is the source language: nothing to load.
    if (code != QLatin1String("en")) {
        if (appTranslator_.load(QStringLiteral("cloudmus_%1.qm").arg(code), resourcePrefix_))
            QCoreApplication::installTranslator(&appTranslator_);
        else
            qCWarning(lcI18n) << "no catalog for" << code << "in" << resourcePrefix_;
        // Qt's own catalog: from its installation, else one shipped with
        // the app next to ours (Windows builds, say). Belarusian has none;
        // Portuguese only Brazil's, whose buttons read the same.
        const QString qtCatalog
            = QStringLiteral("qtbase_%1.qm").arg(code == QLatin1String("pt") ? QStringLiteral("pt_BR") : code);
        if (qtTranslator_.load(qtCatalog, QLibraryInfo::path(QLibraryInfo::TranslationsPath))
            || qtTranslator_.load(qtCatalog, resourcePrefix_))
            QCoreApplication::installTranslator(&qtTranslator_);
    }
    QLocale::setDefault(QLocale(code));
    language_ = code;
    emit languageChanged(code);
}

void Translator::setSystemLanguages(const QStringList& uiLanguages)
{
    if (uiLanguages == systemLanguages_)
        return;
    systemLanguages_ = uiLanguages;
    setLanguage(setting_);
}

} // namespace I18n

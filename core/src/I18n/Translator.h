#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTranslator>

namespace I18n {

// The texts of both fronts and the core (core/translations). One English text
// has one translation wherever it's shown, so Qt's context — the class or the
// QML file that asks — doesn't count.
class Catalog : public QTranslator {
public:
    QString translate(const char* context, const char* text, const char* disambiguation, int n) const override;
};

// The language of the front's own texts: installs the matching catalogs
// (the app's, and Qt's for its standard buttons and dialogs) and the
// default QLocale, so dates and numbers follow. Installing a translator
// makes Qt send every widget a LanguageChange event; whatever builds its
// texts up front re-reads them then.
class Translator : public QObject {
    Q_OBJECT

public:
    // `resourcePrefix`: where the app's cloudmus_<code>.qm are, a Qt
    // resource path normally.
    explicit Translator(QString resourcePrefix = QStringLiteral(":/i18n"), QObject* parent = nullptr);

    // `setting`: a language code, or empty to follow the system.
    void setLanguage(const QString& setting);
    // The language in effect — a code from supportedLanguages().
    const QString& language() const { return language_; }
    // What "follow the system" means, when this process can't tell (the
    // Android playback service has no Android locale): the UI process's
    // QLocale::uiLanguages(). Empty: ask QLocale::system() here.
    void setSystemLanguages(const QStringList& uiLanguages);

signals:
    void languageChanged(const QString& code);

private:
    QString resourcePrefix_;
    QString setting_;
    QStringList systemLanguages_;
    QString language_;
    Catalog appTranslator_;
    QTranslator qtTranslator_;
};

} // namespace I18n

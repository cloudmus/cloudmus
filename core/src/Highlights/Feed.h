#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QVariantList>

#include <functional>

#include "ReleaseFeed.h"
#include "Slides.h"

class QNetworkAccessManager;

namespace I18n {
class Translator;
}

namespace Highlights {

struct SlideText {
    QString title;
    QString text;
    QString textPhone;
};

struct Slide {
    QString id;
    Update::Version version;
    QString seed;
    QHash<QString, SlideText> texts;
    QString artFile;
    Intro::Device device = Intro::Device::Computer;

    // In `language`, falling back to "en"; on a phone `textPhone` where set.
    QString title(const QString& language) const;
    QString text(const QString& language) const;
};

// Serializes slides into `{id, seed, title, text, art}` maps for views and
// Qt Remote Objects replicas.
QVariantList toVariantList(const QList<Slide>& slides, const QString& language);

// Current language code for retranslating slides.
QString resolveSlideLanguage(const I18n::Translator* translator);

class Request : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

signals:
    // `complete`: the site answered in full, so no slides means there are
    // none. False with the index from the cache or a picture that didn't load.
    void finished(QList<Highlights::Slide> slides, bool complete);
};

// Fetches and caches release highlight slides and their Lottie animations.
class Feed : public QObject {
    Q_OBJECT

public:
    static constexpr int kMaxSlides = 8;
    // How long a view waits for the slides.
    static constexpr int kWaitMs = 4000;
    static constexpr qsizetype kMaxIndexBytes = 1024 * 1024;

    Feed(QNetworkAccessManager& network, Intro::Device device, QString cacheDir, QObject* parent = nullptr);

    static QUrl defaultUrl();
    static QString defaultCacheDir();
    static bool isRedirectAllowed(const QUrl& from, const QUrl& to);

    void setUrl(QUrl url);
    QUrl url() const { return url_; }
    void setVersion(QString version);

    // Fetches the index and pictures for releases matching `wanted`, up to
    // `timeoutMs` total. Deleting the returned Request cancels the fetch.
    Request* fetch(std::function<bool(const Update::Version&)> wanted, int timeoutMs, QObject* parent = nullptr);

private:
    QNetworkAccessManager& network_;
    Intro::Device device_;
    QString cacheDir_;
    QUrl url_;
    QString version_;
};

} // namespace Highlights

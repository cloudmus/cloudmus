#pragma once

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>
#include <QTest>

#include "DesktopCore.h"
#include "FakeUpstream.h"
#include "LottieSample.h"
#include "ReleaseFeed.h"

namespace Tests {

// What the site serves for one release, in the form the updates and What's
// New read it: the real texts of the slides in highlights/<version>/ in every
// language, a release feed that has the version, and its notes. The pictures
// are the real ones when CLOUDMUS_HIGHLIGHTS_SITE names a folder
// `highlights/build.py` wrote, else a small sample.
class ReleaseSite {
public:
    // `offered`: the newest release, when it's a later one than the slides'.
    explicit ReleaseSite(const QString& version = QStringLiteral("1.0.0"), const QString& offered = QString())
    {
        QFile texts(QStringLiteral(CLOUDMUS_HIGHLIGHTS_DIR "/%1/texts.json").arg(version));
        QVERIFY2(texts.open(QIODevice::ReadOnly), "highlights/<version>/texts.json");
        const QJsonObject root = QJsonDocument::fromJson(texts.readAll()).object();
        for (const QJsonValue& id : root.value(QStringLiteral("order")).toArray()) {
            ids_.append(id.toString());
            slides_.append(root.value(QStringLiteral("slides")).toObject().value(id.toString()).toObject());
        }
        const QString site = qEnvironmentVariable("CLOUDMUS_HIGHLIGHTS_SITE");
        QJsonArray slides;
        for (int i = 0; i < ids_.size(); ++i) {
            QByteArray art = kLottieSample;
            if (!site.isEmpty()) {
                const QStringList found = QDir(site + QLatin1Char('/') + version)
                                              .entryList({ ids_[i] + QStringLiteral("-computer-*.json") });
                if (!found.isEmpty()) {
                    QFile file(site + QLatin1Char('/') + version + QLatin1Char('/') + found.first());
                    if (file.open(QIODevice::ReadOnly))
                        art = file.readAll();
                }
            }
            const QString hash
                = QString::fromLatin1(QCryptographicHash::hash(art, QCryptographicHash::Sha256).toHex().left(8));
            const QString path = QStringLiteral("%1/%2-%3.json").arg(version, ids_[i], hash);
            upstream.bodies.insert(QStringLiteral("/") + path, art);
            slides.append(QJsonObject {
                { QStringLiteral("id"), ids_[i] },
                { QStringLiteral("seed"), QStringLiteral("CloudMus · ") + ids_[i] },
                { QStringLiteral("art"), path },
                { QStringLiteral("texts"), slides_[i] },
            });
        }
        upstream.bodies.insert(QStringLiteral("/highlights.json"),
            QJsonDocument(QJsonObject { { QStringLiteral("releases"),
                              QJsonArray { QJsonObject {
                                  { QStringLiteral("version"), version }, { QStringLiteral("slides"), slides } } } } })
                .toJson());
        QJsonArray releases;
        if (!offered.isEmpty() && offered != version)
            releases.append(release(offered));
        releases.append(release(version));
        upstream.bodies.insert(QStringLiteral("/releases.json"), QJsonDocument(releases).toJson());
    }

    // No slides at all: only the notes are left.
    void withoutSlides()
    {
        upstream.bodies.insert(QStringLiteral("/highlights.json"),
            QJsonDocument(QJsonObject { { QStringLiteral("releases"), QJsonArray() } }).toJson());
    }

    // The app at `current` looks here for what's new and for the slides.
    void use(App::DesktopCore& core, const QString& current)
    {
        core.settings().setHighlightsSeenVersion(QString());
        core.settings().setSkippedUpdateVersion(QString());
        core.updates().configure(current, QUrl(upstream.url(QStringLiteral("/releases.json"))));
        core.highlightsFeed().setUrl(QUrl(upstream.url(QStringLiteral("/highlights.json"))));
        core.highlightsFeed().setVersion(current);
    }

    // The slides in `language`, as the view models give them but for the
    // picture.
    QVariantList slides(const QString& language) const
    {
        QVariantList result;
        for (int i = 0; i < ids_.size(); ++i) {
            const QJsonObject text = slides_[i].value(language).toObject();
            result.append(QVariantMap {
                { QStringLiteral("id"), ids_[i] },
                { QStringLiteral("seed"), QStringLiteral("CloudMus · ") + ids_[i] },
                { QStringLiteral("title"), text.value(QStringLiteral("title")).toString() },
                { QStringLiteral("text"), text.value(QStringLiteral("text")).toString() },
                { QStringLiteral("art"), QString() },
            });
        }
        return result;
    }

    QStringList languages() const { return slides_.first().keys(); }
    int slideCount() const { return int(ids_.size()); }

    FakeUpstream upstream;

private:
    QJsonObject release(const QString& tag) const
    {
        const QString name = QStringLiteral("CloudMus-%1%2").arg(tag, Update::platformAssetSuffix());
        return QJsonObject {
            { QStringLiteral("tag_name"), tag },
            { QStringLiteral("body"),
                QStringLiteral("- A queue you can reorder\n- The web remote\n- Fixes and polish\n\n"
                               "A longer note, to see the paragraphs of the notes laid out as they are.") },
            { QStringLiteral("html_url"), QStringLiteral("https://example.org/releases/") + tag },
            { QStringLiteral("published_at"), QStringLiteral("2026-09-10T12:00:00Z") },
            { QStringLiteral("draft"), false },
            { QStringLiteral("prerelease"), false },
            { QStringLiteral("assets"),
                QJsonArray { QJsonObject {
                    { QStringLiteral("name"), name },
                    { QStringLiteral("browser_download_url"), upstream.url(QStringLiteral("/") + tag) },
                    { QStringLiteral("size"), 4096 },
                } } },
        };
    }

    QStringList ids_;
    QList<QJsonObject> slides_;
};

} // namespace Tests

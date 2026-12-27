#pragma once

#include <QByteArray>
#include <QDate>
#include <QList>
#include <QString>
#include <QUrl>

#include <compare>
#include <optional>

namespace Update {

// A file of those this repository publishes on GitHub Pages for the app
// (.github/workflows/pages.yml), by its path there.
QUrl publishedFile(const QString& path);

// A version as the app and its releases name it: an "x.y.z" tag, or what
// cmake/Version.cmake makes of a build between tags — "x.y.z-5-g1a2b3c4"
// after the tag, "x.y.z+g1a2b3c4" with no tag yet, either "-dirty" too.
// Such a dev build sorts after its own x.y.z and before the next one.
struct Version {
    int major = 0;
    int minor = 0;
    int patch = 0;
    bool dev = false;

    auto operator<=>(const Version&) const = default;
    QString toString() const;
};

// Leading "v" allowed; nullopt for anything not starting with x.y.z.
std::optional<Version> parseVersion(const QString& text);

// The version an Android versionCode stands for, as fronts/mobile/CMakeLists.txt
// makes one: x·10⁷ + y·10⁵ + z·10³ + the commits since the tag (dev if any).
// A store tells the version it has by this code alone.
std::optional<Version> versionFromCode(int code);

// One published release with a file this platform can install.
struct Release {
    Version version;
    QString name; // the tag, e.g. "0.6.0"
    QDate published; // invalid if the feed gave none
    QString notes; // Markdown, from the annotated tag (see docs/releasing.md)
    QUrl pageUrl;
    QString assetName;
    QUrl assetUrl;
    qint64 assetSize = 0;
};

// What the user is offered: the newest release, and every release since
// the running version, newest first, for its notes.
struct PendingUpdate {
    QList<Release> releases;
    // When the running version was released, if the feed knows it (not
    // for a dev build).
    QDate currentPublished;

    const Release& latest() const { return releases.first(); }
};

// The asset this platform installs from: the AppImage, the NSIS setup, the
// DMG of this Mac's architecture or the APK of this Android's.
QString platformAssetSuffix();

// GitHub's GET /repos/{owner}/{repo}/releases response. Drafts,
// prereleases, tags that aren't x.y.z and releases without an asset named
// *`assetSuffix` are left out. Newest first; nullopt if `json` isn't such
// a response at all.
std::optional<QList<Release>> parseReleases(const QByteArray& json, const QString& assetSuffix);

// The release `current` is, or — for a dev build — was built on top of.
std::optional<Release> releaseOf(const QList<Release>& releases, const Version& current);

// The releases newer than `current`, if any.
std::optional<PendingUpdate> pendingUpdate(const QList<Release>& releases, const Version& current);

// User-Agent header shared by update and highlights requests.
QString userAgent(const QString& currentVersion);

// "3 October 2026".
QString releaseDate(const QDate& date);

// Release notes as Markdown, newest first.
QString formatReleaseNotes(const QList<Release>& releases);

} // namespace Update

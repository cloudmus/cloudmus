#pragma once

#include <QObject>
#include <QString>

namespace Config {
class Settings;
}
namespace Covers {
class CoverArtCache;
}
namespace Playback {
class PlaybackController;
}

namespace ViewModel {

// The caches as a view shows them: how much of the disk and the memory
// they may take — the tracks downloaded ahead, the covers — and how much
// of the disk is kept free for everything else. Everything a view needs
// is here ready-made — the usage numbers, the warning text — so a view
// only decides how it looks.
class Caching : public QObject {
    Q_OBJECT
    Q_PROPERTY(int tracksMaxMb READ tracksMaxMb WRITE setTracksMaxMb NOTIFY settingsChanged)
    Q_PROPERTY(int reserveMb READ reserveMb WRITE setReserveMb NOTIFY settingsChanged)
    Q_PROPERTY(int coversDiskMaxMb READ coversDiskMaxMb WRITE setCoversDiskMaxMb NOTIFY settingsChanged)
    Q_PROPERTY(int coversMemoryMb READ coversMemoryMb WRITE setCoversMemoryMb NOTIFY settingsChanged)
    Q_PROPERTY(qint64 diskFreeBytes READ diskFreeBytes NOTIFY diskFreeChanged)
    Q_PROPERTY(qint64 tracksUsedBytes READ tracksUsedBytes NOTIFY tracksUsedChanged)
    Q_PROPERTY(qint64 coversDiskUsedBytes READ coversDiskUsedBytes NOTIFY coversDiskUsedChanged)

public:
    Caching(Playback::PlaybackController& playback, Covers::CoverArtCache& covers, Config::Settings& settings,
        QObject* parent = nullptr);

    // Settings — applied and saved at once.
    // The disk space the tracks downloaded ahead may take
    // (Playback::TrackCache's limit).
    int tracksMaxMb() const;
    void setTracksMaxMb(int megabytes);
    // The disk space kept free (Playback::DiskSpace), for everything that
    // writes: the caches shrink before it, downloads stop at it.
    static constexpr int kMaxReserveMb = 64 * 1024;
    int reserveMb() const;
    void setReserveMb(int megabytes);
    // The disk the covers' caches may take (Covers::CoverArtCache's disk
    // limit).
    int coversDiskMaxMb() const;
    void setCoversDiskMaxMb(int megabytes);
    // The covers' whole memory budget (CoverArtCache's memory limit).
    // The least: QCache refuses an object that costs more than its whole
    // budget, so a cover dearer than that would never be taken in — each
    // paint would miss, decode it again, be told pixmapReady() and paint
    // again, round after round.
    static constexpr int kMinCoversMemoryMb = 32;
    // Generous: more than a page full of covers holds at any one time.
    static constexpr int kMaxCoversMemoryMb = 2048;
    int coversMemoryMb() const;
    void setCoversMemoryMb(int megabytes);

    // Free on the disk the tracks go to, as last looked at; -1 if unknown.
    qint64 diskFreeBytes() const;

    qint64 tracksUsedBytes() const;
    // Of the disk space set aside for tracks, 0..1; 0 with none set aside.
    // Changes on tracksUsedChanged and settingsChanged.
    double tracksUsedFraction() const;
    // Everything but the playing track and the ones about to play.
    Q_INVOKABLE void clearTracks();
    // What the covers take on the disk, as last looked at: their
    // directories are walked to tell, so it is refreshed by
    // refreshUsage(), setCoversDiskMaxMb() and clearCovers() rather than
    // on every change.
    qint64 coversDiskUsedBytes() const;
    // Of the disk space set aside for covers, 0..1; 0 with none set aside.
    // Changes on coversDiskUsedChanged and settingsChanged.
    double coversDiskUsedFraction() const;
    // The share of what's set aside past which a view shows a usage bar
    // as nearly full.
    static constexpr double kNearlyFull = 0.9;
    // The covers' caches on the disk, fetched and written files alike.
    Q_INVOKABLE void clearCovers();
    // Looks at what the covers take on the disk now — a view shows the
    // number, so it asks for it when it does.
    Q_INVOKABLE void refreshUsage();
    // What's held back for lack of room on the disk, and why, for the user;
    // empty while there's room. See Playback::TrackCache::Space.
    QString spaceWarning() const;

signals:
    void settingsChanged();
    void tracksUsedChanged();
    void coversDiskUsedChanged();
    void spaceWarningChanged();
    void diskFreeChanged();

private:
    Playback::PlaybackController& playback_;
    Covers::CoverArtCache& covers_;
    Config::Settings& settings_;
    // What the covers take on the disk, as last looked at; 0 until
    // refreshUsage() first runs.
    qint64 coversDiskUsedBytes_ = 0;
};

} // namespace ViewModel

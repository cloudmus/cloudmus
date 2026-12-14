#include "Caching.h"

#include "CoverArtCache.h"
#include "DiskSpace.h"
#include "PlaybackController.h"
#include "Settings.h"
#include "TrackCache.h"

namespace ViewModel {

namespace {

constexpr qint64 kMegabyte = 1024 * 1024;

// Of the space set aside for a cache, the share taken, 0..1; 0 with none
// set aside. The cache can run over its limit for a moment, until it's
// trimmed.
double usedFraction(qint64 used, qint64 limit)
{
    return limit > 0 ? qBound(0.0, double(used) / double(limit), 1.0) : 0.0;
}

} // namespace

Caching::Caching(Playback::PlaybackController& playback, Covers::CoverArtCache& covers, Config::Settings& settings,
    QObject* parent)
    : QObject(parent)
    , playback_(playback)
    , covers_(covers)
    , settings_(settings)
{
    playback_.trackCache().setMaxBytes(qint64(settings_.preloadCacheMaxMb()) * kMegabyte);
    Playback::DiskSpace::setReserveBytes(qint64(settings_.diskReserveMb()) * kMegabyte);
    playback_.trackCache().checkSpace();
    // As saved, but never under the minimum: what a cover dearer than the
    // budget does to the painting is why there is one (kMinCoversMemoryMb).
    covers_.setMemoryLimit(qint64(qBound(kMinCoversMemoryMb, settings_.coversMemoryMb(), kMaxCoversMemoryMb)) * kMegabyte);
    covers_.setDiskLimit(qint64(settings_.coversDiskMaxMb()) * kMegabyte);

    connect(&playback_.trackCache(), &Playback::TrackCache::changed, this, &Caching::tracksUsedChanged);
    connect(&playback_.trackCache(), &Playback::TrackCache::spaceChanged, this, &Caching::spaceWarningChanged);
    connect(&playback_.trackCache(), &Playback::TrackCache::freeBytesChanged, this, &Caching::diskFreeChanged);
}

int Caching::tracksMaxMb() const { return int(playback_.trackCache().maxBytes() / kMegabyte); }

void Caching::setTracksMaxMb(int megabytes)
{
    megabytes = qMax(0, megabytes);
    if (megabytes == tracksMaxMb())
        return;
    settings_.setPreloadCacheMaxMb(megabytes);
    playback_.trackCache().setMaxBytes(qint64(megabytes) * kMegabyte);
    emit settingsChanged();
}

int Caching::reserveMb() const { return int(Playback::DiskSpace::reserveBytes() / kMegabyte); }

void Caching::setReserveMb(int megabytes)
{
    megabytes = qBound(0, megabytes, kMaxReserveMb);
    if (megabytes == reserveMb())
        return;
    settings_.setDiskReserveMb(megabytes);
    Playback::TrackCache& cache = playback_.trackCache();
    const auto before = cache.space();
    Playback::DiskSpace::setReserveBytes(qint64(megabytes) * kMegabyte);
    cache.checkSpace();
    emit settingsChanged();
    // The text names the reserve; a change of state has told already.
    if (cache.space() == before && !spaceWarning().isEmpty())
        emit spaceWarningChanged();
}

qint64 Caching::diskFreeBytes() const { return playback_.trackCache().lastFreeBytes(); }

qint64 Caching::tracksUsedBytes() const { return playback_.trackCache().totalBytes(); }

double Caching::tracksUsedFraction() const
{
    return usedFraction(tracksUsedBytes(), playback_.trackCache().maxBytes());
}

void Caching::clearTracks() { playback_.trackCache().clear(); }

int Caching::coversDiskMaxMb() const { return settings_.coversDiskMaxMb(); }

void Caching::setCoversDiskMaxMb(int megabytes)
{
    megabytes = qMax(0, megabytes);
    if (megabytes == coversDiskMaxMb())
        return;
    settings_.setCoversDiskMaxMb(megabytes);
    covers_.setDiskLimit(qint64(megabytes) * kMegabyte);
    // The user's own change, so the walk is fine here: the files are cut
    // down to the new limit, and what they take now is told again.
    covers_.trimDisk();
    emit settingsChanged();
    refreshUsage();
}

int Caching::coversMemoryMb() const { return int(covers_.memoryLimit() / kMegabyte); }

void Caching::setCoversMemoryMb(int megabytes)
{
    megabytes = qBound(kMinCoversMemoryMb, megabytes, kMaxCoversMemoryMb);
    if (megabytes == coversMemoryMb())
        return;
    settings_.setCoversMemoryMb(megabytes);
    covers_.setMemoryLimit(qint64(megabytes) * kMegabyte);
    emit settingsChanged();
}

qint64 Caching::coversDiskUsedBytes() const { return coversDiskUsedBytes_; }

double Caching::coversDiskUsedFraction() const
{
    return usedFraction(coversDiskUsedBytes_, qint64(coversDiskMaxMb()) * kMegabyte);
}

void Caching::clearCovers()
{
    covers_.clearDisk();
    refreshUsage();
}

void Caching::refreshUsage()
{
    const qint64 used = covers_.diskUsedBytes();
    if (used == coversDiskUsedBytes_)
        return;
    coversDiskUsedBytes_ = used;
    emit coversDiskUsedChanged();
}

QString Caching::spaceWarning() const
{
    const Playback::TrackCache& cache = playback_.trackCache();
    if (cache.space() == Playback::TrackCache::Space::Fine)
        return { };
    const qint64 free = qMax(qint64(0), cache.freeBytes()) / kMegabyte;
    return tr("Only %1 MB left on the disk, less than the %2 MB kept free: old tracks are removed, new ones play "
              "without being downloaded, and nothing is saved.")
        .arg(free)
        .arg(reserveMb());
}

} // namespace ViewModel

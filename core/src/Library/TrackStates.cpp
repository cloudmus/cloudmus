#include "TrackStates.h"

#include <QStringList>

namespace Library {

QString streamQualityText(const StreamQuality& quality, const QString& kbpsFormat)
{
    static const QHash<QString, QString> names {
        { QStringLiteral("opus"), QStringLiteral("Opus") },
        { QStringLiteral("vorbis"), QStringLiteral("Vorbis") },
    };
    QStringList parts;
    if (!quality.codec.isEmpty())
        parts.append(names.value(quality.codec.toLower(), quality.codec.toUpper()));
    if (quality.bitrateKbps > 0)
        parts.append(kbpsFormat.arg(quality.bitrateKbps));
    return parts.join(QStringLiteral(" · "));
}

TrackStates::TrackStates(QObject* parent)
    : QObject(parent)
{
}

TrackState TrackStates::state(const QString& sourceId, const QString& trackId) const
{
    return states_.value(key(sourceId, trackId));
}

bool TrackStates::merge(const QString& sourceId, const Track& track, bool onlyIfUnknown)
{
    const bool hasQuality = track.codec.has_value() || track.bitrateKbps.has_value();
    if (!track.liked.has_value() && !track.disliked.has_value() && !hasQuality)
        return false;
    TrackState& s = states_[key(sourceId, track.id)];
    bool changed = false;
    const auto apply = [&](std::optional<bool>& field, const std::optional<bool>& value) {
        if (!value.has_value() || (onlyIfUnknown && field.has_value()) || field == value)
            return;
        field = value;
        changed = true;
    };
    // A like not sent yet is what the source will say once it is.
    if (!heldRatings_.contains(key(sourceId, track.id))) {
        apply(s.liked, track.liked);
        apply(s.disliked, track.disliked);
    }
    // What the source knows of the audio before streaming it; a resolved
    // stream's own is at least as good, so it is not replaced.
    if (hasQuality && !s.streamQuality.has_value()) {
        s.streamQuality = StreamQuality { track.codec.value_or(QString()), track.bitrateKbps.value_or(0) };
        changed = true;
    }
    return changed;
}

void TrackStates::observe(const QString& sourceId, const Track& track, bool onlyIfUnknown)
{
    if (merge(sourceId, track, onlyIfUnknown))
        emit changed(sourceId, track.id);
}

void TrackStates::observe(const QString& sourceId, const QList<Track>& tracks)
{
    bool any = false;
    for (const Track& track : tracks)
        any = merge(sourceId, track, /*onlyIfUnknown=*/false) || any;
    if (any)
        emit bulkChanged();
}

void TrackStates::setLiked(const QString& sourceId, const QString& trackId, bool liked)
{
    TrackState& s = states_[key(sourceId, trackId)];
    s.liked = liked;
    if (liked)
        s.disliked = false;
    emit changed(sourceId, trackId);
    emit feedbackChanged(sourceId, trackId);
}

void TrackStates::setDisliked(const QString& sourceId, const QString& trackId, bool disliked)
{
    TrackState& s = states_[key(sourceId, trackId)];
    s.disliked = disliked;
    if (disliked)
        s.liked = false;
    emit changed(sourceId, trackId);
    emit feedbackChanged(sourceId, trackId);
}

void TrackStates::holdRating(const QString& sourceId, const QString& trackId, bool held)
{
    if (held)
        heldRatings_.insert(key(sourceId, trackId));
    else
        heldRatings_.remove(key(sourceId, trackId));
}

void TrackStates::setLastPlayed(const QString& sourceId, const QString& trackId, const QDateTime& playedAtUtc)
{
    TrackState& s = states_[key(sourceId, trackId)];
    if (s.lastPlayedAt.isValid() && s.lastPlayedAt >= playedAtUtc)
        return;
    s.lastPlayedAt = playedAtUtc;
    emit changed(sourceId, trackId);
}

void TrackStates::setStreamQuality(const QString& sourceId, const QString& trackId, const StreamQuality& quality)
{
    if (quality.codec.isEmpty() && quality.bitrateKbps <= 0)
        return;
    TrackState& s = states_[key(sourceId, trackId)];
    StreamQuality known = quality;
    // The same stream resolved again: its source still can't tell the
    // bitrate, but the file has.
    if (known.bitrateKbps <= 0 && s.streamQuality.has_value() && s.streamQuality->codec == known.codec)
        known.bitrateKbps = s.streamQuality->bitrateKbps;
    if (s.streamQuality == known)
        return;
    s.streamQuality = known;
    emit changed(sourceId, trackId);
}

void TrackStates::requestStreamQuality(const QString& sourceId, const QString& trackId)
{
    const auto it = states_.constFind(key(sourceId, trackId));
    if (it == states_.constEnd() || !it->streamQuality.has_value() || it->streamQuality->bitrateKbps <= 0)
        emit streamQualityWanted(sourceId, trackId);
}

void TrackStates::setUnavailable(const QString& sourceId, const QString& trackId)
{
    TrackState& s = states_[key(sourceId, trackId)];
    if (s.unavailable)
        return;
    s.unavailable = true;
    emit changed(sourceId, trackId);
    emit availabilityChanged(sourceId, trackId);
}

void TrackStates::clearUnavailable(const QString& sourceId, const QString& trackId)
{
    const auto it = states_.find(key(sourceId, trackId));
    if (it == states_.end() || !it->unavailable)
        return;
    it->unavailable = false;
    emit changed(sourceId, trackId);
    emit availabilityChanged(sourceId, trackId);
}

} // namespace Library

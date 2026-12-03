#include "Dispatcher.h"

#include <algorithm>

#include "NowPlaying.h"
#include "Registry.h"

namespace Hotkeys {

namespace {
constexpr int kVolumeStep = 5;
constexpr qint64 kSeekStepMs = 10'000;
} // namespace

Dispatcher::Dispatcher(ViewModel::NowPlaying& nowPlaying, Registry& registry, QObject* parent)
    : QObject(parent)
    , nowPlaying_(nowPlaying)
    , registry_(registry)
{
}

void Dispatcher::trigger(const QString& actionId, const QString& activationToken)
{
    if (const ActionInfo* entry = infoById(actionId))
        trigger(entry->action, activationToken);
}

QString Dispatcher::artists() const
{
    QString artists;
    const Track& track = nowPlaying_.track();
    for (int i = 0; i < track.artists.size(); ++i) {
        if (i > 0)
            artists += QStringLiteral(", ");
        artists += track.artists[i].name;
    }
    return artists;
}

Dispatcher::Notice Dispatcher::trackNotice(const QString& title) const
{
    Notice notice;
    notice.title = title;
    if (!nowPlaying_.hasTrack())
        return notice;
    const Track& track = nowPlaying_.track();
    const QString artists = this->artists();
    notice.body = artists.isEmpty() ? track.title : track.title + QStringLiteral(" — ") + artists;
    notice.coverUrl = track.coverUrl.value_or(QString());
    if (notice.coverUrl.isEmpty() && track.album.has_value())
        notice.coverUrl = track.album->coverUrl.value_or(QString());
    return notice;
}

void Dispatcher::trigger(Action action, const QString& activationToken)
{
    const Binding binding = registry_.binding(action);
    const auto say = [&](const Notice& notice) {
        if (binding.notify)
            emit noticeRequested(notice);
    };
    const auto sound = [&](Playback::Cue cue) {
        if (binding.sound)
            emit cueRequested(cue);
    };

    switch (action) {
        case Action::ShowPlayer:
            emit showPlayerRequested(activationToken);
            break;
        case Action::PlayPause:
            nowPlaying_.togglePause();
            break;
        case Action::Next:
            nowPlaying_.next();
            break;
        case Action::Previous:
            nowPlaying_.previous();
            break;
        case Action::SeekBackward:
            nowPlaying_.seek(nowPlaying_.positionMs() - kSeekStepMs);
            break;
        case Action::SeekForward:
            nowPlaying_.seek(nowPlaying_.positionMs() + kSeekStepMs);
            break;
        case Action::Stop:
            nowPlaying_.stop();
            break;
        case Action::VolumeUp:
        case Action::VolumeDown: {
            const int step = action == Action::VolumeUp ? kVolumeStep : -kVolumeStep;
            nowPlaying_.setVolume(std::clamp(nowPlaying_.volume() + step, 0, 100));
            say({ tr("Volume"), tr("%1%").arg(nowPlaying_.volume()), { } });
            break;
        }
        case Action::ToggleQuiet:
            nowPlaying_.setQuiet(!nowPlaying_.quiet());
            say({ tr("Quiet mode"), nowPlaying_.quiet() ? tr("On") : tr("Off"), { } });
            break;
        case Action::Like: {
            const ViewModel::NowPlaying::Feedback feedback = nowPlaying_.feedback();
            if (!feedback.likeSupported) {
                say({ tr("Like"), tr("Nothing to like"), { } });
                break;
            }
            if (feedback.likeBusy)
                break;
            const Notice notice = trackNotice(feedback.liked ? tr("Removed from liked") : tr("Liked"));
            nowPlaying_.setLiked(!feedback.liked);
            say(notice);
            sound(feedback.liked ? Playback::Cue::Unlike : Playback::Cue::Like);
            break;
        }
        case Action::Dislike: {
            const ViewModel::NowPlaying::Feedback feedback = nowPlaying_.feedback();
            if (!feedback.dislikeSupported) {
                say({ tr("Dislike"), tr("Nothing to dislike"), { } });
                break;
            }
            if (feedback.dislikeBusy)
                break;
            // Before the call: a dislike moves on to the next track at once,
            // and the notice is about the one that was disliked.
            const Notice notice = trackNotice(feedback.disliked ? tr("Dislike removed") : tr("Disliked"));
            nowPlaying_.setDisliked(!feedback.disliked);
            say(notice);
            sound(feedback.disliked ? Playback::Cue::Undislike : Playback::Cue::Dislike);
            break;
        }
        case Action::Download: {
            const ViewModel::NowPlaying::Feedback feedback = nowPlaying_.feedback();
            if (!nowPlaying_.hasTrack() || !feedback.downloadSupported) {
                say({ tr("Download"), tr("Nothing to download"), { } });
                break;
            }
            if (feedback.downloadBusy)
                break;
            const Notice notice = trackNotice(tr("Downloading"));
            nowPlaying_.download();
            say(notice);
            sound(Playback::Cue::Download);
            break;
        }
        case Action::ShowTrack: {
            // Always shown, whatever the binding says: it is the whole action.
            if (!nowPlaying_.hasTrack()) {
                emit noticeRequested({ tr("Now playing"), tr("Nothing is playing"), { } });
                break;
            }
            // Laid out as the track change notification is: the title, then the artists.
            Notice notice = trackNotice(nowPlaying_.track().title);
            notice.body = artists();
            emit noticeRequested(notice);
            break;
        }
    }
}

} // namespace Hotkeys

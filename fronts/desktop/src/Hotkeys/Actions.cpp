#include "Actions.h"

namespace Hotkeys {

namespace {
// Ctrl+Alt+Shift: free in KDE's default shortcuts, unlike the Meta+Alt group
// (Plasma, KWin and the screen reader take P, Left, Right and S).
QKeySequence chord(Qt::Key key) { return QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | key); }

} // namespace

const QList<ActionInfo>& actions()
{
    static const QList<ActionInfo> list = {
        { Action::ShowPlayer, QStringLiteral("showPlayer"), QT_TRANSLATE_NOOP("Hotkeys", "Show or hide the player"),
            chord(Qt::Key_M), true, false },
        { Action::PlayPause, QStringLiteral("playPause"), QT_TRANSLATE_NOOP("Hotkeys", "Play / pause"),
            chord(Qt::Key_P), true, false },
        { Action::Next, QStringLiteral("next"), QT_TRANSLATE_NOOP("Hotkeys", "Next track"), chord(Qt::Key_N), true,
            false },
        { Action::Previous, QStringLiteral("previous"), QT_TRANSLATE_NOOP("Hotkeys", "Previous track"),
            chord(Qt::Key_B), true, false },
        { Action::SeekBackward, QStringLiteral("seekBackward"), QT_TRANSLATE_NOOP("Hotkeys", "Rewind"),
            chord(Qt::Key_Left), true, false },
        { Action::SeekForward, QStringLiteral("seekForward"), QT_TRANSLATE_NOOP("Hotkeys", "Fast forward"),
            chord(Qt::Key_Right), true, false },
        { Action::Stop, QStringLiteral("stop"), QT_TRANSLATE_NOOP("Hotkeys", "Stop"), chord(Qt::Key_S), true, false },
        { Action::VolumeUp, QStringLiteral("volumeUp"), QT_TRANSLATE_NOOP("Hotkeys", "Volume up"), chord(Qt::Key_Up),
            true, true, false },
        { Action::VolumeDown, QStringLiteral("volumeDown"), QT_TRANSLATE_NOOP("Hotkeys", "Volume down"),
            chord(Qt::Key_Down), true, true, false },
        { Action::ToggleQuiet, QStringLiteral("toggleQuiet"), QT_TRANSLATE_NOOP("Hotkeys", "Quiet mode on / off"),
            chord(Qt::Key_Q), true, true, false },
        { Action::Like, QStringLiteral("like"), QT_TRANSLATE_NOOP("Hotkeys", "Like / unlike"), chord(Qt::Key_L), true,
            true, true, true },
        { Action::Dislike, QStringLiteral("dislike"), QT_TRANSLATE_NOOP("Hotkeys", "Dislike / remove dislike"),
            chord(Qt::Key_D), true, true, false, true },
        { Action::Download, QStringLiteral("download"), QT_TRANSLATE_NOOP("Hotkeys", "Download track"), QKeySequence(),
            true, true, true, true },
        // No notice setting: the notification is all it does.
        { Action::ShowTrack, QStringLiteral("showTrack"), QT_TRANSLATE_NOOP("Hotkeys", "Show the current track"),
            chord(Qt::Key_I), true, false },
    };
    return list;
}

const ActionInfo& info(Action action)
{
    for (const ActionInfo& entry : actions()) {
        if (entry.action == action)
            return entry;
    }
    return actions().first();
}

const ActionInfo* infoById(const QString& id)
{
    for (const ActionInfo& entry : actions()) {
        if (entry.id == id)
            return &entry;
    }
    return nullptr;
}

} // namespace Hotkeys

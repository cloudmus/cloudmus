#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <optional>

namespace Rpc {

// A volume that's plugged in, but can't be read.
struct BlockedVolume {
    enum class Reason {
        Permission, // the user hasn't let the app read the storage
        System, // this system doesn't show such volumes to apps
    };
    QString title;
    Reason reason = Reason::Permission;
};

// The media library the front's platform keeps, such as Android's
// MediaStore, for the sources that ask for it (capability hostMedia,
// docs/protocol.md §7.10). The desktop has none.
class HostMedia : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    // The file media.setLibrary names, written anew for each revision;
    // empty while there's none yet.
    virtual QString libraryPath() const = 0;
    virtual qint64 revision() const = 0;
    // What a source asked for with media/wanted: everything on the device,
    // or only what this app saved. The platform may have to ask the user
    // for the first; changed() follows either way.
    virtual void want(const QString& sourceId, bool all) = 0;
    // Everything was asked for, and the platform waits for the user to
    // allow it.
    virtual bool permissionNeeded() const { return false; }
    // Plugged in and unreadable, for the user to be told; none when it's
    // unplugged or can be read.
    virtual std::optional<BlockedVolume> blockedVolume() const { return std::nullopt; }
    // Deletes these items (a source's catalog.deleteTracks handed them back,
    // docs/protocol.md §7.11); the platform may ask the user first. A new
    // revision follows.
    virtual void remove(const QStringList& uris) { Q_UNUSED(uris); }

signals:
    // A new revision of the library is written.
    void changed();
    void permissionNeededChanged();
    void blockedVolumeChanged();
    // The volume mounted at `path` is about to be unmounted: whoever has its
    // files open closes them at once. Android kills the processes that don't,
    // seconds later. The library without it follows in changed().
    void volumeLeaving(const QString& path);
    // Some of remove()'s items wait for the user's yes, which the app asks
    // for with its own window.
    void removalNeedsConsent(const QStringList& uris);
};

} // namespace Rpc

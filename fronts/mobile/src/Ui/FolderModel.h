#pragma once

#include <QAbstractListModel>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QtQml/qqmlregistration.h>

namespace Ui {

// What a folder holds, for PathPicker: folders first, then files, each by name
// as a person counts ("2" before "10", the locale's own order), hidden ones
// left out, and with `extensions` only the files of those kinds. The folder is
// read on a worker thread (a USB drive can take seconds), and a read that's no
// longer the one asked for is dropped as it comes. Nothing stays open between
// reads and nothing is watched: Android kills the processes that hold files on
// a drive that's being ejected.
class FolderModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY pathChanged)
    // Lower case with no dot ("mp3"); none: every file.
    Q_PROPERTY(QStringList extensions READ extensions WRITE setExtensions NOTIFY extensionsChanged)
    Q_PROPERTY(State state READ state NOTIFY stateChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Role {
        NameRole = Qt::UserRole + 1,
        PathRole,
        IsDirRole,
    };
    enum State {
        Idle, // no folder asked for
        Loading,
        Ready,
        Empty, // read, and there is nothing to show in it
        Denied, // it's there and the app may not read it
        Gone, // not there (a drive taken out), or not a folder
    };
    Q_ENUM(State)

    // One entry of a folder, as the worker hands it over.
    struct Entry {
        QString name;
        QString path;
        bool isDir = false;
    };
    struct Reading {
        State state = Ready;
        QVector<Entry> entries;
    };

    explicit FolderModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = { }) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString path() const { return path_; }
    void setPath(const QString& path);
    QStringList extensions() const { return extensions_; }
    void setExtensions(const QStringList& extensions);
    State state() const { return state_; }

    // Reads the folder again, as it may have changed (the permission was
    // given, a drive came back).
    Q_INVOKABLE void reload();
    // The folder's own name for the path bar, and the one above it ("" at "/").
    Q_INVOKABLE static QString parentPath(const QString& path);
    // Whether `path` is a folder that can be listed at all: for the start.
    Q_INVOKABLE static bool isFolder(const QString& path);
    Q_INVOKABLE static bool isFile(const QString& path);
    // Audio files' extensions (Files::audioExtensions()).
    Q_INVOKABLE static QStringList audioExtensions();

    // The worker's part, apart from the model for a test to call.
    static Reading read(const QString& path, const QStringList& extensions);

signals:
    void pathChanged();
    void extensionsChanged();
    void stateChanged();
    void countChanged();

private:
    void start();
    void setState(State state);
    // The new folder's entries in the old one's rows: a view keeps what it
    // built for them, as building it all anew took it several frames.
    void replace(const QVector<Entry>& entries);

    QString path_;
    QStringList extensions_;
    State state_ = Idle;
    QVector<Entry> entries_;
    // Counted up for each read: an answer that isn't the last one's is old.
    int generation_ = 0;
};

} // namespace Ui

#include "FolderModel.h"

#include "AudioFiles.h"

#include <QCollator>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

namespace Ui {

FolderModel::FolderModel(QObject* parent)
    : QAbstractListModel(parent)
{
}

int FolderModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : int(entries_.size());
}

QVariant FolderModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= entries_.size())
        return { };
    const Entry& entry = entries_.at(index.row());
    switch (role) {
    case NameRole:
        return entry.name;
    case PathRole:
        return entry.path;
    case IsDirRole:
        return entry.isDir;
    default:
        return { };
    }
}

QHash<int, QByteArray> FolderModel::roleNames() const
{
    return { { NameRole, "name" }, { PathRole, "path" }, { IsDirRole, "isDir" } };
}

void FolderModel::setPath(const QString& path)
{
    if (path == path_)
        return;
    path_ = path;
    emit pathChanged();
    start();
}

void FolderModel::setExtensions(const QStringList& extensions)
{
    QStringList lowered;
    for (const QString& extension : extensions)
        lowered.append(extension.toLower());
    if (lowered == extensions_)
        return;
    extensions_ = lowered;
    emit extensionsChanged();
    if (!path_.isEmpty())
        start();
}

void FolderModel::reload()
{
    if (!path_.isEmpty())
        start();
}

QString FolderModel::parentPath(const QString& path)
{
    QDir dir(path);
    return dir.cdUp() ? dir.absolutePath() : QString();
}

bool FolderModel::isFolder(const QString& path)
{
    return !path.isEmpty() && QFileInfo(path).isDir();
}

bool FolderModel::isFile(const QString& path)
{
    return !path.isEmpty() && QFileInfo(path).isFile();
}

QStringList FolderModel::audioExtensions()
{
    return Files::audioExtensions();
}

void FolderModel::setState(State state)
{
    if (state == state_)
        return;
    state_ = state;
    emit stateChanged();
}

void FolderModel::start()
{
    ++generation_;
    if (path_.isEmpty()) {
        beginResetModel();
        entries_.clear();
        endResetModel();
        emit countChanged();
        setState(Idle);
        return;
    }
    // The rows of the old folder stay in view meanwhile: a flash of nothing at
    // each step down would be worse than a moment of the old list.
    setState(Loading);
    // One watcher for each read, as the old one's answer is dropped by its
    // generation and must not block the next.
    const int generation = generation_;
    auto* watcher = new QFutureWatcher<Reading>(this);
    connect(watcher, &QFutureWatcher<Reading>::finished, this, [this, watcher, generation] {
        const Reading reading = watcher->result();
        watcher->deleteLater();
        if (generation != generation_)
            return;
        replace(reading.entries);
        emit countChanged();
        setState(reading.state);
    });
    watcher->setFuture(QtConcurrent::run(&FolderModel::read, path_, extensions_));
}

void FolderModel::replace(const QVector<Entry>& entries)
{
    const qsizetype kept = std::min(entries_.size(), entries.size());
    if (entries_.size() > kept) {
        beginRemoveRows({ }, int(kept), int(entries_.size()) - 1);
        entries_.resize(kept);
        endRemoveRows();
    }
    if (kept > 0) {
        std::copy_n(entries.cbegin(), kept, entries_.begin());
        emit dataChanged(index(0), index(int(kept) - 1));
    }
    if (entries.size() > kept) {
        beginInsertRows({ }, int(kept), int(entries.size()) - 1);
        entries_ = entries;
        endInsertRows();
    }
}

FolderModel::Reading FolderModel::read(const QString& path, const QStringList& extensions)
{
    Reading reading;
    const QFileInfo info(path);
    if (!info.exists() || !info.isDir()) {
        reading.state = Gone;
        return reading;
    }
    const QDir dir(path);
    // QDir's own test: read and search permission.
    if (!info.isReadable() || !info.isExecutable()) {
        reading.state = Denied;
        return reading;
    }
    // Hidden ones aren't listed by default: names with a dot at the start.
    const QFileInfoList list = dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System);
    for (const QFileInfo& item : list) {
        const bool isDir = item.isDir();
        if (!isDir) {
            if (!item.isFile())
                continue;
            if (!extensions.isEmpty() && !extensions.contains(item.suffix().toLower()))
                continue;
        }
        reading.entries.append({ item.fileName(), item.absoluteFilePath(), isDir });
    }
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::stable_sort(reading.entries.begin(), reading.entries.end(), [&](const Entry& a, const Entry& b) {
        if (a.isDir != b.isDir)
            return a.isDir;
        return collator.compare(a.name, b.name) < 0;
    });
    // A folder that lists as nothing, with its permission missing, is how some
    // Androids refuse (no error, an empty answer): not told from empty here;
    // the picker knows the volume's `readable`.
    reading.state = reading.entries.isEmpty() ? Empty : Ready;
    return reading;
}

} // namespace Ui

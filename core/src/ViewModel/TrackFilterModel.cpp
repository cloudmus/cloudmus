#include "TrackFilterModel.h"

#include <algorithm>
#include <utility>

#include "Models.h"
#include "TrackListModel.h"

namespace ViewModel {

bool matchesFilter(const QString& text, const QString& needle)
{
    return text.contains(needle, Qt::CaseInsensitive);
}

void TrackFilterModel::setSourceModel(QAbstractItemModel* model)
{
    beginResetModel();
    if (sourceModel())
        sourceModel()->disconnect(this);
    QAbstractProxyModel::setSourceModel(model);
    rows_ = acceptedRows();
    if (model) {
        using Model = QAbstractItemModel;
        connect(model, &Model::rowsInserted, this,
            [this](const QModelIndex&, int first, int last) { sourceInserted(first, last); });
        connect(model, &Model::rowsAboutToBeRemoved, this,
            [this](const QModelIndex&, int first, int last) { sourceAboutToBeRemoved(first, last); });
        connect(model, &Model::rowsRemoved, this,
            [this](const QModelIndex&, int first, int last) { sourceRemoved(first, last); });
        connect(model, &Model::rowsAboutToBeMoved, this,
            [this](const QModelIndex&, int first, int last, const QModelIndex&, int before) {
                sourceAboutToBeMoved(first, last, before);
            });
        connect(model, &Model::rowsMoved, this,
            [this](const QModelIndex&, int first, int last, const QModelIndex&, int before) {
                sourceMoved(first, last, before);
            });
        connect(model, &Model::dataChanged, this, &TrackFilterModel::sourceChanged);
        connect(model, &Model::modelAboutToBeReset, this, [this]() { beginResetModel(); });
        connect(model, &Model::modelReset, this, [this]() {
            rows_ = acceptedRows();
            endResetModel();
        });
    }
    endResetModel();
}

void TrackFilterModel::setNeedle(const QString& needle)
{
    const QString trimmed = needle.trimmed();
    if (trimmed == needle_)
        return;
    needle_ = trimmed;
    refilter();
}

int TrackFilterModel::sourceRow(int row) const { return row >= 0 && row < rows_.size() ? rows_[row] : -1; }

QModelIndex TrackFilterModel::mapToSource(const QModelIndex& index) const
{
    const int row = index.isValid() && sourceModel() ? sourceRow(index.row()) : -1;
    return row < 0 ? QModelIndex() : sourceModel()->index(row, index.column());
}

QModelIndex TrackFilterModel::mapFromSource(const QModelIndex& index) const
{
    if (!index.isValid())
        return {};
    const int row = lowerBound(index.row());
    return row < rows_.size() && rows_[row] == index.row() ? createIndex(row, index.column()) : QModelIndex();
}

QModelIndex TrackFilterModel::index(int row, int column, const QModelIndex& parent) const
{
    return hasIndex(row, column, parent) ? createIndex(row, column) : QModelIndex();
}

bool TrackFilterModel::accepts(int sourceRow) const
{
    if (needle_.isEmpty())
        return true;
    const Track track = sourceModel()->index(sourceRow, 0).data(TrackListModel::TrackRole).value<Track>();
    if (matchesFilter(track.title, needle_))
        return true;
    for (const Artist& artist : track.artists) {
        if (matchesFilter(artist.name, needle_))
            return true;
    }
    return track.album.has_value() && matchesFilter(track.album->title, needle_);
}

QList<int> TrackFilterModel::acceptedRows() const
{
    QList<int> rows;
    const int count = sourceModel() ? sourceModel()->rowCount() : 0;
    for (int row = 0; row < count; ++row) {
        if (accepts(row))
            rows.append(row);
    }
    return rows;
}

int TrackFilterModel::lowerBound(int sourceRow) const
{
    return int(std::lower_bound(rows_.cbegin(), rows_.cend(), sourceRow) - rows_.cbegin());
}

void TrackFilterModel::refilter()
{
    const QList<int> wanted = acceptedRows();
    const auto isWanted = [&wanted](int row) { return std::binary_search(wanted.cbegin(), wanted.cend(), row); };
    for (int last = int(rows_.size()) - 1; last >= 0; --last) {
        if (isWanted(rows_[last]))
            continue;
        int first = last;
        while (first > 0 && !isWanted(rows_[first - 1]))
            --first;
        beginRemoveRows({}, first, last);
        rows_.remove(first, last - first + 1);
        endRemoveRows();
        last = first;
    }
    for (int first = 0; first < wanted.size(); ++first) {
        if (first < rows_.size() && rows_[first] == wanted[first])
            continue;
        int last = first;
        while (last + 1 < wanted.size() && (first >= rows_.size() || wanted[last + 1] < rows_[first]))
            ++last;
        beginInsertRows({}, first, last);
        rows_.insert(first, last - first + 1, 0);
        std::copy(wanted.cbegin() + first, wanted.cbegin() + last + 1, rows_.begin() + first);
        endInsertRows();
        first = last;
    }
}

void TrackFilterModel::sourceInserted(int first, int last)
{
    const int at = lowerBound(first);
    for (int row = at; row < rows_.size(); ++row)
        rows_[row] += last - first + 1;
    QList<int> fresh;
    for (int row = first; row <= last; ++row) {
        if (accepts(row))
            fresh.append(row);
    }
    if (fresh.isEmpty())
        return;
    beginInsertRows({}, at, at + int(fresh.size()) - 1);
    rows_.insert(at, fresh.size(), 0);
    std::copy(fresh.cbegin(), fresh.cend(), rows_.begin() + at);
    endInsertRows();
}

void TrackFilterModel::sourceAboutToBeRemoved(int first, int last)
{
    const int from = lowerBound(first);
    const int to = lowerBound(last + 1);
    if (from == to)
        return;
    beginRemoveRows({}, from, to - 1);
    rows_.remove(from, to - from);
    endRemoveRows();
}

void TrackFilterModel::sourceRemoved(int first, int last)
{
    for (int row = lowerBound(first); row < rows_.size(); ++row)
        rows_[row] -= last - first + 1;
}

void TrackFilterModel::sourceAboutToBeMoved(int first, int last, int before)
{
    const int from = lowerBound(first);
    const int to = lowerBound(last + 1);
    movedCount_ = to - from;
    if (movedCount_ == 0)
        return;
    if (splitMoves_) {
        beginRemoveRows({}, from, to - 1);
        rows_.remove(from, movedCount_);
        endRemoveRows();
    } else {
        // Among the rows shown it may stay where it is.
        const int target = lowerBound(before);
        moving_ = (target < from || target > to) && beginMoveRows({}, from, to - 1, {}, target);
    }
}

void TrackFilterModel::sourceMoved(int first, int last, int before)
{
    const int count = last - first + 1;
    // Where each row went. With split moves the moved ones aren't here.
    for (int& row : rows_) {
        if (row >= first && row <= last)
            row += before > last ? before - last - 1 : before - first;
        else if (row > last && row < before)
            row -= count;
        else if (row >= before && row < first)
            row += count;
    }
    if (splitMoves_) {
        if (movedCount_ > 0) {
            const int start = before > last ? before - count : before;
            QList<int> shown;
            for (int row = start; row < start + count; ++row) {
                if (accepts(row))
                    shown.append(row);
            }
            const int at = lowerBound(start);
            beginInsertRows({}, at, at + int(shown.size()) - 1);
            rows_.insert(at, shown.size(), 0);
            std::copy(shown.cbegin(), shown.cend(), rows_.begin() + at);
            endInsertRows();
        }
    } else {
        std::sort(rows_.begin(), rows_.end());
        if (std::exchange(moving_, false))
            endMoveRows();
    }
    movedCount_ = 0;
}

void TrackFilterModel::sourceChanged(
    const QModelIndex& topLeft, const QModelIndex& bottomRight, const QList<int>& roles)
{
    // What's searched may have changed with it.
    if (!needle_.isEmpty() && (roles.isEmpty() || roles.contains(TrackListModel::TrackRole)))
        refilter();
    const int from = lowerBound(topLeft.row());
    const int to = lowerBound(bottomRight.row() + 1);
    if (from < to)
        emit dataChanged(index(from, 0), index(to - 1, 0), roles);
}

} // namespace ViewModel

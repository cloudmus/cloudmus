#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QVariantHash>

#include <functional>

namespace ViewModel {

// Rows of plain values, for lists small enough to rebuild whole: a new list
// of the same length only tells of the rows that differ, so a cover arriving
// doesn't throw a view's scroll position away. A reset replaces delegates
// when the rows belong to another context. Roles are fixed: a replica
// learns them when it connects.
class RowsModel : public QAbstractListModel {
    Q_OBJECT

public:
    explicit RowsModel(const QList<QByteArray>& roles, QObject* parent = nullptr);

    void setRows(const QList<QVariantHash>& rows, bool reset = false);

    // A role whose rows hold a cover's address: a view gets what `resolve`
    // makes of it, only for the rows it shows — in a long list, not every
    // cover is fetched. coverReady() tells of the rows with that cover.
    void setCovers(const QByteArray& role, std::function<QString(const QString& url)> resolve);
    void coverReady(const QString& url);

    int rowCount(const QModelIndex& parent = { }) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override { return roles_; }

private:
    QHash<int, QByteArray> roles_;
    QList<QVariantHash> rows_;
    int coverRole_ = -1;
    std::function<QString(const QString& url)> resolveCover_;
};

} // namespace ViewModel

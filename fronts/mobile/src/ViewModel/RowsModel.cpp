#include "RowsModel.h"

namespace ViewModel {

RowsModel::RowsModel(const QList<QByteArray>& roles, QObject* parent)
    : QAbstractListModel(parent)
{
    int role = Qt::UserRole + 1;
    for (const QByteArray& name : roles)
        roles_.insert(role++, name);
}

void RowsModel::setRows(const QList<QVariantHash>& rows, bool reset)
{
    if (reset || rows.size() != rows_.size()) {
        beginResetModel();
        rows_ = rows;
        endResetModel();
        return;
    }
    for (int row = 0; row < rows.size(); ++row) {
        if (rows[row] != rows_[row]) {
            rows_[row] = rows[row];
            emit dataChanged(index(row), index(row));
        }
    }
}

int RowsModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : int(rows_.size()); }

QVariant RowsModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= rows_.size())
        return { };
    const QVariant value = rows_[index.row()].value(QString::fromLatin1(roles_.value(role)));
    return role == coverRole_ ? QVariant(resolveCover_(value.toString())) : value;
}

void RowsModel::setCovers(const QByteArray& role, std::function<QString(const QString& url)> resolve)
{
    coverRole_ = roles_.key(role);
    resolveCover_ = std::move(resolve);
}

void RowsModel::coverReady(const QString& url)
{
    const QString name = QString::fromLatin1(roles_.value(coverRole_));
    for (int row = 0; row < rows_.size(); ++row) {
        if (rows_[row].value(name).toString() == url)
            emit dataChanged(index(row), index(row), { coverRole_ });
    }
}

} // namespace ViewModel

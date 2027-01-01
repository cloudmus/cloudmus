#pragma once

#include <QAbstractProxyModel>
#include <QList>
#include <QString>

namespace ViewModel {

bool matchesFilter(const QString& text, const QString& needle);

// A TrackListModel's rows that match what was typed: a case-insensitive
// substring of the title, an artist's name or the album. Lives where the rows
// are: over a replica, a filter would pull every row through the socket.
//
// Not a QSortFilterProxyModel: that one tells of a moved row as of a new
// layout, which Qt Remote Objects turns into a reset, and a view in the other
// process goes back to the top of the list.
class TrackFilterModel : public QAbstractProxyModel {
    Q_OBJECT

public:
    using QAbstractProxyModel::QAbstractProxyModel;

    // Tells of a moved row as of one gone and one come. For a model that goes
    // over Qt Remote Objects: of a move, its replica (Qt 6.7) keeps what it had
    // read of the rows passed, under the wrong numbers.
    void setSplitMoves(bool split) { splitMoves_ = split; }

    void setSourceModel(QAbstractItemModel* model) override;

    // The row of the source model behind a row here; -1 if there's none.
    int sourceRow(int row) const;

    QModelIndex mapToSource(const QModelIndex& index) const override;
    QModelIndex mapFromSource(const QModelIndex& index) const override;
    QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override;
    QModelIndex parent(const QModelIndex&) const override { return {}; }
    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(rows_.size()); }
    int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : 1; }

public slots:
    void setNeedle(const QString& needle);

private:
    bool accepts(int sourceRow) const;
    QList<int> acceptedRows() const;
    // The first row here whose source row is at least that.
    int lowerBound(int sourceRow) const;
    // Shows just the rows that match now, the ones that did staying.
    void refilter();
    void sourceInserted(int first, int last);
    void sourceAboutToBeRemoved(int first, int last);
    void sourceRemoved(int first, int last);
    void sourceAboutToBeMoved(int first, int last, int before);
    void sourceMoved(int first, int last, int before);
    void sourceChanged(const QModelIndex& topLeft, const QModelIndex& bottomRight, const QList<int>& roles);

    QString needle_;
    QList<int> rows_; // the source's rows shown, in its order
    bool splitMoves_ = false;
    int movedCount_ = 0; // of the move under way: the rows shown of it
    bool moving_ = false; // beginMoveRows() was called for it
};

} // namespace ViewModel

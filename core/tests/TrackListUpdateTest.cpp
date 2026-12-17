#include <QAbstractItemModelTester>
#include <QPersistentModelIndex>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTest>

#include "Models.h"
#include "TrackFilterModel.h"
#include "TrackListModel.h"

namespace Tests {

namespace {

using Entry = ViewModel::TrackListModel::MixedSourceEntry;

QList<Entry> rows(const QStringList& ids)
{
    QList<Entry> result;
    for (const QString& id : ids) {
        Track track;
        track.id = id;
        track.title = id;
        track.durationMs = 1000;
        result.append({ QStringLiteral("src"), track, QDateTime() });
    }
    return result;
}

QStringList ids(const ViewModel::TrackListModel& model)
{
    QStringList result;
    for (const Track& track : model.allTracks())
        result.append(track.id);
    return result;
}

// The queue's rows, edited by hand.
class QueueRows : public ViewModel::TrackListModel {
public:
    using TrackListModel::updateQueueTracks;
};

} // namespace

// What a view showing the list keeps: its scroll position and what's drawn, as
// long as nothing says the whole list is another.
class TrackListUpdateTest : public QObject {
    Q_OBJECT

    ViewModel::TrackListModel model_;

private slots:
    void init() { model_.setMixedSourceTracks(rows(QStringList { "a", "b", "c", "d" })); }

    void theSameListTellsNothing()
    {
        QSignalSpy reset(&model_, &QAbstractItemModel::modelReset);
        QSignalSpy removed(&model_, &QAbstractItemModel::rowsRemoved);
        QSignalSpy inserted(&model_, &QAbstractItemModel::rowsInserted);
        QSignalSpy changed(&model_, &QAbstractItemModel::dataChanged);
        model_.updateMixedSourceTracks(rows(QStringList { "a", "b", "c", "d" }));
        QCOMPARE(reset.size() + removed.size() + inserted.size() + changed.size(), 0);
    }

    void theFilterFollowsTheList_data()
    {
        QTest::addColumn<bool>("split");
        QTest::addColumn<QString>("needle");
        QTest::newRow("all") << false << QString();
        QTest::newRow("filtered") << false << QStringLiteral("odd");
        QTest::newRow("all-split") << true << QString();
        QTest::newRow("filtered-split") << true << QStringLiteral("odd");
    }

    // Whatever is done to the list, the filter shows what matches, in order, and
    // neither resets nor tells of a new layout: a view keeps its place.
    void theFilterFollowsTheList()
    {
        QFETCH(bool, split);
        QFETCH(QString, needle);
        quint64 uid = 0;
        const auto fresh = [&uid]() {
            Track track;
            ++uid;
            track.id = QString::number(uid);
            track.title = track.id + (uid % 2 ? QStringLiteral(" odd") : QStringLiteral(" even"));
            return Entry { QStringLiteral("src"), track, QDateTime(), uid };
        };
        QList<Entry> entries;
        for (int i = 0; i < 12; ++i)
            entries.append(fresh());
        QueueRows source;
        source.updateQueueTracks(entries);
        ViewModel::TrackFilterModel filter;
        filter.setSplitMoves(split);
        filter.setSourceModel(&source);
        filter.setNeedle(needle);
        const QAbstractItemModelTester tester(&filter, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy reset(&filter, &QAbstractItemModel::modelReset);
        QSignalSpy layout(&filter, &QAbstractItemModel::layoutChanged);
        QSignalSpy moved(&filter, &QAbstractItemModel::rowsMoved);
        QRandomGenerator random(7);
        for (int step = 0; step < 400; ++step) {
            const int at = random.bounded(int(entries.size()));
            switch (random.bounded(4)) {
                case 0:
                    if (entries.size() > 3)
                        entries.removeAt(at);
                    break;
                case 1:
                    entries.insert(at, fresh());
                    break;
                default:
                    entries.move(at, random.bounded(int(entries.size())));
                    break;
            }
            source.updateQueueTracks(entries);
            QStringList wanted;
            for (const Entry& entry : std::as_const(entries)) {
                if (entry.track.title.contains(needle))
                    wanted.append(entry.track.title);
            }
            QStringList shown;
            for (int row = 0; row < filter.rowCount(); ++row) {
                const QModelIndex index = filter.index(row, 0);
                shown.append(index.data(ViewModel::TrackListModel::TitleRole).toString());
                QCOMPARE(filter.mapFromSource(filter.mapToSource(index)), index);
            }
            QCOMPARE(shown, wanted);
        }
        QCOMPARE(reset.size(), 0);
        QCOMPARE(layout.size(), 0);
        QCOMPARE(moved.isEmpty(), split);

        filter.setNeedle(QStringLiteral("even"));
        for (int row = 0; row < filter.rowCount(); ++row)
            QVERIFY(filter.index(row, 0).data(ViewModel::TrackListModel::TitleRole).toString().contains("even"));
        filter.setNeedle({});
        QCOMPARE(filter.rowCount(), int(entries.size()));
        QCOMPARE(reset.size(), 0);
    }

    // The track that plays changing touches its row and the one before, not
    // every row: a view in another process fetches each row it's told of.
    void theCurrentTrackTouchesTwoRows()
    {
        model_.setCurrentTrack(QStringLiteral("src"), QStringLiteral("a"));
        QSignalSpy changed(&model_, &QAbstractItemModel::dataChanged);
        model_.setCurrentTrack(QStringLiteral("src"), QStringLiteral("c"));
        QCOMPARE(changed.size(), 2);
        QCOMPARE(changed.at(0).at(0).value<QModelIndex>().row(), 0);
        QCOMPARE(changed.at(0).at(1).value<QModelIndex>().row(), 0);
        QCOMPARE(changed.at(1).at(0).value<QModelIndex>().row(), 2);
        QVERIFY(model_.index(2).data(ViewModel::TrackListModel::IsCurrentRole).toBool());
        QVERIFY(!model_.index(0).data(ViewModel::TrackListModel::IsCurrentRole).toBool());
    }

    // History's rows kept in place take their new time of play.
    void aKeptRowTakesItsNewPlayTime()
    {
        QList<Entry> again = rows(QStringList { "a", "b", "c", "d" });
        again[1].playedAt = QDateTime::fromSecsSinceEpoch(1000);
        QSignalSpy changed(&model_, &QAbstractItemModel::dataChanged);
        model_.updateMixedSourceTracks(again);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(changed.first().at(0).value<QModelIndex>().row(), 1);
    }

    void aStationGrowingOnlyAddsToTheEnd()
    {
        QSignalSpy reset(&model_, &QAbstractItemModel::modelReset);
        QSignalSpy inserted(&model_, &QAbstractItemModel::rowsInserted);
        model_.updateMixedSourceTracks(rows(QStringList { "a", "b", "c", "d", "e", "f" }));
        QCOMPARE(reset.size(), 0);
        QCOMPARE(inserted.size(), 1);
        QCOMPARE(inserted.first().at(1).toInt(), 4);
        QCOMPARE(inserted.first().at(2).toInt(), 5);
        QCOMPARE(ids(model_), (QStringList { "a", "b", "c", "d", "e", "f" }));
    }

    // What was played and downloaded stays; what's ahead is another now.
    void aStationReplacesOnlyWhatsAhead()
    {
        QSignalSpy reset(&model_, &QAbstractItemModel::modelReset);
        QSignalSpy removed(&model_, &QAbstractItemModel::rowsRemoved);
        QSignalSpy inserted(&model_, &QAbstractItemModel::rowsInserted);
        model_.updateMixedSourceTracks(rows(QStringList { "a", "b", "x", "y", "z" }));
        QCOMPARE(reset.size(), 0);
        QCOMPARE(removed.first().at(1).toInt(), 2);
        QCOMPARE(removed.first().at(2).toInt(), 3);
        QCOMPARE(inserted.first().at(1).toInt(), 2);
        QCOMPARE(inserted.first().at(2).toInt(), 4);
        QCOMPARE(ids(model_), (QStringList { "a", "b", "x", "y", "z" }));
    }

    void whatAStationLetsGoOfGoesFromTheStart()
    {
        QSignalSpy reset(&model_, &QAbstractItemModel::modelReset);
        QSignalSpy removed(&model_, &QAbstractItemModel::rowsRemoved);
        model_.updateMixedSourceTracks(rows(QStringList { "c", "d", "e" }));
        QCOMPARE(reset.size(), 0);
        QCOMPARE(removed.first().at(1).toInt(), 0);
        QCOMPARE(removed.first().at(2).toInt(), 1);
        QCOMPARE(ids(model_), (QStringList { "c", "d", "e" }));
    }

    void aRowFromTheMiddleGoesAlone()
    {
        QSignalSpy reset(&model_, &QAbstractItemModel::modelReset);
        QSignalSpy removed(&model_, &QAbstractItemModel::rowsRemoved);
        QSignalSpy inserted(&model_, &QAbstractItemModel::rowsInserted);
        model_.updateMixedSourceTracks(rows(QStringList { "a", "c", "d" }));
        QCOMPARE(reset.size(), 0);
        QCOMPARE(inserted.size(), 0);
        QCOMPARE(removed.first().at(1).toInt(), 1);
        QCOMPARE(removed.first().at(2).toInt(), 1);
        QCOMPARE(ids(model_), (QStringList { "a", "c", "d" }));
    }

    void aRepeatedTrackDoesntConfuseIt()
    {
        model_.setMixedSourceTracks(rows(QStringList { "a", "b", "a", "c" }));
        model_.updateMixedSourceTracks(rows(QStringList { "a", "b", "a", "c", "a" }));
        QCOMPARE(ids(model_), (QStringList { "a", "b", "a", "c", "a" }));
        model_.updateMixedSourceTracks(rows(QStringList { "b", "a", "x" }));
        QCOMPARE(ids(model_), (QStringList { "b", "a", "x" }));
    }

    void anotherListIsANewOne()
    {
        QSignalSpy reset(&model_, &QAbstractItemModel::modelReset);
        model_.updateMixedSourceTracks(rows(QStringList { "x", "y" }));
        QCOMPARE(reset.size(), 1);
        QCOMPARE(ids(model_), (QStringList { "x", "y" }));
    }

    void aRowThatLooksDifferentIsToldOf()
    {
        QSignalSpy changed(&model_, &QAbstractItemModel::dataChanged);
        QList<Entry> fresh = rows(QStringList { "a", "b", "c", "d" });
        fresh[1].track.title = QStringLiteral("B!");
        model_.updateMixedSourceTracks(fresh);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(changed.first().at(0).toModelIndex().row(), 1);
        QCOMPARE(model_.allTracks().at(1).title, QStringLiteral("B!"));
    }

    // A playlist with no picture always gets a glyph: the source's, else its kind's.
    void playlistCoverIconFallsBackToKind()
    {
        Playlist playlist;
        playlist.kind = QStringLiteral("playlist");
        QCOMPARE(ViewModel::playlistCoverIcon(playlist), QStringLiteral("playlist"));
        playlist.kind = QStringLiteral("liked");
        QCOMPARE(ViewModel::playlistCoverIcon(playlist), QStringLiteral("liked"));
        playlist.kind = QStringLiteral("radioStation");
        QCOMPARE(ViewModel::playlistCoverIcon(playlist), QStringLiteral("wave"));
        playlist.coverIcon = QString();
        QCOMPARE(ViewModel::playlistCoverIcon(playlist), QStringLiteral("wave"));
        playlist.coverIcon = QStringLiteral("album");
        QCOMPARE(ViewModel::playlistCoverIcon(playlist), QStringLiteral("album"));
        QCOMPARE(ViewModel::coverIconSymbol(QStringLiteral("liked")), QStringLiteral("favorite"));
        QVERIFY(ViewModel::coverIconSymbol(QStringLiteral("unknown")).isEmpty());
    }
};

QObject* makeTrackListUpdateTest() { return new TrackListUpdateTest; }

} // namespace Tests

#include "TrackListUpdateTest.moc"

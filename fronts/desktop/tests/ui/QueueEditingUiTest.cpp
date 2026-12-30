#include <QApplication>
#include <QContextMenuEvent>
#include <QImage>
#include <QLineEdit>
#include <QMenu>
#include <QDataStream>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QUrl>
#include <QTest>

#include <memory>

#include "ActiveTracks.h"
#include "CurrentTrackButton.h"
#include "DesktopCore.h"
#include "FakeBackend.h"
#include "MainWindow.h"
#include "QueueListView.h"
#include "TestSupport.h"
#include "TrackRowDelegate.h"

namespace Tests {

class QueueEditingUiTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        installFakeBackendManifest();
        // Silence that really plays: a track with no stream would be skipped
        // past, moving the queue on under the test.
        QVERIFY(audio_.isValid());
        QFile file(audio_.filePath(QStringLiteral("silence.wav")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        constexpr quint32 kRate = 8000;
        constexpr quint32 kBytes = kRate * 120;
        QDataStream wav(&file);
        wav.setByteOrder(QDataStream::LittleEndian);
        wav.writeRawData("RIFF", 4);
        wav << quint32(36 + kBytes);
        wav.writeRawData("WAVEfmt ", 8);
        wav << quint32(16) << quint16(1) << quint16(1) << kRate << kRate << quint16(1) << quint16(8);
        wav.writeRawData("data", 4);
        wav << kBytes;
        file.write(QByteArray(kBytes, char(0x80)));
    }

    void init()
    {
        Config::Settings settings;
        settings.setIntroductionSeen(true);
        settings.setSidebarSelection({});
        settings.setResumePlaybackAtStartup(false);

        core_ = std::make_unique<App::DesktopCore>();
        window_ = std::make_unique<Ui::MainWindow>(*core_);
        window_->resize(1000, 700);
        window_->show();
        window_->activateWindow();
        QVERIFY(QTest::qWaitForWindowExposed(window_.get()));
        core_->sourceManager().startAll();
        QTRY_VERIFY(!core_->sources().playlists(kSource).isEmpty());
        view_ = window_->findChild<Ui::QueueListView*>(QStringLiteral("trackListView"));
        QVERIFY(view_);
        button_ = view_->findChild<Ui::CurrentTrackButton*>(QStringLiteral("currentTrackButton"));
        QVERIFY(button_);

        QVector<Playback::QueueEntry> entries;
        for (int i = 0; i < kCount; ++i) {
            Track track;
            // A URL of its own for each, all of them the one file.
            track.id = QUrl::fromLocalFile(audio_.path()).toString() + QLatin1Char('/')
                + QStringLiteral("./").repeated(i) + QStringLiteral("silence.wav");
            track.title = QStringLiteral("t%1").arg(i);
            track.durationMs = 120000;
            entries.append({ kSource, track });
        }
        Playlist playlist {};
        playlist.id = QStringLiteral("queue-test");
        playlist.title = QStringLiteral("Queue test");
        playlist.kind = QStringLiteral("playlist");
        core_->activePlaylist().activate({ kSource, playlist }, entries, kPlaying);
        QTRY_VERIFY(core_->playback().hasCurrentTrack() && !core_->playback().isStarting());
        QTRY_COMPARE(view_->model()->rowCount(), kCount);
        QTRY_VERIFY(view_->viewport()->height() > 6 * view_->sizeHintForRow(0));
        view_->setFocus();
        view_->scrollToTop();
    }

    void cleanup()
    {
        for (Rpc::RpcClient* client : core_->sourceManager().clients())
            await(client->shutdown());
        window_.reset();
        core_.reset();
    }

    void deleteRemovesTheSelectionAndSelectsANeighbor()
    {
        click(4);
        QTest::keyClick(view_, Qt::Key_Delete);
        QCOMPARE(view_->model()->rowCount(), kCount - 1);
        QCOMPARE(title(4), QStringLiteral("t5"));
        QCOMPARE(view_->currentIndex().row(), 4);
        QVERIFY(view_->selectionModel()->isSelected(view_->currentIndex()));
        QVERIFY(view_->hasFocus());

        click(4);
        click(6, Qt::ControlModifier);
        QTest::keyClick(view_, Qt::Key_Delete);
        QCOMPARE(view_->model()->rowCount(), kCount - 3);
        QCOMPARE(title(4), QStringLiteral("t6"));
        QCOMPARE(title(5), QStringLiteral("t8"));
        QCOMPARE(view_->currentIndex().row(), 5);

        // The one that plays stays.
        click(kPlaying);
        QTest::keyClick(view_, Qt::Key_Delete);
        QCOMPARE(view_->model()->rowCount(), kCount - 3);
    }

    void theMenuRemovesAndMovesToTheEnd()
    {
        QVERIFY(chooseFromMenu(5, QStringLiteral("Remove from queue")));
        QCOMPARE(view_->model()->rowCount(), kCount - 1);
        QCOMPARE(title(5), QStringLiteral("t6"));

        QVERIFY(chooseFromMenu(5, QStringLiteral("Add to the end")));
        QCOMPARE(view_->model()->rowCount(), kCount - 1);
        QCOMPARE(title(kCount - 2), QStringLiteral("t6"));

        QVERIFY(!chooseFromMenu(kPlaying, QStringLiteral("Remove from queue")));
    }

    void playNextMovesTheEntry()
    {
        QVERIFY(chooseFromMenu(7, QStringLiteral("Play next")));
        QCOMPARE(view_->model()->rowCount(), kCount);
        QCOMPARE(title(kPlaying + 1), QStringLiteral("t7"));
        QCOMPARE(title(7), QStringLiteral("t6"));

        QVERIFY(!chooseFromMenu(kPlaying, QStringLiteral("Play next")));
        QVERIFY(!chooseFromMenu(kPlaying + 1, QStringLiteral("Play next")));
        QVERIFY(chooseFromMenu(0, QStringLiteral("Play next")));
        QCOMPARE(view_->model()->rowCount(), kCount);
        // The playing one has moved up a row, with the moved one after it.
        QCOMPARE(title(kPlaying - 1), QStringLiteral("t2"));
        QCOMPARE(title(kPlaying), QStringLiteral("t0"));
    }

    void draggingMovesARowDownUpAndAcrossThePlayingOne()
    {
        drag(4, 7);
        QCOMPARE(title(7), QStringLiteral("t4"));
        QCOMPARE(title(4), QStringLiteral("t5"));
        QCOMPARE(view_->currentIndex().row(), 7);

        drag(7, 4);
        QCOMPARE(title(4), QStringLiteral("t4"));
        QCOMPARE(title(7), QStringLiteral("t7"));

        drag(5, 0);
        QCOMPARE(title(0), QStringLiteral("t5"));
        QCOMPARE(title(kPlaying + 1), QStringLiteral("t2"));
        QCOMPARE(view_->model()->rowCount(), kCount);
    }

    void aClickSelectsAndADoubleClickPlays()
    {
        click(5);
        QCOMPARE(view_->currentIndex().row(), 5);
        QCOMPARE(title(5), QStringLiteral("t5"));
        QTest::mouseDClick(view_->viewport(), Qt::LeftButton, {}, center(5));
        QTest::mouseRelease(view_->viewport(), Qt::LeftButton, {}, center(5));
        QTRY_COMPARE(core_->playback().currentTrack().title, QStringLiteral("t5"));
    }

    void theCurrentRowCannotBeDragged()
    {
        press(kPlaying);
        moveTo(center(6));
        QVERIFY(!view_->isDragging());
        release(center(6));
        QCOMPARE(title(kPlaying), QStringLiteral("t2"));
    }

    void escapeCancelsADrag()
    {
        startDrag(4, 8);
        QVERIFY(view_->isDragging());
        QTest::keyClick(view_, Qt::Key_Escape);
        QVERIFY(!view_->isDragging());
        release(center(8));
        QCOMPARE(title(4), QStringLiteral("t4"));
    }

    void aDragSurvivesTheQueueChanging()
    {
        startDrag(5, 8);
        QVERIFY(view_->isDragging());
        // A row above goes, and one comes in at the end.
        QVERIFY(core_->activePlaylist().removeFromQueue(uid(1)));
        Track added;
        added.id = QStringLiteral("added");
        added.title = added.id;
        core_->activePlaylist().addToQueue(kSource, added);
        QVERIFY(view_->isDragging());
        QCOMPARE(view_->model()->rowCount(), kCount);
        moveTo(center(8));
        release(center(8));
        QCOMPARE(title(8), QStringLiteral("t5"));
        QCOMPARE(view_->model()->rowCount(), kCount);
    }

    void aDragOfARemovedRowIsCancelled()
    {
        startDrag(5, 8);
        QVERIFY(core_->activePlaylist().removeFromQueue(uid(5)));
        QVERIFY(!view_->isDragging());
        release(center(8));
        QCOMPARE(view_->model()->rowCount(), kCount - 1);
        QCOMPARE(title(5), QStringLiteral("t6"));
        QCOMPARE(title(8), QStringLiteral("t9"));
    }

    void aDragOfTheRowThatStartsPlayingIsCancelled()
    {
        startDrag(5, 8);
        core_->activePlaylist().playRow(5);
        QVERIFY(!view_->isDragging());
        release(center(8));
        QCOMPARE(title(5), QStringLiteral("t5"));
    }

    void draggingPastTheEdgeScrolls()
    {
        startDrag(4, 6);
        moveTo(QPoint(center(6).x(), view_->viewport()->height() - 2));
        QTRY_VERIFY(view_->verticalScrollBar()->value() > 3 * view_->sizeHintForRow(0));
        release(QPoint(center(6).x(), view_->viewport()->height() - 2));
        QVERIFY(!view_->isDragging());
        int row = 0;
        while (title(row) != QStringLiteral("t4"))
            ++row;
        QVERIFY(row > 10);
    }

    void altArrowsMoveTheSelectedRow()
    {
        click(5);
        QTest::keyClick(view_, Qt::Key_Down, Qt::AltModifier);
        QCOMPARE(title(6), QStringLiteral("t5"));
        QCOMPARE(view_->currentIndex().row(), 6);
        QTest::keyClick(view_, Qt::Key_Up, Qt::AltModifier);
        QTest::keyClick(view_, Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(title(4), QStringLiteral("t5"));
        QCOMPARE(view_->currentIndex().row(), 4);
        click(0);
        QTest::keyClick(view_, Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(title(0), QStringLiteral("t0"));
        QCOMPARE(view_->model()->rowCount(), kCount);
    }

    void aFilteredListIsNotReordered()
    {
        auto* filter = window_->findChild<QLineEdit*>(QStringLiteral("trackListFilter"));
        QVERIFY(filter);
        filter->setText(QStringLiteral("t1"));
        QTRY_VERIFY(view_->model()->rowCount() < kCount);
        view_->setFocus();
        // "t1", "t10", …
        QCOMPARE(title(1), QStringLiteral("t10"));
        drag(1, 3);
        QCOMPARE(title(1), QStringLiteral("t10"));
        click(2);
        QTest::keyClick(view_, Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(title(2), QStringLiteral("t11"));
        QTest::keyClick(view_, Qt::Key_Delete);
        QCOMPARE(title(2), QStringLiteral("t12"));
        filter->clear();
        QCOMPARE(view_->model()->rowCount(), kCount - 1);
        drag(4, 6);
        QCOMPARE(title(6), QStringLiteral("t4"));
    }

    void theButtonPointsToThePlayingRowAndGoesThere()
    {
        QVERIFY(!button_->isOffered());
        view_->scrollToBottom();
        QTRY_VERIFY(button_->isOffered() && button_->isVisible());
        QVERIFY(button_->pointsUp());
        QTest::mouseClick(button_, Qt::LeftButton, {}, button_->rect().center());
        QTRY_VERIFY(!button_->isVisible());
        const QRect row = view_->visualRect(view_->model()->index(kPlaying, 0));
        QVERIFY(view_->viewport()->rect().intersects(row));

        QVERIFY(core_->activePlaylist().moveInQueue(uid(10), 0));
        core_->activePlaylist().playRow(kCount - 5);
        QTRY_COMPARE(core_->activePlaylist().currentRow(), kCount - 5);
        // The list follows what starts, then is scrolled away.
        QTest::qWait(400);
        view_->verticalScrollBar()->setValue(0);
        QTRY_VERIFY(button_->isOffered());
        QVERIFY(!button_->pointsUp());

        // Out of the way of a drag.
        startDrag(1, 3);
        QVERIFY(!button_->isOffered());
        release(center(3));
        QTRY_VERIFY(button_->isOffered());

        // And a filter that hides the row.
        window_->findChild<QLineEdit*>(QStringLiteral("trackListFilter"))->setText(QStringLiteral("t3"));
        QTRY_VERIFY(!button_->isOffered());
    }

    void playedRowsAreDimmed()
    {
        const auto rowImage = [this](int row) {
            QTest::mouseMove(window_.get(), QPoint(1, 1));
            view_->clearSelection();
            view_->setCurrentIndex({});
            return view_->viewport()->grab(view_->visualRect(view_->model()->index(row, 0))).toImage();
        };
        const auto played = [this](int row) {
            return view_->model()->index(row, 0).data(ViewModel::ActiveTracks::PlayedRole).toBool();
        };
        QVERIFY(played(0));
        QVERIFY(!played(4));
        const QImage before = rowImage(4);
        core_->activePlaylist().playRow(6);
        QTRY_COMPARE(core_->activePlaylist().currentRow(), 6);
        QTRY_VERIFY(!core_->playback().isStarting());
        QTest::qWait(400); // the greeting and any glide to the row
        view_->scrollToTop();
        QTRY_VERIFY(played(4) && played(kPlaying));
        QVERIFY(rowImage(4) != before);
    }

    void aRowDraggedSidewaysLeavesTheQueue()
    {
        swipe(4, view_->viewport()->width() * 2 / 5);
        QTRY_COMPARE(view_->model()->rowCount(), kCount - 1);
        QCOMPARE(title(4), QStringLiteral("t5"));
        QCOMPARE(view_->currentIndex().row(), 4);
        swipe(4, -view_->viewport()->width() * 2 / 5);
        QTRY_COMPARE(view_->model()->rowCount(), kCount - 2);
        QCOMPARE(title(4), QStringLiteral("t6"));
    }

    void aRowDraggedSidewaysALittleComesBack()
    {
        const int height = view_->sizeHintForRow(0);
        swipe(4, height - 5);
        QTest::qWait(400);
        QCOMPARE(view_->model()->rowCount(), kCount);

        // Further, but held there before it's let go: not thrown.
        const int further = height + 10;
        QVERIFY(further < view_->viewport()->width() / 4);
        startSwipe(4, further);
        QTest::qWait(200);
        release(center(4) + QPoint(further, 0));
        QTest::qWait(400);
        QCOMPARE(view_->model()->rowCount(), kCount);
        QCOMPARE(title(4), QStringLiteral("t4"));

        swipe(4, further);
        QTRY_COMPARE(view_->model()->rowCount(), kCount - 1);
    }

    void aSwipeTakesOnlyItsRowOutOfTheSelection()
    {
        click(4);
        click(6, Qt::ControlModifier);
        wheelSwipe(4, view_->viewport()->width() / 2);
        QTRY_COMPARE(view_->model()->rowCount(), kCount - 1);
        QCOMPARE(title(5), QStringLiteral("t6"));
        QVERIFY(view_->selectionModel()->isSelected(view_->model()->index(5, 0)));
        QCOMPARE(view_->selectionModel()->selectedRows().size(), 1);
    }

    void theCurrentRowCannotBeSwiped()
    {
        swipe(kPlaying, view_->viewport()->width() / 2);
        wheelSwipe(kPlaying, view_->viewport()->width() / 2);
        QTest::qWait(400);
        QCOMPARE(view_->model()->rowCount(), kCount);
    }

    void theGripOnlyMoves()
    {
        const QRect row = view_->visualRect(view_->model()->index(4, 0));
        const auto* delegate = qobject_cast<Ui::TrackRowDelegate*>(view_->itemDelegate());
        QVERIFY(delegate);
        const QPoint grip = delegate->gripHitRect(row).center();
        QTest::mousePress(view_->viewport(), Qt::LeftButton, {}, grip);
        moveTo(grip - QPoint(QApplication::startDragDistance() + 2, 0));
        QVERIFY(view_->isDragging());
        QVERIFY(!view_->isSwiping());
        release(grip);
        QCOMPARE(view_->model()->rowCount(), kCount);
    }

    void escapeCancelsASwipe()
    {
        const int far = view_->viewport()->width() / 2;
        startSwipe(4, far);
        QVERIFY(view_->isSwiping());
        QTest::keyClick(view_, Qt::Key_Escape);
        QVERIFY(!view_->isSwiping());
        moveTo(center(4) + QPoint(far + 10, 0));
        release(center(4) + QPoint(far + 10, 0));
        QTest::qWait(400);
        QCOMPARE(view_->model()->rowCount(), kCount);
        QCOMPARE(view_->selectionModel()->selectedRows().size(), 1);
    }

    void aSwipeOfARowThatGoesOrPlaysIsCancelled()
    {
        const int far = view_->viewport()->width() / 2;
        startSwipe(5, far);
        QVERIFY(core_->activePlaylist().removeFromQueue(uid(5)));
        QVERIFY(!view_->isSwiping());
        release(center(5) + QPoint(far, 0));
        QTest::qWait(400);
        QCOMPARE(view_->model()->rowCount(), kCount - 1);

        startSwipe(5, far);
        core_->activePlaylist().playRow(5);
        QVERIFY(!view_->isSwiping());
        release(center(5) + QPoint(far, 0));
        QTest::qWait(400);
        QCOMPARE(view_->model()->rowCount(), kCount - 1);
    }

    void aFilteredListIsSwiped()
    {
        auto* filter = window_->findChild<QLineEdit*>(QStringLiteral("trackListFilter"));
        filter->setText(QStringLiteral("t1"));
        QTRY_VERIFY(view_->model()->rowCount() < kCount);
        const int shown = view_->model()->rowCount();
        QCOMPARE(title(2), QStringLiteral("t11"));
        swipe(2, view_->viewport()->width() / 2);
        QTRY_COMPARE(view_->model()->rowCount(), shown - 1);
        QCOMPARE(title(2), QStringLiteral("t12"));
        filter->clear();
        QCOMPARE(view_->model()->rowCount(), kCount - 1);
    }

    void twoFingersSwipeARow()
    {
        const int far = view_->viewport()->width() / 2;
        wheelSwipe(5, -far);
        QTRY_COMPARE(view_->model()->rowCount(), kCount - 1);
        QCOMPARE(title(5), QStringLiteral("t6"));

        // What it goes on sending by itself is neither a swipe nor a scroll.
        const QPoint pos = center(5);
        wheel(pos, {}, Qt::ScrollBegin);
        wheel(pos, { 30, 2 }, Qt::ScrollUpdate);
        QVERIFY(view_->isSwiping());
        wheel(pos, { far, -60 }, Qt::ScrollMomentum);
        wheel(pos, {}, Qt::ScrollEnd);
        QTest::qWait(400);
        QCOMPARE(view_->model()->rowCount(), kCount - 1);
        QCOMPARE(view_->verticalScrollBar()->value(), 0);
    }

    void twoFingersSwipeWhereTheSystemTellsNoEnd()
    {
        const QPoint pos = center(5);
        for (int gone = 0; gone < view_->viewport()->width() / 2; gone += 25)
            wheel(pos, { 25, 0 }, Qt::NoScrollPhase, QPoint(205, 0));
        QVERIFY(view_->isSwiping());
        QTRY_COMPARE(view_->model()->rowCount(), kCount - 1);
        QCOMPARE(title(5), QStringLiteral("t6"));
    }

    void scrollingIsNoSwipe()
    {
        const QPoint pos = center(5);
        const int far = view_->viewport()->width();
        // Up and down first: it stays so.
        wheel(pos, {}, Qt::ScrollBegin);
        wheel(pos, { 5, -40 }, Qt::ScrollUpdate);
        wheel(pos, { far, -40 }, Qt::ScrollUpdate);
        QVERIFY(!view_->isSwiping());
        wheel(pos, {}, Qt::ScrollEnd);
        QTRY_VERIFY(view_->verticalScrollBar()->value() > 0);
        // A mouse's wheel, tilted.
        for (int i = 0; i < 20; ++i)
            wheel(pos, {}, Qt::NoScrollPhase, QPoint(120, 0));
        QVERIFY(!view_->isSwiping());
        QTest::qWait(400);
        QCOMPARE(view_->model()->rowCount(), kCount);
    }

    void aSwipeAtTheEndOfTheListTakesTheRightRow()
    {
        view_->scrollToBottom();
        const int row = kCount - 2;
        swipe(row, view_->viewport()->width() / 2);
        QTRY_COMPARE(view_->model()->rowCount(), kCount - 1);
        QCOMPARE(title(row), QStringLiteral("t39"));
        QCOMPARE(view_->verticalScrollBar()->value(), view_->verticalScrollBar()->maximum());
        // Another, with the rows still closing up.
        swipe(row, view_->viewport()->width() / 2);
        QTRY_COMPARE(view_->model()->rowCount(), kCount - 2);
        QCOMPARE(title(row - 1), QStringLiteral("t37"));
    }

    // The last one: shuffle stays on, as a setting.
    void aShuffledQueueIsEditedInItsPlayOrder()
    {
        const auto queueOrder = [this] {
            QStringList ids;
            for (const auto& entry : core_->playback().queue())
                ids.append(entry.track.id);
            return ids;
        };
        const QStringList before = queueOrder();
        core_->playback().setShuffle(true);
        QTRY_COMPARE(title(0), QStringLiteral("t2"));
        view_->scrollToTop();
        const QString dragged = title(3);
        const QString passed = title(4);
        drag(3, 6);
        QCOMPARE(title(6), dragged);
        QCOMPARE(title(3), passed);
        click(6);
        QTest::keyClick(view_, Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(title(5), dragged);
        QCOMPARE(queueOrder(), before);
    }

private:
    static constexpr int kCount = 40;
    static constexpr int kPlaying = 2;
    const QString kSource = QStringLiteral("fake");

    QString title(int row) const
    {
        return view_->model()->index(row, 0).data(ViewModel::TrackListModel::TitleRole).toString();
    }
    quint64 uid(int row) const
    {
        return view_->model()->index(row, 0).data(ViewModel::ActiveTracks::UidRole).toULongLong();
    }
    // Clear of the cover's play button.
    QPoint center(int row) const { return view_->visualRect(view_->model()->index(row, 0)).center(); }

    void click(int row, Qt::KeyboardModifiers modifiers = {})
    {
        QTest::mouseClick(view_->viewport(), Qt::LeftButton, modifiers, center(row));
    }
    void press(int row) { QTest::mousePress(view_->viewport(), Qt::LeftButton, {}, center(row)); }
    void moveTo(const QPoint& pos) { QTest::mouseMove(view_->viewport(), pos); }
    void release(const QPoint& pos) { QTest::mouseRelease(view_->viewport(), Qt::LeftButton, {}, pos); }
    void startDrag(int from, int to)
    {
        const QPoint target = center(to);
        press(from);
        moveTo(center(from) + QPoint(0, QApplication::startDragDistance() + 2));
        moveTo(target);
    }
    void drag(int from, int to)
    {
        const QPoint target = center(to);
        startDrag(from, to);
        release(target);
    }

    void startSwipe(int row, int distance)
    {
        const QPoint from = center(row);
        press(row);
        moveTo(from + QPoint((distance < 0 ? -1 : 1) * (QApplication::startDragDistance() + 2), 0));
        moveTo(from + QPoint(distance, 3));
    }
    void swipe(int row, int distance)
    {
        const QPoint to = center(row) + QPoint(distance, 3);
        startSwipe(row, distance);
        release(to);
    }
    void wheel(const QPoint& pos, const QPoint& pixels, Qt::ScrollPhase phase, const QPoint& angle = {})
    {
        QWheelEvent event(pos, view_->viewport()->mapToGlobal(pos), pixels, angle.isNull() ? pixels * 8 : angle,
            Qt::NoButton, Qt::NoModifier, phase, false);
        QApplication::sendEvent(view_->viewport(), &event);
    }
    void wheelSwipe(int row, int distance)
    {
        const QPoint pos = center(row);
        wheel(pos, {}, Qt::ScrollBegin);
        for (int i = 0; i < 10; ++i)
            wheel(pos, { distance / 10, 1 }, Qt::ScrollUpdate);
        wheel(pos, {}, Qt::ScrollEnd);
    }

    // Opens the row's menu and picks `text` from it; false if it's not there.
    bool chooseFromMenu(int row, const QString& text)
    {
        view_->scrollTo(view_->model()->index(row, 0));
        click(row);
        QContextMenuEvent event(
            QContextMenuEvent::Mouse, center(row), view_->viewport()->mapToGlobal(center(row)));
        QApplication::sendEvent(view_->viewport(), &event);
        QMenu* menu = nullptr;
        for (QMenu* candidate : window_->findChildren<QMenu*>()) {
            if (candidate->isVisible())
                menu = candidate;
        }
        if (menu == nullptr)
            return false;
        bool found = false;
        for (QAction* action : menu->actions()) {
            if (action->text() == text) {
                found = true;
                action->trigger();
                break;
            }
        }
        menu->close();
        QTest::qWait(10); // the menu deletes itself
        view_->setFocus();
        return found;
    }

    QTemporaryDir audio_;
    std::unique_ptr<App::DesktopCore> core_;
    std::unique_ptr<Ui::MainWindow> window_;
    Ui::QueueListView* view_ = nullptr;
    Ui::CurrentTrackButton* button_ = nullptr;
};

QObject* makeQueueEditingUiTest() { return new QueueEditingUiTest; }

} // namespace Tests

#include "QueueEditingUiTest.moc"

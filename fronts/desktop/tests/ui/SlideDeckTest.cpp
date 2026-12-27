#include <QApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>

#include "ReleaseSite.h"
#include "SlideDeck.h"

namespace Tests {

namespace {

QList<Ui::SlideDeck::Slide> slidesIn(const ReleaseSite& site, const QString& language)
{
    QList<Ui::SlideDeck::Slide> slides;
    for (const QVariant& value : site.slides(language)) {
        const QVariantMap slide = value.toMap();
        slides.append({ slide.value(QStringLiteral("seed")).toString(), slide.value(QStringLiteral("title")).toString(),
            slide.value(QStringLiteral("text")).toString() });
    }
    return slides;
}

QPushButton* buttonOf(QWidget* parent, const char* name)
{
    return parent->findChild<QPushButton*>(QLatin1String(name));
}

} // namespace

class SlideDeckTest : public QObject {
    Q_OBJECT

private slots:
    void goesThroughTheSlidesAndThePageAfterThem()
    {
        ReleaseSite site;
        Ui::SlideDeck deck;
        QLabel notes(QStringLiteral("notes"));
        deck.setSlides(slidesIn(site, QStringLiteral("en")));
        deck.setLastPage(&notes);
        deck.setNavigationButtons(true);
        QSignalSpy last(&deck, &Ui::SlideDeck::lastPageReached);
        QSignalSpy changed(&deck, &Ui::SlideDeck::currentChanged);
        deck.resize(deck.sizeHint());
        deck.show();
        QVERIFY(QTest::qWaitForWindowExposed(&deck));

        QCOMPARE(deck.pageCount(), site.slideCount() + 1);
        QCOMPARE(deck.current(), 0);
        QVERIFY(!notes.isVisible());
        QVERIFY(!buttonOf(&deck, "slideDeckBack")->isVisible());
        QVERIFY(buttonOf(&deck, "slideDeckNext")->isVisible());

        // By the buttons and the keys: the page after the slides comes last, and
        // only it counts as the last.
        QTest::mouseClick(buttonOf(&deck, "slideDeckNext"), Qt::LeftButton);
        QCOMPARE(deck.current(), 1);
        QVERIFY(buttonOf(&deck, "slideDeckBack")->isVisible());
        QKeyEvent right(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
        QKeyEvent left(QEvent::KeyPress, Qt::Key_Left, Qt::NoModifier);
        QVERIFY(deck.handleKey(&right, /*act=*/true));
        QCOMPARE(deck.current(), 2);
        QVERIFY(deck.handleKey(&left, /*act=*/true));
        QCOMPARE(deck.current(), 1);
        QCOMPARE(last.count(), 0);
        for (int i = 2; i < deck.pageCount(); ++i)
            deck.goTo(i);
        QCOMPARE(deck.current(), site.slideCount());
        QVERIFY(deck.onLast());
        QCOMPARE(last.count(), 1);
        QVERIFY(!buttonOf(&deck, "slideDeckNext")->isVisible());
        // It's in view once the glide to it is over.
        QTRY_VERIFY(notes.isVisible());
        deck.next();
        QCOMPARE(deck.current(), site.slideCount());
        QCOMPARE(last.count(), 1);

        // Back off it and on again: reached again.
        deck.previous();
        QTRY_VERIFY(!notes.isVisible());
        deck.next();
        QCOMPARE(last.count(), 2);

        // The same slides in another language: the page stays.
        deck.goTo(1, /*animate=*/false);
        const int changes = int(changed.count());
        deck.setSlides(slidesIn(site, QStringLiteral("ru")));
        QCOMPARE(deck.current(), 1);
        QCOMPARE(int(changed.count()), changes);
        QCOMPARE(
            deck.slides().first().title, site.slides(QStringLiteral("ru")).first().toMap().value("title").toString());
    }

    void aSingleSlideAloneIsTheLastPage()
    {
        ReleaseSite site;
        Ui::SlideDeck deck;
        QSignalSpy last(&deck, &Ui::SlideDeck::lastPageReached);
        deck.setSlides(slidesIn(site, QStringLiteral("en")).mid(0, 1));
        QCOMPARE(last.count(), 1);
        QVERIFY(deck.onLast());
        // A page after it: no longer the last.
        QLabel notes;
        deck.setLastPage(&notes);
        QVERIFY(!deck.onLast());
        deck.next();
        QCOMPARE(last.count(), 2);
    }

    void movesOnlyOnScreenOnASlide()
    {
        ReleaseSite site;
        Ui::SlideDeck deck;
        QLabel notes;
        deck.setSlides(slidesIn(site, QStringLiteral("en")));
        deck.setLastPage(&notes);
        deck.setArtPainter([](QPainter&, int, qreal, qint64) { });
        QVERIFY(!deck.isMoving());
        deck.show();
        QVERIFY(QTest::qWaitForWindowActive(&deck));
        QVERIFY(deck.isMoving());
        // The page after the slides has no picture.
        deck.goTo(deck.pageCount() - 1);
        QTRY_VERIFY(!deck.isMoving());
        deck.goTo(0);
        QTRY_VERIFY(deck.isMoving());
        deck.hide();
        QVERIFY(!deck.isMoving());
    }

    // Every word, whole, in every language and at every size from the
    // smallest.
    void wordsFit_data()
    {
        QTest::addColumn<QString>("language");
        QTest::addColumn<QSize>("size");
        ReleaseSite site;
        for (const QString& language : site.languages()) {
            QTest::addRow("%s least", qPrintable(language)) << language << Ui::SlideDeck::minimumDeckSize();
            QTest::addRow("%s hint", qPrintable(language)) << language << Ui::SlideDeck().sizeHint();
            QTest::addRow("%s narrow", qPrintable(language))
                << language << QSize(Ui::SlideDeck::minimumDeckSize().width(), 900);
            QTest::addRow("%s low", qPrintable(language))
                << language << QSize(1400, Ui::SlideDeck::minimumDeckSize().height());
            QTest::addRow("%s large", qPrintable(language)) << language << QSize(1920, 1080);
        }
    }

    void wordsFit()
    {
        QFETCH(QString, language);
        QFETCH(QSize, size);
        ReleaseSite site;
        Ui::SlideDeck deck;
        deck.setNavigationButtons(true);
        deck.setSlides(slidesIn(site, language));
        deck.resize(size);
        deck.show();
        QVERIFY(QTest::qWaitForWindowExposed(&deck));
        QVERIFY(deck.wordsFit());
    }
};

QObject* makeSlideDeckTest() { return new SlideDeckTest; }

} // namespace Tests

#include "SlideDeckTest.moc"

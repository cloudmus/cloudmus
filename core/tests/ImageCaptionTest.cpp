#include <QTest>

#include "ImageCaption.h"

namespace Tests {

namespace {

using Covers::ImageCaption;

QList<ImageCaption::Target> targets(const ImageCaption& caption)
{
    QList<ImageCaption::Target> result;
    for (const ImageCaption::Line& line : caption.lines())
        result.append(line.target);
    return result;
}

} // namespace

class ImageCaptionTest : public QObject {
    Q_OBJECT

private slots:
    void eachKindLeadsWithItsOwnTitle()
    {
        ImageCaption artist;
        artist.kind = ImageCaption::Kind::Artist;
        artist.title = QStringLiteral("A");
        QCOMPARE(targets(artist), QList<ImageCaption::Target>({ ImageCaption::Target::Artist }));

        ImageCaption album;
        album.kind = ImageCaption::Kind::Album;
        album.title = QStringLiteral("B");
        album.artist = QStringLiteral("A");
        QCOMPARE(
            targets(album), QList<ImageCaption::Target>({ ImageCaption::Target::Album, ImageCaption::Target::Artist }));

        ImageCaption track;
        track.kind = ImageCaption::Kind::Track;
        track.title = QStringLiteral("T");
        track.artist = QStringLiteral("A");
        track.album = QStringLiteral("B");
        QCOMPARE(targets(track),
            QList<ImageCaption::Target>(
                { ImageCaption::Target::Track, ImageCaption::Target::Artist, ImageCaption::Target::Album }));
    }

    void emptyPartsAreLeftOut()
    {
        ImageCaption track;
        track.kind = ImageCaption::Kind::Track;
        track.title = QStringLiteral("T");
        QCOMPARE(targets(track), QList<ImageCaption::Target>({ ImageCaption::Target::Track }));
        QCOMPARE(track.linesVariant().size(), 1);
    }

    void largePictureIsPreferredButNotRequired()
    {
        ImageCaption caption;
        caption.coverUrl = QStringLiteral("small");
        QCOMPARE(caption.bestUrl(), QStringLiteral("small"));
        caption.largeUrl = QStringLiteral("large");
        QCOMPARE(caption.bestUrl(), QStringLiteral("large"));
    }
};

QObject* makeImageCaptionTest() { return new ImageCaptionTest; }

} // namespace Tests

#include "ImageCaptionTest.moc"

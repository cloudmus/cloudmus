#include "SearchPanel.h"

#include <QScrollBar>
#include <QVBoxLayout>

#include "FlowLayout.h"
#include "OverlayScrollBar.h"
#include "PictureTile.h"
#include "ScrollEdgeFade.h"
#include "SmoothScroller.h"
#include "Spacing.h"
#include "Tokens.h"
#include "TrackListModel.h"

namespace Ui {

SearchPanel::SearchPanel(Covers::CoverArtCache* covers, QWidget* parent)
    : QScrollArea(parent)
    , covers_(covers)
{
    setObjectName(QStringLiteral("searchPanel"));
    setFrameShape(QFrame::NoFrame);
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFocusPolicy(Qt::NoFocus);
    auto* column = new QWidget(this);
    setWidget(column);
    column->setAutoFillBackground(false);
    viewport()->setAutoFillBackground(false);

    auto* layout = new QVBoxLayout(column);
    layout->setContentsMargins(Theme::Spacing::space4 - PictureTile::padding, Theme::Spacing::space1,
        Theme::Spacing::space4 - PictureTile::padding, Theme::Spacing::space4);
    layout->setSpacing(Theme::Spacing::space3);
    // Real results are many (of two services, about ten artists and thirty albums):
    // the first rows of each, the rest on request, so that the artists don't
    // push the albums off the screen.
    artists_ = TileSection::create(tr("Artists"), column, 0, 1);
    albums_ = TileSection::create(tr("Albums"), column, 0, 2);
    artists_.flow->parentWidget()->installEventFilter(this);
    albums_.flow->parentWidget()->installEventFilter(this);
    layout->addWidget(artists_.box);
    layout->addWidget(albums_.box);
    layout->addStretch(1);

    SmoothScroller::attach(this);
    ScrollEdgeFade::attach(this, [] { return Theme::palette().surface0; });
    OverlayScrollBar::attach(this);
}

void SearchPanel::setResults(const QList<ViewModel::Search::ArtistRow>& artists,
    const QList<ViewModel::Search::AlbumRow>& albums)
{
    QStringList keys;
    for (const auto& row : artists)
        keys.append(row.sourceId + QLatin1Char('/') + row.artist.id);
    fill(artists_, keys, [&](int i) {
        const auto& row = artists[i];
        auto* tile = new PictureTile(covers_, row.artist.name, QString(), row.artist.coverUrl.value_or(QString()),
            QStringLiteral("person"), /*round=*/true, artists_.flow->parentWidget());
        tile->setObjectName(QStringLiteral("searchArtistTile"));
        tile->setProperty("sourceId", row.sourceId);
        connect(tile, &PictureTile::clicked, this,
            [this, row] { emit artistActivated(row.sourceId, row.artist.id, row.artist.name); });
        connect(tile, &PictureTile::menuRequested, this,
            [this, row](const QPoint& pos) { emit artistMenuRequested(row.sourceId, row.artist, pos); });
        connect(tile, &PictureTile::imageRequested, this,
            [this, row](const QRect& from) { emit artistImageRequested(row.sourceId, row.artist, from); });
        return tile;
    });
    keys.clear();
    for (const auto& row : albums)
        keys.append(row.sourceId + QLatin1Char('/') + row.album.id);
    fill(albums_, keys, [&](int i) {
        const auto& row = albums[i];
        auto* tile = new PictureTile(covers_, row.album.title, ViewModel::albumSubtitle(row.album),
            row.album.coverUrl.value_or(QString()), QStringLiteral("album"), /*round=*/false,
            albums_.flow->parentWidget());
        tile->setObjectName(QStringLiteral("searchAlbumTile"));
        tile->setProperty("sourceId", row.sourceId);
        connect(tile, &PictureTile::clicked, this, [this, row] { emit albumActivated(row.sourceId, row.album); });
        connect(tile, &PictureTile::menuRequested, this,
            [this, row](const QPoint& pos) { emit albumMenuRequested(row.sourceId, row.album, pos); });
        connect(tile, &PictureTile::imageRequested, this,
            [this, row](const QRect& from) { emit albumImageRequested(row.sourceId, row.album, from); });
        return tile;
    });
    artists_.box->setVisible(!artists.isEmpty());
    albums_.box->setVisible(!albums.isEmpty());
    updateBadges();
}

void SearchPanel::fill(TileSection& section, const QStringList& keys, const std::function<PictureTile*(int)>& make)
{
    // A late source adds its rows among the ones shown, and a chip takes some
    // away: tiles made all over again would flicker, with covers fading in
    // once more.
    QHash<QString, QWidget*> kept;
    while (QLayoutItem* item = section.flow->takeAt(0)) {
        QWidget* widget = item->widget();
        const QString key = widget->property("resultKey").toString();
        if (keys.contains(key) && !kept.contains(key)) {
            kept.insert(key, widget);
        } else {
            // Later: this may be answering a click on one of them.
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
    for (int i = 0; i < keys.size(); ++i) {
        QWidget* tile = kept.take(keys[i]);
        if (!tile) {
            tile = make(i);
            tile->setProperty("resultKey", keys[i]);
        }
        section.flow->addWidget(tile);
    }
    section.flow->invalidate();
    section.fold();
}

void SearchPanel::showFromTop()
{
    artists_.collapse();
    albums_.collapse();
    verticalScrollBar()->setValue(0);
}

bool SearchPanel::eventFilter(QObject* watched, QEvent* event)
{
    // The width the rows have decides how many tiles are a row.
    if (event->type() == QEvent::Resize) {
        if (watched == artists_.flow->parentWidget())
            artists_.fold();
        else if (watched == albums_.flow->parentWidget())
            albums_.fold();
    }
    return QScrollArea::eventFilter(watched, event);
}

void SearchPanel::setSources(const QList<ViewModel::Search::Source>& sources, bool showSources)
{
    badges_.clear();
    if (showSources) {
        for (const auto& source : sources)
            badges_.insert(source.id, source.iconPath);
    }
    updateBadges();
}

bool SearchPanel::hasResults() const
{
    return artists_.flow->count() > 0 || albums_.flow->count() > 0;
}

void SearchPanel::focusFirstResult()
{
    const auto* flow = artists_.flow->count() > 0 ? artists_.flow : albums_.flow;
    if (const auto* item = flow->itemAt(0))
        item->widget()->setFocus();
}

void SearchPanel::updateBadges()
{
    for (const auto& section : { artists_, albums_ }) {
        for (int i = 0; i < section.flow->count(); ++i) {
            auto* tile = static_cast<PictureTile*>(section.flow->itemAt(i)->widget());
            tile->setBadgeIconPath(badges_.value(tile->property("sourceId").toString()));
        }
    }
}

} // namespace Ui

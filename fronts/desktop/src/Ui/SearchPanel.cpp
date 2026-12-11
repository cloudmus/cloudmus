#include "SearchPanel.h"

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
    artists_ = TileSection::create(tr("Artists"), column, 0);
    albums_ = TileSection::create(tr("Albums"), column, 0);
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
    artists_.clear();
    albums_.clear();
    for (const auto& row : artists) {
        auto* tile = new PictureTile(covers_, row.artist.name, QString(), row.artist.coverUrl.value_or(QString()),
            QStringLiteral("person"), /*round=*/true, artists_.flow->parentWidget());
        tile->setObjectName(QStringLiteral("searchArtistTile"));
        tile->setProperty("sourceId", row.sourceId);
        connect(tile, &PictureTile::clicked, this,
            [this, row] { emit artistActivated(row.sourceId, row.artist.id, row.artist.name); });
        connect(tile, &PictureTile::menuRequested, this,
            [this, row](const QPoint& pos) { emit artistMenuRequested(row.sourceId, row.artist, pos); });
        artists_.flow->addWidget(tile);
    }
    for (const auto& row : albums) {
        auto* tile = new PictureTile(covers_, row.album.title, ViewModel::albumSubtitle(row.album),
            row.album.coverUrl.value_or(QString()), QStringLiteral("album"), /*round=*/false,
            albums_.flow->parentWidget());
        tile->setObjectName(QStringLiteral("searchAlbumTile"));
        tile->setProperty("sourceId", row.sourceId);
        connect(tile, &PictureTile::clicked, this, [this, row] { emit albumActivated(row.sourceId, row.album); });
        connect(tile, &PictureTile::menuRequested, this,
            [this, row](const QPoint& pos) { emit albumMenuRequested(row.sourceId, row.album, pos); });
        albums_.flow->addWidget(tile);
    }
    artists_.box->setVisible(!artists.isEmpty());
    albums_.box->setVisible(!albums.isEmpty());
    updateBadges();
}

void SearchPanel::setSources(const QList<ViewModel::Search::Source>& sources)
{
    badges_.clear();
    int enabled = 0;
    for (const auto& source : sources) {
        if (source.enabled) {
            ++enabled;
            badges_.insert(source.id, source.iconPath);
        }
    }
    if (enabled < 2)
        badges_.clear();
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

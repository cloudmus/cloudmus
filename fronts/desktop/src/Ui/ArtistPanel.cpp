#include "ArtistPanel.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>

#include <functional>

#include "AboutBlock.h"
#include "FlowLayout.h"
#include "OpenArtist.h"
#include "OverlayScrollBar.h"
#include "PictureTile.h"
#include "ScrollEdgeFade.h"
#include "SmoothScroller.h"
#include "Spacing.h"
#include "Tokens.h"
#include "Typography.h"

namespace Ui {

namespace {
constexpr int kTilePadding = PictureTile::padding;
} // namespace

ArtistPanel::ArtistPanel(Covers::CoverArtCache* coverCache, QWidget* parent)
    : QWidget(parent)
    , coverCache_(coverCache)
{
    auto* scroll = new QScrollArea(this);
    scroll_ = scroll;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* column = new QWidget(scroll);
    scroll->setWidget(column);
    // After setWidget(), as in SourcePanel: transparent over the sheet.
    column->setAutoFillBackground(false);
    scroll->viewport()->setAutoFillBackground(false);
    scroll->setFocusPolicy(Qt::NoFocus); // Tab goes to the buttons inside
    SmoothScroller::attach(scroll);
    ScrollEdgeFade::attach(scroll, [] { return Theme::palette().surface0; });
    OverlayScrollBar::attach(scroll);

    status_ = new QLabel(column);
    status_->setProperty("secondary", true); // see StyleSheet.cpp's labelsBlock()
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    status_->setFont(Theme::font(Theme::TextStyle::Body));
    retryButton_ = new QPushButton(tr("Try again"), column);
    retryButton_->setObjectName(QStringLiteral("artistRetry"));
    retryButton_->setProperty("variant", "secondary");
    retryButton_->setFont(Theme::font(Theme::TextStyle::Button));
    connect(retryButton_, &QPushButton::clicked, this, &ArtistPanel::retryRequested);

    about_ = new AboutBlock(column);

    auto* layout = new QVBoxLayout(column);
    // The tiles reach out by the padding around their pictures, for the
    // pictures to line up with the texts.
    layout->setContentsMargins(Theme::Spacing::space4 - kTilePadding, Theme::Spacing::space1,
        Theme::Spacing::space4 - kTilePadding, Theme::Spacing::space4);
    layout->setSpacing(Theme::Spacing::space3);
    auto* about = new QVBoxLayout;
    about->setContentsMargins(kTilePadding, 0, kTilePadding, 0);
    about->setSpacing(Theme::Spacing::space3);
    about->addWidget(status_);
    about->addWidget(retryButton_, 0, Qt::AlignLeft);
    about->addWidget(about_);
    layout->addLayout(about);
    albums_ = TileSection::create(tr("Albums and singles"), column, 0);
    similar_ = TileSection::create(tr("Similar artists"), column, 0);
    layout->addWidget(albums_.box);
    layout->addWidget(similar_.box);
    layout->addStretch(1);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(scroll);

    reset();
}

void ArtistPanel::reset()
{
    about_->reset();
    filter_.clear();
    static_cast<QScrollArea*>(scroll_)->verticalScrollBar()->setValue(0);
    setArtist(ArtistDetails {}, false, QString());
}

void ArtistPanel::setArtist(const ArtistDetails& artist, bool loading, const QString& error)
{
    status_->setText(error.isEmpty() ? tr("Loading…") : error);
    status_->setVisible(loading || !error.isEmpty());
    retryButton_->setVisible(!error.isEmpty());

    artist_ = artist;
    about_->setAbout(artist.description.value_or(QString()), artist.links, artist.webUrl);

    albums_.clear();
    for (const Playlist& album : artist.albums) {
        auto* tile = new PictureTile(coverCache_, album.title, album.year ? QString::number(*album.year) : QString(),
            album.coverUrl.value_or(QString()), QStringLiteral("album"), /*round=*/false,
            albums_.flow->parentWidget());
        connect(tile, &PictureTile::clicked, this, [this, album]() { emit albumActivated(album); });
        connect(tile, &PictureTile::menuRequested, this,
            [this, album](const QPoint& globalPos) { emit albumMenuRequested(album, globalPos); });
        connect(tile, &PictureTile::imageRequested, this,
            [this, album](const QRect& from) { emit albumImageRequested(album, from); });
        albums_.flow->addWidget(tile);
    }

    similar_.clear();
    for (const SimilarArtist& other : artist.similar) {
        auto* tile = new PictureTile(coverCache_, other.name, QString(), other.coverUrl.value_or(QString()),
            QStringLiteral("person"), /*round=*/true, similar_.flow->parentWidget());
        connect(tile, &PictureTile::clicked, this, [this, other]() { emit similarActivated(other.id, other.name); });
        connect(tile, &PictureTile::menuRequested, this, [this, other](const QPoint& globalPos) {
            emit similarMenuRequested(SavedArtist { other.id, other.name, other.coverUrl }, globalPos);
        });
        connect(tile, &PictureTile::imageRequested, this, [this, other](const QRect& from) {
            emit similarImageRequested(SavedArtist { other.id, other.name, other.coverUrl }, from);
        });
        similar_.flow->addWidget(tile);
    }
    applyFilter();
}

void ArtistPanel::setFilter(const QString& filter)
{
    filter_ = filter.trimmed();
    applyFilter();
}

void ArtistPanel::applyFilter()
{
    const auto show = [](const TileSection& section, const std::function<bool(int)>& matches) {
        bool any = false;
        for (int i = 0; i < section.flow->count(); ++i) {
            const bool shown = matches(i);
            section.flow->itemAt(i)->widget()->setVisible(shown);
            any = any || shown;
        }
        section.box->setVisible(any);
    };
    // As OpenArtist filters them, by their places in the lists.
    show(albums_, [this](int i) { return ViewModel::OpenArtist::matches(artist_.albums[i], filter_); });
    show(similar_, [this](int i) { return ViewModel::OpenArtist::matches(artist_.similar[i], filter_); });
}

} // namespace Ui

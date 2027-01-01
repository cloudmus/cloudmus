#include "SourcePanel.h"

#include <QHBoxLayout>
#include <QContextMenuEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QVBoxLayout>

#include "AuthCard.h"
#include "CapabilityTags.h"
#include "Card.h"
#include "CoverArtCache.h"
#include "FlowLayout.h"
#include "GeneratedCoverArt.h"
#include "Icons.h"
#include "Models.h"
#include "OverlayScrollBar.h"
#include "PictureTile.h"
#include "Radius.h"
#include "ScrollEdgeFade.h"
#include "SectionTitle.h"
#include "SmoothScroller.h"
#include "SourcePage.h"
#include "Spacing.h"
#include "TabOrder.h"
#include "Tokens.h"
#include "TrackListModel.h"
#include "Typography.h"

namespace Ui {

using ViewModel::playlistCountText;
using ViewModel::TrackListModel;

namespace {
constexpr int kPlaylistRowHeight = 44;
constexpr int kPlaylistThumb = 32;
constexpr int kStarSide = 18;

// Small self-painted pieces — painted with the current Theme::palette()
// at paint time (no QSS), like the rest of the app's custom widgets.

// "N tracks" / "Radio".
QString caption(const Playlist& p)
{
    return p.kind == QStringLiteral("radioStation") ? QObject::tr("Radio") : playlistCountText(p);
}

// A line of secondary text, optionally led by a glyph.
class HintLine : public QWidget {
public:
    HintLine(QWidget* parent, const QString& glyph = QString())
        : QWidget(parent)
        , glyph_(glyph)
    {
        setFixedHeight(24);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    void setText(const QString& text)
    {
        text_ = text;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        int x = 0;
        if (!glyph_.isEmpty()) {
            constexpr int kSide = 16;
            Theme::icon(glyph_, Theme::IconColor::Accent, kSide)
                .paint(&painter, QRect(0, (height() - kSide) / 2, kSide, kSide));
            x = kSide + Theme::Spacing::space2;
        }
        painter.setFont(Theme::font(Theme::TextStyle::BodySecondary));
        painter.setPen(Theme::palette().inkSecondary);
        painter.drawText(rect().adjusted(x, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, text_);
    }

private:
    QString glyph_;
    QString text_;
};

// The source's playlists as clickable rows: cover thumbnail, title and a
// "N tracks" / "Radio" caption; hover highlight like the track lists. A
// star at the right edge of the hovered one makes it a favorite.
class PlaylistRows : public QWidget {
public:
    PlaylistRows(Covers::CoverArtCache* coverCache, QWidget* parent)
        : QWidget(parent)
        , coverCache_(coverCache)
    {
        setMouseTracking(true);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(coverCache_, &Covers::CoverArtCache::pixmapReady, this, qOverload<>(&QWidget::update));
    }

    void setPlaylists(const QList<Playlist>& playlists)
    {
        playlists_ = playlists;
        hovered_ = -1;
        setFixedHeight(int(playlists_.size()) * kPlaylistRowHeight);
        update();
    }

    std::function<void(const Playlist&)> onActivated;
    std::function<void(const Playlist&)> onFavoriteToggled;
    std::function<void(const Playlist&, const QPoint& globalPos)> onMenuRequested;
    // Middle click on a row with a cover; `from` is its thumbnail, in the window.
    std::function<void(const Playlist&, const QRect& from)> onImageRequested;

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        const Theme::Palette& pal = Theme::palette();
        const QFont titleFont = Theme::font(Theme::TextStyle::Body);
        const QFont captionFont = Theme::font(Theme::TextStyle::Caption);
        const QFontMetrics titleMetrics(titleFont);
        const QFontMetrics captionMetrics(captionFont);
        for (int i = 0; i < playlists_.size(); ++i) {
            const Playlist& p = playlists_[i];
            const QRect row(0, i * kPlaylistRowHeight, width(), kPlaylistRowHeight);
            if (i == hovered_) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(Theme::hoverFill(pal.surface0));
                painter.drawRoundedRect(row, Theme::Radius::md, Theme::Radius::md);
            }
            const QRect thumb = thumbRect(row);
            painter.save();
            QPainterPath clip;
            clip.addRoundedRect(thumb, Theme::Radius::sm, Theme::Radius::sm);
            painter.setClipPath(clip);
            QPixmap cover;
            const bool hasCover = p.coverUrl.has_value() && !p.coverUrl->isEmpty();
            if (hasCover)
                cover = coverCache_->pixmap(*p.coverUrl, thumb.size());
            if (cover.isNull())
                cover = generatedCover(p.title);
            painter.drawPixmap(thumb, cover);
            painter.restore();
            // The playlist's glyph over its generated cover, as on its page
            // (PlaylistSheet): a bare aura looked like a cover still loading.
            const QString symbol = hasCover ? QString() : ViewModel::coverIconSymbol(ViewModel::playlistCoverIcon(p));
            if (!symbol.isEmpty()) {
                const int side = kPlaylistThumb / 2;
                Theme::iconFromFile(
                    QStringLiteral(":/icons/symbols/%1.svg").arg(symbol), QColor(255, 255, 255, 235), side)
                    .paint(&painter,
                        QRect(thumb.center().x() - side / 2 + 1, thumb.center().y() - side / 2 + 1, side, side));
            }

            if (i == hovered_) {
                const QRect star = starRect(row);
                const QRect glyph(
                    star.center().x() - kStarSide / 2 + 1, star.center().y() - kStarSide / 2 + 1, kStarSide, kStarSide);
                Theme::icon(QStringLiteral("star_border"),
                    starHovered_ ? Theme::IconColor::Ink : Theme::IconColor::InkTertiary, kStarSide)
                    .paint(&painter, glyph);
            }

            const int textLeft = thumb.right() + 1 + Theme::Spacing::space3;
            const int textWidth = starRect(row).left() - textLeft - Theme::Spacing::space2;
            const int blockTop = row.top() + (row.height() - titleMetrics.height() - captionMetrics.height()) / 2;
            painter.setFont(titleFont);
            painter.setPen(pal.ink);
            painter.drawText(QRect(textLeft, blockTop, textWidth, titleMetrics.height()),
                Qt::AlignLeft | Qt::AlignVCenter, titleMetrics.elidedText(p.title, Qt::ElideRight, textWidth));
            painter.setFont(captionFont);
            painter.setPen(pal.inkSecondary);
            painter.drawText(QRect(textLeft, blockTop + titleMetrics.height(), textWidth, captionMetrics.height()),
                Qt::AlignLeft | Qt::AlignVCenter, caption(p));
        }
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        const QPoint pos = event->position().toPoint();
        const int row = rowAt(pos);
        const bool onStar = row >= 0 && starRect(rowRect(row)).contains(pos);
        if (onStar != starHovered_) {
            starHovered_ = onStar;
            setToolTip(onStar ? QObject::tr("Add to favorites") : QString());
            update();
        }
        setHovered(row);
    }
    void leaveEvent(QEvent*) override
    {
        starHovered_ = false;
        setHovered(-1);
    }
    void contextMenuEvent(QContextMenuEvent* event) override
    {
        const int row = rowAt(event->pos());
        if (row >= 0 && onMenuRequested)
            onMenuRequested(playlists_[row], event->globalPos());
    }
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        const QPoint pos = event->position().toPoint();
        const int row = rowAt(pos);
        if (event->button() == Qt::MiddleButton && row >= 0) {
            if (!playlists_[row].coverUrl.value_or(QString()).isEmpty() && onImageRequested) {
                const QRect thumb = thumbRect(rowRect(row));
                onImageRequested(playlists_[row], QRect(mapTo(window(), thumb.topLeft()), thumb.size()));
            }
            return;
        }
        if (event->button() != Qt::LeftButton || row < 0)
            return;
        if (starRect(rowRect(row)).contains(pos)) {
            if (onFavoriteToggled)
                onFavoriteToggled(playlists_[row]);
        } else if (onActivated) {
            onActivated(playlists_[row]);
        }
    }

private:
    QRect rowRect(int row) const { return QRect(0, row * kPlaylistRowHeight, width(), kPlaylistRowHeight); }

    static QRect thumbRect(const QRect& row)
    {
        const int pad = (kPlaylistRowHeight - kPlaylistThumb) / 2;
        return QRect(row.left() + pad, row.top() + pad, kPlaylistThumb, kPlaylistThumb);
    }

    // A square hit area at the row's right edge, as tall as the thumbnail.
    static QRect starRect(const QRect& row)
    {
        const int pad = (kPlaylistRowHeight - kPlaylistThumb) / 2;
        return QRect(row.right() + 1 - pad - kPlaylistThumb, row.top() + pad, kPlaylistThumb, kPlaylistThumb);
    }

    int rowAt(const QPoint& pos) const
    {
        const int row = pos.y() / kPlaylistRowHeight;
        return rect().contains(pos) && row < playlists_.size() ? row : -1;
    }

    void setHovered(int row)
    {
        if (row == hovered_)
            return;
        hovered_ = row;
        setCursor(row >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }


    QPixmap generatedCover(const QString& seed)
    {
        auto it = generated_.find(seed);
        if (it == generated_.end())
            it = generated_.insert(
                seed, generateCoverPlaceholder(seed, QSize(kPlaylistThumb, kPlaylistThumb) * devicePixelRatioF()));
        return it.value();
    }

    Covers::CoverArtCache* coverCache_;
    QList<Playlist> playlists_;
    QHash<QString, QPixmap> generated_;
    int hovered_ = -1;
    bool starHovered_ = false;
};
} // namespace

SourcePanel::SourcePanel(Covers::CoverArtCache* coverCache, QWidget* parent)
    : QWidget(parent)
    , coverCache_(coverCache)
{
    // Everything lives in one scrollable, top-aligned column — the auth
    // card can get tall (a multiline paste field) and a source can have
    // many playlists.
    auto* scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* column = new QWidget(scroll);
    scroll->setWidget(column);
    // After setWidget(), which turns the widget's autoFillBackground on —
    // the column is transparent over the sheet's own background.
    column->setAutoFillBackground(false);
    scroll->viewport()->setAutoFillBackground(false);
    SmoothScroller::attach(scroll);
    // The sheet's own background shows through this transparent column.
    ScrollEdgeFade::attach(scroll, [] { return Theme::palette().surface0; });
    OverlayScrollBar::attach(scroll);

    authCard_ = new AuthCard(column);
    connect(authCard_, &AuthCard::submitRequested, this,
        [this](const QJsonObject& fields) { emit submitRequested(currentSourceId_, fields); });
    connect(authCard_, &AuthCard::retryRequested, this, [this]() { emit retryRequested(currentSourceId_); });
    connect(authCard_, &AuthCard::browserRequested, this, [this]() { emit browserRequested(currentSourceId_); });
    authCard_->hide();

    // Not signed in yet: what there'll be to use.
    capabilitiesCard_ = new Card(column);
    capabilityTags_ = new CapabilityTags(capabilitiesCard_);
    auto* capabilitiesLayout = new QVBoxLayout(capabilitiesCard_);
    capabilitiesLayout->setContentsMargins(
        Theme::Spacing::space4, Theme::Spacing::space4, Theme::Spacing::space4, Theme::Spacing::space4);
    capabilitiesLayout->setSpacing(Theme::Spacing::space3);
    capabilitiesLayout->addWidget(new SectionTitle(tr("Capabilities"), capabilitiesCard_));
    capabilitiesLayout->addWidget(capabilityTags_);
    capabilitiesCard_->hide();

    auto* rows = new PlaylistRows(coverCache, column);
    rows->onActivated = [this](const Playlist& p) { emit playlistActivated(currentSourceId_, p); };
    rows->onFavoriteToggled = [this](const Playlist& p) { emit favoriteToggled(currentSourceId_, p.id); };
    rows->onMenuRequested = [this](const Playlist& p, const QPoint& globalPos) {
        emit playlistMenuRequested(currentSourceId_, p, globalPos);
    };
    rows->onImageRequested
        = [this](const Playlist& p, const QRect& from) { emit albumImageRequested(currentSourceId_, p, from); };
    playlistRows_ = rows;
    playlistsHint_ = new HintLine(column);

    favoritesGrid_ = addGrid(tr("Favorites"), column);
    artistsGrid_ = addGrid(tr("Artists"), column);
    albumsGrid_ = addGrid(tr("Albums"), column);
    othersTitle_ = new SectionTitle(tr("All playlists and stations"), column);

    // The same left margin as the sheet's header above it; the tiles reach out
    // by the padding around their pictures, for those to line up with it.
    auto* content = new QVBoxLayout(column);
    content->setContentsMargins(Theme::Spacing::space4 - PictureTile::padding, Theme::Spacing::space2,
        Theme::Spacing::space3, Theme::Spacing::space4);
    content->setSpacing(Theme::Spacing::space3);
    // A card as wide as the window is no good to read: these keep theirs.
    const auto addInset = [content](QWidget* widget, int maximumWidth = QWIDGETSIZE_MAX) {
        widget->setMaximumWidth(maximumWidth);
        auto* inset = new QHBoxLayout;
        inset->setContentsMargins(PictureTile::padding, 0, 0, 0);
        inset->addWidget(widget, 1);
        if (maximumWidth != QWIDGETSIZE_MAX)
            inset->addStretch(0);
        content->addLayout(inset);
    };
    constexpr int kCardMaxWidth = 640;
    addInset(authCard_, kCardMaxWidth);
    addInset(capabilitiesCard_, kCardMaxWidth);
    content->addWidget(favoritesGrid_.box);
    content->addWidget(artistsGrid_.box);
    content->addWidget(albumsGrid_.box);
    addInset(othersTitle_);
    addInset(playlistRows_);
    addInset(playlistsHint_);
    content->addStretch(1);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(scroll);
    scroll->setFocusPolicy(Qt::NoFocus); // Tab goes to the buttons inside
    chainTabOrder(this);

    connect(&Theme::notifier(), &Theme::Notifier::changed, this, [column]() { column->update(); });
    hide();
}

void SourcePanel::setSource(const QString& sourceId, const QString& sourceName, const QJsonObject& capabilities)
{
    currentSourceId_ = sourceId;
    authCard_->setSource(sourceId, sourceName);
    capabilityTags_->setCapabilities(ViewModel::SourcePage::capabilityIds(capabilities));
    show();
}

SourcePanel::Grid SourcePanel::addGrid(const QString& title, QWidget* column)
{
    Grid grid;
    grid.box = new QWidget(column);
    auto* layout = new QVBoxLayout(grid.box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(Theme::Spacing::space1);
    auto* heading = new QHBoxLayout;
    heading->setContentsMargins(PictureTile::padding, 0, 0, 0);
    heading->addWidget(new SectionTitle(title, grid.box));
    layout->addLayout(heading);
    auto* tiles = new QWidget(grid.box);
    grid.flow = new FlowLayout(tiles);
    grid.flow->setSpacing(0);
    layout->addWidget(tiles);
    grid.box->hide();
    return grid;
}

void SourcePanel::empty(const Grid& grid)
{
    while (QLayoutItem* item = grid.flow->takeAt(0)) {
        // Later: this may be answering a click on one of them.
        item->widget()->hide();
        item->widget()->deleteLater();
        delete item;
    }
    grid.flow->invalidate();
}

void SourcePanel::setPlaylists(const QList<Playlist>& favorites, const QList<Playlist>& others, bool loading)
{
    favorites_ = favorites;
    others_ = others;
    playlistsLoading_ = loading;
    refreshPlaylistsSection();
}

void SourcePanel::setSaved(const QList<SavedArtist>& artists, const QList<Playlist>& albums)
{
    artists_ = artists;
    albums_ = albums;
    refreshPlaylistsSection();
}

void SourcePanel::refreshPlaylistsSection()
{
    // Until the source is signed in there's nothing to list.
    const bool signInPending = !authCard_->isHidden();
    capabilitiesCard_->setVisible(signInPending && !capabilityTags_->isEmpty());

    const auto fill = [signInPending](const Grid& grid, const auto& items, const auto& makeTile) {
        empty(grid);
        if (!signInPending) {
            for (const auto& item : items) {
                PictureTile* tile = makeTile(item, grid.flow->parentWidget());
                grid.flow->addWidget(tile);
                tile->show();
            }
        }
        grid.box->setVisible(grid.flow->count() > 0);
    };
    fill(favoritesGrid_, favorites_, [this](const Playlist& playlist, QWidget* parent) {
        auto* tile = new PictureTile(coverCache_, playlist.title, caption(playlist),
            playlist.coverUrl.value_or(QString()),
            ViewModel::coverIconSymbol(ViewModel::playlistCoverIcon(playlist)), /*round=*/false, parent);
        connect(tile, &PictureTile::clicked, this,
            [this, playlist]() { emit playlistActivated(currentSourceId_, playlist); });
        connect(tile, &PictureTile::menuRequested, this, [this, playlist](const QPoint& globalPos) {
            emit playlistMenuRequested(currentSourceId_, playlist, globalPos);
        });
        connect(tile, &PictureTile::imageRequested, this,
            [this, playlist](const QRect& from) { emit albumImageRequested(currentSourceId_, playlist, from); });
        return tile;
    });
    fill(artistsGrid_, artists_, [this](const SavedArtist& artist, QWidget* parent) {
        auto* tile = new PictureTile(coverCache_, artist.name, QString(), artist.coverUrl.value_or(QString()),
            QStringLiteral("person"), /*round=*/true, parent);
        connect(tile, &PictureTile::clicked, this,
            [this, artist]() { emit artistActivated(currentSourceId_, artist.id, artist.name); });
        connect(tile, &PictureTile::menuRequested, this, [this, artist](const QPoint& globalPos) {
            emit artistMenuRequested(currentSourceId_, artist, globalPos);
        });
        connect(tile, &PictureTile::imageRequested, this,
            [this, artist](const QRect& from) { emit artistImageRequested(currentSourceId_, artist, from); });
        return tile;
    });
    fill(albumsGrid_, albums_, [this](const Playlist& album, QWidget* parent) {
        auto* tile = new PictureTile(coverCache_, album.title, ViewModel::albumSubtitle(album),
            album.coverUrl.value_or(QString()), QStringLiteral("album"), /*round=*/false, parent);
        connect(tile, &PictureTile::clicked, this, [this, album]() { emit albumActivated(currentSourceId_, album); });
        connect(tile, &PictureTile::menuRequested, this, [this, album](const QPoint& globalPos) {
            emit albumMenuRequested(currentSourceId_, album, globalPos);
        });
        connect(tile, &PictureTile::imageRequested, this,
            [this, album](const QRect& from) { emit albumImageRequested(currentSourceId_, album, from); });
        return tile;
    });

    const bool showRows = !signInPending && !others_.isEmpty();
    static_cast<PlaylistRows*>(playlistRows_)->setPlaylists(showRows ? others_ : QList<Playlist>());
    playlistRows_->setVisible(showRows);
    othersTitle_->setVisible(showRows);
    QString hint;
    if (!signInPending && favorites_.isEmpty() && others_.isEmpty())
        hint = playlistsLoading_ ? tr("Loading playlists…") : tr("No playlists");
    static_cast<HintLine*>(playlistsHint_)->setText(hint);
    playlistsHint_->setVisible(!hint.isEmpty());
}

void SourcePanel::showSignIn(const Rpc::AuthStates::State& state, const SignIn::BrowserSignIn::Offer& browser)
{
    authCard_->showState(state, browser);
    refreshPlaylistsSection();
}

void SourcePanel::hideSignIn()
{
    authCard_->hide();
    refreshPlaylistsSection();
}

void SourcePanel::setAuthActionBusy(bool busy) { authCard_->setBusy(busy); }

} // namespace Ui

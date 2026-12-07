#include "SourcePanel.h"

#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QVBoxLayout>

#include "AuthCard.h"
#include "CapabilityTags.h"
#include "Card.h"
#include "CoverArtCache.h"
#include "GeneratedCoverArt.h"
#include "Icons.h"
#include "Models.h"
#include "OverlayScrollBar.h"
#include "Radius.h"
#include "ScrollEdgeFade.h"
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
constexpr int kColumnMaxWidth = 640;
constexpr int kPlaylistRowHeight = 44;
constexpr int kPlaylistThumb = 32;
constexpr int kStarSide = 18;

// Small self-painted pieces — painted with the current Theme::palette()
// at paint time (no QSS), like the rest of the app's custom widgets.

// A section heading, same LabelUpper treatment as the sidebar's "PLAYLISTS".
class SectionTitle : public QWidget {
public:
    SectionTitle(const QString& text, QWidget* parent)
        : QWidget(parent)
        , text_(text.toUpper())
    {
        setFixedHeight(QFontMetrics(Theme::font(Theme::TextStyle::LabelUpper)).height() + Theme::Spacing::space1);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    }

    QSize sizeHint() const override
    {
        return { QFontMetrics(Theme::font(Theme::TextStyle::LabelUpper)).horizontalAdvance(text_), height() };
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setFont(Theme::font(Theme::TextStyle::LabelUpper));
        painter.setPen(Theme::palette().inkTertiary);
        painter.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter, text_);
    }

private:
    QString text_;
};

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
// star at the right edge — filled on favorites, an outline on the hovered
// row otherwise — toggles whether the sidebar lists it.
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
    std::function<bool(const Playlist&)> isFavorite;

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
            const int pad = (kPlaylistRowHeight - kPlaylistThumb) / 2;
            const QRect thumb(row.left() + pad, row.top() + pad, kPlaylistThumb, kPlaylistThumb);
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

            const bool favorite = isFavorite && isFavorite(p);
            if (favorite || i == hovered_) {
                const QRect star = starRect(row);
                const QRect glyph(
                    star.center().x() - kStarSide / 2 + 1, star.center().y() - kStarSide / 2 + 1, kStarSide, kStarSide);
                const bool starHovered = i == hovered_ && starHovered_;
                Theme::icon(favorite ? QStringLiteral("star") : QStringLiteral("star_border"),
                    favorite ? Theme::IconColor::Accent
                             : (starHovered ? Theme::IconColor::Ink : Theme::IconColor::InkTertiary),
                    kStarSide)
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
            setToolTip(onStar ? (isFavorite && isFavorite(playlists_[row]) ? QObject::tr("Remove from favorites")
                                                                           : QObject::tr("Add to favorites"))
                              : QString());
            update();
        }
        setHovered(row);
    }
    void leaveEvent(QEvent*) override
    {
        starHovered_ = false;
        setHovered(-1);
    }
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        const QPoint pos = event->position().toPoint();
        const int row = rowAt(pos);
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

    static QString caption(const Playlist& p)
    {
        if (p.kind == QStringLiteral("radioStation"))
            return QObject::tr("Radio");
        return playlistCountText(p);
    }

    QPixmap generatedCover(const QString& seed)
    {
        auto it = generated_.find(seed);
        if (it == generated_.end())
            it = generated_.insert(
                seed, generateMeshAuraGradientCover(seed, QSize(kPlaylistThumb, kPlaylistThumb) * devicePixelRatioF()));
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
    rows->isFavorite = [this](const Playlist& p) { return favoriteCheck_ && favoriteCheck_(currentSourceId_, p.id); };
    playlistRows_ = rows;
    playlistsHint_ = new HintLine(column);

    auto* content = new QVBoxLayout;
    content->setContentsMargins(0, 0, 0, 0);
    content->setSpacing(Theme::Spacing::space3);
    content->addWidget(authCard_);
    content->addWidget(capabilitiesCard_);
    content->addWidget(playlistRows_);
    content->addWidget(playlistsHint_);

    // Left-aligned column of a readable width, same left margin as the
    // sheet's header above it.
    auto* columnWrap = new QWidget(column);
    columnWrap->setMaximumWidth(kColumnMaxWidth);
    columnWrap->setLayout(content);
    auto* columnLayout = new QHBoxLayout;
    columnLayout->setContentsMargins(0, 0, 0, 0);
    columnLayout->addWidget(columnWrap, 1);
    columnLayout->addStretch(0);
    auto* outerColumn = new QVBoxLayout(column);
    outerColumn->setContentsMargins(
        Theme::Spacing::space4, Theme::Spacing::space2, Theme::Spacing::space3, Theme::Spacing::space4);
    outerColumn->addLayout(columnLayout);
    outerColumn->addStretch(1);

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

void SourcePanel::setPlaylists(const QList<Playlist>& playlists, bool loading)
{
    playlists_ = playlists;
    playlistsLoading_ = loading;
    refreshPlaylistsSection();
}

void SourcePanel::setFavoriteCheck(std::function<bool(const QString&, const QString&)> check)
{
    favoriteCheck_ = std::move(check);
    playlistRows_->update();
}

void SourcePanel::favoritesChanged() { playlistRows_->update(); }

void SourcePanel::refreshPlaylistsSection()
{
    // Until the source is signed in there's nothing to list.
    const bool signInPending = !authCard_->isHidden();
    capabilitiesCard_->setVisible(signInPending && !capabilityTags_->isEmpty());
    const bool showRows = !signInPending && !playlists_.isEmpty();
    static_cast<PlaylistRows*>(playlistRows_)->setPlaylists(showRows ? playlists_ : QList<Playlist>());
    playlistRows_->setVisible(showRows);
    QString hint;
    if (!signInPending && playlists_.isEmpty())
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

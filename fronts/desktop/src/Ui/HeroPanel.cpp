#include "HeroPanel.h"

#include "AudioPulse.h"
#include "MeshAura.h"
#include "NowPlaying.h"

#include <QFontMetrics>
#include <QIcon>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadialGradient>
#include <QResizeEvent>
#include <QTimer>

#include "CircularLoader.h"
#include "CoverArtCache.h"
#include "CoverPlaceholder.h"
#include "Debounce.h"
#include "GeneratedCoverArt.h"
#include "Icons.h"
#include "Metrics.h"
#include "Radius.h"
#include "RemoteControl.h"
#include "RemoteGuestsStrip.h"
#include "Spacing.h"
#include "TextLayout.h"
#include "ThemedToolTip.h"
#include "Typography.h"

namespace Ui {

namespace {
constexpr int kStandardMargin = Theme::Spacing::space4;
constexpr int kItemSpacing = Theme::Spacing::space2;

// Applied as a multiplier of the base app font's point size, not a fixed
// +Npt bump. 2.0 was the first pass, then ×(1/1.2) and ×0.87 as "a bit
// smaller" follow-ups (22px Display → 32px). Title only — the subtitle
// (description/artist name) uses kSubtitleFontScale instead, reported too
// large at this same scale (a source's description in SourcePanel's
// banner in particular), then a touch too small at 1.0 (12px → 13px).
constexpr qreal kFontScale = 2.0 / 1.2 * 0.87;
constexpr qreal kSubtitleFontScale = 1.1;
// A track's artist and album, larger than a playlist's description, each led
// by an icon that says which it is.
constexpr qreal kLinkFontScale = 1.35;
constexpr int kLinkIconSide = 18;
constexpr int kLinkIconGap = Theme::Spacing::space2;
const QString kArtistSeparator = QStringLiteral(", ");
// Fraction of the panel's shorter dimension the real-cover overlay
// renders at (see overlayTargetSide()). Same history: 0.5 → ×1.5 → ×(1/1.2).
constexpr qreal kCoverFraction = 0.75 / 1.2;
// Below this the cover is left out rather than shown as a postage stamp —
// the title and subtitle get the room instead (see overlayTargetSide()).
constexpr int kMinCoverSide = 64;

// How long a cover may take before the placeholder tile stands in for it.
constexpr int kPlaceholderDelayMs = 300;

// New cover grows in from 150%, a leaving one shrinks away to 50% —
// both fading. The exit is shorter and accelerates (InCubic) so the old
// cover gets out of the way while the new one settles (OutCubic).
const TransitionEffect kCoverEnter { 450, QEasingCurve::OutCubic, { 0.0, 1.5 } };
const TransitionEffect kCoverExit { 300, QEasingCurve::InCubic, { 0.0, 0.5 } };
const TransitionEffect kTextEnter { 350, QEasingCurve::OutCubic, { 0.0, 1.0 } };
const TransitionEffect kTextExit { 200, QEasingCurve::InQuad, { 0.0, 1.0 } };
// The old background stays fully opaque underneath (exit to {1, 1}) for
// as long as the new one takes to fade in over it — fading both at once
// would let the window behind show through mid-transition.
const TransitionEffect kBackgroundEnter { 500, QEasingCurve::InOutQuad, { 0.0, 1.0 } };
const TransitionEffect kBackgroundExit { 500, QEasingCurve::Linear, { 1.0, 1.0 } };

// Long titles wrap instead of running off the panel's edges; past these
// line counts the last line is elided.
constexpr int kTitleMaxLines = 2;
constexpr int kSubtitleMaxLines = 3;
constexpr int kAlbumMaxLines = 2;

// How near over the snow on the cover a click still counts as on it.
constexpr int kSnowSlop = 4;
constexpr int kSnowHemLayers = 7;

const QColor kWhiteText = QColor(255, 255, 255);
const QColor kWhiteSubtext = QColor(255, 255, 255, 220);

// Round and soft, from one picture stretched to each.
void paintFlakes(QPainter& painter, const QList<Holiday::Snowfall::Flake>& flakes)
{
    using Holiday::Snowfall;
    static const QPixmap soft = []() {
        constexpr int side = 32;
        QPixmap picture(side, side);
        picture.fill(Qt::transparent);
        QRadialGradient light(QPointF(side, side) / 2, side / 2.0);
        QColor clear = Holiday::kSnowTop;
        clear.setAlpha(0);
        light.setColorAt(0, Holiday::kSnowTop);
        light.setColorAt(Snowfall::kSolid / Snowfall::kSoft, Holiday::kSnowTop);
        light.setColorAt(1, clear);
        QPainter(&picture).fillRect(picture.rect(), light);
        return picture;
    }();
    if (flakes.isEmpty())
        return;
    painter.save();
    for (const auto& flake : flakes) {
        const qreal radius = flake.radius * Snowfall::kSoft;
        painter.setOpacity(flake.opacity);
        painter.drawPixmap(QRectF(flake.center - QPointF(radius, radius), QSizeF(radius, radius) * 2), soft,
            QRectF(soft.rect()));
    }
    painter.restore();
}
} // namespace

HeroPanel::HeroPanel(Covers::CoverArtCache* coverCache, QWidget* parent)
    : QWidget(parent)
    , coverCache_(coverCache)
    , backgroundLayer_(this, kBackgroundEnter, kBackgroundExit)
    , coverLayer_(this, kCoverEnter, kCoverExit)
    , titleLayer_(this, kTextEnter, kTextExit)
    , subtitleLayer_(this, kTextEnter, kTextExit)
    , albumLayer_(this, kTextEnter, kTextExit)
{
    // Theme::Typography::font(Display/BodySecondary) as the base for this
    // widget's own proportional up-scaling — the immersive hero keeps its
    // existing kFontScale/kSubtitleFontScale multipliers on top (see their
    // doc comment above) rather than switching to the design system's raw
    // display/body-secondary pixel sizes outright, since those are tuned
    // for compact UI text, not a full-bleed hero title.
    titleFont_ = Theme::font(Theme::TextStyle::Display, font());
    titleFont_.setPixelSize(qRound(titleFont_.pixelSize() * kFontScale));

    subtitleFont_ = Theme::font(Theme::TextStyle::BodySecondary, font());
    linkFont_ = subtitleFont_;
    linkFont_.setPixelSize(qRound(subtitleFont_.pixelSize() * kLinkFontScale));
    subtitleFont_.setPixelSize(qRound(subtitleFont_.pixelSize() * kSubtitleFontScale));

    // The one real child widget — see the class doc for why it isn't
    // drawn in paintEvent() like everything else. Not added to any
    // QLayout; relayout() positions it by hand via setGeometry(), so it
    // can never impose a size constraint on this widget either.
    playButton_ = new QPushButton(this);
    playButton_->setToolTip(tr("Play"));
    playButton_->setObjectName(QStringLiteral("heroPlayButton")); // 40px — see StyleSheet's radius override
    playButton_->setProperty("variant", "play");
    playButton_->setIconSize(QSize(Theme::Metrics::playGlyphSize, Theme::Metrics::playGlyphSize));
    playButton_->setFixedSize(Theme::Metrics::playButtonSize, Theme::Metrics::playButtonSize);
    connect(playButton_, &QPushButton::clicked, this, &HeroPanel::playClicked);
    playButton_->hide(); // nothing to show until applyContent()
    Theme::followTheme(playButton_, [this]() {
        playButton_->setIcon(
            Theme::icon(QStringLiteral("play_arrow"), Theme::IconColor::OnAccent, Theme::Metrics::playGlyphSize));
    });
    // Busy: the ring along its edge, the glyph stays — see setPlayBusy().
    playLoader_ = new CircularLoader(playButton_);
    playLoader_->attachTo(playButton_);

    titleHint_ = new QWidget(this);
    titleHint_->setObjectName(QStringLiteral("heroTitleHint"));
    titleHint_->hide();

    // The background (always) and the cover overlay (when present) depend
    // on size() — debounced rather than regenerated on every single
    // resizeEvent, since a live window/splitter drag fires a lot of these
    // in a row.
    regenerate_ = new Timing::Debounce(200, [this]() { regenerateSizedLayers(); }, this);

    placeholderTimer_ = new QTimer(this);
    placeholderTimer_->setSingleShot(true);
    placeholderTimer_->setInterval(kPlaceholderDelayMs);
    connect(placeholderTimer_, &QTimer::timeout, this, &HeroPanel::showCoverPlaceholder);

    // pixmap() below may return a null placeholder while the cover fetches
    // in the background (see Covers::CoverArtCache) — repaint once it's ready.
    connect(coverCache_, &Covers::CoverArtCache::pixmapReady, this, [this](const QString& url) {
        if (url != currentCoverUrl_)
            return;
        refreshCoverOverlay();
    });

    connect(&snow_, &Holiday::Snow::changed, this, qOverload<>(&QWidget::update));
    connect(&snowTicker_, &FrameTicker::frame, &snow_, &Holiday::Snow::frame);
    connect(&snow_, &Holiday::Snow::runningChanged, this, [this](bool running) {
        if (running)
            snowTicker_.start();
        else
            snowTicker_.stop();
    });
    connect(&snow_, &Holiday::Snow::wantsBeatsChanged, this, &HeroPanel::holdPulse);

    setMouseTracking(true); // the artist and the album are links

    setFillMode(false);
    // The background is drawn once the panel is shown, at its real size —
    // see renderBackground().
    sizedLayersStale_ = true;
}

HeroPanel::~HeroPanel() { holdPulse(false); }

void HeroPanel::setPulse(ViewModel::AudioPulse* pulse)
{
    holdPulse(false);
    if (pulse_)
        disconnect(pulse_, nullptr, &snow_, nullptr);
    pulse_ = pulse;
    if (pulse_)
        connect(pulse_, &ViewModel::AudioPulse::beat, &snow_, &Holiday::Snow::beat);
    holdPulse(snow_.wantsBeats());
}

void HeroPanel::holdPulse(bool hold)
{
    if (!pulse_ || hold == holdsPulse_)
        return;
    holdsPulse_ = hold;
    if (hold)
        pulse_->acquire();
    else
        pulse_->release();
}

void HeroPanel::setPlaylist(const Playlist& playlist)
{
    snow_.setTrack(QString());
    applyContent(Content { playlist.title, playlist.description.value_or(QString()),
        playlist.coverUrl.value_or(QString()), playlist.title, /*isPromo=*/true });
}

void HeroPanel::setNowPlaying(const Track& track)
{
    setTrack(track, false);
    snow_.setTrack(track.id);
}

void HeroPanel::setResumeTrack(const Track& track)
{
    snow_.setTrack(QString());
    setTrack(track, true);
}

void HeroPanel::setTrack(const Track& track, bool showPlayButton)
{
    QString artistNames;
    for (int i = 0; i < track.artists.size(); ++i) {
        if (i > 0)
            artistNames += kArtistSeparator;
        artistNames += track.artists[i].name;
    }

    QString coverUrl = track.coverUrl.value_or(QString());
    if (coverUrl.isEmpty() && track.album.has_value())
        coverUrl = track.album->coverUrl.value_or(QString());

    const QString bgSeed = ViewModel::NowPlaying::backgroundSeed(track);

    // A single is often its own album: not the same line twice.
    QString album = track.album ? track.album->title : QString();
    if (album == track.title)
        album.clear();

    applyContent(Content { track.title, artistNames, coverUrl, bgSeed, /*isPromo=*/showPlayButton, /*isTrack=*/true,
        album, track.artists });
}

void HeroPanel::clearNowPlaying()
{
    regenerate_->cancel();
    placeholderTimer_->stop();
    snow_.setTrack(QString());
    isPromo_ = true;
    currentCoverUrl_.clear();
    titleText_.clear();
    subtitleText_.clear();
    albumText_.clear();
    artists_.clear();
    isTrack_ = false;
    setHoveredLink({ });
    titleHint_->hide();
    setAccessibleName(QString());
    coverLayer_.hide();
    titleLayer_.hide();
    subtitleLayer_.hide();
    albumLayer_.hide();
    playButton_->hide();
    if (!currentBgSeed_.isEmpty()) {
        currentBgSeed_.clear();
        renderBackground();
    }
    relayout();
    updateGeometry();
}

void HeroPanel::applyContent(const Content& content)
{
    // Cancel a debounced regenerateSizedLayers() left over from resizing
    // the *previous* content's panel — it would otherwise still fire
    // (using currentBgSeed_/currentCoverUrl_, both already updated below)
    // shortly after this synchronous, already-correctly-sized render,
    // redoing the same work for nothing.
    regenerate_->cancel();

    isPromo_ = content.isPromo;
    titleText_ = content.title;
    subtitleText_ = content.subtitle;
    albumText_ = content.album;
    artists_ = content.artists;
    isTrack_ = content.isTrack;
    setHoveredLink({ });
    setAccessibleName(titleText_);
    setTextLayer(titleLayer_, titleText_);
    setTextLayer(subtitleLayer_, subtitleText_, isTrack_ ? QStringLiteral("person") : QString());
    setTextLayer(albumLayer_, albumText_, QStringLiteral("album"));

    // Same seed/cover (e.g. the next track off the same album) keeps the
    // existing background and cover as they are instead of re-animating
    // them into an identical copy of themselves.
    if (content.bgSeed != currentBgSeed_) {
        currentBgSeed_ = content.bgSeed;
        renderBackground();
    }

    if (content.coverUrl != currentCoverUrl_) {
        currentCoverUrl_ = content.coverUrl;
        coverLayer_.hide();
    }
    refreshCoverOverlay();

    // heightForWidth()'s return value just changed (new title/subtitle
    // text) but this widget's own geometry didn't — nothing tells the
    // parent layout its cached size hint for this child is stale without
    // this call. See the old PlaylistHeader's identical comment.
    relayout();
    updateGeometry();
}

void HeroPanel::setTextLayer(LayerTransition<TextLayer>& layer, const QString& text, const QString& icon)
{
    const TextLayer* current = layer.current();
    if (current && current->text == text && current->icon == icon)
        return;
    if (text.isEmpty())
        layer.hide();
    else
        layer.show(TextLayer { text, QRect(), Qt::AlignLeft, 1, icon });
}

void HeroPanel::setPlayButtonVisible(bool visible)
{
    playButtonVisible_ = visible;
    relayout();
}

void HeroPanel::setPlayBusy(bool busy)
{
    playButton_->setEnabled(!busy);
    playLoader_->setActive(busy);
}

void HeroPanel::setFillMode(bool fill)
{
    fillMode_ = fill;
    relayout();
}

void HeroPanel::setRemoteControl(ViewModel::RemoteControl* remote)
{
    delete remoteGuests_;
    remoteGuests_ = nullptr;
    if (remote != nullptr) {
        remoteGuests_ = new RemoteGuestsStrip(*remote, this);
        connect(remoteGuests_, &RemoteGuestsStrip::sizeHintChanged, this, &HeroPanel::relayout);
    }
    relayout();
}

QSize HeroPanel::sizeHint() const
{
    const int w = width() > 0 ? width() : 400;
    return QSize(w, heightForWidth(w));
}

bool HeroPanel::hasHeightForWidth() const { return true; }

int HeroPanel::heightForWidth(int w) const
{
    const int availWidth = qMax(0, w - 2 * kStandardMargin);
    const int coverSide = currentCoverUrl_.isEmpty() ? 0 : overlayTargetSide();
    const bool hasCover = coverSide > 0;
    const bool showButton = isPromo_ && playButtonVisible_;

    // size(), not sizeHint(): the button is fixed at 40x40 (design system's
    // circular play-button spec) via setFixedSize() in the constructor,
    // not laid out by a QLayout that would otherwise respect that
    // constraint on its own — sizeHint() would still report the button's
    // unconstrained icon+padding size.
    const int buttonHeight = showButton ? playButton_->size().height() : 0;

    int total = 0;
    if (hasCover)
        total += coverSide + kItemSpacing;
    total += textsHeight(availWidth) + buttonHeight;
    return total + 2 * kStandardMargin;
}

int HeroPanel::subtitleHeight(int availWidth) const
{
    return isTrack_ ? TextLayout::wrappedHeight(linkFont_, subtitleText_, linkTextWidth(availWidth), kSubtitleMaxLines)
                    : TextLayout::wrappedHeight(subtitleFont_, subtitleText_, availWidth, kSubtitleMaxLines);
}

int HeroPanel::albumHeight(int availWidth) const
{
    return TextLayout::wrappedHeight(linkFont_, albumText_, linkTextWidth(availWidth), kAlbumMaxLines);
}

int HeroPanel::linkTextWidth(int availWidth) { return qMax(0, availWidth - kLinkIconSide - kLinkIconGap); }

int HeroPanel::textsHeight(int availWidth) const
{
    int total = 0;
    for (const int height : { TextLayout::wrappedHeight(titleFont_, titleText_, availWidth, kTitleMaxLines),
             subtitleHeight(availWidth), albumHeight(availWidth) }) {
        if (height > 0)
            total += height + kItemSpacing;
    }
    return total;
}

int HeroPanel::textBlockHeight(int availWidth) const
{
    int total = textsHeight(availWidth);
    if (isPromo_ && playButtonVisible_)
        total += playButton_->size().height();
    return total;
}

int HeroPanel::overlayTargetSide() const
{
    // The usual share of the panel, but never so much that the text below
    // it gets pushed out of a short panel: the cover shrinks to what's
    // left, and goes once that's too little to be worth showing.
    const int preferred = qRound(kCoverFraction * qMin(width(), height()));
    const int room = height() - 2 * kStandardMargin - textBlockHeight(width() - 2 * kStandardMargin) - kItemSpacing;
    const int side = qMin(preferred, room);
    return side >= kMinCoverSide ? side : 0;
}

void HeroPanel::refreshCoverOverlay()
{
    if (currentCoverUrl_.isEmpty())
        return;
    const int side = overlayTargetSide();
    if (side <= 0) {
        relayout(); // no room for it — relayout() leaves it out
        return;
    }
    // May return a null placeholder while the fetch is in flight —
    // pixmapReady's handler (constructor) calls this again once it lands,
    // so the new cover's entrance starts when there's actually something
    // to show, not when its URL arrives.
    const QPixmap pixmap = coverCache_->pixmap(currentCoverUrl_, QSize(side, side));
    if (!pixmap.isNull()) {
        placeholderTimer_->stop();
        CoverLayer* current = coverLayer_.current();
        if (current && current->url == currentCoverUrl_ && !current->placeholder)
            current->pixmap = pixmap; // same cover re-rendered for a new size — no animation
        else
            coverLayer_.show(CoverLayer { currentCoverUrl_, pixmap, coverRect_ });
    } else {
        CoverLayer* current = coverLayer_.current();
        if (current && current->placeholder)
            showCoverPlaceholder(); // re-render at the new size, in place
        else if (!current && !placeholderTimer_->isActive())
            placeholderTimer_->start();
    }
    relayout();
}

void HeroPanel::showCoverPlaceholder()
{
    const int side = overlayTargetSide();
    if (currentCoverUrl_.isEmpty() || side <= 0)
        return;
    const qreal dpr = devicePixelRatioF();
    QPixmap pixmap(QSize(side, side) * dpr);
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    {
        QPainter painter(&pixmap);
        Theme::paintCoverPlaceholder(&painter, QRect(0, 0, side, side), currentCoverUrl_);
    }
    CoverLayer* current = coverLayer_.current();
    if (current && current->placeholder) {
        current->pixmap = pixmap;
        update();
    } else {
        coverLayer_.show(CoverLayer { currentCoverUrl_, pixmap, coverRect_, /*placeholder=*/true });
        relayout();
    }
}

void HeroPanel::renderBackground()
{
    // A hidden panel still has the size it was created or last laid out
    // with (a child starts at 100x30): rendering now would show a tiny
    // picture stretched over the page, then another one, then the sharp
    // one. It's drawn once the panel shows (showEvent()).
    if (!isVisible()) {
        sizedLayersStale_ = true;
        return;
    }
    backgroundLayer_.show(generateMeshAuraGradientCover(currentBgSeed_, size(), Covers::meshAuraRenderScale(size())));
}

void HeroPanel::regenerateSizedLayers()
{
    sizedLayersStale_ = false;
    // Always keep the background matched to the current size, even with
    // no content set (currentBgSeed_ is just empty then — still a valid,
    // deterministic seed) — otherwise the panel shows a stale render from
    // whatever size it happened to be at construction/last content change.
    edgeFade_ = generateMeshAuraEdgeFade(size(), edgeFadeColor_);
    // Crossfades from the stretched old render to the sharp new one.
    backgroundLayer_.show(generateMeshAuraGradientCover(currentBgSeed_, size(), Covers::meshAuraRenderScale(size())));
    if (!currentCoverUrl_.isEmpty())
        refreshCoverOverlay();
    else
        update();
}

void HeroPanel::relayout()
{
    const QRect avail = rect().adjusted(kStandardMargin, kStandardMargin, -kStandardMargin, -kStandardMargin);
    const int coverSide = currentCoverUrl_.isEmpty() ? 0 : overlayTargetSide();
    const bool hasCover = coverSide > 0;
    const bool showButton = isPromo_ && playButtonVisible_;

    const int titleHeight = TextLayout::wrappedHeight(titleFont_, titleText_, avail.width(), kTitleMaxLines);
    const int subtitleHeight = this->subtitleHeight(avail.width());
    const int albumHeight = this->albumHeight(avail.width());
    const QSize buttonSize = playButton_->size(); // fixed 40x40 — see heightForWidth()'s comment

    int totalHeight = 0;
    if (hasCover)
        totalHeight += coverSide + kItemSpacing;
    totalHeight += textsHeight(avail.width());
    if (showButton)
        totalHeight += buttonSize.height();

    int y = fillMode_ ? avail.top() + qMax(0, (avail.height() - totalHeight) / 2) : avail.top();
    const auto centeredX = [&](int itemWidth) {
        return fillMode_ ? avail.left() + qMax(0, (avail.width() - itemWidth) / 2) : avail.left();
    };

    coverRect_ = hasCover ? QRect(centeredX(coverSide), y, coverSide, coverSide) : QRect();
    if (hasCover)
        y += coverSide + kItemSpacing;

    titleRect_ = titleHeight > 0 ? QRect(avail.left(), y, avail.width(), titleHeight) : QRect();
    if (titleHeight > 0)
        y += titleHeight + kItemSpacing;

    subtitleRect_ = subtitleHeight > 0 ? QRect(avail.left(), y, avail.width(), subtitleHeight) : QRect();
    if (subtitleHeight > 0)
        y += subtitleHeight + kItemSpacing;

    albumRect_ = albumHeight > 0 ? QRect(avail.left(), y, avail.width(), albumHeight) : QRect();
    if (albumHeight > 0)
        y += albumHeight + kItemSpacing;

    const bool titleCut
        = TextLayout::wrapLines(titleFont_, titleText_, avail.width(), kTitleMaxLines + 1).size() > kTitleMaxLines;
    titleHint_->setGeometry(titleRect_);
    titleHint_->setToolTip(titleCut ? plainToolTip(titleText_) : QString());
    titleHint_->setVisible(titleCut);

    // Only the current layers follow the new layout; leaving ones finish
    // their exit where they were.
    const Qt::Alignment textAlign = fillMode_ ? Qt::AlignHCenter : Qt::AlignLeft;
    if (CoverLayer* cover = coverLayer_.current())
        cover->rect = coverRect_;
    if (TextLayer* title = titleLayer_.current()) {
        title->rect = titleRect_;
        title->align = textAlign;
        title->maxLines = kTitleMaxLines;
    }
    if (TextLayer* subtitle = subtitleLayer_.current()) {
        subtitle->rect = subtitleRect_;
        subtitle->align = textAlign;
        subtitle->maxLines = kSubtitleMaxLines;
    }
    if (TextLayer* album = albumLayer_.current()) {
        album->rect = albumRect_;
        album->align = textAlign;
        album->maxLines = kAlbumMaxLines;
    }

    if (showButton) {
        playButton_->setGeometry(centeredX(buttonSize.width()), y, buttonSize.width(), buttonSize.height());
        playButton_->show();
    } else {
        playButton_->hide();
    }

    snow_.setScene(size(), coverRect_, coverRect_.top());

    if (remoteGuests_ != nullptr) {
        const QSize guestsSize = remoteGuests_->sizeHint();
        if (!guestsSize.isEmpty()) {
            remoteGuests_->setGeometry(
                kStandardMargin, height() - kStandardMargin - guestsSize.height(), guestsSize.width(),
                guestsSize.height());
            remoteGuests_->raise();
        }
    }

    update();
}

void HeroPanel::paintBackdrop(QPainter& painter)
{
    backgroundLayer_.forEach([&](const QPixmap& pixmap, const LayerState& state) {
        painter.setOpacity(state.opacity);
        painter.drawPixmap(rect(), pixmap);
    });
    painter.setOpacity(1.0);

    // Static, above the animated background layers — see
    // generateMeshAuraEdgeFade(). Stretched until the debounced
    // regenerateSizedLayers() catches up with a resize, same as the
    // background itself. The window color is what used to show through
    // the cover's own translucent edges before it became opaque.
    const QColor edgeColor = palette().color(QPalette::Window);
    if (edgeFade_.isNull() || edgeFadeColor_ != edgeColor) {
        edgeFade_ = generateMeshAuraEdgeFade(size(), edgeColor);
        edgeFadeColor_ = edgeColor;
    }
    painter.drawPixmap(rect(), edgeFade_);

    Covers::paintMeshAuraVignette(painter, rect());
}

void HeroPanel::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    const QPixmap* background = backgroundLayer_.current();
    const QColor edgeColor = palette().color(QPalette::Window);
    if (!snow_.running() || !background || !backgroundLayer_.settled()) {
        backdrop_ = QPixmap();
        paintBackdrop(painter);
    } else {
        const QSize pixels = size() * devicePixelRatioF();
        if (backdrop_.size() != pixels || backdropOf_ != background->cacheKey() || edgeFadeColor_ != edgeColor) {
            backdrop_ = QPixmap(pixels);
            backdrop_.setDevicePixelRatio(devicePixelRatioF());
            backdrop_.fill(Qt::transparent);
            QPainter onto(&backdrop_);
            onto.setRenderHint(QPainter::SmoothPixmapTransform);
            paintBackdrop(onto);
            backdropOf_ = background->cacheKey();
        }
        painter.drawPixmap(0, 0, backdrop_);
    }

    paintSnowBehind(painter);

    // 2x Radius::md, not the bare token: this cover is large enough that
    // md's own 8px (right for other panels at their
    // usual size) read as barely-rounded here — doubled rather than
    // reused, since this is now specific to how big this particular cover
    // renders, not the shared panel radius itself.
    constexpr int kCoverRadius = Theme::Radius::md * 2;
    coverLayer_.forEach([&](const CoverLayer& cover, const LayerState& state) {
        if (cover.pixmap.isNull() || !cover.rect.isValid())
            return;
        painter.save();
        applyLayerState(painter, state, QRectF(cover.rect).center());
        QPainterPath clip;
        clip.addRoundedRect(cover.rect, kCoverRadius, kCoverRadius);
        painter.setClipPath(clip);
        painter.drawPixmap(cover.rect, cover.pixmap);
        painter.restore();
    });

    paintSnowInFront(painter);

    // `link`: the layer shown now, underlined while the mouse is on it.
    const auto paintText = [&](QFont font, const QColor& color, const TextLayer* link = nullptr) {
        return [&painter, font, color, link](const TextLayer& text, const LayerState& state) mutable {
            if (!text.rect.isValid())
                return;
            painter.save();
            applyLayerState(painter, state, QRectF(text.rect).center());
            painter.setPen(color);
            font.setUnderline(&text == link);
            QRect textRect = text.rect;
            if (!text.icon.isEmpty()) {
                // Beside the first line, the two of them centered as one.
                textRect.setLeft(textRect.left() + kLinkIconSide + kLinkIconGap);
                const QStringList lines = TextLayout::wrapLines(font, text.text, textRect.width(), text.maxLines);
                const QFontMetrics metrics(font);
                int widest = 0;
                for (const QString& line : lines)
                    widest = qMax(widest, metrics.horizontalAdvance(line));
                const int left = text.align & Qt::AlignHCenter ? textRect.left() + (textRect.width() - widest) / 2
                                                               : textRect.left();
                Theme::iconFromFile(QStringLiteral(":/icons/symbols/%1.svg").arg(text.icon), color, kLinkIconSide)
                    .paint(&painter,
                        QRect(left - kLinkIconGap - kLinkIconSide,
                            textRect.top() + (metrics.lineSpacing() - kLinkIconSide) / 2, kLinkIconSide,
                            kLinkIconSide));
            }
            TextLayout::drawWrapped(painter, font, textRect, text.align, text.text, text.maxLines);
            painter.restore();
        };
    };
    titleLayer_.forEach(paintText(titleFont_, kWhiteText));
    subtitleLayer_.forEach(paintText(isTrack_ ? linkFont_ : subtitleFont_, kWhiteSubtext,
        nullptr));
    albumLayer_.forEach(
        paintText(linkFont_, kWhiteSubtext, hoveredLink_.link == Link::Album ? albumLayer_.current() : nullptr));

    // Only one of the artists' names is underlined, not their whole line.
    if (hoveredLink_.link == Link::Artist) {
        const QFontMetrics metrics(linkFont_);
        QList<QRect> rects = linkRects(hoveredLink_);
        if (hoveredLink_.artist == 0 && !rects.isEmpty())
            rects.removeFirst(); // the icon
        for (const QRect& name : std::as_const(rects))
            painter.fillRect(QRect(name.left(), name.top() + metrics.ascent() + metrics.underlinePos(), name.width(),
                                 qMax(1, metrics.lineWidth())),
                kWhiteSubtext);
    }
}

void HeroPanel::paintSnowBehind(QPainter& painter) const { paintFlakes(painter, snow_.snowfall().falling()); }

void HeroPanel::paintSnowInFront(QPainter& painter) const
{
    using Column = Holiday::Snowfall::Column;
    const QList<Column> drift = snow_.snowfall().drift();
    if (!drift.isEmpty()) {
        const auto outline = [&drift](auto above, auto below) {
            QPolygonF polygon;
            polygon.reserve(drift.size() * 2);
            for (const Column& column : drift)
                polygon.append(QPointF(column.x, above(column)));
            for (auto column = drift.crbegin(); column != drift.crend(); ++column)
                polygon.append(QPointF(column->x, below(*column)));
            return polygon;
        };
        painter.save();
        painter.setPen(Qt::NoPen);
        // Its lower edge dissolves along its own shape: see-through layers, each
        // reaching less far down than the one before. Only that edge, and a little
        // under the body for no seam: filled up to the top, they'd cost more than
        // the rest of the panel.
        const auto underBody = [](const Column& column) { return std::max(column.top, column.edge - 1.5); };
        QColor hem = Holiday::kSnowBottom;
        hem.setAlphaF(0.36f);
        painter.setBrush(hem);
        for (int layer = kSnowHemLayers; layer > 0; --layer) {
            painter.drawPolygon(outline(underBody, [layer](const Column& column) {
                return column.edge + (column.bottom - column.edge) * layer / kSnowHemLayers;
            }));
        }
        const QPolygonF body = outline(
            [](const Column& column) { return column.top; }, [](const Column& column) { return column.edge; });
        const QRectF bounds = body.boundingRect();
        QLinearGradient white(bounds.topLeft(), bounds.bottomLeft());
        white.setColorAt(0, Holiday::kSnowTop);
        white.setColorAt(1, Holiday::kSnowBottom);
        painter.setBrush(white);
        painter.drawPolygon(body);
        painter.restore();
        paintFlakes(painter, snow_.snowfall().powder());
    }
    paintFlakes(painter, snow_.snowfall().avalanche());
}

bool HeroPanel::snowHit(const QPoint& pos) const { return snow_.hitsDrift(pos, kSnowSlop); }

void HeroPanel::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    // Minimized too, where isVisible() goes on being true.
    snow_.setShown(false);
}

void HeroPanel::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    relayout();
    // Even with no content set — see regenerateSizedLayers()'s comment on
    // why the background needs to stay live. But not while hidden: a hidden panel gets its resizes whenever something
    // renders the window (a photo opening grabs a picture of it), and
    // drawing the background then stalls whatever is on screen. It's
    // drawn once the panel shows.
    if (isVisible()) {
        regenerate_->trigger();
    } else {
        regenerate_->cancel();
        sizedLayersStale_ = true;
    }
}

void HeroPanel::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    snow_.setShown(true);
    if (sizedLayersStale_) {
        // The render takes a moment and blocks the UI, so let the page
        // switch paint first; the background then fades in (nothing to
        // fade from, or a stale render of another station).
        regenerate_->cancel();
        QTimer::singleShot(0, this, [this]() {
            if (sizedLayersStale_ && isVisible())
                regenerateSizedLayers();
        });
    }
}

QList<QRect> HeroPanel::linkRects(const Target& target) const
{
    const bool album = target.link == Link::Album;
    const QRect rect = album ? albumRect_ : subtitleRect_;
    if (!isTrack_ || target.link == Link::None || !rect.isValid() || !linkCheck_
        || !linkCheck_(target.link, album ? Artist { } : artists_.value(target.artist)))
        return { };
    const QString& text = album ? albumText_ : subtitleText_;
    const int maxLines = album ? kAlbumMaxLines : kSubtitleMaxLines;
    int start = 0;
    int length = text.size();
    if (!album) {
        for (int i = 0; i < target.artist; ++i)
            start += artists_[i].name.size() + kArtistSeparator.size();
        length = artists_[target.artist].name.size();
    }
    const Qt::Alignment align = fillMode_ ? Qt::AlignHCenter : Qt::AlignLeft;
    const QRect textRect = rect.adjusted(kLinkIconSide + kLinkIconGap, 0, 0, 0);
    QList<QRect> rects = TextLayout::rangeRects(linkFont_, textRect, align, text, maxLines, start, length);
    // The icon before the first line is part of what it leads.
    if (start == 0 && !rects.isEmpty()) {
        const QList<QRect> whole
            = TextLayout::rangeRects(linkFont_, textRect, align, text, maxLines, 0, text.size());
        // Beside the widest line, as painted.
        int left = whole.first().left();
        for (const QRect& line : whole)
            left = qMin(left, line.left());
        rects.prepend(QRect(left - kLinkIconGap - kLinkIconSide, rect.top(), kLinkIconGap + kLinkIconSide,
            QFontMetrics(linkFont_).lineSpacing()));
    }
    return rects;
}

HeroPanel::Target HeroPanel::linkAt(const QPoint& pos) const
{
    QList<Target> targets { { Link::Album } };
    for (int i = 0; i < artists_.size(); ++i)
        targets.append({ Link::Artist, i });
    for (const Target& target : std::as_const(targets)) {
        for (const QRect& rect : linkRects(target)) {
            if (rect.contains(pos))
                return target;
        }
    }
    return { };
}

void HeroPanel::setHoveredLink(const Target& target)
{
    if (target == hoveredLink_)
        return;
    hoveredLink_ = target;
    if (target.link == Link::None)
        unsetCursor();
    else
        setCursor(Qt::PointingHandCursor);
    update();
}

bool HeroPanel::coverClickable(const QPoint& pos) const
{
    // A generated cover is nothing to look at.
    return !currentCoverUrl_.isEmpty() && !coverRect_.isNull() && coverRect_.contains(pos);
}

void HeroPanel::mouseMoveEvent(QMouseEvent* event)
{
    setHoveredLink(linkAt(event->position().toPoint()));
    const bool pointing = hoveredLink_.link != Link::None || snowHit(event->position().toPoint())
        || coverClickable(event->position().toPoint());
    setCursor(pointing ? Qt::PointingHandCursor : Qt::ArrowCursor);
    QWidget::mouseMoveEvent(event);
}

void HeroPanel::mousePressEvent(QMouseEvent* event)
{
    // The middle button looks at pictures: the cover's, as a left click does,
    // and that of what a link names.
    const bool used = event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton;
    pressedButton_ = event->button();
    pressedLink_ = used ? linkAt(event->position().toPoint()) : Target { };
    snowPressed_ = event->button() == Qt::LeftButton && snowHit(event->position().toPoint());
    coverPressed_ = used && !snowPressed_ && coverClickable(event->position().toPoint());
    QWidget::mousePressEvent(event);
}

void HeroPanel::mouseReleaseEvent(QMouseEvent* event)
{
    const Target target = linkAt(event->position().toPoint());
    const bool same = event->button() == pressedButton_;
    if (same && target.link != Link::None && target == pressedLink_) {
        if (event->button() == Qt::LeftButton)
            emit linkClicked(target.link, artists_.value(target.artist));
        else
            emit linkImageRequested(target.link, artists_.value(target.artist), linkRects(target).value(0));
    }
    pressedLink_ = { };
    if (same && snowPressed_)
        snow_.collapseAt(event->position());
    snowPressed_ = false;
    if (same && coverPressed_ && coverClickable(event->position().toPoint()))
        emit coverClicked(coverRect_);
    coverPressed_ = false;
    QWidget::mouseReleaseEvent(event);
}

void HeroPanel::leaveEvent(QEvent* event)
{
    setHoveredLink({ });
    QWidget::leaveEvent(event);
}

} // namespace Ui

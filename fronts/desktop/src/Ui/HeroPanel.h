#pragma once

#include <QFont>
#include <QPixmap>
#include <QRect>
#include <QWidget>

#include <functional>

#include "FrameClock.h"
#include "Models.h"
#include "Snow.h"
#include "Transition.h"

class QPushButton;
class QResizeEvent;
class QPaintEvent;
class QTimer;

namespace Timing {
class Debounce;
}

namespace Covers {
class CoverArtCache;
}

namespace ViewModel {
class AudioPulse;
class RemoteControl;
}

namespace Ui {

class CircularLoader;
class RemoteGuestsStrip;

// The central "hero" panel: a tall left-hand pane (in MainWindow, beside
// the track list) that also doubles as a short banner (in SourcePanel).
// Renders playlist and track content:
//  - Promo (setPlaylist()): the currently-browsed playlist's cover/title/
//    description, plus a Play button.
//  - Saved track (setResumeTrack()): its cover/artist/title with a Play button.
//  - Now playing (setNowPlaying()): the playing track's cover/artist/title,
//    without a Play button.
//
// Background, vignette, cover image, and title/subtitle are all drawn
// directly in paintEvent() — not child QLabel widgets in a QLayout.
// Two reasons: (1) a layout's children fight the panel being shrunk below
// their own size hints (a real cover pixmap or long title text refusing
// to compress), which a plain paintEvent() has no equivalent of — it just
// redraws whatever fits at whatever size it's given; (2) every one of
// those elements animates between contents (see Ui::LayerTransition) —
// animating paint parameters (opacity/scale) frame to frame is
// straightforward, animating a QLabel's geometry inside a QLayout
// fighting it the whole time is not. playButton_ is the one exception (needs real click/hover
// handling) — it stays a normal QPushButton child, but positioned by hand
// via setGeometry() in relayout(), not managed by any QLayout, so it
// can't itself impose a size constraint on this widget either.
class HeroPanel : public QWidget {
    Q_OBJECT

public:
    explicit HeroPanel(Covers::CoverArtCache* coverCache, QWidget* parent = nullptr);
    ~HeroPanel() override;

    void setPlaylist(const Playlist& playlist);
    void setNowPlaying(const Track& track);
    // A saved track before playback starts: its artwork with a Play button.
    void setResumeTrack(const Track& track);
    // Reverts to the empty state (background + vignette only, no title/
    // cover/button) — the state this widget starts in. No MainWindow call
    // site under the recommended hasCurrentTrack()-based mode switch (see
    // the plan); kept for API symmetry and as the escape hatch a caller
    // driving the switch off isPlaying() instead would need.
    void clearNowPlaying();

    void setPlayBusy(bool busy);
    // Applies only while displaying promo content — setNowPlaying() always
    // force-hides the button regardless of this flag (see applyContent()).
    void setPlayButtonVisible(bool visible);

    // false (default): pack to natural content height, top-aligned — the
    // SourcePanel banner usage. true: vertically center content and claim
    // all available height — MainWindow's tall splitter pane. Replaces the
    // old Playlist.kind=="radioStation" inference; this widget no longer
    // looks at kind at all.
    void setFillMode(bool fill);
    // Connected web-remote guests shown at the bottom-left of the panel.
    void setRemoteControl(ViewModel::RemoteControl* remote);
    // The holidays' snow on the playing track's cover: it sways to the beats
    // of `pulse`, held only while it falls.
    void setPulse(ViewModel::AudioPulse* pulse);
    Holiday::Snow& snow() { return snow_; }
    // Where the cover is, in the panel; empty if there's none.
    QRect coverRectInPanel() const { return coverRect_; }

    // A track's artists, each on its own, and its album can be clicked while
    // `check` says so of them, asked as the mouse comes: its source may not
    // be up yet. `artist` is the one meant; empty for the album.
    enum class Link { None, Artist, Album };
    void setLinkCheck(std::function<bool(Link, const Artist&)> check) { linkCheck_ = std::move(check); }

    // Hand-implemented against the same measurement relayout() uses —
    // there's no QLayout here to delegate to.
    QSize sizeHint() const override;
    bool hasHeightForWidth() const override;
    int heightForWidth(int w) const override;

signals:
    void playClicked();
    void linkClicked(Ui::HeroPanel::Link link, const Artist& artist);
    // Middle click on a link: to look at the picture of what it names. `rect`
    // is where the link is, in the panel.
    void linkImageRequested(Ui::HeroPanel::Link link, const Artist& artist, const QRect& rect);
    // The cover (a real one, not the placeholder) was clicked; `rect` is where it is, in the panel.
    void coverClicked(const QRect& rect);

protected:
    void paintEvent(QPaintEvent* event) override;
    // The background (always) and the cover overlay (when present) depend
    // on size() — debounced (regenerate_) rather than regenerated on
    // every single resizeEvent, since a live window/splitter drag fires a
    // lot of these in a row. Restarted even with no content set, so the
    // background never goes stale/unscaled — see regenerateSizedLayers();
    // while hidden, only once it shows (showEvent()). relayout() itself (position math, cheap)
    // still runs synchronously on every resize.
    void resizeEvent(QResizeEvent* event) override;
    // Draws what a resize while hidden left stale (see resizeEvent()).
    void showEvent(QShowEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    struct Content {
        QString title;
        QString subtitle; // playlist description, or artist names
        QString coverUrl; // empty if none
        QString bgSeed; // playlist title, or track album/track title
        bool isPromo = true;
        bool isTrack = false; // its subtitle is the artists
        QString album; // a track's; empty if none
        QList<Artist> artists; // a track's, as named in the subtitle
    };
    struct Target {
        Link link = Link::None;
        int artist = -1; // in artists_, for Link::Artist
        bool operator==(const Target&) const = default;
    };
    struct CoverLayer {
        QString url;
        QPixmap pixmap;
        QRect rect;
        bool placeholder = false; // the "no artwork" tile, not the real cover
    };
    struct TextLayer {
        QString text;
        QRect rect;
        Qt::Alignment align; // horizontal
        int maxLines; // wrapped, the last line elided — see TextLayout
        QString icon; // a symbol before its first line; empty: none
    };
    void applyContent(const Content& content);
    void holdPulse(bool hold);
    bool snowHit(const QPoint& pos) const;
    void paintBackdrop(QPainter& painter);
    void paintSnowBehind(QPainter& painter) const;
    void paintSnowInFront(QPainter& painter) const;
    void setTrack(const Track& track, bool showPlayButton);
    void regenerateSizedLayers();
    void renderBackground();
    void refreshCoverOverlay();
    // The "no artwork" tile as a cover layer, shown when a cover is slow
    // to arrive (see placeholderTimer_).
    void showCoverPlaceholder();
    // The cover's side: 0 when the panel is too short to fit it above the
    // text (then it's left out).
    int overlayTargetSide() const;
    // Title + subtitle + play button, with their spacing, at a text width.
    int textBlockHeight(int availWidth) const;
    // Recomputes coverRect_/titleRect_/subtitleRect_ and playButton_'s
    // geometry from the current content + this widget's current size.
    // Shared measurement math with heightForWidth() (see the .cpp) so the
    // two can't disagree about how tall the content block is.
    void relayout();
    // How tall the wrapped texts are, with the space under each.
    int textsHeight(int availWidth) const;
    int subtitleHeight(int availWidth) const;
    int albumHeight(int availWidth) const;
    // What's left of the width beside a link's icon.
    static int linkTextWidth(int availWidth);
    // Where the link's text is drawn, line by line; empty if it isn't one now.
    QList<QRect> linkRects(const Target& target) const;
    Target linkAt(const QPoint& pos) const;
    bool coverClickable(const QPoint& pos) const;
    void setHoveredLink(const Target& target);
    // Swaps `layer` to `text` with a crossfade — or leaves it alone if it
    // already shows exactly that text. Geometry is filled in by relayout().
    static void setTextLayer(
        LayerTransition<TextLayer>& layer, const QString& text, const QString& icon = QString());

    Covers::CoverArtCache* coverCache_;
    Holiday::Snow snow_;
    FrameTicker snowTicker_; // while the snow moves
    ViewModel::AudioPulse* pulse_ = nullptr;
    bool holdsPulse_ = false;

    QPushButton* playButton_ = nullptr; // needs real clicks — see the class doc
    CircularLoader* playLoader_ = nullptr;
    // Nothing to see: lies over a title that's cut off, for its tooltip.
    QWidget* titleHint_ = nullptr;
    RemoteGuestsStrip* remoteGuests_ = nullptr;

    Timing::Debounce* regenerate_ = nullptr;
    // Resized while hidden: the sized layers are redrawn when it shows.
    bool sizedLayersStale_ = false;
    // Fires when the current cover has been loading for a while: only then
    // is the placeholder shown, so a cover that arrives right away doesn't
    // flash it first.
    QTimer* placeholderTimer_ = nullptr;

    // Each keeps drawing a previous value while it animates out, so the
    // old cover/text stays at its old geometry even after relayout()
    // moves things around for the new content — see LayerTransition.
    LayerTransition<QPixmap> backgroundLayer_;
    // Static edge falloff over the background layers (see paintEvent()).
    QPixmap edgeFade_;
    // All of the backdrop as one picture, while the snow has the panel drawn on
    // every frame: scaling and blending it anew each time is most of the work.
    QPixmap backdrop_;
    qint64 backdropOf_ = 0; // the background it was made of
    QColor edgeFadeColor_;
    LayerTransition<CoverLayer> coverLayer_;
    LayerTransition<TextLayer> titleLayer_;
    LayerTransition<TextLayer> subtitleLayer_;
    LayerTransition<TextLayer> albumLayer_;

    QRect coverRect_;
    QRect titleRect_;
    QRect subtitleRect_;
    QRect albumRect_;

    QFont titleFont_;
    QFont subtitleFont_;
    QFont linkFont_; // a track's artists and album

    QString titleText_;
    QString subtitleText_;
    QString albumText_;
    QList<Artist> artists_;
    std::function<bool(Link, const Artist&)> linkCheck_;
    Target hoveredLink_;
    Target pressedLink_;
    bool coverPressed_ = false;
    bool snowPressed_ = false;
    Qt::MouseButton pressedButton_ = Qt::NoButton;
    bool isTrack_ = false;
    QString currentCoverUrl_;
    QString currentBgSeed_;
    bool isPromo_ = true;
    // Last value passed to setPlayButtonVisible(); applied only while
    // isPromo_ (see applyContent()/setPlayButtonVisible()).
    bool playButtonVisible_ = true;
    bool fillMode_ = false;
};

} // namespace Ui

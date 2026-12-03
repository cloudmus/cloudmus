#pragma once

#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QSet>
#include <QStyledItemDelegate>

class QTimer;

namespace Covers {
class CoverArtCache;
}

namespace Ui {

class FrameTicker;

// Compact, one-line row: small inline cover thumbnail + title/artist
// stacked + duration right-aligned — see the plan's UI/UX design (chosen
// over a multi-column table). Colors/fonts come from Theme::Tokens/
// Theme::Typography (the CloudMus design system's own fixed palette), not
// QPalette — the app no longer rides the native/KDE theme for these tokens.
class TrackRowDelegate : public QStyledItemDelegate {
    Q_OBJECT

public:
    explicit TrackRowDelegate(Covers::CoverArtCache* coverCache, QObject* parent = nullptr);

    // Marks (sourceId, trackId) as the row to render as "currently
    // playing" — an accent-colored title and equalizer bars over its
    // cover. Pass empty strings to clear the indicator (e.g. nothing
    // loaded). `animate` greets a newly started track: the row flashes
    // accent and the bars rise — not for a track that was already playing
    // when the window opened. Does not itself trigger a repaint — callers
    // update the view (see MainWindow's NowPlaying::trackChanged wiring).
    void setCurrentlyPlaying(const QString& sourceId, const QString& trackId, bool animate = false);
    // Whether the current track plays: its bars move only then, and hold
    // still while paused. Repaints like setCurrentlyPlaying().
    void setPlaying(bool playing);
    // Horizontal padding inside the view: each row (highlight and content)
    // is inset by this much, e.g. to line up with a header above the list
    // and keep the right-hand text clear of an overlay scrollbar.
    void setRowInsets(int left, int right);

    // "Today, 16:34" / "Yesterday, 16:34" / "31.07.2026, 16:34" in the
    // viewer's local time zone (History::PlaybackHistory persists UTC —
    // see its record()). Shared with TrackHoverCard.
    static QString formatPlayedAt(const QDateTime& utcWhen);
    // "3:07"
    static QString formatDuration(qint64 ms);

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    bool editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option,
        const QModelIndex& index) override;

signals:
    // The cover thumbnail's hover-only play overlay (see paint()) was
    // clicked. MainWindow wires this to the same handler as a row
    // double-click — both mean "play this one track".
    void playRequested(const QModelIndex& index);

private:
    // Shared between paint() (drawing the hover overlay) and editorEvent()
    // (hit-testing a click against it) so they can never disagree.
    QRect thumbRect(const QRect& rowRect) const;
    QRect insetRow(const QRect& itemRect) const { return itemRect.adjusted(insetLeft_, 0, -insetRight_, 0); }

    // Cover fade-in: a cover that arrives while its row is showing the
    // placeholder fades in over it instead of popping. Keyed by cover URL;
    // mutable since paint() is const. See paintThumb().
    void paintThumb(QPainter* painter, const QRect& thumb, const QString& coverUrl, const QString& stableId,
        const QWidget* view) const;
    void tick();
    // Keeps the frame ticker running and repainting `view` until the next
    // tick: for short effects (fades, the play greeting, the press pulse).
    void animateView(const QWidget* view) const;
    mutable QSet<QString> placeholderShown_; // URLs painted as a placeholder, still loading
    mutable QHash<QString, qint64> fadeStartMs_; // URL -> when its fade-in began
    mutable QHash<QWidget*, QPointer<QWidget>> animatedViews_; // viewports to repaint while animating
    QElapsedTimer clock_;
    FrameTicker* ticker_ = nullptr;

    // The bars keep moving for as long as music plays, so they don't ride
    // the display-rate ticker: a few frames a second (as often as the seek
    // bar moves) and only the playing row's cover gets repainted. The row
    // asks again each time it's painted, so once it's scrolled away,
    // hidden or paused, the timer stops by itself.
    void repaintEqualizers();
    void scheduleEqualizer(const QWidget* view, const QRect& rect) const;
    struct EqualizerRect {
        QPointer<QWidget> view;
        QRect rect;
    };
    mutable QHash<QWidget*, EqualizerRect> equalizerRects_;
    QTimer* equalizerTimer_ = nullptr;

    // The cover's play button fades in and out with the hover rather than
    // snapping (the row's own hover fill stays instant). Keyed by row;
    // mutable since paint() is the one that notices the hover change.
    struct HoverFade {
        bool in = true;
        qreal from = 0; // linear progress when this direction began
        qint64 startMs = 0;
    };
    static qreal hoverValue(const HoverFade& fade, qint64 nowMs);
    qreal playButtonProgress(const QModelIndex& index, bool hovered, const QWidget* view) const;
    mutable QHash<QPersistentModelIndex, HoverFade> hoverFades_;

    // Press feedback for the cover's play button: it shrinks while held,
    // and a release that plays sends a pulse out across the cover.
    QPersistentModelIndex pressedIndex_;
    QPersistentModelIndex pulseIndex_;
    qint64 pulseStartMs_ = -1;
    // 0 -> 1 over the pulse; -1 when there's none on this row.
    qreal pulseProgress(const QModelIndex& index, const QWidget* view) const;

    // 0 -> 1 over the greeting of a newly started track; 1 when settled.
    qreal playStartProgress(const QWidget* view) const;
    qint64 playStartMs_ = -1;

    // The bars' own clock: it only runs while playing, so a pause freezes
    // them where they were and resuming carries on from there.
    qint64 equalizerMs() const;
    bool playing_ = false;
    qint64 equalizerOffsetMs_ = 0; // clock_ minus bar time, while playing
    qint64 equalizerFrozenMs_ = 0; // bar time, while paused

    Covers::CoverArtCache* coverCache_;
    QString currentSourceId_;
    QString currentTrackId_;
    int insetLeft_ = 0;
    int insetRight_ = 0;
    static constexpr int kRowHeight = 52; // design system's TrackRow spec
    static constexpr int kThumbSize = 36;
    static constexpr int kBadgeSize = 14;
};

} // namespace Ui

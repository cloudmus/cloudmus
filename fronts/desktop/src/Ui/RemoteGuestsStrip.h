#pragma once

#include <QEasingCurve>
#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QTimer>
#include <QWidget>

namespace ViewModel {
class RemoteControl;
}

namespace Ui {

class ValueBubble;

// Connected web-remote guests shown at the bottom-left of HeroPanel:
// - 0 guests: hidden.
// - 1..inlineLimit guests: horizontal row of animal emojis; clicking opens the
//   action menu (Disconnect / Block) directly.
// - > inlineLimit guests: smoothly collapses into a single group icon. Clicking
//   it morphs open into an overlay tray with all guests, and collapses back
//   when dismissed. On guest activity while collapsed, the group icon swaps to
//   that guest's animal emoji and pops upward with a ValueBubble.
class RemoteGuestsStrip : public QWidget {
    Q_OBJECT

public:
    explicit RemoteGuestsStrip(ViewModel::RemoteControl& remote, QWidget* parent = nullptr);
    ~RemoteGuestsStrip() override;

    QSize sizeHint() const override;

    // Inspection helpers for tests.
    int guestCount() const;
    bool isStacked() const;
    bool isTrayOpen() const;
    bool isActivityVisible() const;
    QString activityText() const;
    QRect badgeRectAt(int index) const;
    QRect stackHitRect() const;

signals:
    void sizeHintChanged();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    class TrayOverlay;
    friend class TrayOverlay;

    struct AnimValue {
        qreal start = 0.0;
        qreal current = 0.0;
        qreal target = 0.0;
        qint64 startMs = 0;
        int durationMs = 0;
        QEasingCurve::Type curve = QEasingCurve::OutCubic;

        bool active() const { return durationMs > 0; }
        void snap(qreal value);
        void animateTo(qreal nextTarget, qint64 nowMs, int ms, QEasingCurve::Type easing);
        bool step(qint64 nowMs);
    };

    struct VisualGuest {
        QString id;
        QString emoji;
        QString address;
        bool leaving = false;
        AnimValue x;
        AnimValue presence;
        AnimValue lift;
        AnimValue hover;
        AnimValue speaker; // its mark: it plays the sound along
        bool strained = false; // the network doesn't keep up with it
    };

    void syncGuests();
    void syncSpeakers();
    void onGuestActivity(const QString& clientId, const QString& emoji, const QString& text);
    void onActivityTimeout(const QString& clientId);
    void tickAnimations();
    void ensureTicking();
    qint64 nowMs();

    QList<int> visibleStripIndices() const;
    QRectF restingBadgeRect(qreal x) const;
    QPoint bubbleTipForGuest(const QString& clientId) const;
    void updateBubblePosition();
    int hitTestStrip(const QPoint& pos) const;
    void showGuestMenu(const QString& clientId, const QPoint& globalPos);
    void openTray();
    void closeTray();
    void onTrayClosed();
    QRect collapsedRectInWindow() const;
    QList<QPointF> collapsedBadgeTopLeftsInWindow() const;

    ViewModel::RemoteControl& remote_;
    QList<VisualGuest> guests_;
    QHash<QString, QPointer<QTimer>> activityTimers_;
    QString activeBubbleGuestId_;
    QString activeBubbleText_;
    QString lastActiveEmoji_;
    QString hoveredGuestId_;
    QString pressedGuestId_;
    AnimValue groupBlend_;
    AnimValue groupHover_;
    AnimValue groupSpeaker_;
    bool hoveredStack_ = false;
    bool pressedStack_ = false;
    bool menuOpen_ = false;

    QElapsedTimer clock_;
    QTimer tickTimer_;
    QPointer<ValueBubble> bubble_;
    QPointer<TrayOverlay> tray_;
    QSize lastSizeHint_;
};

} // namespace Ui

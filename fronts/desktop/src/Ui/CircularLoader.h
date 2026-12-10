#pragma once

#include <QElapsedTimer>
#include <QWidget>

#include <optional>

namespace Ui {

class AmbientTicker;

// The one loader for a round button or a round cover, drawn as a ring along
// its edge (the same on mobile: CircularLoader.qml; what it looks like is in
// Loader/LoaderStyle.h). Two modes: an arc going round while there's nothing
// to measure, or a ring filled to the progress.
//
// attachTo() lays it over a round widget (it ignores the mouse and follows the
// widget's size); a loader that isn't attached sits where a layout puts it,
// for a place with no round edge to run along.
class CircularLoader : public QWidget {
    Q_OBJECT
public:
    explicit CircularLoader(QWidget* parent);

    // Fills `round` with the ring; `round` is the loader's parent.
    void attachTo(QWidget* round);
    // The arc goes round with `progress` < 0, else the ring is filled to it
    // (0..1). Nothing is drawn while not active.
    void setActive(bool active, double progress = -1);
    // The ring's colour; the palette's accent by default.
    void setColor(const std::optional<QColor>& color);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent*) override;
    void showEvent(QShowEvent*) override;

private:
    void apply();
    bool needsAnimation() const;
    void startTicker();

    AmbientTicker* ticker_;
    QElapsedTimer clock_;
    QElapsedTimer spinClock_;
    std::optional<QColor> color_;
    // What was asked for, and what's shown: while saving power a report waits
    // for the next tick, as it does for the other ambient effects.
    bool pending_ = false;
    bool wantedActive_ = false;
    double wantedProgress_ = -1;
    bool active_ = false;
    double progress_ = -1;
    double shown_ = 0;
};

} // namespace Ui

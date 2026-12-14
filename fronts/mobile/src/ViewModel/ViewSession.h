#pragma once

#include <QList>
#include <QObject>
#include <QString>

#include <functional>

namespace App {
class Core;
}

namespace ViewModel {

// What the core knows of its view: whether it's seen, and what it has to be
// told once it is. A hidden view's event loop may be stopped (Android), so
// what happens meanwhile mustn't pile up on the way to it.
class ViewSession : public QObject {
    Q_OBJECT
    // The `serial` of the last show(): it reaches a view after all that was
    // sent to it before, so the view knows it has caught up.
    Q_PROPERTY(int shownSerial READ shownSerial NOTIFY shownSerialChanged)

public:
    // How long a notice is worth telling: longer than a toast stays up (4 s),
    // for a quick look away, but old news is no news.
    static constexpr qint64 noticeLifetimeMs = 10000;
    // As many as the views stack.
    static constexpr int maxNotices = 4;

    explicit ViewSession(App::Core& core, QObject* parent = nullptr);

    int shownSerial() const { return shownSerial_; }
    // For tests; milliseconds on a clock that goes on while the device sleeps.
    void setClock(std::function<qint64()> clock) { clock_ = std::move(clock); }

public slots:
    // The view is seen; `serial` is its own, a new one each time.
    void show(int serial);
    // The view is out of sight and may stop listening.
    void hide();

signals:
    // A toast (ViewModel::Messages), in plain types. Only while seen.
    void message(int kind, const QString& text, const QString& details);
    void shownSerialChanged();
    // For Remote::Host: whether to hold back what only the latest of matters.
    void pausedChanged(bool paused);

private:
    struct Notice {
        int kind;
        QString text;
        QString details;
        qint64 at;
    };
    void post(int kind, const QString& text, const QString& details);

    std::function<qint64()> clock_;
    QList<Notice> held_;
    // No view yet: a new one is told what has just happened.
    bool shown_ = false;
    int shownSerial_ = 0;
};

} // namespace ViewModel

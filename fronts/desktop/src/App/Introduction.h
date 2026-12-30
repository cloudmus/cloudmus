#pragma once

#include <QObject>

namespace Config {
class Settings;
}

namespace App {

// The introduction's slides (Intro::slides()): whether they're up, and which
// one is in view. Here rather than in the window, which may be replaced
// meanwhile. A new install sees them at its first launch — until they're
// closed, however that's done; anyone can open them again from the About dialog.
class Introduction : public QObject {
    Q_OBJECT

public:
    explicit Introduction(Config::Settings& settings, QObject* parent = nullptr);

    // At startup, before this launch leaves any trace in the settings
    // (StarPrompt::recordUsage(), the window's geometry): they're how an
    // update from a version without the slides is told from a new install.
    void openIfNew();

    bool isOpen() const { return open_; }
    int current() const { return current_; }
    bool onLast() const;

    void open();
    void close();
    void goTo(int index);
    void next() { goTo(current_ + 1); }
    void previous() { goTo(current_ - 1); }

signals:
    void openChanged();
    void currentChanged();

private:
    Config::Settings& settings_;
    bool open_ = false;
    int current_ = 0;
};

} // namespace App

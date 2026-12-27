#pragma once

#include <QDialog>

class QLabel;
class QPushButton;
class QStackedLayout;

namespace Timing {
class Debounce;
}
namespace ViewModel {
class HighlightsScreen;
}

namespace Ui {

class CircularLoader;
class ReleaseNotesView;
class ReleaseSlideDeck;

// What's new in this version of CloudMus (ViewModel::HighlightsScreen): the
// slides of its release, then its notes, or whichever there is. Not modal:
// the player stays usable. Closing it, however it's done, closes the screen.
class WhatsNewDialog : public QDialog {
    Q_OBJECT

public:
    WhatsNewDialog(ViewModel::HighlightsScreen& screen, QWidget* parent = nullptr);

    void reject() override;

    // The page in view (0 while there are no slides), and a window's
    // successor takes it up where it was.
    int page() const;
    void setPage(int page);

signals:
    void pageChanged(int page);

private:
    // What the screen has now: loading, the reason it has nothing, or the
    // pages.
    void sync();
    void showNotesInDeck(bool inDeck);
    void syncButtons();
    void primaryClicked();

    ViewModel::HighlightsScreen& screen_;
    // The screen tells of its content a property at a time: looked at once
    // they've all been told.
    Timing::Debounce* sync_;

    QLabel* heading_;
    QStackedLayout* stack_;
    QWidget* loadingPage_;
    CircularLoader* loader_;
    QLabel* message_;
    ReleaseSlideDeck* deck_;
    ReleaseNotesView* notes_;
    bool notesInDeck_ = false;
    QString shownNotes_;
    QPushButton* back_;
    QPushButton* primary_;
};

} // namespace Ui

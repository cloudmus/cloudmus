#pragma once

#include <QDialog>

class QDialogButtonBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QVBoxLayout;

namespace ViewModel {
class UpdateScreen;
}

namespace Ui {

class ReleaseNotesView;
class ReleaseSlideDeck;

// The whole of installing an update, one step after another in the same
// window, as ViewModel::UpdateScreen takes them: what's new (Install / Skip
// This Version), the download (Cancel), and the install starts as soon as
// it's done (Update::Installer). Closing the window at any step backs out,
// and a download it leaves unfinished is deleted.
//
// The offer of a release with highlight slides shows them, the notes the last
// page; one without, the notes alone.
class UpdateDialog : public QDialog {
    Q_OBJECT

public:
    UpdateDialog(ViewModel::UpdateScreen& screen, QWidget* parent = nullptr);

    void reject() override;

    // The page of the offer in view (0 without slides), and a window's
    // successor takes it up where it was.
    int page() const;
    void setPage(int page);

signals:
    // The installer (or the new AppImage) is waiting for the app to exit.
    void quitRequested();
    void pageChanged(int page);

private:
    enum class Step {
        Offer,
        Downloading,
        Failed,
    };

    // What the screen's step is now.
    void showStep();
    void showOffer();
    void showDownload();
    void showProgress();
    void showFailure(const QString& error);
    void install();
    void openReleasePage();
    void setStep(Step step, const QString& heading, const QString& text);
    // The slides, and the notes after them, or the notes alone.
    void syncSlides();
    void showNotesInDeck(bool inDeck);
    QPushButton* addButton(const QString& text, const char* variant);

    ViewModel::UpdateScreen& screen_;
    int shownStep_ = -1;
    Step step_ = Step::Offer;

    QVBoxLayout* root_ = nullptr;
    QLabel* heading_ = nullptr;
    QLabel* text_ = nullptr;
    ReleaseSlideDeck* deck_ = nullptr;
    ReleaseNotesView* notes_ = nullptr;
    bool notesInDeck_ = false;
    QProgressBar* progressBar_ = nullptr;
    QLabel* progressLabel_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;
};

} // namespace Ui

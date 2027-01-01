#pragma once

#include <QWidget>

#include "AlbumAbout.h"

class QVariantAnimation;

namespace Ui {

class AboutBlock;

// What there is to read about an album (AboutBlock), above its tracks in
// PlaylistSheet and scrolling with them (HeadedListView). Hidden with nothing
// to read.
class AlbumAboutPane : public QWidget {
    Q_OBJECT

public:
    explicit AlbumAboutPane(QWidget* parent);

    // Another album, or a page that isn't one's: nothing, at once.
    void reset();
    // Coming to a page already shown, it opens up over the tracks.
    void setAbout(const ViewModel::AlbumAbout& about);

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;

protected:
    bool event(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    int wholeHeight(int width) const;

    QWidget* column_ = nullptr; // whole, however much of it is revealed
    AboutBlock* block_ = nullptr;
    QVariantAnimation* reveal_ = nullptr;
    double revealed_ = 1.0; // of its height
};

} // namespace Ui

#pragma once

#include <QList>
#include <QWidget>

#include <optional>

#include "Models.h"
#include "TileSection.h"

class QLabel;
class QPushButton;
class QVariantAnimation;

namespace Ui {

// What there is to read about an artist or an album: a description, a long one
// folded behind "Show more", and links that open in the browser. Hidden with
// neither.
class AboutBlock : public QWidget {
    Q_OBJECT

public:
    explicit AboutBlock(QWidget* parent = nullptr);

    // Nothing to read, and the next description folded.
    void reset();
    // `artistPage`: the artist's own at the service.
    void setAbout(const QString& description, const QList<ArtistLink>& links,
        const std::optional<QString>& artistPage = std::nullopt);

private:
    void showDescription();
    QString foldedDescription() const;
    void addLink(const QString& title, const QString& url, const QString& symbol);

    QWidget* descriptionBox_ = nullptr;
    QLabel* description_ = nullptr;
    QVariantAnimation* unfold_ = nullptr;
    QPushButton* moreButton_ = nullptr;
    TileSection links_;
    QString text_;
    bool expanded_ = false;
};

} // namespace Ui

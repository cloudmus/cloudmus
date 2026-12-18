#pragma once

#include <QAbstractButton>
#include <QPixmap>

class QVariantAnimation;

namespace Covers {
class CoverArtCache;
}

namespace Ui {

// An album or a playlist (a cover, its title, a caption), or an artist (a
// round photo, the name), of a grid of them. Its picture fills its place and
// fades in as it comes.
class PictureTile : public QAbstractButton {
    Q_OBJECT

public:
    // The room around the picture, where the highlight goes: a grid reaches out
    // by this for its pictures to line up with what's around it.
    static constexpr int padding = 8; // Theme::Spacing::space2

    // `symbol`: the icon over a generated cover, when there's no `url`.
    PictureTile(Covers::CoverArtCache* coverCache, const QString& title, const QString& caption, const QString& url,
        const QString& symbol, bool round, QWidget* parent);

    const QString& badgeIconPath() const { return badgeIconPath_; }
    void setBadgeIconPath(const QString& path);

    QSize sizeHint() const override;

signals:
    void menuRequested(const QPoint& globalPos);
    // Middle click: to look at its picture, at `from` in the window. Not for a
    // generated cover, there's nothing to look at.
    void imageRequested(const QRect& from);

protected:
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    Covers::CoverArtCache* coverCache_;
    QString caption_;
    QString url_;
    QString symbol_;
    QString badgeIconPath_;
    bool round_;
    bool middlePressed_ = false;
    QPixmap generated_;
    // The cover as last shown: the cache can drop the pixmap it handed out
    // (an eviction), and the tile goes on showing it rather than falling
    // back to the placeholder and fading in all over again when the cover
    // comes back.
    QPixmap cover_;
    QVariantAnimation* fade_;
    // Shown without its picture so far, which then comes with a fade.
    bool waiting_ = false;
};

} // namespace Ui

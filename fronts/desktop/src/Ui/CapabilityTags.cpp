#include "CapabilityTags.h"

#include <QPainter>

#include "FlowLayout.h"
#include "Spacing.h"
#include "Tokens.h"
#include "Typography.h"

namespace Ui {

namespace {

// Painted with the current Theme::palette() at paint time (no QSS), like the
// rest of the app's custom widgets.
class Tag : public QWidget {
public:
    Tag(const QString& text, QWidget* parent)
        : QWidget(parent)
        , text_(text)
    {
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        setAccessibleName(text);
    }

    QSize sizeHint() const override
    {
        const QFontMetrics metrics(Theme::font(Theme::TextStyle::Caption));
        return { metrics.horizontalAdvance(text_) + 2 * Theme::Spacing::space3,
            metrics.height() + 2 * Theme::Spacing::space1 };
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const Theme::Palette& pal = Theme::palette();
        painter.setPen(QPen(pal.border, 1));
        painter.setBrush(pal.surface200);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        painter.drawRoundedRect(r, r.height() / 2, r.height() / 2);
        painter.setFont(Theme::font(Theme::TextStyle::Caption));
        painter.setPen(pal.inkSecondary);
        painter.drawText(rect(), Qt::AlignCenter, text_);
    }

private:
    QString text_;
};

} // namespace

CapabilityTags::CapabilityTags(QWidget* parent)
    : QWidget(parent)
{
    auto* flow = new FlowLayout(this);
    flow->setSpacing(Theme::Spacing::space2);
}

void CapabilityTags::setCapabilities(const QStringList& ids)
{
    if (ids == ids_)
        return;
    ids_ = ids;
    while (QLayoutItem* item = layout()->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    for (const QString& id : ids)
        layout()->addWidget(new Tag(title(id), this));
    updateGeometry();
}

QString CapabilityTags::title(const QString& id)
{
    if (id == QLatin1String("playlists"))
        return tr("Playlists");
    if (id == QLatin1String("likedTracks"))
        return tr("Liked tracks");
    if (id == QLatin1String("radio"))
        return tr("Radio");
    if (id == QLatin1String("search"))
        return tr("Search");
    if (id == QLatin1String("editPlaylists"))
        return tr("Playlist editing");
    if (id == QLatin1String("like"))
        return tr("Likes");
    if (id == QLatin1String("dislike"))
        return tr("Dislikes");
    if (id == QLatin1String("stream"))
        return tr("Streaming");
    if (id == QLatin1String("seek"))
        return tr("Seeking");
    if (id == QLatin1String("download"))
        return tr("Downloads");
    if (id == QLatin1String("settings"))
        return tr("Settings");
    return id;
}

} // namespace Ui

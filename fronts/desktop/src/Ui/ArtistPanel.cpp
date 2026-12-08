#include "ArtistPanel.h"

#include <QAbstractButton>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QUrl>
#include <QVBoxLayout>
#include <QVariantAnimation>

#include <functional>

#include "CoverArtCache.h"
#include "FlowLayout.h"
#include "FocusRing.h"
#include "GeneratedCoverArt.h"
#include "Icons.h"
#include "OpenArtist.h"
#include "OverlayScrollBar.h"
#include "Radius.h"
#include "ScrollEdgeFade.h"
#include "SectionTitle.h"
#include "SmoothScroller.h"
#include "Spacing.h"
#include "TextLayout.h"
#include "ThemedToolTip.h"
#include "Tokens.h"
#include "Typography.h"

namespace Ui {

namespace {
constexpr int kTileSide = 112;
constexpr int kTilePadding = Theme::Spacing::space2;
// A longer description starts folded to about this many characters.
constexpr int kDescriptionFold = 280;
constexpr int kUnfoldMs = 240;

void paintPicture(QPainter& painter, const QRect& rect, qreal radius, const QPixmap& pixmap)
{
    painter.save();
    QPainterPath clip;
    clip.addRoundedRect(rect, radius, radius);
    painter.setClipPath(clip);
    painter.drawPixmap(rect, pixmap);
    painter.restore();
}
} // namespace

// An album (a cover, its title, the year) or an artist (a round photo, the name).
class ArtistPanel::Tile : public QAbstractButton {
public:
    Tile(Covers::CoverArtCache* coverCache, const QString& title, const QString& caption, const QString& url,
        bool round, QWidget* parent)
        : QAbstractButton(parent)
        , coverCache_(coverCache)
        , caption_(caption)
        , url_(url)
        , round_(round)
    {
        setText(title);
        setAccessibleName(caption.isEmpty() ? title : title + QStringLiteral(", ") + caption);
        setToolTip(plainToolTip(title));
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::TabFocus);
        setAttribute(Qt::WA_Hover);
        connect(coverCache_, &Covers::CoverArtCache::pixmapReady, this, [this](const QString& ready) {
            if (ready == url_)
                update();
        });
    }

    QSize sizeHint() const override
    {
        const int pad = kTilePadding;
        return { kTileSide + 2 * pad,
            kTileSide + 3 * pad + QFontMetrics(titleFont()).lineSpacing() * (round_ ? 1 : 2)
                + (round_ ? 0 : QFontMetrics(captionFont()).lineSpacing()) };
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        const Theme::Palette& pal = Theme::palette();
        if (underMouse()) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(Theme::hoverFill(pal.surface0));
            painter.drawRoundedRect(rect(), Theme::Radius::md, Theme::Radius::md);
        }
        if (Theme::focusVisible(this))
            Theme::paintFocusRing(&painter, rect(), Theme::Radius::md);

        const int pad = kTilePadding;
        const QRect picture(pad, pad, kTileSide, kTileSide);
        QPixmap cover = url_.isEmpty() ? QPixmap() : coverCache_->pixmap(url_, picture.size(), Covers::CoverArtCache::Fit::Crop);
        const bool generated = cover.isNull();
        if (generated) {
            if (generated_.isNull())
                generated_ = generateMeshAuraGradientCover(text(), picture.size() * devicePixelRatioF());
            cover = generated_;
        }
        paintPicture(painter, picture, round_ ? kTileSide / 2.0 : Theme::Radius::md, cover);
        if (generated && url_.isEmpty()) {
            constexpr int kGlyph = kTileSide / 3;
            Theme::iconFromFile(round_ ? QStringLiteral(":/icons/symbols/person.svg")
                                       : QStringLiteral(":/icons/symbols/album.svg"),
                QColor(255, 255, 255, 235), kGlyph)
                .paint(&painter,
                    QRect(picture.center().x() - kGlyph / 2 + 1, picture.center().y() - kGlyph / 2 + 1, kGlyph,
                        kGlyph));
        }

        const Qt::Alignment align = round_ ? Qt::AlignHCenter : Qt::AlignLeft;
        const int maxLines = round_ ? 1 : 2;
        const QRect textRect(pad, picture.bottom() + 1 + pad, kTileSide, height());
        painter.setPen(pal.ink);
        TextLayout::drawWrapped(painter, titleFont(), textRect, align, text(), maxLines);
        if (!caption_.isEmpty()) {
            painter.setPen(pal.inkSecondary);
            TextLayout::drawWrapped(painter, captionFont(),
                textRect.translated(0, TextLayout::wrappedHeight(titleFont(), text(), kTileSide, maxLines)), align,
                caption_, 1);
        }
    }

private:
    static QFont titleFont() { return Theme::font(Theme::TextStyle::BodySecondary); }
    static QFont captionFont() { return Theme::font(Theme::TextStyle::Caption); }

    Covers::CoverArtCache* coverCache_;
    QString caption_;
    QString url_;
    QPixmap generated_;
    bool round_;
};

ArtistPanel::ArtistPanel(Covers::CoverArtCache* coverCache, QWidget* parent)
    : QWidget(parent)
    , coverCache_(coverCache)
{
    auto* scroll = new QScrollArea(this);
    scroll_ = scroll;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* column = new QWidget(scroll);
    scroll->setWidget(column);
    // After setWidget(), as in SourcePanel: transparent over the sheet.
    column->setAutoFillBackground(false);
    scroll->viewport()->setAutoFillBackground(false);
    scroll->setFocusPolicy(Qt::NoFocus); // Tab goes to the buttons inside
    SmoothScroller::attach(scroll);
    ScrollEdgeFade::attach(scroll, [] { return Theme::palette().surface0; });
    OverlayScrollBar::attach(scroll);

    status_ = new QLabel(column);
    status_->setProperty("secondary", true); // see StyleSheet.cpp's labelsBlock()
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    status_->setFont(Theme::font(Theme::TextStyle::Body));
    retryButton_ = new QPushButton(tr("Try again"), column);
    retryButton_->setObjectName(QStringLiteral("artistRetry"));
    retryButton_->setProperty("variant", "secondary");
    retryButton_->setFont(Theme::font(Theme::TextStyle::Button));
    connect(retryButton_, &QPushButton::clicked, this, &ArtistPanel::retryRequested);

    // The whole text, in a box that opens up over it.
    descriptionBox_ = new QWidget(column);
    description_ = new QLabel(descriptionBox_);
    description_->setProperty("secondary", true);
    // The service's text: shown as it is, never as markup.
    description_->setTextFormat(Qt::PlainText);
    description_->setWordWrap(true);
    description_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    description_->setFont(Theme::font(Theme::TextStyle::Body));
    description_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    auto* descriptionLayout = new QVBoxLayout(descriptionBox_);
    descriptionLayout->setContentsMargins(0, 0, 0, 0);
    descriptionLayout->addWidget(description_);
    unfold_ = new QVariantAnimation(this);
    unfold_->setDuration(kUnfoldMs);
    unfold_->setEasingCurve(QEasingCurve::OutCubic);
    connect(unfold_, &QVariantAnimation::valueChanged, this,
        [this](const QVariant& value) { descriptionBox_->setMaximumHeight(value.toInt()); });
    connect(unfold_, &QVariantAnimation::finished, this, [this]() {
        // Folded, the words that don't fit go; open, it follows its text.
        showDescription();
    });
    moreButton_ = new QPushButton(column);
    moreButton_->setProperty("variant", "chip");
    moreButton_->setFont(Theme::font(Theme::TextStyle::Button));
    connect(moreButton_, &QPushButton::clicked, this, [this]() {
        const int from = descriptionBox_->height();
        expanded_ = !expanded_;
        const int width = description_->width();
        description_->setText(artist_.description.value_or(QString()).trimmed());
        const int to = expanded_
            ? description_->heightForWidth(width)
            : description_->fontMetrics()
                  .boundingRect(QRect(0, 0, width, 1), Qt::TextWordWrap, foldedDescription())
                  .height();
        moreButton_->setText(expanded_ ? tr("Show less") : tr("Show more"));
        unfold_->stop();
        descriptionBox_->setMaximumHeight(from);
        // Cut, not squeezed, on the way.
        description_->setMinimumHeight(qMax(from, to));
        unfold_->setStartValue(from);
        unfold_->setEndValue(to);
        unfold_->start();
    });

    auto* layout = new QVBoxLayout(column);
    // The tiles reach out by the padding around their pictures, for the
    // pictures to line up with the texts.
    layout->setContentsMargins(Theme::Spacing::space4 - kTilePadding, Theme::Spacing::space1,
        Theme::Spacing::space4 - kTilePadding, Theme::Spacing::space4);
    layout->setSpacing(Theme::Spacing::space3);
    auto* about = new QVBoxLayout;
    about->setContentsMargins(kTilePadding, 0, kTilePadding, 0);
    about->setSpacing(Theme::Spacing::space3);
    about->addWidget(status_);
    about->addWidget(retryButton_, 0, Qt::AlignLeft);
    about->addWidget(descriptionBox_);
    about->addWidget(moreButton_, 0, Qt::AlignLeft);
    layout->addLayout(about);
    links_ = addSection(QString(), column, Theme::Spacing::space2);
    albums_ = addSection(tr("Albums and singles"), column, 0);
    similar_ = addSection(tr("Similar artists"), column, 0);
    about->addWidget(links_.box);
    layout->addWidget(albums_.box);
    layout->addWidget(similar_.box);
    layout->addStretch(1);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(scroll);

    reset();
}

ArtistPanel::Section ArtistPanel::addSection(const QString& title, QWidget* column, int spacing)
{
    Section section;
    section.box = new QWidget(column);
    auto* layout = new QVBoxLayout(section.box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(Theme::Spacing::space1);
    if (!title.isEmpty()) {
        auto* heading = new QHBoxLayout;
        heading->setContentsMargins(kTilePadding, 0, kTilePadding, 0);
        heading->addWidget(new SectionTitle(title, section.box));
        layout->addLayout(heading);
    }
    auto* rows = new QWidget(section.box);
    section.flow = new FlowLayout(rows);
    section.flow->setSpacing(spacing);
    layout->addWidget(rows);
    return section;
}

void ArtistPanel::empty(const Section& section)
{
    while (QLayoutItem* item = section.flow->takeAt(0)) {
        // Later: this may be answering a click on one of them.
        if (QWidget* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
    section.flow->invalidate();
}

void ArtistPanel::reset()
{
    expanded_ = false;
    filter_.clear();
    static_cast<QScrollArea*>(scroll_)->verticalScrollBar()->setValue(0);
    setArtist(ArtistDetails {}, false, QString());
}

void ArtistPanel::setArtist(const ArtistDetails& artist, bool loading, const QString& error)
{
    status_->setText(error.isEmpty() ? tr("Loading…") : error);
    status_->setVisible(loading || !error.isEmpty());
    retryButton_->setVisible(!error.isEmpty());

    artist_ = artist;
    showDescription();

    empty(links_);
    const auto addLink = [this](const QString& title, const QString& url, const QString& symbol) {
        auto* button = new QPushButton(title, links_.flow->parentWidget());
        button->setProperty("variant", "chip");
        button->setFont(Theme::font(Theme::TextStyle::Button));
        button->setToolTip(plainToolTip(url));
        Theme::followTheme(
            button, [button, symbol]() { button->setIcon(Theme::icon(symbol, Theme::IconColor::Ink, 16)); });
        connect(button, &QPushButton::clicked, this, [url]() { QDesktopServices::openUrl(QUrl(url)); });
        links_.flow->addWidget(button);
    };
    for (const ArtistLink& link : artist.links) {
        addLink(link.kind == QStringLiteral("official") ? tr("Official site") : link.title, link.url,
            QStringLiteral("public"));
    }
    if (artist.webUrl)
        addLink(tr("Artist page"), *artist.webUrl, QStringLiteral("open_in_new"));
    for (int i = 0; i < links_.flow->count(); ++i)
        links_.flow->itemAt(i)->widget()->show();
    links_.box->setVisible(links_.flow->count() > 0);

    empty(albums_);
    for (const Playlist& album : artist.albums) {
        auto* tile = new Tile(coverCache_, album.title, album.year ? QString::number(*album.year) : QString(),
            album.coverUrl.value_or(QString()), /*round=*/false, albums_.flow->parentWidget());
        connect(tile, &Tile::clicked, this, [this, album]() { emit albumActivated(album); });
        albums_.flow->addWidget(tile);
    }

    empty(similar_);
    for (const SimilarArtist& other : artist.similar) {
        auto* tile = new Tile(coverCache_, other.name, QString(), other.coverUrl.value_or(QString()), /*round=*/true,
            similar_.flow->parentWidget());
        connect(tile, &Tile::clicked, this, [this, other]() { emit similarActivated(other.id, other.name); });
        similar_.flow->addWidget(tile);
    }
    applyFilter();
}

QString ArtistPanel::foldedDescription() const
{
    const QString text = artist_.description.value_or(QString()).trimmed();
    if (text.size() <= kDescriptionFold)
        return text;
    return text.left(qMax(qsizetype(1), text.lastIndexOf(QLatin1Char(' '), kDescriptionFold))).trimmed()
        + QChar(0x2026);
}

void ArtistPanel::showDescription()
{
    unfold_->stop();
    description_->setMinimumHeight(0);
    descriptionBox_->setMaximumHeight(QWIDGETSIZE_MAX);
    const QString text = artist_.description.value_or(QString()).trimmed();
    description_->setText(expanded_ ? text : foldedDescription());
    descriptionBox_->setVisible(!text.isEmpty());
    moreButton_->setText(expanded_ ? tr("Show less") : tr("Show more"));
    moreButton_->setVisible(text.size() > kDescriptionFold);
}

void ArtistPanel::setFilter(const QString& filter)
{
    filter_ = filter.trimmed();
    applyFilter();
}

void ArtistPanel::applyFilter()
{
    const auto show = [](const Section& section, const std::function<bool(int)>& matches) {
        bool any = false;
        for (int i = 0; i < section.flow->count(); ++i) {
            const bool shown = matches(i);
            section.flow->itemAt(i)->widget()->setVisible(shown);
            any = any || shown;
        }
        section.box->setVisible(any);
    };
    // As OpenArtist filters them, by their places in the lists.
    show(albums_, [this](int i) { return ViewModel::OpenArtist::matches(artist_.albums[i], filter_); });
    show(similar_, [this](int i) { return ViewModel::OpenArtist::matches(artist_.similar[i], filter_); });
}

} // namespace Ui

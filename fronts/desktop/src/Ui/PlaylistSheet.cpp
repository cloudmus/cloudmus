#include "PlaylistSheet.h"

#include "TrackFilterModel.h"

#include <QAction>
#include <QEvent>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QLabel>
#include <QClipboard>
#include <QGuiApplication>
#include <QMenu>
#include <QMouseEvent>
#include <QListView>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QShortcut>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <functional>

#include "AnimatedPresenter.h"
#include "AlbumAboutPane.h"
#include "ArtistPanel.h"
#include "CoverArtCache.h"
#include "EmptyStatePlaceholder.h"
#include "FlowLayout.h"
#include "GeneratedCoverArt.h"
#include "HeroPanel.h"
#include "Icons.h"
#include "KeyActivation.h"
#include "Metrics.h"
#include "OverlayScrollBar.h"
#include "Style.h"
#include "Radius.h"
#include "ScrollEdgeFade.h"
#include "SearchPanel.h"
#include "SectionTitle.h"
#include "SourcePanel.h"
#include "Spacing.h"
#include "TabOrder.h"
#include "Tokens.h"
#include "TrackFilterField.h"
#include "TrackListModel.h"
#include "TrackRowDelegate.h"
#include "Typography.h"

namespace Ui {

using ViewModel::trackCountText;
using ViewModel::TrackListModel;

namespace {

constexpr int kCoverSide = 56;

// A source's chip: its icon and a tooltip, both saying whether it is searched.
void updateChip(QPushButton* chip)
{
    const bool on = chip->isChecked();
    const QString name = chip->text();
    chip->setToolTip(on ? PlaylistSheet::tr("Searching in %1").arg(name) : PlaylistSheet::tr("Not searching in %1").arg(name));
    const QString path = chip->property("sourceIconPath").toString();
    if (path.isEmpty()) {
        chip->setIcon(QIcon());
        return;
    }
    // A button leaves a fixed few pixels between its icon and text, too tight
    // for a logo: the icon is drawn on a wider canvas, its right side empty.
    const qreal ratio = chip->devicePixelRatioF();
    const QSize glyph(16, 16);
    const QSize canvas(glyph.width() + Theme::Spacing::space2, glyph.height());
    QPixmap pixmap(canvas * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    Theme::iconFromFile(path, on ? Theme::IconColor::Ink : Theme::IconColor::InkTertiary, glyph.width())
        .paint(&painter, QRect(QPoint(0, 0), glyph));
    painter.end();
    chip->setIconSize(canvas);
    chip->setIcon(QIcon(pixmap));
}

// Slides in from the left while fading in; leaves the same way back.
// A short slide, not the full width: a full-width slide combined with a
// fade reads as a translucent sheet dragged across the screen, while a
// short one reads as the page arriving. See AnimatedPresenter.
const TransitionEffect kSheetEnter { 280, QEasingCurve::OutCubic, { 0.0, 1.0, QPointF(-80.0, 0.0) } };
const TransitionEffect kSheetExit { 220, QEasingCurve::InCubic, { 0.0, 1.0, QPointF(-80.0, 0.0) } };

// From one of the sidebar's pages to another: the old one goes off up or down, the new
// one comes in from the other side, as on mobile.
constexpr qreal kSourceShift = 32;
TransitionEffect sourceEnter(int direction)
{
    return { 280, QEasingCurve::OutCubic, { 0.0, 1.0, QPointF(0, kSourceShift * direction) } };
}
TransitionEffect sourceExit(int direction)
{
    // Gone at once, as tabs do it: anything slower shows through the one coming.
    return { 70, QEasingCurve::OutQuad, { 0.0, 1.0, QPointF(0, -kSourceShift * direction) } };
}

} // namespace

// Cover thumbnail + title + subtitle, painted at paint time from the
// current Theme::palette() like HeroPanel, so a theme flip needs no
// re-styling here.
class PlaylistSheet::HeaderInfo : public QWidget {
public:
    HeaderInfo(Covers::CoverArtCache* coverCache, QWidget* parent)
        : QWidget(parent)
        , coverCache_(coverCache)
    {
        setMinimumHeight(kCoverSide);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(coverCache_, &Covers::CoverArtCache::pixmapReady, this, [this](const QString& url) {
            if (url == coverUrl_)
                update();
        });
        setMouseTracking(true);
        setContextMenuPolicy(Qt::CustomContextMenu);
        connect(this, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
            if (title_.isEmpty())
                return;
            auto* menu = new QMenu(this);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->addAction(Theme::icon(QStringLiteral("content_copy"), Theme::IconColor::Ink, 16),
                PlaylistSheet::tr("Copy title"), this,
                [title = title_]() { QGuiApplication::clipboard()->setText(title); });
            Theme::popupMenu(menu, mapToGlobal(pos));
        });
        connect(&Theme::notifier(), &Theme::Notifier::changed, this, qOverload<>(&QWidget::update));
    }

    void set(const QString& title, const QString& subtitle, const QString& coverUrl, const QString& coverSeed,
        const QString& iconPath, const QString& logoPath, bool round)
    {
        if (coverUrl != coverUrl_ || round != round_) {
            // A different cover (or a different fit of one) is on its way:
            // the last one shown (cover_) is not it.
            cover_ = QPixmap();
        }
        round_ = round;
        // The icon marks a generated cover only: a playlist's own artwork
        // is shown as it is (as in SourcePanel's tiles).
        iconPath_ = coverUrl.isEmpty() ? iconPath : QString();
        logoPath_ = logoPath;
        title_ = title;
        subtitle_ = subtitle;
        coverUrl_ = coverUrl;
        generatedCover_ = coverUrl.isEmpty() && logoPath.isEmpty()
            ? generateCoverPlaceholder(coverSeed, QSize(kCoverSide, kCoverSide) * devicePixelRatioF())
            : QPixmap();
        update();
    }

    void setSubtitle(const QString& subtitle)
    {
        subtitle_ = subtitle;
        update();
    }

    void setLink(const QString& link)
    {
        link_ = link;
        update();
    }
    std::function<void(const QPoint& globalPos)> onLinkClicked;
    std::function<void(const QPoint& globalPos)> onLinkImageRequested;
    // The cover was clicked, which is at `rect` of the window.
    std::function<void(const QRect& rect)> onCoverClicked;

    QSize sizeHint() const override { return { 200, kCoverSide }; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        const Theme::Palette& pal = Theme::palette();

        const QRect coverRect = this->coverRect();
        if (!logoPath_.isEmpty()) {
            // A logo is the brand's own artwork, shape and colors included:
            // drawn as is, in place of the cover and the tinted icon.
            Theme::logoFromFile(logoPath_, kCoverSide).paint(&painter, coverRect);
            paintText(painter, coverRect);
            return;
        }
        QPixmap cover = coverUrl_.isEmpty() ? generatedCover_ : smallCover();
        if (!coverUrl_.isEmpty()) {
            // As PictureTile: the cover once shown is kept, so the cache
            // dropping its pixmap doesn't blank the header until the
            // refetch lands — pixmapReady() repaints it back.
            if (cover.isNull())
                cover = cover_;
            else
                cover_ = cover;
        }
        const qreal radius = round_ ? kCoverSide / 2.0 : Theme::Radius::md;
        QPainterPath clip;
        clip.addRoundedRect(coverRect, radius, radius);
        painter.save();
        painter.setClipPath(clip);
        if (cover.isNull())
            painter.fillRect(coverRect, pal.surface300);
        else
            painter.drawPixmap(coverRect, cover);
        painter.restore();
        // A source's own icon over its generated cover (always dark-ish
        // and colorful, so plain white reads on it in either theme).
        if (!iconPath_.isEmpty()) {
            constexpr int kIconSide = 28;
            Theme::iconFromFile(iconPath_, QColor(255, 255, 255, 235), kIconSide)
                .paint(&painter,
                    QRect(coverRect.center().x() - kIconSide / 2 + 1, coverRect.center().y() - kIconSide / 2 + 1,
                        kIconSide, kIconSide));
        }
        paintText(painter, coverRect);
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        const Part part = partAt(event->position().toPoint());
        if (part == hovered_)
            return;
        hovered_ = part;
        if (part == Part::None)
            unsetCursor();
        else
            setCursor(Qt::PointingHandCursor);
        update();
    }
    void leaveEvent(QEvent*) override
    {
        hovered_ = Part::None;
        unsetCursor();
        update();
    }
    void mousePressEvent(QMouseEvent* event) override
    {
        // The middle button looks at pictures: the cover's, as a left click
        // does, and that of whoever the link names.
        const bool used = event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton;
        pressedButton_ = event->button();
        pressed_ = used ? partAt(event->position().toPoint()) : Part::None;
    }
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        const Part part = partAt(event->position().toPoint());
        if (event->button() == pressedButton_ && part == pressed_) {
            if (part == Part::Cover)
                enlarge();
            else if (part == Part::Link) {
                const auto& act = event->button() == Qt::LeftButton ? onLinkClicked : onLinkImageRequested;
                if (act)
                    act(event->globalPosition().toPoint());
            }
        }
        pressed_ = Part::None;
    }

private:
    enum class Part { None, Cover, Link };

    QRect coverRect() const { return { 0, (height() - kCoverSide) / 2, kCoverSide, kCoverSide }; }
    QPixmap smallCover() const
    {
        return coverCache_->pixmap(coverUrl_, QSize(kCoverSide, kCoverSide),
            round_ ? Covers::CoverArtCache::Fit::Crop : Covers::CoverArtCache::Fit::Blurred);
    }

    Part partAt(const QPoint& pos) const
    {
        // A generated cover is nothing to look at.
        if (!coverUrl_.isEmpty() && coverRect().contains(pos))
            return Part::Cover;
        return !link_.isEmpty() && linkRect_.contains(pos) ? Part::Link : Part::None;
    }

    void enlarge()
    {
        if (onCoverClicked)
            onCoverClicked(QRect(mapTo(window(), coverRect().topLeft()), coverRect().size()));
    }

    void paintText(QPainter& painter, const QRect& coverRect)
    {
        const Theme::Palette& pal = Theme::palette();
        const int textLeft = coverRect.right() + 1 + Theme::Spacing::space3;
        const QRect textRect(textLeft, 0, width() - textLeft, height());
        const QFont titleFont = Theme::font(Theme::TextStyle::Display);
        const QFont subtitleFont = Theme::font(Theme::TextStyle::BodySecondary);
        const QFontMetrics titleMetrics(titleFont);
        const QFontMetrics subtitleMetrics(subtitleFont);
        const int blockHeight
            = titleMetrics.height() + (subtitle_.isEmpty() ? 0 : Theme::Spacing::space1 + subtitleMetrics.height());
        int y = (height() - blockHeight) / 2;

        painter.setFont(titleFont);
        painter.setPen(pal.ink);
        painter.drawText(QRect(textLeft, y, textRect.width(), titleMetrics.height()), Qt::AlignLeft | Qt::AlignVCenter,
            titleMetrics.elidedText(title_, Qt::ElideRight, textRect.width()));
        if (!subtitle_.isEmpty()) {
            y += titleMetrics.height() + Theme::Spacing::space1;
            painter.setFont(subtitleFont);
            painter.setPen(pal.inkSecondary);
            const QString text = subtitleMetrics.elidedText(subtitle_, Qt::ElideRight, textRect.width());
            painter.drawText(QRect(textLeft, y, textRect.width(), subtitleMetrics.height()),
                Qt::AlignLeft | Qt::AlignVCenter, text);
            // The link is what the subtitle starts with: gone over, and
            // underlined under the mouse.
            linkRect_ = QRect();
            if (!link_.isEmpty() && subtitle_.startsWith(link_)) {
                linkRect_ = QRect(textLeft, y,
                    qMin(subtitleMetrics.horizontalAdvance(link_), textRect.width()), subtitleMetrics.height());
                if (hovered_ == Part::Link) {
                    QFont underlined = subtitleFont;
                    underlined.setUnderline(true);
                    painter.setFont(underlined);
                    painter.drawText(linkRect_, Qt::AlignLeft | Qt::AlignVCenter,
                        subtitleMetrics.elidedText(link_, Qt::ElideRight, linkRect_.width()));
                }
            }
        }
    }

    Covers::CoverArtCache* coverCache_;
    QString title_;
    QString subtitle_;
    QString coverUrl_;
    QPixmap generatedCover_;
    // The fetched cover as last shown, held through a cache miss (see
    // paintEvent and set()).
    QPixmap cover_;
    QString iconPath_;
    QString logoPath_;
    bool round_ = false;
    QString link_;
    QRect linkRect_;
    Part hovered_ = Part::None;
    Part pressed_ = Part::None;
    Qt::MouseButton pressedButton_ = Qt::NoButton;
};

PlaylistSheet::PlaylistSheet(Covers::CoverArtCache* coverCache, QWidget* parent)
    : QWidget(parent)
{
    setAutoFillBackground(false);

    headerInfo_ = new HeaderInfo(coverCache, this);

    playAllButton_ = new QPushButton(this);
    playAllButton_->setProperty("variant", "play");
    playAllButton_->setToolTip(tr("Play all"));
    playAllButton_->setFixedSize(Theme::Metrics::iconButtonSize, Theme::Metrics::iconButtonSize);
    playAllButton_->setIconSize(QSize(Theme::Metrics::iconGlyphSize, Theme::Metrics::iconGlyphSize));
    connect(playAllButton_, &QPushButton::clicked, this, &PlaylistSheet::playAllClicked);

    downloadAllButton_ = new QToolButton(this);
    downloadAllButton_->setProperty("variant", "icon");
    downloadAllButton_->setProperty("filled", true);
    downloadAllButton_->setToolTip(tr("Save playlist"));
    downloadAllButton_->setFixedSize(Theme::Metrics::iconButtonSize, Theme::Metrics::iconButtonSize);
    downloadAllButton_->setIconSize(QSize(Theme::Metrics::iconGlyphSize, Theme::Metrics::iconGlyphSize));
    downloadAllButton_->hide();
    connect(downloadAllButton_, &QToolButton::clicked, this, &PlaylistSheet::downloadAllClicked);

    // Back, at the sheet's left edge — right next to the sidebar the sheet
    // was opened from, so closing it doesn't need a trip across the window.
    // Filled so it reads as a round button even at rest.
    backButton_ = new QToolButton(this);
    backButton_->setObjectName(QStringLiteral("sheetBack"));
    backButton_->setProperty("variant", "icon");
    backButton_->setProperty("filled", true);
    backButton_->setToolTip(tr("Back"));
    backButton_->setFixedSize(Theme::Metrics::iconButtonSize, Theme::Metrics::iconButtonSize);
    backButton_->setIconSize(QSize(Theme::Metrics::iconGlyphSize, Theme::Metrics::iconGlyphSize));
    connect(backButton_, &QToolButton::clicked, this, &PlaylistSheet::closeRequested);

    sourceMenuButton_ = new QToolButton(this);
    sourceMenuButton_->setObjectName(QStringLiteral("sourceMenuButton"));
    sourceMenuButton_->setProperty("variant", "icon");
    sourceMenuButton_->setProperty("filled", true);
    sourceMenuButton_->setToolTip(tr("More"));
    sourceMenuButton_->setAccessibleName(tr("More"));
    sourceMenuButton_->setFixedSize(Theme::Metrics::iconButtonSize, Theme::Metrics::iconButtonSize);
    sourceMenuButton_->setIconSize(QSize(Theme::Metrics::iconGlyphSize, Theme::Metrics::iconGlyphSize));
    sourceMenuButton_->hide();
    connect(sourceMenuButton_, &QToolButton::clicked, this, [this]() { emit sourceMenuRequested(sourceMenuButton_); });

    headerInfo_->onLinkClicked = [this](const QPoint& globalPos) { emit subtitleLinkClicked(globalPos); };
    headerInfo_->onLinkImageRequested = [this](const QPoint& globalPos) { emit subtitleLinkImageRequested(globalPos); };
    headerInfo_->onCoverClicked = [this](const QRect& rect) { emit coverClicked(rect); };

    starButton_ = new QToolButton(this);
    starButton_->setObjectName(QStringLiteral("sheetStar"));
    starButton_->setProperty("variant", "icon");
    starButton_->setProperty("filled", true);
    starButton_->setFixedSize(Theme::Metrics::iconButtonSize, Theme::Metrics::iconButtonSize);
    starButton_->setIconSize(QSize(Theme::Metrics::iconGlyphSize, Theme::Metrics::iconGlyphSize));
    starButton_->hide();
    connect(starButton_, &QToolButton::clicked, this, &PlaylistSheet::starClicked);

    auto* headerRow = new QHBoxLayout;
    headerRow_ = headerRow;
    headerRow->setSpacing(Theme::Spacing::space3);
    headerRow->addWidget(backButton_);
    headerRow->addWidget(headerInfo_, 1);
    headerRow->addWidget(starButton_);
    headerRow->addWidget(downloadAllButton_);
    headerRow->addWidget(playAllButton_);
    headerRow->addWidget(sourceMenuButton_);

    filterEdit_ = new QLineEdit(this);
    filterEdit_->setProperty("variant", "filter"); // see StyleSheet.cpp's inputsBlock()
    filterEdit_->setPlaceholderText(tr("Filter by title, artist or album"));
    filterEdit_->setObjectName(QStringLiteral("sheetFilter"));
    filterEdit_->setFont(Theme::font(Theme::TextStyle::Body));
    configureTrackFilterField(filterEdit_, [this](const QString& text) {
        // The words go on to the search; the list is whole again.
        filterEdit_->clear();
        emit searchEverywhereRequested(text);
    });

    Theme::followTheme(this, [this]() {
        setStar(!starButton_->isHidden(), starred_);
        playAllButton_->setIcon(
            Theme::icon(QStringLiteral("play_arrow"), Theme::IconColor::OnAccent, Theme::Metrics::iconGlyphSize));
        downloadAllButton_->setIcon(
            Theme::icon(QStringLiteral("file_download"), Theme::IconColor::Ink, Theme::Metrics::iconGlyphSize));
        backButton_->setIcon(
            Theme::icon(QStringLiteral("arrow_back"), Theme::IconColor::Ink, Theme::Metrics::iconGlyphSize));
        sourceMenuButton_->setIcon(
            Theme::icon(QStringLiteral("more_vert"), Theme::IconColor::Ink, Theme::Metrics::iconGlyphSize));
    });

    trackModel_ = new TrackListModel(this);
    filterProxy_ = new ViewModel::TrackFilterModel(this);
    filterProxy_->setSourceModel(trackModel_);
    connect(filterEdit_, &QLineEdit::textChanged, filterProxy_, &ViewModel::TrackFilterModel::setNeedle);

    trackDelegate_ = new TrackRowDelegate(coverCache, this);
    // Rows line up with the header: the thumbnail under the back button
    // (header margin minus the row's own thumbnail inset), the duration
    // under the Play button — which also keeps it clear of the overlay
    // scrollbar floating at the view's right edge.
    trackDelegate_->setRowInsets(Theme::Spacing::space2, Theme::Spacing::space1);
    connect(coverCache, &Covers::CoverArtCache::pixmapReady, this, [this]() { trackView_->viewport()->update(); });
    trackView_ = new HeadedListView(this);
    trackView_->setObjectName(QStringLiteral("trackListView")); // same look as the main list — StyleSheet.cpp
    trackView_->setModel(filterProxy_);
    trackView_->setItemDelegate(trackDelegate_);
    trackView_->setMouseTracking(true);
    trackView_->setContextMenuPolicy(Qt::CustomContextMenu);
    // Before OverlayScrollBar::attach — see ScrollEdgeFade's class doc.
    ScrollEdgeFade::attach(trackView_, [] { return Theme::palette().surface0; });
    OverlayScrollBar::attach(trackView_);
    albumAbout_ = new AlbumAboutPane(trackView_->viewport());
    trackView_->setHeader(albumAbout_);
    const auto activate = [this](const QModelIndex& index) {
        if (index.isValid())
            emit trackActivated(sourceRow(index));
    };
    connect(trackView_, &QListView::doubleClicked, this, activate);
    activateCurrentOnKey(trackView_, [activate](const QModelIndex& index, Qt::Key) { activate(index); });
    connect(trackDelegate_, &TrackRowDelegate::playRequested, this, activate);
    connect(trackView_, &QListView::customContextMenuRequested, this, [this](const QPoint& pos) {
        const QModelIndex index = trackView_->indexAt(pos);
        if (index.isValid())
            emit trackContextMenuRequested(sourceRow(index), trackView_->viewport()->mapToGlobal(pos));
    });

    // Floating over the list's top edge rather than in a layout, so
    // showing it doesn't shove the list down — same as MainWindow's.
    busyIndicator_ = new QProgressBar(trackView_);
    busyIndicator_->setProperty("themed", true);
    busyIndicator_->setRange(0, 0);
    busyIndicator_->setTextVisible(false);
    busyIndicator_->hide();
    trackView_->installEventFilter(this);

    sourcePanel_ = new SourcePanel(coverCache, this);

    pages_ = new QStackedWidget(this);
    artistPanel_ = new ArtistPanel(coverCache, this);
    searchPanel_ = new SearchPanel(coverCache, this);
    searchPanel_->hide();
    artistPanel_->hide();
    trackPage_ = new QWidget(this);
    auto* trackPageLayout = new QHBoxLayout(trackPage_);
    trackPageLayout->setContentsMargins(0, 0, 0, 0);
    trackPageLayout->setSpacing(0);
    trackPageLayout->addWidget(artistPanel_, 1);
    trackPageLayout->addWidget(searchPanel_, 1);
    tracksBox_ = new QWidget(trackPage_);
    auto* tracksLayout = new QVBoxLayout(tracksBox_);
    tracksLayout->setContentsMargins(0, 0, 0, 0);
    tracksLayout->setSpacing(0);
    popularTitle_ = new QWidget(tracksBox_);
    auto* popularLayout = new QVBoxLayout(popularTitle_);
    popularLayout->setContentsMargins(Theme::Spacing::space4, 0, Theme::Spacing::space4, Theme::Spacing::space1);
    auto* popularText = new SectionTitle(tr("Popular tracks"), popularTitle_);
    popularText->setObjectName(QStringLiteral("tracksTitleText"));
    popularLayout->addWidget(popularText);
    popularTitle_->hide();
    tracksLayout->addWidget(popularTitle_);
    tracksLayout->addWidget(trackView_, 1);
    trackPageLayout->addWidget(tracksBox_, 1);
    // What's typed is for all of an artist's page.
    connect(filterEdit_, &QLineEdit::textChanged, this, [this](const QString& text) {
        artistPanel_->setFilter(text);
        showPopular();
    });
    connect(filterProxy_, &QAbstractItemModel::modelReset, this, &PlaylistSheet::showPopular);
    connect(filterProxy_, &QAbstractItemModel::rowsInserted, this, &PlaylistSheet::showPopular);
    connect(filterProxy_, &QAbstractItemModel::rowsRemoved, this, &PlaylistSheet::showPopular);
    pages_->addWidget(trackPage_);
    pages_->addWidget(sourcePanel_);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto* headerBlock = new QVBoxLayout;
    headerBlock_ = headerBlock;
    headerBlock->setContentsMargins(
        Theme::Spacing::space4, Theme::Spacing::space3, Theme::Spacing::space3, Theme::Spacing::space3);
    headerBlock->setSpacing(Theme::Spacing::space3);
    headerBlock->addLayout(headerRow);
    headerBlock->addWidget(filterEdit_);
    layout->addLayout(headerBlock);
    layout->addWidget(pages_, 1);

    // Not a pages_ page: it covers the whole sheet, header row included, so
    // the gradient runs to the top edge like the main screen's hero. The
    // back button stays where it is on every other page, raised over it.
    radioHero_ = new HeroPanel(coverCache, this);
    radioHero_->setFillMode(true);
    radioHero_->setPlayButtonVisible(true);
    radioHero_->hide();
    connect(radioHero_, &HeroPanel::playClicked, this, &PlaylistSheet::playAllClicked);
    backButton_->raise();
    // The radio page hides the header's title block and the pages under the
    // hero; they keep their space so the back button stays top-left instead
    // of the layouts centering it as their only visible item.
    for (QWidget* widget : { static_cast<QWidget*>(headerInfo_), static_cast<QWidget*>(pages_) }) {
        QSizePolicy policy = widget->sizePolicy();
        policy.setRetainSizeWhenHidden(true);
        widget->setSizePolicy(policy);
    }

    // Window-wide, not just while focus is inside the sheet: clicking the
    // sidebar to open it leaves focus there. Enabled only while presented.
    escapeShortcut_ = new QShortcut(QKeySequence(Qt::Key_Escape), parent);
    connect(this, &QObject::destroyed, escapeShortcut_, &QObject::deleteLater);
    escapeShortcut_->setContext(Qt::WindowShortcut);
    escapeShortcut_->setEnabled(false);
    connect(escapeShortcut_, &QShortcut::activated, this, [this] {
        if (searchEdit_ && !searchEdit_->text().isEmpty()) {
            searchEdit_->clear();
            emit searchEdited(QString());
            focusSearch();
        } else {
            emit closeRequested();
        }
    });

    presenter_ = new AnimatedPresenter(this, kSheetEnter, kSheetExit);
    connect(presenter_, &AnimatedPresenter::presented, this, &PlaylistSheet::presentFinished);
    connect(presenter_, &AnimatedPresenter::presented, this, [this]() {
        if (searchEdit_)
            focusSearch();
        else if (filterEdit_->isVisible())
            filterEdit_->setFocus();
        else
            setFocus();
    });
    connect(presenter_, &AnimatedPresenter::dismissed, this, &PlaylistSheet::dismissed);
    chainTabOrder(this);
}

void PlaylistSheet::setHeader(const QString& title, const QString& subtitle, const QString& coverUrl,
    const QString& coverSeed, const QString& iconPath, const QString& logoPath)
{
    headerInfo_->set(title, subtitle, coverUrl, coverSeed, iconPath, logoPath, !artistPanel_->isHidden());
    headerInfo_->show();
}

void PlaylistSheet::showTracks(const QString& title, const QString& subtitle, const QString& coverUrl,
    const QString& coverSeed, const QString& coverIcon, bool canPlayAll)
{
    radioHero_->hide();
    pages_->show();
    artistPanel_->hide();
    albumAbout_->reset();
    hasTracks_ = true;
    showPopular();
    setSubtitleLink(QString());
    starButton_->hide(); // setStar() says
    setTracksHeader(title, subtitle, coverUrl, coverSeed, coverIcon);
    playAllButton_->setVisible(canPlayAll);
    sourceMenuButton_->hide();
    downloadAllButton_->hide(); // setDownloadAvailable() says, for a playlist that can be saved
    filterEdit_->clear();
    filterEdit_->show();
    pages_->setCurrentWidget(trackPage_);
    trackView_->scrollToTop();
}

void PlaylistSheet::setTracksHeader(const QString& title, const QString& subtitle, const QString& coverUrl,
    const QString& coverSeed, const QString& coverIcon)
{
    setHeader(title, subtitle, coverUrl, coverSeed,
        coverIcon.isEmpty() ? QString() : QStringLiteral(":/icons/symbols/%1.svg").arg(coverIcon));
}

void PlaylistSheet::showArtist()
{
    showTracks(QString(), QString(), QString(), QString(), QString(), /*canPlayAll=*/false);
    artistPanel_->reset();
    artistPanel_->show();
    setBusy(false);
}

void PlaylistSheet::setArtistHeader(
    const QString& name, const QString& facts, const QString& coverUrl, bool hasTracks)
{
    setTracksHeader(name, facts, coverUrl, name, QStringLiteral("person"));
    playAllButton_->setVisible(hasTracks);
    hasTracks_ = hasTracks;
    showPopular();
}

void PlaylistSheet::showPopular()
{
    if (searchEdit_)
        return;
    const bool artist = !artistPanel_->isHidden();
    tracksBox_->setVisible(hasTracks_);
    popularTitle_->setVisible(artist && filterProxy_->rowCount() > 0);
}


void PlaylistSheet::setAlbumAbout(const ViewModel::AlbumAbout& about) { albumAbout_->setAbout(about); }

void PlaylistSheet::setSubtitleLink(const QString& text) { headerInfo_->setLink(text); }

void PlaylistSheet::setStar(bool available, bool on)
{
    starred_ = on;
    starButton_->setVisible(available);
    starButton_->setIcon(Theme::icon(on ? QStringLiteral("star") : QStringLiteral("star_border"),
        on ? Theme::IconColor::Accent : Theme::IconColor::Ink, Theme::Metrics::iconGlyphSize));
    const QString text = on ? tr("Remove from favorites") : tr("Add to favorites");
    starButton_->setToolTip(text);
    starButton_->setAccessibleName(text);
}

void PlaylistSheet::setCovered(bool covered)
{
    escapeShortcut_->setEnabled(!covered && isPresented());
    if (isPresented())
        setVisible(!covered);
}

void PlaylistSheet::setDownloadAvailable(bool available) { downloadAllButton_->setVisible(available); }

void PlaylistSheet::showRadio(const Playlist& station)
{
    starButton_->hide();
    // The size first: the hero draws its background for the size it has.
    radioHero_->setGeometry(rect());
    radioHero_->setPlaylist(station);
    radioHero_->show();
    headerInfo_->hide();
    playAllButton_->hide();
    sourceMenuButton_->hide();
    downloadAllButton_->hide();
    filterEdit_->hide();
    pages_->hide(); // covered anyway; hidden so Tab doesn't wander into it
    setBusy(false);
}

void PlaylistSheet::showSearch(const QString& query)
{
    setObjectName(QStringLiteral("searchSheet"));
    searchEdit_ = new QLineEdit(query, this);
    searchEdit_->setObjectName(QStringLiteral("searchEdit"));
    searchEdit_->setProperty("variant", "filter");
    searchEdit_->setPlaceholderText(tr("Search artists, albums and tracks"));
    searchEdit_->setAccessibleName(tr("Search"));
    searchEdit_->setClearButtonEnabled(true);
    searchEdit_->setFont(Theme::font(Theme::TextStyle::Body));
    auto* icon = searchEdit_->addAction(QIcon(), QLineEdit::LeadingPosition);
    Theme::followTheme(searchEdit_, [icon] {
        icon->setIcon(Theme::icon(QStringLiteral("search"), Theme::IconColor::InkTertiary, 16));
    });
    connect(searchEdit_, &QLineEdit::textEdited, this, &PlaylistSheet::searchEdited);
    connect(searchEdit_, &QLineEdit::returnPressed, this, &PlaylistSheet::searchSubmitted);
    auto* down = new QShortcut(QKeySequence(Qt::Key_Down), searchEdit_);
    down->setContext(Qt::WidgetShortcut);
    connect(down, &QShortcut::activated, this, &PlaylistSheet::focusSearchResults);
    headerRow_->insertWidget(1, searchEdit_, 1);

    QSizePolicy headerPolicy = headerInfo_->sizePolicy();
    headerPolicy.setRetainSizeWhenHidden(false);
    headerInfo_->setSizePolicy(headerPolicy);
    headerInfo_->hide();
    playAllButton_->hide();
    filterEdit_->hide();

    // The artist page's heading over its list, here "Tracks", level with the
    // panel's first heading (the panel's top margin is the same space1).
    delete popularTitle_->findChild<QWidget*>(QStringLiteral("tracksTitleText"));
    auto* tracksTitle = static_cast<QVBoxLayout*>(popularTitle_->layout());
    tracksTitle->setContentsMargins(Theme::Spacing::space4, Theme::Spacing::space1, Theme::Spacing::space4,
        Theme::Spacing::space1);
    tracksTitle->addWidget(new SectionTitle(tr("Tracks"), popularTitle_));

    searchChips_ = new QWidget(this);
    searchChips_->setObjectName(QStringLiteral("searchSources"));
    searchChipLayout_ = new FlowLayout(searchChips_);
    searchChipLayout_->setSpacing(Theme::Spacing::space2);
    headerBlock_->addWidget(searchChips_);

    searchFailures_ = new QLabel(this);
    searchFailures_->setObjectName(QStringLiteral("searchFailures"));
    searchFailures_->setProperty("secondary", true);
    searchFailures_->setTextFormat(Qt::PlainText);
    searchFailures_->setWordWrap(true);
    headerBlock_->addWidget(searchFailures_);

    searchPlaceholder_ = new EmptyStatePlaceholder(QString(), pages_);
    searchPlaceholder_->setObjectName(QStringLiteral("searchPlaceholder"));
    connect(searchPlaceholder_, &EmptyStatePlaceholder::retryRequested, this, &PlaylistSheet::searchRetryRequested);
    pages_->addWidget(searchPlaceholder_);
    busyIndicator_->setParent(pages_);
    pages_->installEventFilter(this);
    busyIndicator_->setGeometry(0, 0, pages_->width(), 4);
}

void PlaylistSheet::setSearchText(const QString& text)
{
    searchEdit_->setText(text);
    searchEdit_->setCursorPosition(text.size());
}

void PlaylistSheet::focusSearch(bool selectAll)
{
    if (searchEdit_) {
        searchEdit_->setFocus(Qt::ShortcutFocusReason);
        if (selectAll)
            searchEdit_->selectAll();
    }
}

void PlaylistSheet::focusSearchResults()
{
    if (trackView_->isVisible() && filterProxy_->rowCount() > 0) {
        trackView_->setFocus();
        if (!trackView_->currentIndex().isValid())
            trackView_->setCurrentIndex(filterProxy_->index(0, 0));
    } else if (searchPanel_->isVisible()) {
        searchPanel_->focusFirstResult();
    } else if (auto* retry = searchPlaceholder_->findChild<QPushButton*>(QStringLiteral("searchRetry"));
        retry && retry->isVisible()) {
        retry->setFocus();
    }
}

void PlaylistSheet::showSearchFromTop()
{
    searchPanel_->showFromTop();
    trackView_->verticalScrollBar()->setValue(0);
}

void PlaylistSheet::setSearchSources(const QList<ViewModel::Search::Source>& sources, bool showSources)
{
    bool same = searchChipLayout_->count() == sources.size();
    for (int i = 0; same && i < sources.size(); ++i)
        same = searchChipLayout_->itemAt(i)->widget()->property("sourceId").toString() == sources[i].id;

    if (!same) {
        while (auto* item = searchChipLayout_->takeAt(0)) {
            item->widget()->hide();
            item->widget()->deleteLater();
            delete item;
        }
        for (const auto& source : sources) {
            auto* chip = new QPushButton(searchChips_);
            chip->setObjectName(QStringLiteral("searchSourceChip"));
            chip->setProperty("variant", "filterChip");
            chip->setProperty("sourceId", source.id);
            chip->setCheckable(true);
            chip->setFocusPolicy(Qt::StrongFocus);
            connect(chip, &QPushButton::clicked, this,
                [this, chip, id = source.id](bool enabled) {
                    chip->setChecked(!enabled);
                    emit searchSourceToggled(id, enabled);
                });
            auto* enter = new QShortcut(chip);
            enter->setKeys({ QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter) });
            enter->setContext(Qt::WidgetShortcut);
            connect(enter, &QShortcut::activated, chip, &QPushButton::click);
            Theme::followTheme(chip, [chip] { updateChip(chip); });
            searchChipLayout_->addWidget(chip);
        }
    }
    for (int i = 0; i < sources.size(); ++i) {
        auto* chip = static_cast<QPushButton*>(searchChipLayout_->itemAt(i)->widget());
        const auto& source = sources[i];
        chip->setText(source.name);
        chip->setProperty("sourceIconPath", source.iconPath);
        chip->setChecked(source.enabled);
        updateChip(chip);
    }
    searchChips_->setVisible(sources.size() >= 2);
    searchPanel_->setSources(sources, showSources);
}

void PlaylistSheet::setSearchState(ViewModel::Search::State state, bool searching, const QStringList& failures,
    const QString& error)
{
    using State = ViewModel::Search::State;
    searchFailures_->setText(tr("No answer from %1").arg(failures.join(QStringLiteral(", "))));
    searchFailures_->setVisible(!failures.isEmpty() && state != State::Failed);
    searchPanel_->setVisible(searchPanel_->hasResults());
    tracksBox_->setVisible(trackModel_->rowCount() > 0);
    popularTitle_->setVisible(trackModel_->rowCount() > 0);
    QString hint;
    QString glyph;
    switch (state) {
        case State::NoQuery: hint = tr("Enter a search term"); glyph = QStringLiteral("search"); break;
        case State::NoSources: hint = tr("Sign in to a service to search"); glyph = QStringLiteral("cloud_off"); break;
        case State::Empty: hint = tr("Nothing found"); glyph = QStringLiteral("search"); break;
        case State::Failed: hint = error; glyph = QStringLiteral("warning"); break;
        case State::Searching:
        case State::Results: break;
    }
    searchPlaceholder_->setHint(hint);
    searchPlaceholder_->setIcon(glyph);
    searchPlaceholder_->setRetryAvailable(state == State::Failed);
    pages_->setCurrentWidget(state == State::Results ? trackPage_ : searchPlaceholder_);
    setBusy(searching);
    busyIndicator_->raise();
}

void PlaylistSheet::showSource(
    const QString& name, const QString& description, const QString& iconPath, const QString& logoPath)
{
    radioHero_->hide();
    starButton_->hide();
    pages_->show();
    setHeader(name, description, QString(), name, iconPath, logoPath);
    playAllButton_->hide();
    sourceMenuButton_->show();
    downloadAllButton_->hide();
    filterEdit_->hide();
    pages_->setCurrentWidget(sourcePanel_);
    setBusy(false);
}

void PlaylistSheet::setSubtitle(const QString& subtitle) { headerInfo_->setSubtitle(subtitle); }

void PlaylistSheet::setBusy(bool busy) { busyIndicator_->setVisible(busy); }

void PlaylistSheet::updateRows() { trackView_->viewport()->update(); }

void PlaylistSheet::present()
{
    escapeShortcut_->setEnabled(true);
    presenter_->present();
    emit presentedChanged(true);
}

void PlaylistSheet::presentInPlaceOf(PlaylistSheet* previous, int direction)
{
    escapeShortcut_->setEnabled(true);
    presenter_->presentOver(previous->presenter_->snapshot(), sourceEnter(direction), sourceExit(direction),
        Theme::palette().surface0);
    emit presentedChanged(true);
}

void PlaylistSheet::dismiss()
{
    escapeShortcut_->setEnabled(false);
    presenter_->dismiss();
    emit presentedChanged(false);
}

bool PlaylistSheet::isPresented() const { return presenter_->isPresented(); }

int PlaylistSheet::sourceRow(const QModelIndex& viewIndex) const { return filterProxy_->mapToSource(viewIndex).row(); }

void PlaylistSheet::paintEvent(QPaintEvent*)
{
    // Opaque: the sheet fully covers the active playlist underneath.
    QPainter(this).fillRect(rect(), Theme::palette().surface0);
}

void PlaylistSheet::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    radioHero_->setGeometry(rect());
}

bool PlaylistSheet::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == busyIndicator_->parentWidget() && event->type() == QEvent::Resize)
        busyIndicator_->setGeometry(0, 0, busyIndicator_->parentWidget()->width(), 4);
    return QWidget::eventFilter(watched, event);
}

} // namespace Ui

#include "PlaylistSheet.h"

#include "TrackFilterModel.h"

#include <QAction>
#include <QEvent>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListView>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QShortcut>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include "AnimatedPresenter.h"
#include "ArtistPanel.h"
#include "CoverArtCache.h"
#include "GeneratedCoverArt.h"
#include "HeroPanel.h"
#include "Icons.h"
#include "KeyActivation.h"
#include "Metrics.h"
#include "OverlayScrollBar.h"
#include "Radius.h"
#include "ScrollEdgeFade.h"
#include "SmoothScroller.h"
#include "SourcePanel.h"
#include "Spacing.h"
#include "TabOrder.h"
#include "Tokens.h"
#include "TrackListModel.h"
#include "TrackRowDelegate.h"
#include "Typography.h"

namespace Ui {

using ViewModel::trackCountText;
using ViewModel::TrackListModel;

namespace {

constexpr int kCoverSide = 56;

// Slides in from the left while fading in; leaves the same way back.
// A short slide, not the full width: a full-width slide combined with a
// fade reads as a translucent sheet dragged across the screen, while a
// short one reads as the page arriving. See AnimatedPresenter.
const TransitionEffect kSheetEnter { 280, QEasingCurve::OutCubic, { 0.0, 1.0, QPointF(-80.0, 0.0) } };
const TransitionEffect kSheetExit { 220, QEasingCurve::InCubic, { 0.0, 1.0, QPointF(-80.0, 0.0) } };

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
        connect(&Theme::notifier(), &Theme::Notifier::changed, this, qOverload<>(&QWidget::update));
    }

    void set(const QString& title, const QString& subtitle, const QString& coverUrl, const QString& coverSeed,
        const QString& iconPath, const QString& logoPath)
    {
        // The icon marks a generated cover only: a playlist's own artwork
        // is shown as it is (as in SourcePanel's tiles).
        iconPath_ = coverUrl.isEmpty() ? iconPath : QString();
        logoPath_ = logoPath;
        title_ = title;
        subtitle_ = subtitle;
        coverUrl_ = coverUrl;
        generatedCover_ = coverUrl.isEmpty() && logoPath.isEmpty()
            ? generateMeshAuraGradientCover(coverSeed, QSize(kCoverSide, kCoverSide) * devicePixelRatioF())
            : QPixmap();
        update();
    }

    void setSubtitle(const QString& subtitle)
    {
        subtitle_ = subtitle;
        update();
    }

    QSize sizeHint() const override { return { 200, kCoverSide }; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        const Theme::Palette& pal = Theme::palette();

        const QRect coverRect(0, (height() - kCoverSide) / 2, kCoverSide, kCoverSide);
        if (!logoPath_.isEmpty()) {
            // A logo is the brand's own artwork, shape and colors included:
            // drawn as is, in place of the cover and the tinted icon.
            Theme::logoFromFile(logoPath_, kCoverSide).paint(&painter, coverRect);
            paintText(painter, coverRect);
            return;
        }
        const QPixmap cover
            = coverUrl_.isEmpty() ? generatedCover_ : coverCache_->pixmap(coverUrl_, QSize(kCoverSide, kCoverSide));
        QPainterPath clip;
        clip.addRoundedRect(coverRect, Theme::Radius::md, Theme::Radius::md);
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

private:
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
            painter.drawText(QRect(textLeft, y, textRect.width(), subtitleMetrics.height()),
                Qt::AlignLeft | Qt::AlignVCenter,
                subtitleMetrics.elidedText(subtitle_, Qt::ElideRight, textRect.width()));
        }
    }

    Covers::CoverArtCache* coverCache_;
    QString title_;
    QString subtitle_;
    QString coverUrl_;
    QPixmap generatedCover_;
    QString iconPath_;
    QString logoPath_;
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

    auto* headerRow = new QHBoxLayout;
    headerRow->setSpacing(Theme::Spacing::space3);
    headerRow->addWidget(backButton_);
    headerRow->addWidget(headerInfo_, 1);
    headerRow->addWidget(downloadAllButton_);
    headerRow->addWidget(playAllButton_);
    headerRow->addWidget(sourceMenuButton_);

    filterEdit_ = new QLineEdit(this);
    filterEdit_->setProperty("variant", "filter"); // see StyleSheet.cpp's inputsBlock()
    filterEdit_->setPlaceholderText(tr("Filter by title, artist or album"));
    filterEdit_->setClearButtonEnabled(true);
    auto* searchAction = filterEdit_->addAction(QIcon(), QLineEdit::LeadingPosition);
    filterEdit_->setFont(Theme::font(Theme::TextStyle::Body));

    Theme::followTheme(this, [this, searchAction]() {
        playAllButton_->setIcon(
            Theme::icon(QStringLiteral("play_arrow"), Theme::IconColor::OnAccent, Theme::Metrics::iconGlyphSize));
        downloadAllButton_->setIcon(
            Theme::icon(QStringLiteral("file_download"), Theme::IconColor::Ink, Theme::Metrics::iconGlyphSize));
        backButton_->setIcon(
            Theme::icon(QStringLiteral("arrow_back"), Theme::IconColor::Ink, Theme::Metrics::iconGlyphSize));
        sourceMenuButton_->setIcon(
            Theme::icon(QStringLiteral("more_vert"), Theme::IconColor::Ink, Theme::Metrics::iconGlyphSize));
        searchAction->setIcon(Theme::icon(QStringLiteral("search"), Theme::IconColor::InkTertiary, 16));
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
    trackView_ = new QListView(this);
    trackView_->setObjectName(QStringLiteral("trackListView")); // same look as the main list — StyleSheet.cpp
    trackView_->setModel(filterProxy_);
    trackView_->setItemDelegate(trackDelegate_);
    trackView_->setMouseTracking(true);
    trackView_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    trackView_->setContextMenuPolicy(Qt::CustomContextMenu);
    SmoothScroller::attach(trackView_);
    // Before OverlayScrollBar::attach — see ScrollEdgeFade's class doc.
    ScrollEdgeFade::attach(trackView_, [] { return Theme::palette().surface0; });
    OverlayScrollBar::attach(trackView_);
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
    artistPanel_->hide();
    trackPage_ = new QWidget(this);
    auto* trackPageLayout = new QHBoxLayout(trackPage_);
    trackPageLayout->setContentsMargins(0, 0, 0, 0);
    trackPageLayout->setSpacing(0);
    trackPageLayout->addWidget(artistPanel_, 1);
    trackPageLayout->addWidget(trackView_, 1);
    pages_->addWidget(trackPage_);
    pages_->addWidget(sourcePanel_);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto* headerBlock = new QVBoxLayout;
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
    escapeShortcut_->setContext(Qt::WindowShortcut);
    escapeShortcut_->setEnabled(false);
    connect(escapeShortcut_, &QShortcut::activated, this, &PlaylistSheet::closeRequested);

    presenter_ = new AnimatedPresenter(this, kSheetEnter, kSheetExit);
    connect(presenter_, &AnimatedPresenter::presented, this, [this]() {
        if (filterEdit_->isVisible())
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
    headerInfo_->set(title, subtitle, coverUrl, coverSeed, iconPath, logoPath);
    headerInfo_->show();
}

void PlaylistSheet::showTracks(const QString& title, const QString& subtitle, const QString& coverUrl,
    const QString& coverSeed, const QString& coverIcon, bool canPlayAll)
{
    radioHero_->hide();
    pages_->show();
    artistPanel_->hide();
    trackView_->show();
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
    filterEdit_->setVisible(hasTracks);
    trackView_->setVisible(hasTracks);
}

void PlaylistSheet::setDownloadAvailable(bool available) { downloadAllButton_->setVisible(available); }

void PlaylistSheet::showRadio(const Playlist& station)
{
    radioHero_->setPlaylist(station);
    radioHero_->setGeometry(rect());
    radioHero_->show();
    headerInfo_->hide();
    playAllButton_->hide();
    sourceMenuButton_->hide();
    downloadAllButton_->hide();
    filterEdit_->hide();
    pages_->hide(); // covered anyway; hidden so Tab doesn't wander into it
    setBusy(false);
}

void PlaylistSheet::showSource(
    const QString& name, const QString& description, const QString& iconPath, const QString& logoPath)
{
    radioHero_->hide();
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
    if (watched == trackView_ && event->type() == QEvent::Resize)
        busyIndicator_->setGeometry(0, 0, trackView_->width(), 4);
    return QWidget::eventFilter(watched, event);
}

} // namespace Ui

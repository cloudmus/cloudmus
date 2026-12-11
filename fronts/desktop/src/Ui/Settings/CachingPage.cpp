#include "Settings/CachingPage.h"

#include <QGridLayout>
#include <QLabel>
#include <QLocale>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QStyle>
#include <QVBoxLayout>

#include "Caching.h"
#include "Metrics.h"
#include "Settings/PageWidgets.h"
#include "Spacing.h"
#include "Typography.h"

namespace Ui::Settings {

CachingPage::CachingPage(ViewModel::Caching& caching, QObject* parent)
    : Page(parent)
    , caching_(caching)
{
}

QString CachingPage::title() const { return tr("Caching"); }

QWidget* CachingPage::createWidget(QWidget* parent)
{
    auto* page = new QWidget(parent);

    // One grid for all the rows, so the limits line up, as wide as the
    // widest of them: name, limit, how much is used or free, Clear.
    auto* grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(Theme::Spacing::space3);
    grid->setVerticalSpacing(Theme::Spacing::space2);
    grid->setColumnStretch(2, 1);
    const auto addLimit = [page, grid](const QString& name, QSpinBox* limit) {
        const int row = grid->rowCount();
        grid->addWidget(new QLabel(name, page), row, 0);
        grid->addWidget(limit, row, 1);
        return row;
    };

    // The range first, then the value: a QSpinBox holds what it is given to
    // its current range, and the default one tops out at 99.
    const auto megabytesSpin = [this, page](int minimum, int maximum, int value) {
        auto* spin = new QSpinBox(page);
        spin->setFont(Theme::font(Theme::TextStyle::Body));
        spin->setRange(minimum, maximum);
        spin->setSingleStep(256);
        //: Megabytes, after a number: "1024 MB"
        spin->setSuffix(QLatin1Char(' ') + tr("MB"));
        spin->setValue(value);
        connect(spin, &QSpinBox::valueChanged, this, &Page::dirtyChanged);
        return spin;
    };
    // Created in the order they sit on the page.
    tracksSpin_ = megabytesSpin(0, 1024 * 1024, caching_.tracksMaxMb());
    coversDiskSpin_ = megabytesSpin(0, 1024 * 1024, caching_.coversDiskMaxMb());
    coversMemorySpin_ = megabytesSpin(
        ViewModel::Caching::kMinCoversMemoryMb, ViewModel::Caching::kMaxCoversMemoryMb, caching_.coversMemoryMb());
    coversMemorySpin_->setSingleStep(32);
    reserveSpin_ = megabytesSpin(0, ViewModel::Caching::kMaxReserveMb, caching_.reserveMb());

    // --- the disk space for tracks and covers: limit, used, Clear, bar
    const UsageRow tracks = addUsage(
        page, grid, addLimit(tr("Disk space for tracks"), tracksSpin_), &ViewModel::Caching::clearTracks);
    tracksUsedLabel_ = tracks.used;
    tracksUsedBar_ = tracks.bar;
    connect(&caching_, &ViewModel::Caching::tracksUsedChanged, page, [this]() { updateTracksUsed(); });
    connect(&caching_, &ViewModel::Caching::settingsChanged, page, [this]() { updateTracksUsed(); });
    updateTracksUsed();

    const UsageRow covers = addUsage(
        page, grid, addLimit(tr("Disk space for covers"), coversDiskSpin_), &ViewModel::Caching::clearCovers);
    coversUsedLabel_ = covers.used;
    coversUsedBar_ = covers.bar;
    // What the covers take is walked on demand, not on every file written:
    // here, when the page is built — not whenever the dialog is — and by
    // the view model after a new limit or a Clear. So the bar is as fresh
    // as the page's opening and follows the limit as applied.
    connect(&caching_, &ViewModel::Caching::coversDiskUsedChanged, page, [this]() { updateCoversUsed(); });
    connect(&caching_, &ViewModel::Caching::settingsChanged, page, [this]() { updateCoversUsed(); });
    caching_.refreshUsage();
    updateCoversUsed();

    addLimit(tr("Memory for covers"), coversMemorySpin_);

    // --- the disk space kept free, a block of its own: an empty row sets it
    // apart, as a gap does between the blocks of the other pages
    grid->setRowMinimumHeight(grid->rowCount(), Theme::Spacing::space3);
    // What there is to keep free, beside how much to keep.
    freeLabel_ = makeHint(page);
    connect(&caching_, &ViewModel::Caching::diskFreeChanged, freeLabel_, [this]() { updateFree(); });
    updateFree();
    grid->addWidget(freeLabel_, addLimit(tr("Keep free on the disk"), reserveSpin_), 2);

    auto* pageLayout = new QVBoxLayout(page);
    pageLayout->setContentsMargins(0, 0, 0, 0);
    pageLayout->setSpacing(Theme::Spacing::space3);
    pageLayout->addLayout(grid);
    auto* spaceWarning = new QLabel(page);
    spaceWarning->setProperty("error", true);
    spaceWarning->setFont(Theme::font(Theme::TextStyle::BodySecondary));
    spaceWarning->setWordWrap(true);
    const auto showSpaceWarning = [this, spaceWarning]() {
        spaceWarning->setText(caching_.spaceWarning());
        spaceWarning->setVisible(!spaceWarning->text().isEmpty());
    };
    connect(&caching_, &ViewModel::Caching::spaceWarningChanged, spaceWarning, showSpaceWarning);
    showSpaceWarning();
    pageLayout->addWidget(spaceWarning);
    return page;
}

CachingPage::UsageRow CachingPage::addUsage(
    QWidget* page, QGridLayout* grid, int row, void (ViewModel::Caching::*clear)())
{
    UsageRow usage;
    usage.used = makeHint(page);
    // How full the space set aside is; red when nearly out. Follows the
    // limit as applied, not the one being typed in.
    usage.bar = new QProgressBar(page);
    usage.bar->setProperty("themed", true); // see StyleSheet.cpp's progressBarBlock()
    usage.bar->setProperty("meter", true);
    usage.bar->setRange(0, 1000);
    usage.bar->setTextVisible(false);
    // Exactly the height its rounded corners are drawn for.
    usage.bar->setFixedHeight(Theme::Metrics::meterHeight);

    // Takes effect at once, like any action that isn't a setting.
    auto* clearButton = new QPushButton(tr("Clear"), page);
    clearButton->setProperty("variant", "secondary");
    clearButton->setFont(Theme::font(Theme::TextStyle::Button));
    connect(clearButton, &QPushButton::clicked, &caching_, clear);

    grid->addWidget(usage.used, row, 2);
    grid->addWidget(clearButton, row, 3);
    grid->addWidget(usage.bar, row + 1, 1, 1, 3);
    return usage;
}

void CachingPage::showUsage(QLabel* used, QProgressBar* bar, qint64 bytes, double fraction)
{
    used->setText(tr("%1 used").arg(QLocale().formattedDataSize(bytes)));
    bar->setValue(qRound(fraction * bar->maximum()));
    const bool nearlyFull = fraction > ViewModel::Caching::kNearlyFull;
    if (bar->property("nearlyFull").toBool() != nearlyFull) {
        bar->setProperty("nearlyFull", nearlyFull);
        // A dynamic property in a selector is only re-read on a re-polish.
        bar->style()->unpolish(bar);
        bar->style()->polish(bar);
    }
}

void CachingPage::updateTracksUsed()
{
    showUsage(tracksUsedLabel_, tracksUsedBar_, caching_.tracksUsedBytes(), caching_.tracksUsedFraction());
}

void CachingPage::updateCoversUsed()
{
    showUsage(coversUsedLabel_, coversUsedBar_, caching_.coversDiskUsedBytes(), caching_.coversDiskUsedFraction());
}

void CachingPage::updateFree()
{
    const qint64 free = caching_.diskFreeBytes();
    freeLabel_->setText(free < 0 ? QString() : tr("%1 free now").arg(QLocale().formattedDataSize(free)));
}

bool CachingPage::isDirty() const
{
    if (!tracksSpin_)
        return false;
    return tracksSpin_->value() != caching_.tracksMaxMb() || reserveSpin_->value() != caching_.reserveMb()
        || coversDiskSpin_->value() != caching_.coversDiskMaxMb()
        || coversMemorySpin_->value() != caching_.coversMemoryMb();
}

Rpc::Task<bool> CachingPage::apply()
{
    if (!tracksSpin_)
        co_return true;
    caching_.setTracksMaxMb(tracksSpin_->value());
    caching_.setReserveMb(reserveSpin_->value());
    caching_.setCoversDiskMaxMb(coversDiskSpin_->value());
    caching_.setCoversMemoryMb(coversMemorySpin_->value());
    co_return true;
}

} // namespace Ui::Settings

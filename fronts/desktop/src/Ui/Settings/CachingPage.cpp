#include "Settings/CachingPage.h"

#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QStyle>
#include <QVBoxLayout>

#include "Caching.h"
#include "Metrics.h"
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
    tracksSpin_ = megabytesSpin(0, 1024 * 1024, caching_.tracksMaxMb());
    reserveSpin_ = megabytesSpin(0, ViewModel::Caching::kMaxReserveMb, caching_.reserveMb());
    coversDiskSpin_ = megabytesSpin(0, 1024 * 1024, caching_.coversDiskMaxMb());
    coversMemorySpin_ = megabytesSpin(
        ViewModel::Caching::kMinCoversMemoryMb, ViewModel::Caching::kMaxCoversMemoryMb, caching_.coversMemoryMb());
    coversMemorySpin_->setSingleStep(32);

    // --- the disk space for tracks
    tracksUsedLabel_ = new QLabel(page);
    tracksUsedLabel_->setProperty("hint", true);
    tracksUsedLabel_->setFont(Theme::font(Theme::TextStyle::BodySecondary));
    // How full the space set aside is; red when nearly out. Follows the
    // limit as applied, not the one being typed in.
    tracksUsedBar_ = new QProgressBar(page);
    tracksUsedBar_->setProperty("themed", true); // see StyleSheet.cpp's progressBarBlock()
    tracksUsedBar_->setProperty("meter", true);
    tracksUsedBar_->setRange(0, 1000);
    tracksUsedBar_->setTextVisible(false);
    // Exactly the height its rounded corners are drawn for.
    tracksUsedBar_->setFixedHeight(Theme::Metrics::meterHeight);
    connect(&caching_, &ViewModel::Caching::tracksUsedChanged, tracksUsedLabel_, [this]() { updateTracksUsed(); });
    connect(&caching_, &ViewModel::Caching::settingsChanged, tracksUsedBar_, [this]() { updateTracksUsed(); });
    updateTracksUsed();

    // Takes effect at once, like any action that isn't a setting.
    auto* clearTracksButton = new QPushButton(tr("Clear"), page);
    clearTracksButton->setProperty("variant", "secondary");
    clearTracksButton->setFont(Theme::font(Theme::TextStyle::Button));
    connect(clearTracksButton, &QPushButton::clicked, &caching_, &ViewModel::Caching::clearTracks);

    auto* tracksRow = new QHBoxLayout;
    tracksRow->setSpacing(Theme::Spacing::space2);
    tracksRow->addWidget(tracksSpin_);
    tracksRow->addWidget(tracksUsedLabel_, 1);
    tracksRow->addWidget(clearTracksButton);
    auto* tracksField = new QVBoxLayout;
    tracksField->setSpacing(Theme::Spacing::space2);
    tracksField->addLayout(tracksRow);
    tracksField->addWidget(tracksUsedBar_);

    // --- the disk space kept free
    auto* reserveHint = new QLabel(tr("When space runs low, old tracks and covers are removed."),
        page);
    reserveHint->setProperty("hint", true);
    reserveHint->setFont(Theme::font(Theme::TextStyle::BodySecondary));
    reserveHint->setWordWrap(true);
    // What there is to keep free, beside how much to keep.
    freeLabel_ = new QLabel(page);
    freeLabel_->setProperty("hint", true);
    freeLabel_->setFont(Theme::font(Theme::TextStyle::BodySecondary));
    connect(&caching_, &ViewModel::Caching::diskFreeChanged, freeLabel_, [this]() { updateFree(); });
    updateFree();
    auto* reserveRow = new QHBoxLayout;
    reserveRow->setSpacing(Theme::Spacing::space2);
    reserveRow->addWidget(reserveSpin_);
    reserveRow->addWidget(freeLabel_, 1);
    auto* reserveField = new QVBoxLayout;
    reserveField->setSpacing(Theme::Spacing::space2);
    reserveField->addLayout(reserveRow);
    reserveField->addWidget(reserveHint);

    // --- the disk space for covers
    coversUsedLabel_ = new QLabel(page);
    coversUsedLabel_->setProperty("hint", true);
    coversUsedLabel_->setFont(Theme::font(Theme::TextStyle::BodySecondary));
    // No bar: what the covers take is walked when the page opens, so a bar
    // wouldn't follow it as it changes — a number is all there is to show.
    connect(&caching_, &ViewModel::Caching::coversDiskUsedChanged, coversUsedLabel_,
        [this]() { updateCoversUsed(); });
    // The walk runs when the page is opened, not whenever the dialog is.
    caching_.refreshUsage();
    updateCoversUsed();

    auto* clearCoversButton = new QPushButton(tr("Clear"), page);
    clearCoversButton->setProperty("variant", "secondary");
    clearCoversButton->setFont(Theme::font(Theme::TextStyle::Button));
    connect(clearCoversButton, &QPushButton::clicked, &caching_, &ViewModel::Caching::clearCovers);

    auto* coversDiskRow = new QHBoxLayout;
    coversDiskRow->setSpacing(Theme::Spacing::space2);
    coversDiskRow->addWidget(coversDiskSpin_);
    coversDiskRow->addWidget(coversUsedLabel_, 1);
    coversDiskRow->addWidget(clearCoversButton);

    auto* form = new QFormLayout;
    form->setContentsMargins(0, 0, 0, 0);
    form->setHorizontalSpacing(Theme::Spacing::space3);
    form->setVerticalSpacing(Theme::Spacing::space2);
    form->addRow(tr("Disk space for tracks"), tracksField);
    form->addRow(tr("Keep free on the disk"), reserveField);
    form->addRow(tr("Disk space for covers"), coversDiskRow);
    form->addRow(tr("Memory for covers"), coversMemorySpin_);

    auto* pageLayout = new QVBoxLayout(page);
    pageLayout->setContentsMargins(0, 0, 0, 0);
    pageLayout->setSpacing(Theme::Spacing::space3);
    pageLayout->addLayout(form);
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

void CachingPage::updateTracksUsed()
{
    tracksUsedLabel_->setText(tr("%1 used").arg(QLocale().formattedDataSize(caching_.tracksUsedBytes())));
    const double fraction = caching_.tracksUsedFraction();
    tracksUsedBar_->setValue(qRound(fraction * tracksUsedBar_->maximum()));
    const bool nearlyFull = fraction > kNearlyFull;
    if (tracksUsedBar_->property("nearlyFull").toBool() != nearlyFull) {
        tracksUsedBar_->setProperty("nearlyFull", nearlyFull);
        // A dynamic property in a selector is only re-read on a re-polish.
        tracksUsedBar_->style()->unpolish(tracksUsedBar_);
        tracksUsedBar_->style()->polish(tracksUsedBar_);
    }
}

void CachingPage::updateCoversUsed()
{
    coversUsedLabel_->setText(tr("%1 used").arg(QLocale().formattedDataSize(caching_.coversDiskUsedBytes())));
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

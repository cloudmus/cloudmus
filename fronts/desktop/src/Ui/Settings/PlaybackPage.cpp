#include "Settings/PlaybackPage.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QLabel>
#include <QSpinBox>
#include <QVBoxLayout>

#include "Preload.h"
#include "Settings.h"
#include "Settings/PageWidgets.h"
#include "Spacing.h"
#include "Typography.h"

namespace Ui::Settings {

PlaybackPage::PlaybackPage(Config::Settings& settings, ViewModel::Preload& preload, QObject* parent)
    : Page(parent)
    , settings_(settings)
    , preload_(preload)
{
}

QString PlaybackPage::title() const { return tr("Playback"); }

QWidget* PlaybackPage::createWidget(QWidget* parent)
{
    auto* page = new QWidget(parent);

    resumePlaybackCheck_ = makeCheck(this, page, tr("Resume playback on start if it was playing at exit"),
        settings_.resumePlaybackAtStartup());

    const auto tracksSpin = [this, page](int value) {
        auto* spin = new QSpinBox(page);
        spin->setFont(Theme::font(Theme::TextStyle::Body));
        spin->setRange(0, ViewModel::Preload::kMaxTracks);
        spin->setValue(value);
        connect(spin, &QSpinBox::valueChanged, this, &Page::dirtyChanged);
        return spin;
    };
    playlistSpin_ = tracksSpin(preload_.playlistTracks());
    radioSpin_ = tracksSpin(preload_.radioTracks());

    auto* hint = makeHint(page, tr("Tracks downloaded in advance play on through a bad connection."));
    hint->setWordWrap(true);

    auto* form = new QFormLayout;
    form->setContentsMargins(0, 0, 0, 0);
    form->setHorizontalSpacing(Theme::Spacing::space3);
    form->setVerticalSpacing(Theme::Spacing::space2);
    form->addRow(tr("Tracks ahead in a playlist"), playlistSpin_);
    form->addRow(tr("Tracks ahead in a radio"), radioSpin_);

    auto* pageLayout = new QVBoxLayout(page);
    pageLayout->setContentsMargins(0, 0, 0, 0);
    pageLayout->setSpacing(Theme::Spacing::space3);
    pageLayout->addWidget(resumePlaybackCheck_);
    pageLayout->addWidget(hint);
    pageLayout->addLayout(form);
    return page;
}

bool PlaybackPage::isDirty() const
{
    return resumePlaybackCheck_
        && (resumePlaybackCheck_->isChecked() != settings_.resumePlaybackAtStartup()
            || playlistSpin_->value() != preload_.playlistTracks() || radioSpin_->value() != preload_.radioTracks());
}

Rpc::Task<bool> PlaybackPage::apply()
{
    if (!resumePlaybackCheck_)
        co_return true;
    settings_.setResumePlaybackAtStartup(resumePlaybackCheck_->isChecked());
    preload_.setPlaylistTracks(playlistSpin_->value());
    preload_.setRadioTracks(radioSpin_->value());
    co_return true;
}

} // namespace Ui::Settings

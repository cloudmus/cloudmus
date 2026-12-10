#include "Settings/PreloadPage.h"

#include <QFormLayout>
#include <QLabel>
#include <QSpinBox>
#include <QVBoxLayout>

#include "Preload.h"
#include "Spacing.h"
#include "Typography.h"

namespace Ui::Settings {

PreloadPage::PreloadPage(ViewModel::Preload& preload, QObject* parent)
    : Page(parent)
    , preload_(preload)
{
}

QString PreloadPage::title() const { return tr("Preloading"); }

QWidget* PreloadPage::createWidget(QWidget* parent)
{
    auto* page = new QWidget(parent);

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

    auto* hint = new QLabel(
        tr("Tracks downloaded in advance play on through a bad connection."),
        page);
    hint->setProperty("hint", true);
    hint->setFont(Theme::font(Theme::TextStyle::BodySecondary));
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
    pageLayout->addWidget(hint);
    pageLayout->addLayout(form);
    return page;
}

bool PreloadPage::isDirty() const
{
    if (!playlistSpin_)
        return false;
    return playlistSpin_->value() != preload_.playlistTracks() || radioSpin_->value() != preload_.radioTracks();
}

Rpc::Task<bool> PreloadPage::apply()
{
    if (!playlistSpin_)
        co_return true;
    preload_.setPlaylistTracks(playlistSpin_->value());
    preload_.setRadioTracks(radioSpin_->value());
    co_return true;
}

} // namespace Ui::Settings

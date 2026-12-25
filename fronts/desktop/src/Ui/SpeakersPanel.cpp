#include "SpeakersPanel.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include "Icons.h"
#include "RemoteControl.h"
#include "Spacing.h"
#include "SpeakerRoom.h"
#include "Typography.h"

namespace Ui {

namespace {

constexpr int kPad = Theme::Spacing::space4;
constexpr int kContentWidth = 440;

} // namespace

SpeakersPanel::SpeakersPanel(ViewModel::RemoteControl& remote, QWidget* parent)
    : PopupPanel(parent)
    , remote_(remote)
{
    // The controls look as in the dialogs.
    setProperty("themedControls", true);
    auto* heading = new QLabel(tr("Speakers").toUpper(), this);
    heading->setFont(Theme::font(Theme::TextStyle::LabelUpper));
    heading->setObjectName(QStringLiteral("sectionLabel")); // color: see StyleSheet.cpp's panelsBlock()
    auto* settings = new QPushButton(this);
    settings->setObjectName(QStringLiteral("speakersSettings"));
    settings->setProperty("variant", "icon");
    settings->setIcon(Theme::icon(QStringLiteral("tune"), Theme::IconColor::InkSecondary, 16));
    settings->setToolTip(tr("Web remote settings"));
    settings->setAccessibleName(tr("Web remote settings"));
    connect(settings, &QPushButton::clicked, this, [this]() {
        toSettings_ = true;
        close();
    });
    auto* header = new QHBoxLayout;
    header->addWidget(heading);
    header->addStretch();
    header->addWidget(settings);
    allow_ = new QCheckBox(tr("Let guests play the sound on their devices"), this);
    allow_->setObjectName(QStringLiteral("speakersAllow"));
    allow_->setFont(Theme::font(Theme::TextStyle::Body));
    connect(allow_, &QCheckBox::clicked, this, [this](bool on) { remote_.setSpeakersAllowed(on); });
    allowHint_ = new QLabel(tr("Phones and computers with the remote open can play the music together with this device, "
                               "each as a speaker in the room."),
        this);
    allowHint_->setFont(Theme::font(Theme::TextStyle::BodySecondary));
    allowHint_->setProperty("hint", true);
    allowHint_->setWordWrap(true);
    room_ = new SpeakerRoom(remote_, this, SpeakerRoom::Where::InPopup);

    auto* layout = new QVBoxLayout(this);
    const int margin = shadowMargin() + kPad;
    layout->setContentsMargins(margin, margin, margin, margin);
    layout->setSpacing(Theme::Spacing::space3);
    layout->addLayout(header);
    layout->addWidget(allow_);
    layout->addWidget(allowHint_);
    layout->addWidget(room_);

    connect(&remote_, &ViewModel::RemoteControl::speakersAllowedChanged, this, &SpeakersPanel::refresh);
    connect(room_, &SpeakerRoom::rowsChanged, this, &SpeakersPanel::fit);
    refresh();
}

void SpeakersPanel::closed()
{
    if (toSettings_)
        emit settingsRequested();
}

void SpeakersPanel::refresh()
{
    const bool allowed = remote_.speakersAllowed();
    allow_->setChecked(allowed);
    allow_->setVisible(!allowed);
    allowHint_->setVisible(!allowed);
    room_->setVisible(allowed);
    fit();
}

void SpeakersPanel::fit()
{
    // Its texts wrap, so its height follows from a width it has to be given.
    const int width = kContentWidth + 2 * (shadowMargin() + kPad);
    layout()->activate();
    setFixedSize(width, layout()->hasHeightForWidth() ? layout()->heightForWidth(width) : sizeHint().height());
    if (isVisible())
        place();
}

} // namespace Ui

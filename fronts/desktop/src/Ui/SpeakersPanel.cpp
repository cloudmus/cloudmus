#include "SpeakersPanel.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include "Icons.h"
#include "Metrics.h"
#include "RemoteControl.h"
#include "Spacing.h"
#include "SpeakerRoom.h"
#include "Typography.h"

namespace Ui {

namespace {

constexpr int kPad = Theme::Spacing::space4;
constexpr int kContentWidth = 500;
constexpr int kGlyph = 16;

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
    settings->setFixedSize(Theme::Metrics::iconButtonSize, Theme::Metrics::iconButtonSize);
    settings->setIconSize(QSize(kGlyph, kGlyph));
    settings->setIcon(Theme::icon(QStringLiteral("tune"), Theme::IconColor::InkSecondary, kGlyph));
    settings->setToolTip(tr("Remote and speakers settings"));
    settings->setAccessibleName(tr("Remote and speakers settings"));
    connect(settings, &QPushButton::clicked, this, [this]() {
        toSettings_ = true;
        close();
    });
    auto* header = new QHBoxLayout;
    header->addWidget(heading);
    header->addStretch();
    header->addWidget(settings);
    auto* room = new SpeakerRoom(remote_, this);

    auto* layout = new QVBoxLayout(this);
    const int margin = shadowMargin() + kPad;
    // The glyph lines up with the edge of the places below, and the button's
    // highlight goes past it into the paddings.
    constexpr int around = (Theme::Metrics::iconButtonSize - kGlyph) / 2;
    layout->setContentsMargins(margin, margin - around, margin - around, margin);
    layout->setSpacing(0);
    layout->addLayout(header);
    layout->addSpacing(Theme::Spacing::space3 - around);
    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, around, 0);
    body->addWidget(room);
    layout->addLayout(body);

    // Not allowed any more: there's nothing to adjust.
    connect(&remote_, &ViewModel::RemoteControl::speakersAllowedChanged, this, [this]() {
        if (!remote_.speakersAllowed())
            close();
    });
    connect(room, &SpeakerRoom::rowsChanged, this, &SpeakersPanel::fit);
    fit();
}

void SpeakersPanel::closed()
{
    if (toSettings_)
        emit settingsRequested();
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

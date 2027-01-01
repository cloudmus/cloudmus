#include "InfoDialog.h"

#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include "DialogButtons.h"
#include "Spacing.h"
#include "Typography.h"

namespace Ui {

namespace {
constexpr int kDialogWidth = 460;
constexpr int kIconSize = 56;
} // namespace

InfoDialog::InfoDialog(const QString& title, const QString& heading, const QString& text, const QString& actionText,
    QWidget* parent, const QString& closeText, const QIcon& icon)
    : QDialog(parent)
{
    setWindowTitle(title);
    setProperty("themed", true); // see StyleSheet.cpp's dialogsBlock() for why
    setProperty("themedControls", true);
    setWindowModality(Qt::ApplicationModal);

    auto* headingLabel = new QLabel(heading, this);
    headingLabel->setFont(Theme::font(Theme::TextStyle::Display)); // as UpdateDialog's
    headingLabel->setWordWrap(true);

    auto* textLabel = new QLabel(text, this);
    textLabel->setFont(Theme::font(Theme::TextStyle::Body));
    textLabel->setWordWrap(true);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    if (!closeText.isEmpty())
        buttons->button(QDialogButtonBox::Close)->setText(closeText);
    if (actionText.isEmpty()) {
        styleDialogButton(buttons->button(QDialogButtonBox::Close), "primary");
    } else {
        styleDialogButton(buttons->button(QDialogButtonBox::Close), "secondary");
        QPushButton* action = buttons->addButton(actionText, QDialogButtonBox::AcceptRole);
        styleDialogButton(action, "primary");
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    }

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(
        Theme::Spacing::space6, Theme::Spacing::space6, Theme::Spacing::space6, Theme::Spacing::space5);
    root->setSpacing(Theme::Spacing::space3);
    if (!icon.isNull()) {
        auto* iconLabel = new QLabel(this);
        iconLabel->setPixmap(icon.pixmap(kIconSize, kIconSize));
        iconLabel->setAlignment(Qt::AlignCenter);
        headingLabel->setAlignment(Qt::AlignCenter);
        textLabel->setAlignment(Qt::AlignCenter);
        root->addWidget(iconLabel);
    }
    root->addWidget(headingLabel);
    root->addWidget(textLabel);
    root->addSpacing(Theme::Spacing::space3);
    root->addWidget(buttons);

    // Fixed at sizeHint(): a short notice sized to its text gains nothing
    // from resizing, and narrower it would clip the wrapped paragraph.
    // Not the layout's SetFixedSize constraint — that measures the
    // word-wrapped labels at Qt's guessed width, not kDialogWidth. Set here
    // rather than left to show() also because of the stale 100×30 size
    // Wayland replays (see AboutDialog's constructor).
    setFixedSize(sizeHint());
}

QSize InfoDialog::sizeHint() const { return { kDialogWidth, heightForWidth(kDialogWidth) }; }

} // namespace Ui

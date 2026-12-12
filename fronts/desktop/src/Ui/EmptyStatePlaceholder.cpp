#include "EmptyStatePlaceholder.h"

#include <QIcon>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

#include "Icons.h"
#include "Spacing.h"
#include "Tokens.h"
#include "Typography.h"

namespace Ui {

namespace {
// Bigger than the design system's own Display/BodySecondary text-style
// pixel sizes (22px/12px) on purpose: this is the one place in the app
// that's ever just a bare, empty content area with nothing else on
// screen, so it reads as a deliberate branding moment rather than an
// ordinary heading — same reasoning that already justifies a logo this
// large only here.
constexpr int kLogoSize = 140;
constexpr int kTitlePixelSize = 32;
constexpr int kHintPixelSize = 15;
// The compact form's glyph: a quiet mark over the message, not a picture.
constexpr int kStateIconSize = 32;
}

EmptyStatePlaceholder::EmptyStatePlaceholder(QWidget* parent)
    : QWidget(parent)
{
    addHint(tr("Select a playlist"), true);
}

EmptyStatePlaceholder::EmptyStatePlaceholder(const QString& hint, QWidget* parent)
    : QWidget(parent)
{
    addHint(hint, false);
}

void EmptyStatePlaceholder::addHint(const QString& hint, bool branded)
{
    auto* column = new QVBoxLayout;
    if (branded) {
        auto* logoLabel = new QLabel(this);
        logoLabel->setPixmap(QIcon(QStringLiteral(":/icons/icons/logo.svg")).pixmap(kLogoSize, kLogoSize));
        logoLabel->setAlignment(Qt::AlignHCenter);

        auto* titleLabel = new QLabel(tr("CloudMus"), this);
        QFont titleFont = Theme::font(Theme::TextStyle::Display);
        titleFont.setPixelSize(kTitlePixelSize);
        titleLabel->setFont(titleFont);
        titleLabel->setAlignment(Qt::AlignHCenter);
        column->addWidget(logoLabel);
        column->addWidget(titleLabel);
    }

    if (!branded) {
        icon_ = new QLabel(this);
        icon_->setAlignment(Qt::AlignHCenter);
        icon_->hide();
        column->addWidget(icon_);
        column->setSpacing(Theme::Spacing::space3);
        Theme::followTheme(icon_, [this] {
            if (!iconName_.isEmpty())
                icon_->setPixmap(Theme::icon(iconName_, Theme::IconColor::InkTertiary, kStateIconSize)
                        .pixmap(kStateIconSize, kStateIconSize));
        });
    }

    hint_ = new QLabel(hint, this);
    hint_->setObjectName(QStringLiteral("secondaryLabel"));
    hint_->setTextFormat(Qt::PlainText);
    hint_->setWordWrap(true);
    QFont hintFont = Theme::font(Theme::TextStyle::BodySecondary);
    hintFont.setPixelSize(kHintPixelSize);
    hint_->setFont(hintFont);
    hint_->setAlignment(Qt::AlignHCenter);
    column->addWidget(hint_);

    if (!branded) {
        retry_ = new QPushButton(tr("Try again"), this);
        retry_->setObjectName(QStringLiteral("searchRetry"));
        retry_->setProperty("variant", "secondary");
        retry_->hide();
        column->addWidget(retry_, 0, Qt::AlignHCenter);
        connect(retry_, &QPushButton::clicked, this, &EmptyStatePlaceholder::retryRequested);
    }

    auto* outer = new QVBoxLayout(this);
    // Beside the edges, so the message wraps instead of running to them.
    outer->setContentsMargins(Theme::Spacing::space4, 0, Theme::Spacing::space4, 0);
    outer->addStretch(1);
    outer->addLayout(column);
    outer->addStretch(1);
}

void EmptyStatePlaceholder::setHint(const QString& hint) { hint_->setText(hint); }

void EmptyStatePlaceholder::setIcon(const QString& name)
{
    if (!icon_ || iconName_ == name)
        return;
    iconName_ = name;
    icon_->setVisible(!name.isEmpty());
    if (!name.isEmpty())
        icon_->setPixmap(Theme::icon(name, Theme::IconColor::InkTertiary, kStateIconSize)
                .pixmap(kStateIconSize, kStateIconSize));
}

void EmptyStatePlaceholder::setRetryAvailable(bool available)
{
    if (retry_)
        retry_->setVisible(available);
}

void EmptyStatePlaceholder::paintEvent(QPaintEvent*)
{
    // Otherwise unstyled (a plain QWidget, no QSS rule targets it) — left
    // at Qt's default Fusion palette background, a light gray visibly
    // mismatched against the rest of this dark-themed app. surface0, not
    // surface100: per the design mockup (pixel-sampled directly —
    // sidebar/toolbar are #1C1714 = surface100, but the main content
    // area and the track list are both #14100D = surface0), this widget
    // sits in the content area, not the chrome, and needs to match its
    // sibling trackListView_ (see StyleSheet.cpp's QListView rule).
    QPainter(this).fillRect(rect(), Theme::palette().surface0);
}

} // namespace Ui

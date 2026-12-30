#include "AboutBlock.h"

#include <QDesktopServices>
#include <QLabel>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QVariantAnimation>

#include "FlowLayout.h"
#include "Icons.h"
#include "Spacing.h"
#include "ThemedToolTip.h"
#include "Typography.h"

namespace Ui {

namespace {
// A longer description starts folded to about this many characters.
constexpr int kDescriptionFold = 280;
constexpr int kUnfoldMs = 240;
} // namespace

AboutBlock::AboutBlock(QWidget* parent)
    : QWidget(parent)
{
    // The whole text, in a box that opens up over it.
    descriptionBox_ = new QWidget(this);
    description_ = new QLabel(descriptionBox_);
    description_->setProperty("secondary", true);
    // The service's text: shown as it is, never as markup.
    description_->setTextFormat(Qt::PlainText);
    description_->setWordWrap(true);
    description_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    description_->setFont(Theme::font(Theme::TextStyle::Body));
    description_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    auto* descriptionLayout = new QVBoxLayout(descriptionBox_);
    descriptionLayout->setContentsMargins(0, 0, 0, 0);
    descriptionLayout->addWidget(description_);
    unfold_ = new QVariantAnimation(this);
    unfold_->setDuration(kUnfoldMs);
    unfold_->setEasingCurve(QEasingCurve::OutCubic);
    connect(unfold_, &QVariantAnimation::valueChanged, this,
        [this](const QVariant& value) { descriptionBox_->setMaximumHeight(value.toInt()); });
    connect(unfold_, &QVariantAnimation::finished, this, [this]() {
        // Folded, the words that don't fit go; open, it follows its text.
        showDescription();
    });
    moreButton_ = new QPushButton(this);
    // An outline (the unchecked filter chip): it's about the text above, not
    // a link like the chips under it.
    moreButton_->setProperty("variant", "filterChip");
    moreButton_->setFont(Theme::font(Theme::TextStyle::Button));
    connect(moreButton_, &QPushButton::clicked, this, [this]() {
        const int from = descriptionBox_->height();
        expanded_ = !expanded_;
        const int width = description_->width();
        description_->setText(text_);
        const int to = expanded_
            ? description_->heightForWidth(width)
            : description_->fontMetrics()
                  .boundingRect(QRect(0, 0, width, 1), Qt::TextWordWrap, foldedDescription())
                  .height();
        moreButton_->setText(expanded_ ? tr("Show less") : tr("Show more"));
        unfold_->stop();
        descriptionBox_->setMaximumHeight(from);
        // Cut, not squeezed, on the way.
        description_->setMinimumHeight(qMax(from, to));
        unfold_->setStartValue(from);
        unfold_->setEndValue(to);
        unfold_->start();
    });

    links_ = TileSection::create(QString(), this, Theme::Spacing::space2);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(Theme::Spacing::space3);
    layout->addWidget(descriptionBox_);
    layout->addWidget(moreButton_, 0, Qt::AlignLeft);
    layout->addWidget(links_.box);
    reset();
}

void AboutBlock::reset()
{
    expanded_ = false;
    setAbout(QString(), { });
}

void AboutBlock::setAbout(
    const QString& description, const QList<ArtistLink>& links, const std::optional<QString>& artistPage)
{
    // The same again (a page refreshed) leaves the unfolding be.
    if (const QString text = description.trimmed(); text != text_ || unfold_->state() != QAbstractAnimation::Running) {
        text_ = text;
        showDescription();
    }

    links_.clear();
    for (const ArtistLink& link : links) {
        addLink(link.kind == QStringLiteral("official") ? tr("Official site") : link.title, link.url,
            QStringLiteral("public"));
    }
    if (artistPage)
        addLink(tr("Artist page"), *artistPage, QStringLiteral("open_in_new"));
    const bool linked = links_.flow->count() > 0;
    links_.box->setVisible(linked);
    setVisible(linked || !text_.isEmpty());
}

void AboutBlock::addLink(const QString& title, const QString& url, const QString& symbol)
{
    auto* button = new QPushButton(title, links_.flow->parentWidget());
    button->setProperty("variant", "chip");
    button->setFont(Theme::font(Theme::TextStyle::Button));
    button->setToolTip(plainToolTip(url));
    Theme::followTheme(
        button, [button, symbol]() { button->setIcon(Theme::icon(symbol, Theme::IconColor::Ink, 16)); });
    connect(button, &QPushButton::clicked, this, [url]() { QDesktopServices::openUrl(QUrl(url)); });
    links_.flow->addWidget(button);
    button->show();
}

QString AboutBlock::foldedDescription() const
{
    if (text_.size() <= kDescriptionFold)
        return text_;
    return text_.left(qMax(qsizetype(1), text_.lastIndexOf(QLatin1Char(' '), kDescriptionFold))).trimmed()
        + QChar(0x2026);
}

void AboutBlock::showDescription()
{
    unfold_->stop();
    description_->setMinimumHeight(0);
    descriptionBox_->setMaximumHeight(QWIDGETSIZE_MAX);
    description_->setText(expanded_ ? text_ : foldedDescription());
    descriptionBox_->setVisible(!text_.isEmpty());
    moreButton_->setText(expanded_ ? tr("Show less") : tr("Show more"));
    moreButton_->setVisible(text_.size() > kDescriptionFold);
}

} // namespace Ui

#include "AlbumAboutPane.h"

#include <QEvent>
#include <QVBoxLayout>
#include <QVariantAnimation>

#include "AboutBlock.h"
#include "Spacing.h"

namespace Ui {

namespace {
constexpr int kRevealMs = 240; // as AboutBlock's unfolding
} // namespace

AlbumAboutPane::AlbumAboutPane(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("albumAbout"));
    column_ = new QWidget(this);
    auto* layout = new QVBoxLayout(column_);
    layout->setContentsMargins(
        Theme::Spacing::space4, Theme::Spacing::space1, Theme::Spacing::space4, Theme::Spacing::space3);
    block_ = new AboutBlock(column_);
    layout->addWidget(block_);
    layout->addStretch(1);

    reveal_ = new QVariantAnimation(this);
    reveal_->setDuration(kRevealMs);
    reveal_->setEasingCurve(QEasingCurve::OutCubic);
    reveal_->setStartValue(0.0);
    reveal_->setEndValue(1.0);
    connect(reveal_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        revealed_ = value.toDouble();
        updateGeometry();
    });
    hide();
}

void AlbumAboutPane::reset()
{
    reveal_->stop();
    revealed_ = 1.0;
    block_->reset();
    hide();
}

void AlbumAboutPane::setAbout(const ViewModel::AlbumAbout& about)
{
    const bool comes = isHidden() && !about.isEmpty();
    block_->setAbout(about.description, about.links);
    if (comes && parentWidget()->isVisible())
        reveal_->start();
    setVisible(!about.isEmpty());
    updateGeometry();
}

int AlbumAboutPane::wholeHeight(int width) const
{
    const QLayout* layout = column_->layout();
    return layout->hasHeightForWidth() ? layout->totalHeightForWidth(width) : layout->totalSizeHint().height();
}

int AlbumAboutPane::heightForWidth(int width) const { return qRound(wholeHeight(width) * revealed_); }

bool AlbumAboutPane::event(QEvent* event)
{
    // The text unfolds, or the links change.
    if (event->type() == QEvent::LayoutRequest) {
        column_->resize(width(), wholeHeight(width()));
        updateGeometry();
    }
    return QWidget::event(event);
}

void AlbumAboutPane::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    column_->resize(width(), wholeHeight(width()));
}

} // namespace Ui

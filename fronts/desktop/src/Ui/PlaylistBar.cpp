#include "PlaylistBar.h"

#include <QFontMetrics>
#include <QGraphicsOpacityEffect>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPainter>
#include <QToolButton>
#include <QVariantAnimation>

#include "Icons.h"
#include "Metrics.h"
#include "Spacing.h"
#include "ThemedToolTip.h"
#include "Tokens.h"
#include "Transition.h"
#include "Typography.h"

namespace Ui {

namespace {
// How far the name and the field slide as they come and go.
constexpr qreal kShift = 32;
// Where they rest in the stage, which is the whole bar: only the bar's own
// edges clip them on their way. On the right there's the button.
constexpr int kLeftInset = Theme::Spacing::space3;
constexpr int kRightInset = Theme::Spacing::space3 + Theme::Metrics::iconButtonSize + Theme::Spacing::space2;
constexpr int kEnterMs = 260;
constexpr int kExitMs = 160;
// The name comes from and leaves to the left; the field, the right.
const TransitionEffect kTitleEnter { kEnterMs, QEasingCurve::OutCubic, { 0.0, 1.0, QPointF(-kShift, 0) } };
const TransitionEffect kTitleExit { kExitMs, QEasingCurve::OutQuad, { 0.0, 1.0, QPointF(-kShift, 0) } };

struct Title {
    QString text;
    int count = 0;
};
} // namespace

// Where the name and the field take turns. No layout: both are placed
// by hand, to slide.
class PlaylistBar::Stage : public QWidget {
public:
    explicit Stage(QWidget* parent)
        : QWidget(parent)
        , layers_(this, kTitleEnter, kTitleExit)
        , edit_(new QLineEdit(this))
        , fade_(new QGraphicsOpacityEffect(edit_))
    {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        edit_->setGraphicsEffect(fade_);
        // Only while it moves: an effect renders the field off screen.
        fade_->setEnabled(false);
        edit_->hide();
        slide_.setStartValue(0.0);
        slide_.setEndValue(1.0);
        connect(&slide_, &QVariantAnimation::valueChanged, this, [this]() { placeEdit(); });
        connect(&slide_, &QVariantAnimation::finished, this, [this]() {
            fade_->setEnabled(false);
            edit_->setVisible(open_);
            placeEdit();
        });
    }

    QLineEdit* edit() const { return edit_; }
    bool isOpen() const { return open_; }

    // As tall as the field, open or not: the list below never moves.
    QSize sizeHint() const override { return edit_->sizeHint(); }
    QSize minimumSizeHint() const override { return QSize(0, edit_->sizeHint().height()); }

    void setTitle(const Title& title)
    {
        const bool renamed = title.text != title_.text;
        title_ = title;
        if (!open_) {
            if (Title* current = layers_.current(); current && !renamed)
                *current = title_;
            else
                layers_.show(title_, isVisible());
        }
        updateHint();
        update();
    }

    void setOpen(bool open, bool animate)
    {
        if (open == open_)
            return;
        // From wherever it is, if it was still on its way.
        from_ = progress();
        slide_.stop();
        open_ = open;
        animate = animate && isVisible();
        if (open)
            layers_.hide(animate);
        else
            layers_.show(title_, animate);
        updateHint();

        fade_->setEnabled(animate);
        edit_->setVisible(open || animate);
        if (animate) {
            slide_.setDuration(open ? kEnterMs : kExitMs);
            slide_.setEasingCurve(open ? QEasingCurve::OutCubic : QEasingCurve::OutQuad);
            slide_.start();
        }
        placeEdit();
    }

protected:
    bool event(QEvent* event) override
    {
        // The field's height follows the style and font.
        if (event->type() == QEvent::LayoutRequest)
            updateGeometry();
        return QWidget::event(event);
    }

    void resizeEvent(QResizeEvent*) override
    {
        placeEdit();
        updateHint();
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        const Theme::Palette& pal = Theme::palette();
        layers_.forEach([&](const Title& title, const LayerState& state) {
            painter.save();
            applyLayerState(painter, state, QRectF(rect()).center());
            const QFont titleFont = Theme::font(Theme::TextStyle::Title, font());
            const QString text = QFontMetrics(titleFont).elidedText(title.text, Qt::ElideRight, titleWidth(title));
            painter.setFont(titleFont);
            painter.setPen(pal.ink);
            QRect drawn;
            const QRect room = rect().adjusted(kLeftInset + Theme::Spacing::space1, 0, -kRightInset, 0);
            painter.drawText(room, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, text, &drawn);
            if (title.count > 0) {
                painter.setFont(Theme::font(Theme::TextStyle::BodySecondary, font()));
                painter.setPen(pal.inkSecondary);
                painter.drawText(room.adjusted(drawn.width() + Theme::Spacing::space2, 0, 0, 0),
                    Qt::AlignLeft | Qt::AlignVCenter, QString::number(title.count));
            }
            painter.restore();
        });
    }

private:
    // What the name has: the count after it always shows whole.
    int titleWidth(const Title& title) const
    {
        int room = width() - kLeftInset - kRightInset - Theme::Spacing::space1;
        if (title.count > 0) {
            const QFontMetrics metrics(Theme::font(Theme::TextStyle::BodySecondary, font()));
            room -= metrics.horizontalAdvance(QString::number(title.count)) + Theme::Spacing::space2;
        }
        return qMax(0, room);
    }

    void updateHint()
    {
        const QFontMetrics metrics(Theme::font(Theme::TextStyle::Title, font()));
        const bool elided = !open_ && metrics.horizontalAdvance(title_.text) > titleWidth(title_);
        setToolTip(elided ? plainToolTip(title_.text) : QString());
    }

    // How far in the field is: 0 gone, 1 in its place.
    qreal progress() const
    {
        if (slide_.state() != QAbstractAnimation::Running)
            return open_ ? 1.0 : 0.0;
        const qreal to = open_ ? 1.0 : 0.0;
        return from_ + (to - from_) * slide_.currentValue().toReal();
    }

    void placeEdit()
    {
        const qreal shown = progress();
        fade_->setOpacity(shown);
        const int editHeight = edit_->sizeHint().height();
        const int x = kLeftInset + qRound(kShift * (1.0 - shown));
        edit_->setGeometry(x, (height() - editHeight) / 2, width() - kLeftInset - kRightInset, editHeight);
    }

    LayerTransition<Title> layers_;
    Title title_;
    QLineEdit* edit_;
    QGraphicsOpacityEffect* fade_;
    QVariantAnimation slide_;
    qreal from_ = 0.0;
    bool open_ = false;
};

PlaylistBar::PlaylistBar(QWidget* parent)
    : QWidget(parent)
    , stage_(new Stage(this))
    , button_(new QToolButton(this))
{
    // One cell for both: the stage under all of the bar, the button over it.
    auto* layout = new QGridLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(stage_, 0, 0);
    auto* buttonRow = new QHBoxLayout;
    buttonRow->setContentsMargins(0, Theme::Spacing::space3, Theme::Spacing::space3, Theme::Spacing::space3);
    buttonRow->addStretch();
    buttonRow->addWidget(button_);
    layout->addLayout(buttonRow, 0, 0);

    button_->setObjectName(QStringLiteral("trackListSearch"));
    button_->setProperty("variant", "icon");
    button_->setFixedSize(Theme::Metrics::iconButtonSize, Theme::Metrics::iconButtonSize); // square, as all of them
    button_->setIconSize(QSize(Theme::Metrics::iconGlyphSize, Theme::Metrics::iconGlyphSize));
    connect(button_, &QToolButton::clicked, this, [this]() {
        if (isFilterOpen())
            closeFilter();
        else
            openFilter();
    });
    Theme::followTheme(button_, [this]() { refreshButton(); });
    refreshButton();
}

QLineEdit* PlaylistBar::filterEdit() const { return stage_->edit(); }

bool PlaylistBar::isFilterOpen() const { return stage_->isOpen(); }

void PlaylistBar::setTitle(const QString& title, int count) { stage_->setTitle({ title, count }); }

void PlaylistBar::openFilter()
{
    stage_->setOpen(true, true);
    refreshButton();
    filterEdit()->setFocus(Qt::ShortcutFocusReason);
    filterEdit()->selectAll();
}

void PlaylistBar::closeFilter(bool animate)
{
    filterEdit()->clear();
    if (!isFilterOpen())
        return;
    if (filterEdit()->hasFocus())
        emit focusReleased();
    stage_->setOpen(false, animate);
    refreshButton();
}

void PlaylistBar::refreshButton()
{
    const bool open = isFilterOpen();
    button_->setIcon(Theme::icon(open ? QStringLiteral("close") : QStringLiteral("search"), Theme::IconColor::Ink,
        Theme::Metrics::iconGlyphSize));
    button_->setToolTip(open ? tr("Close the filter") : tr("Filter the playlist"));
    button_->setAccessibleName(button_->toolTip());
}

} // namespace Ui

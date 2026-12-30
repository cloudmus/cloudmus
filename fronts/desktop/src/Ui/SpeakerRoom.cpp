#include "SpeakerRoom.h"

#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringList>
#include <QStyle>
#include <QVBoxLayout>
#include <QVariantAnimation>

#include <array>

#include "Debounce.h"
#include "Icons.h"
#include "Metrics.h"
#include "Radius.h"
#include "RemoteControl.h"
#include "Spacing.h"
#include "ThemedSlider.h"
#include "Tokens.h"
#include "Typography.h"

namespace Ui {

namespace {

constexpr int kColumns = 3;
constexpr int kPlaceHeight = 64;
constexpr int kGlyphSide = 22;
constexpr int kGlyphGap = 6;
constexpr int kEmojiPixels = 18;
constexpr int kMaxWidth = 500;
// A correction is sent once the number has settled: each one makes the
// speaker start anew.
constexpr int kOffsetWidth = 100;
constexpr int kOffsetSettleMs = 300;
constexpr int kGlideMs = 500;

QFont emojiFont()
{
    QFont font = Theme::font(Theme::TextStyle::Body);
    font.setPixelSize(kEmojiPixels);
    return font;
}

// Moves a slider or a spin box to a value without it counting as the user's
// change; the user's own ends it.
template <typename Control>
QVariantAnimation* makeGlide(Control* control)
{
    auto* glide = new QVariantAnimation(control);
    glide->setDuration(kGlideMs);
    glide->setEasingCurve(QEasingCurve::OutCubic);
    QObject::connect(glide, &QVariantAnimation::valueChanged, control, [control](const QVariant& value) {
        const QSignalBlocker block(control);
        control->setValue(value.toInt());
    });
    QObject::connect(control, &Control::valueChanged, glide, &QAbstractAnimation::stop);
    return glide;
}

template <typename Control>
void showValue(Control* control, QVariantAnimation* glide, int value, bool animated)
{
    const bool gliding = glide->state() == QAbstractAnimation::Running;
    if ((gliding ? glide->endValue().toInt() : control->value()) == value)
        return;
    glide->stop();
    if (animated && control->isVisible()) {
        glide->setStartValue(control->value());
        glide->setEndValue(value);
        glide->start();
        return;
    }
    const QSignalBlocker block(control);
    control->setValue(value);
}

// This device as its icon, a guest as its animal.
void paintGlyph(QPainter& painter, const QRect& rect, const QString& id, const QString& emoji)
{
    if (id.isEmpty()) {
        const int side = rect.width() - 4;
        Theme::icon(QStringLiteral("speaker"), Theme::IconColor::Ink, side)
            .paint(&painter, QRect(rect.x() + 2, rect.y() + 2, side, side));
        return;
    }
    painter.setFont(emojiFont());
    painter.setPen(Theme::palette().ink);
    painter.drawText(rect.adjusted(-6, -4, 6, 4), Qt::AlignCenter, emoji);
}

} // namespace

// One place of the room: its name and, under it, who is there.
class SpeakerRoom::Place : public QAbstractButton {
public:
    struct Speaker {
        QString id;
        QString emoji;
        bool operator==(const Speaker&) const = default;
    };

    Place(const QString& place, const QString& name, SpeakerRoom* room)
        : QAbstractButton(room)
        , room_(room)
        , place_(place)
    {
        setText(name);
        setAccessibleName(name);
        setObjectName(QStringLiteral("speakerPlace-") + place);
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        // A ring only for the keyboard: a click's would look like the choice.
        setFocusPolicy(Qt::TabFocus);
        setFont(Theme::font(Theme::TextStyle::BodySecondary));
        setMinimumHeight(kPlaceHeight);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        Theme::followTheme(this, [this]() { update(); });
    }

    const QString& place() const { return place_; }
    // `marked`: the chosen one, or those heard while adjusting.
    void setSpeakers(const QList<Speaker>& speakers, const QStringList& marked)
    {
        speakers_ = speakers;
        marked_ = marked;
        update();
    }
    void setTarget(bool on)
    {
        if (std::exchange(target_, on) != on)
            update();
    }

    QSize sizeHint() const override { return { 120, kPlaceHeight }; }

protected:
    // Only by what refresh() says: a press asks for the change.
    void nextCheckState() override { }
    void enterEvent(QEnterEvent* event) override
    {
        QAbstractButton::enterEvent(event);
        update();
    }
    void leaveEvent(QEvent* event) override
    {
        QAbstractButton::leaveEvent(event);
        update();
    }

    // A press on a speaker takes hold of it; anywhere else it's a button's.
    void mousePressEvent(QMouseEvent* event) override
    {
        held_ = event->button() == Qt::LeftButton ? speakerAt(event->position().toPoint()) : -1;
        if (held_ < 0) {
            QAbstractButton::mousePressEvent(event);
            return;
        }
        pressedAt_ = event->position().toPoint();
        heldId_ = speakers_[held_].id;
        dragging_ = false;
        room_->choose(heldId_);
    }
    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (held_ < 0) {
            QAbstractButton::mouseMoveEvent(event);
            return;
        }
        const QPoint pos = event->position().toPoint();
        dragging_ |= (pos - pressedAt_).manhattanLength() >= QApplication::startDragDistance();
        if (dragging_)
            room_->dragTo(heldId_, mapToParent(pos));
    }
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (held_ < 0) {
            QAbstractButton::mouseReleaseEvent(event);
            return;
        }
        held_ = -1;
        if (std::exchange(dragging_, false))
            room_->drop(heldId_, mapToParent(event->position().toPoint()));
    }

    void paintEvent(QPaintEvent*) override
    {
        const Theme::Palette& pal = Theme::palette();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(target_ || isChecked() ? QPen(pal.accent, 2)
                : hasFocus()                  ? QPen(pal.inkSecondary, 2)
                                              : QPen(pal.border, 1));
        painter.setBrush(isDown() || target_    ? pal.surface400
                : isChecked() || underMouse() ? pal.surface300
                                              : pal.surface200);
        painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), Theme::Radius::md, Theme::Radius::md);

        painter.setPen(isChecked() ? pal.ink : pal.inkSecondary);
        painter.setFont(font());
        const QRect name = speakers_.isEmpty() ? rect().adjusted(4, 0, -4, 0) : QRect(4, 6, width() - 8, 22);
        painter.drawText(name, Qt::AlignCenter, fontMetrics().elidedText(text(), Qt::ElideRight, name.width()));
        for (int i = 0; i < speakers_.size(); ++i) {
            const QRect rect = glyphRect(i);
            if (marked_.contains(speakers_[i].id) && speakers_.size() > 1) {
                painter.setPen(QPen(pal.accent, 1.5));
                painter.setBrush(Qt::NoBrush);
                painter.drawEllipse(QRectF(rect).adjusted(-2, -2, 2, 2));
            }
            paintGlyph(painter, rect, speakers_[i].id, speakers_[i].emoji);
        }
    }

private:
    QRect glyphRect(int index) const
    {
        // More than fit side by side lie over each other.
        const int count = int(speakers_.size());
        const int step = qMin(kGlyphSide + kGlyphGap, (width() - 12 - kGlyphSide) / qMax(1, count - 1));
        const int left = (width() - (count - 1) * step - kGlyphSide) / 2;
        return { left + index * step, 32, kGlyphSide, kGlyphSide };
    }
    int speakerAt(const QPoint& pos) const
    {
        for (int i = int(speakers_.size()) - 1; i >= 0; --i) {
            if (glyphRect(i).adjusted(-3, -5, 3, 5).contains(pos))
                return i;
        }
        return -1;
    }

    SpeakerRoom* room_;
    QString place_;
    QList<Speaker> speakers_;
    QStringList marked_;
    int held_ = -1;
    QString heldId_;
    QPoint pressedAt_;
    bool dragging_ = false;
    bool target_ = false;
};

// How well the microphone hears a speaker over the room's noise, as a sound
// wave: flat when it isn't heard, green once it's heard well enough. Empty
// until it has been measured.
class SpeakerRoom::SignalWave : public QWidget {
public:
    explicit SignalWave(QWidget* parent)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("speakerSignal"));
        setFixedSize(int(kShape.size()) * (kBarWidth + kBarGap) - kBarGap, 20);
    }

    // One of the calibration's `signals`; empty: not measured.
    void setSignal(const QVariantMap& signal)
    {
        if (signal_ == signal)
            return;
        signal_ = signal;
        const int db = qRound(signal.value(QStringLiteral("db")).toDouble());
        const QString text = signal.isEmpty() ? QString()
            : db > 0                          ? tr("Signal over the noise: %1 dB").arg(db)
                                              : tr("Not heard over the noise");
        setToolTip(text);
        setAccessibleName(text);
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        if (signal_.isEmpty())
            return;
        const double swing = signal_.value(QStringLiteral("level")).toDouble();
        const bool good = signal_.value(QStringLiteral("good")).toBool();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(good ? Theme::palette().success : Theme::palette().danger);
        for (size_t bar = 0; bar < kShape.size(); ++bar) {
            const double barHeight = kBarWidth + (height() - kBarWidth) * kShape[bar] * swing;
            painter.drawRoundedRect(QRectF(double(bar) * (kBarWidth + kBarGap), (height() - barHeight) / 2, kBarWidth,
                                        barHeight),
                kBarWidth / 2.0, kBarWidth / 2.0);
        }
    }

private:
    static constexpr std::array kShape { 0.35, 0.75, 1.0, 0.55, 0.3 };
    static constexpr int kBarWidth = 3;
    static constexpr int kBarGap = 2;
    QVariantMap signal_;
};

SpeakerRoom::SpeakerRoom(ViewModel::RemoteControl& remote, QWidget* parent)
    : QWidget(parent)
    , remote_(remote)
{
    setMaximumWidth(kMaxWidth);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(Theme::Spacing::space3);

    auto* grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(Theme::Spacing::space2);
    const QVariantList places = remote_.speakerPlaces();
    for (const QVariant& item : places) {
        const QVariantMap map = item.toMap();
        auto* place
            = new Place(map.value(QStringLiteral("place")).toString(), map.value(QStringLiteral("name")).toString(), this);
        connect(place, &QAbstractButton::clicked, this,
            [this, place]() { remote_.setSpeakerPlace(chosen_, place->place()); });
        const int index = int(places_.size());
        grid->addWidget(place, index / kColumns, index % kColumns);
        places_.append(place);
    }
    layout->addLayout(grid);

    rowsBox_ = new QWidget(this);
    rowsLayout_ = new QGridLayout(rowsBox_);
    rowsLayout_->setContentsMargins(0, 0, 0, 0);
    rowsLayout_->setHorizontalSpacing(Theme::Spacing::space3);
    rowsLayout_->setVerticalSpacing(Theme::Spacing::space2);
    rowsLayout_->setColumnStretch(2, 1);
    const auto addHeading = [this](const QString& text, int column) {
        auto* label = new QLabel(text, rowsBox_);
        label->setFont(Theme::font(Theme::TextStyle::Caption));
        label->setProperty("hint", true);
        rowsLayout_->addWidget(label, 0, column);
    };
    addHeading(tr("Volume"), 2);
    addHeading(tr("Correction"), 3);
    layout->addWidget(rowsBox_);
    layout->addWidget(makeNetwork());

    if (remote_.calibrationAvailable()) {
        layout->addWidget(makeCalibration());
        layout->addWidget(makeSyncCheck());
    }

    hint_ = new QLabel(this);
    hint_->setFont(Theme::font(Theme::TextStyle::BodySecondary));
    hint_->setProperty("hint", true);
    hint_->setWordWrap(true);
    // The longest it says takes three lines; with their room kept a popup
    // doesn't change its size with it.
    hint_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    hint_->setMinimumHeight(hint_->fontMetrics().lineSpacing() * 3);
    layout->addWidget(hint_);

    connect(&remote_, &ViewModel::RemoteControl::speakersChanged, this, &SpeakerRoom::refresh);
    connect(&remote_, &ViewModel::RemoteControl::testedSpeakersChanged, this, &SpeakerRoom::refresh);
    connect(&remote_, &ViewModel::RemoteControl::speakerLoadsChanged, this, &SpeakerRoom::refreshNetwork);
    refresh();
}

SpeakerRoom::~SpeakerRoom()
{
    // The last number typed isn't lost with a popup closed at once.
    for (const Row& row : std::as_const(rows_))
        row.offsetSettled->flush();
}

void SpeakerRoom::choose(const QString& id)
{
    chosen_ = id;
    refresh();
}

SpeakerRoom::Place* SpeakerRoom::placeAt(const QPoint& pos) const
{
    for (Place* place : places_) {
        if (place->geometry().contains(pos))
            return place;
    }
    return nullptr;
}

void SpeakerRoom::dragTo(const QString& id, const QPoint& pos)
{
    if (!dragged_) {
        QString emoji;
        const QVariantList speakers = remote_.speakers();
        for (const QVariant& item : speakers) {
            const QVariantMap speaker = item.toMap();
            if (speaker.value(QStringLiteral("id")).toString() == id)
                emoji = speaker.value(QStringLiteral("emoji")).toString();
        }
        constexpr int kSide = kGlyphSide + 12;
        QPixmap pixmap(QSize(kSide, kSide) * devicePixelRatioF());
        pixmap.setDevicePixelRatio(devicePixelRatioF());
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        paintGlyph(painter, QRect(6, 6, kGlyphSide, kGlyphSide), id, emoji);
        painter.end();
        dragged_ = new QLabel(this);
        dragged_->setAttribute(Qt::WA_TransparentForMouseEvents);
        dragged_->setPixmap(pixmap);
        dragged_->resize(kSide, kSide);
        dragged_->show();
    }
    dragged_->raise();
    dragged_->move(pos - QPoint(dragged_->width() / 2, dragged_->height() / 2));
    const Place* over = placeAt(pos);
    for (Place* place : std::as_const(places_))
        place->setTarget(place == over);
}

void SpeakerRoom::drop(const QString& id, const QPoint& pos)
{
    delete std::exchange(dragged_, nullptr);
    for (Place* place : std::as_const(places_))
        place->setTarget(false);
    if (const Place* place = placeAt(pos))
        remote_.setSpeakerPlace(id, place->place());
}

void SpeakerRoom::rebuildRows(const QVariantList& speakers)
{
    for (const Row& row : std::as_const(rows_)) {
        row.offsetSettled->flush();
        for (QWidget* widget : std::initializer_list<QWidget*> { row.who, row.test, row.volume, row.offset, row.reset, row.signal, row.limited }) {
            if (!widget)
                continue;
            rowsLayout_->removeWidget(widget);
            widget->hide();
            // Not at once: one of them may be the button being pressed.
            widget->deleteLater();
        }
    }
    rows_.clear();
    int chipHeight = 0;
    for (const QVariant& item : speakers) {
        const QVariantMap speaker = item.toMap();
        const bool own = speaker.value(QStringLiteral("own")).toBool();
        const int line = int(rows_.size()) + 1;
        Row row;
        row.id = speaker.value(QStringLiteral("id")).toString();
        const QString id = row.id;

        row.who
            = new QPushButton(own ? tr("This device") : speaker.value(QStringLiteral("emoji")).toString(), rowsBox_);
        row.who->setObjectName(QStringLiteral("speakerChip"));
        row.who->setProperty("variant", "chip");
        row.who->setFont(Theme::font(Theme::TextStyle::Button));
        row.who->setCheckable(true);
        // An emoji alone is lower than text, too low for the pill's radius.
        // The first chip is this device's, with text.
        row.who->ensurePolished();
        chipHeight = qMax(chipHeight, row.who->sizeHint().height());
        row.who->setFixedHeight(chipHeight);
        connect(row.who, &QPushButton::clicked, this, [this, id]() { choose(id); });

        row.test = new QPushButton(rowsBox_);
        row.test->setObjectName(QStringLiteral("speakerTest"));
        row.test->setProperty("variant", "icon");
        row.test->setFixedSize(Theme::Metrics::iconButtonSize, Theme::Metrics::iconButtonSize);
        row.test->setIconSize(QSize(16, 16));
        row.test->setIcon(Theme::icon(QStringLiteral("music_note"), Theme::IconColor::InkSecondary, 16));
        row.test->setToolTip(tr("Play a test sound"));
        row.test->setAccessibleName(tr("Play a test sound"));
        connect(row.test, &QPushButton::clicked, this, [this, id]() { remote_.testSpeaker(id); });

        row.volume
            = new ThemedSlider(ThemedSlider::Scheme::Neutral, ThemedSlider::HandleVisibility::Always, rowsBox_);
        row.volume->setObjectName(QStringLiteral("speakerVolume"));
        row.volume->setAccessibleName(tr("Volume"));
        row.volume->setRange(0, 100);
        row.volume->setValueShownDisabled(true); // the calibration moves it
        row.volume->setPageStep(10);
        row.volume->setValueBubble([](int volume) { return QStringLiteral("%1%").arg(volume); });
        connect(row.volume, &QSlider::valueChanged, this, [this, id](int value) { remote_.setSpeakerVolume(id, value); });

        row.offset = new QSpinBox(rowsBox_);
        row.offset->setObjectName(QStringLiteral("speakerOffset"));
        row.offset->setAccessibleName(tr("Correction"));
        row.offset->setFont(Theme::font(Theme::TextStyle::Body));
        row.offset->setRange(-remote_.speakerOffsetMaxMs(), remote_.speakerOffsetMaxMs());
        row.offset->setSingleStep(remote_.speakerOffsetStepMs());
        row.offset->setSuffix(tr("%1 ms").arg(QString()));
        row.offset->setMaximumWidth(kOffsetWidth);
        QSpinBox* offset = row.offset;
        auto* settled = new Timing::Debounce(
            kOffsetSettleMs, [this, id, offset]() { remote_.setSpeakerOffset(id, offset->value()); }, offset);
        row.offsetSettled = settled;
        connect(offset, &QSpinBox::valueChanged, settled, [settled]() { settled->trigger(); });

        row.volumeGlide = makeGlide(row.volume);
        row.offsetGlide = makeGlide(row.offset);

        row.reset = new QPushButton(rowsBox_);
        row.reset->setObjectName(QStringLiteral("speakerOffsetReset"));
        row.reset->setProperty("variant", "icon");
        row.reset->setFixedSize(Theme::Metrics::iconButtonSize, Theme::Metrics::iconButtonSize);
        row.reset->setIconSize(QSize(16, 16));
        row.reset->setIcon(Theme::icon(QStringLiteral("undo"), Theme::IconColor::InkSecondary, 16));
        row.reset->setToolTip(tr("Reset the correction to zero"));
        row.reset->setAccessibleName(tr("Reset the correction to zero"));
        QPushButton* reset = row.reset;
        connect(offset, &QSpinBox::valueChanged, reset, [reset](int value) { reset->setEnabled(value != 0); });
        connect(reset, &QPushButton::clicked, offset, [offset, settled]() {
            offset->setValue(0);
            settled->flush();
        });
        rowsLayout_->addWidget(row.who, line, 0, Qt::AlignLeft | Qt::AlignVCenter);
        rowsLayout_->addWidget(row.test, line, 1);
        rowsLayout_->addWidget(row.volume, line, 2);
        rowsLayout_->addWidget(row.offset, line, 3);
        rowsLayout_->addWidget(row.reset, line, 4);
        if (calibrationBox_) {
            row.signal = new SignalWave(rowsBox_);
            rowsLayout_->addWidget(row.signal, line, 5, Qt::AlignVCenter);
            row.limited = new QLabel(tr("max"), rowsBox_);
            row.limited->setObjectName(QStringLiteral("speakerLimited"));
            row.limited->setFont(Theme::font(Theme::TextStyle::Caption));
            row.limited->setToolTip(tr("As loud as it goes. To make it louder, turn it up on the device itself or on "
                                       "its speaker."));
            // Its room is kept: the sliders don't jump as it comes and goes.
            auto kept = row.limited->sizePolicy();
            kept.setRetainSizeWhenHidden(true);
            row.limited->setSizePolicy(kept);
            rowsLayout_->addWidget(row.limited, line, 6, Qt::AlignVCenter);
        }
        for (QWidget* widget : std::initializer_list<QWidget*> { row.who, row.test, row.volume, row.offset, row.reset, row.signal, row.limited }) {
            if (widget)
                widget->show();
        }
        if (row.limited)
            row.limited->hide();
        rows_.append(row);
    }
}

void SpeakerRoom::refresh()
{
    const QVariantList speakers = remote_.speakers();
    bool sameRows = speakers.size() == rows_.size();
    bool chosenIsHere = false;
    for (int i = 0; i < speakers.size(); ++i) {
        const QString id = speakers[i].toMap().value(QStringLiteral("id")).toString();
        sameRows = sameRows && rows_[i].id == id;
        chosenIsHere |= id == chosen_;
    }
    if (!chosenIsHere)
        chosen_.clear();
    if (!sameRows)
        rebuildRows(speakers);

    const QVariantMap calibration = remote_.calibration();
    const bool calibrating = calibration.value(QStringLiteral("state")) == QLatin1String("running");
    const QVariantMap measured = calibration.value(QStringLiteral("signals")).toMap();
    // Whose place and row are lit: nothing is chosen while adjusting, so it
    // says who is heard, and a test shows where it sounds.
    const QStringList tested = remote_.testedSpeakers();
    const QStringList marked = calibrating ? calibration.value(QStringLiteral("sounding")).toStringList()
        : !tested.isEmpty()               ? tested
                                          : QStringList { chosen_ };
    const QStringList limited = calibration.value(QStringLiteral("limited")).toStringList();
    for (int i = 0; i < speakers.size(); ++i) {
        const QVariantMap speaker = speakers[i].toMap();
        const Row& row = rows_[i];
        if (!speaker.value(QStringLiteral("own")).toBool())
            row.who->setText(speaker.value(QStringLiteral("emoji")).toString());
        row.who->setChecked(marked.contains(row.id));
        const int offset = qRound(speaker.value(QStringLiteral("offsetMs")).toDouble());
        if (!row.volume->isSliderDown())
            showValue(row.volume, row.volumeGlide, speaker.value(QStringLiteral("volume")).toInt(), calibrating);
        if (!row.offsetSettled->isPending())
            showValue(row.offset, row.offsetGlide, offset, calibrating);
        row.test->setEnabled(!calibrating);
        row.volume->setEnabled(!calibrating);
        row.offset->setEnabled(!calibrating);
        row.reset->setEnabled(!calibrating && (row.offsetSettled->isPending() ? row.offset->value() : offset) != 0);
        if (row.signal)
            row.signal->setSignal(calibrationSeen_ ? measured.value(row.id).toMap() : QVariantMap());
        if (row.limited)
            row.limited->setVisible(calibrationSeen_ && limited.contains(row.id));
    }

    for (Place* place : std::as_const(places_)) {
        QList<Place::Speaker> here;
        bool markedHere = false;
        for (const QVariant& item : speakers) {
            const QVariantMap speaker = item.toMap();
            if (speaker.value(QStringLiteral("place")).toString() != place->place())
                continue;
            here.append({ speaker.value(QStringLiteral("id")).toString(),
                speaker.value(QStringLiteral("emoji")).toString() });
            markedHere |= marked.contains(here.last().id);
        }
        place->setSpeakers(here, marked);
        place->setChecked(markedHere);
        place->setEnabled(!calibrating);
    }

    const bool guests = speakers.size() > 1;
    rowsBox_->setVisible(guests);
    networkBox_->setVisible(guests);
    loads_->setVisible(speakers.size() > 2); // a single one's is the total
    if (calibrationBox_)
        calibrationBox_->setVisible(guests);
    if (syncCheckBox_)
        syncCheckBox_->setVisible(guests);
    refreshNetwork();
    if (!sameRows)
        emit rowsChanged();
}

void SpeakerRoom::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if (microphones_)
        remote_.refreshMicrophones();
}

QWidget* SpeakerRoom::makeNetwork()
{
    networkBox_ = new QWidget(this);
    auto* layout = new QVBoxLayout(networkBox_);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(Theme::Spacing::space1);
    auto* row = new QHBoxLayout;
    row->setSpacing(Theme::Spacing::space3);
    auto* name = new QLabel(tr("Network"), networkBox_);
    name->setFont(Theme::font(Theme::TextStyle::Caption));
    name->setProperty("hint", true);
    row->addWidget(name);
    network_ = new QProgressBar(networkBox_);
    network_->setObjectName(QStringLiteral("speakerNetworkMeter"));
    network_->setAccessibleName(tr("Network"));
    network_->setRange(0, 100);
    network_->setTextVisible(false);
    network_->setProperty("themed", true); // see StyleSheet.cpp's progressBarBlock()
    network_->setProperty("meter", true);
    network_->setProperty("level", true); // the accent is too close to the red
    network_->setFixedHeight(Theme::Metrics::meterHeight);
    row->addWidget(network_, 1);
    networkText_ = new QLabel(networkBox_);
    networkText_->setObjectName(QStringLiteral("speakerNetworkText"));
    networkText_->setFont(Theme::font(Theme::TextStyle::Caption));
    row->addWidget(networkText_);
    layout->addLayout(row);
    loads_ = new QLabel(networkBox_);
    loads_->setObjectName(QStringLiteral("speakerLoads"));
    loads_->setFont(Theme::font(Theme::TextStyle::Caption));
    loads_->setTextFormat(Qt::RichText);
    loads_->setWordWrap(true);
    layout->addWidget(loads_);
    Theme::followTheme(this, [this]() { refreshNetwork(); });
    return networkBox_;
}

void SpeakerRoom::refreshNetwork()
{
    // Not in a style sheet: the text changes its color with what it says.
    const auto colored = [](const QString& text, bool strained) {
        const QColor color = strained ? Theme::palette().danger : Theme::palette().inkSecondary;
        return QStringLiteral("<span style=\"color:%1\">%2</span>").arg(color.name(), text.toHtmlEscaped());
    };
    const QString unknown = QStringLiteral("–");
    const QVariantMap total = remote_.speakerNetwork();
    // One speaker's trouble shows on that one alone.
    const bool overloaded = total.value(QStringLiteral("overloaded")).toBool();
    network_->setValue(total.value(QStringLiteral("percent")).toInt());
    if (network_->property("nearlyFull").toBool() != overloaded) {
        network_->setProperty("nearlyFull", overloaded);
        network_->setProperty("level", !overloaded);
        network_->style()->unpolish(network_);
        network_->style()->polish(network_);
    }
    networkText_->setText(colored(total.value(QStringLiteral("text"), unknown).toString(), overloaded));

    QStringList each;
    const QVariantMap loads = remote_.speakerLoads();
    const QVariantList speakers = remote_.speakers();
    for (const QVariant& item : speakers) {
        const QVariantMap speaker = item.toMap();
        if (speaker.value(QStringLiteral("own")).toBool())
            continue;
        const QVariantMap load = loads.value(speaker.value(QStringLiteral("id")).toString()).toMap();
        each.append(speaker.value(QStringLiteral("emoji")).toString() + QStringLiteral("&nbsp;")
            + colored(load.value(QStringLiteral("text"), unknown).toString(),
                load.value(QStringLiteral("strained")).toBool()));
    }
    loads_->setText(each.join(QStringLiteral(" &nbsp; ")));
    if (hint_)
        updateHint();
}

QProgressBar* SpeakerRoom::makeLevel(QWidget* parent)
{
    auto* level = new QProgressBar(parent);
    level->setAccessibleName(tr("Microphone"));
    level->setRange(0, 1000);
    level->setTextVisible(false);
    level->setProperty("themed", true);
    level->setProperty("meter", true);
    level->setProperty("level", true);
    level->setFixedHeight(Theme::Metrics::meterHeight);
    return level;
}

QWidget* SpeakerRoom::makeCalibration()
{
    calibrationBox_ = new QWidget(this);
    auto* row = new QHBoxLayout(calibrationBox_);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(Theme::Spacing::space2);
    calibrate_ = new QPushButton(calibrationBox_);
    calibrate_->setObjectName(QStringLiteral("speakerCalibrate"));
    calibrate_->setProperty("variant", "secondary");
    calibrate_->setFont(Theme::font(Theme::TextStyle::Button));
    connect(calibrate_, &QPushButton::clicked, this, [this]() {
        if (remote_.calibration().value(QStringLiteral("state")) == QLatin1String("running")) {
            remote_.cancelCalibration();
            return;
        }
        // An attempt that doesn't even start has something to say too.
        calibrationSeen_ = true;
        remote_.startCalibration();
        refreshCalibration();
    });
    row->addWidget(calibrate_);
    microphones_ = new QComboBox(calibrationBox_);
    microphones_->setObjectName(QStringLiteral("speakerMicrophone"));
    microphones_->setAccessibleName(tr("Microphone"));
    microphones_->setFont(Theme::font(Theme::TextStyle::Body));
    microphones_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    microphones_->setMinimumContentsLength(12);
    connect(microphones_, &QComboBox::activated, this,
        [this](int index) { remote_.setMicrophone(microphones_->itemData(index).toString()); });
    connect(&remote_, &ViewModel::RemoteControl::microphonesChanged, this, &SpeakerRoom::refreshMicrophones);
    connect(&remote_, &ViewModel::RemoteControl::microphoneChanged, this, &SpeakerRoom::refreshMicrophones);
    row->addWidget(microphones_, 1);
    progress_ = new QProgressBar(calibrationBox_);
    progress_->setRange(0, 1000);
    progress_->setTextVisible(false);
    progress_->setProperty("themed", true); // see StyleSheet.cpp's progressBarBlock()
    progress_->setProperty("meter", true);
    progress_->setFixedHeight(Theme::Metrics::meterHeight);
    // What the microphone hears, above how far it has got.
    levelBox_ = new QWidget(calibrationBox_);
    auto* levelRow = new QHBoxLayout(levelBox_);
    levelRow->setContentsMargins(0, 0, 0, 0);
    levelRow->setSpacing(Theme::Spacing::space1);
    auto* microphone = new QLabel(levelBox_);
    microphone->setPixmap(Theme::icon(QStringLiteral("mic"), Theme::IconColor::InkSecondary, 16).pixmap(16, 16));
    levelRow->addWidget(microphone);
    level_ = makeLevel(levelBox_);
    level_->setObjectName(QStringLiteral("speakerMicrophoneLevel"));
    levelRow->addWidget(level_, 1);
    auto* bars = new QVBoxLayout;
    bars->setSpacing(Theme::Spacing::space1);
    bars->addWidget(levelBox_);
    bars->addWidget(progress_);
    row->addLayout(bars, 1);
    connect(&remote_, &ViewModel::RemoteControl::calibrationChanged, this, &SpeakerRoom::refreshCalibration);
    connect(&remote_, &ViewModel::RemoteControl::calibrationHintChanged, this, &SpeakerRoom::updateHint);
    refreshMicrophones();
    refreshCalibration();
    return calibrationBox_;
}

QWidget* SpeakerRoom::makeSyncCheck()
{
    syncCheckBox_ = new QWidget(this);
    auto* layout = new QVBoxLayout(syncCheckBox_);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(Theme::Spacing::space1);
    syncCheck_ = new QCheckBox(tr("Keep in step by the microphone while the music plays"), syncCheckBox_);
    syncCheck_->setObjectName(QStringLiteral("speakerSyncCheck"));
    syncCheck_->setFont(Theme::font(Theme::TextStyle::Body));
    syncCheck_->setToolTip(tr("Once a minute the microphone listens for a sound hidden under the music and corrects "
                              "those that drifted apart. The volume stays as it is, and nothing recorded leaves this "
                              "device."));
    connect(syncCheck_, &QCheckBox::toggled, &remote_, &ViewModel::RemoteControl::setSyncCheck);
    // The microphone beside it while it's on, with what it hears.
    listeningBox_ = new QWidget(syncCheckBox_);
    listeningBox_->setObjectName(QStringLiteral("speakerListening"));
    auto* listening = new QHBoxLayout(listeningBox_);
    listening->setContentsMargins(0, 0, 0, 0);
    listening->setSpacing(Theme::Spacing::space1);
    listeningIcon_ = new QLabel(listeningBox_);
    listening->addWidget(listeningIcon_);
    listeningLevel_ = makeLevel(listeningBox_);
    listeningLevel_->setFixedWidth(64);
    listening->addWidget(listeningLevel_);
    auto policy = listeningBox_->sizePolicy();
    policy.setRetainSizeWhenHidden(true);
    listeningBox_->setSizePolicy(policy);
    auto* row = new QHBoxLayout;
    row->setSpacing(Theme::Spacing::space2);
    row->addWidget(syncCheck_, 1);
    row->addWidget(listeningBox_);
    layout->addLayout(row);
    connect(&remote_, &ViewModel::RemoteControl::microphoneUseChanged, this, &SpeakerRoom::refreshListening);
    connect(&remote_, &ViewModel::RemoteControl::syncCheckLevelChanged, this,
        [this]() { listeningLevel_->setValue(qRound(remote_.syncCheckLevel() * 1000)); });
    refreshListening();
    syncCheckHint_ = new QLabel(syncCheckBox_);
    syncCheckHint_->setObjectName(QStringLiteral("speakerSyncCheckHint"));
    syncCheckHint_->setFont(Theme::font(Theme::TextStyle::Caption));
    syncCheckHint_->setProperty("hint", true);
    syncCheckHint_->setWordWrap(true);
    // Its line is kept, for the popup not to change its size with it.
    syncCheckHint_->setMinimumHeight(syncCheckHint_->fontMetrics().lineSpacing());
    layout->addWidget(syncCheckHint_);
    connect(&remote_, &ViewModel::RemoteControl::syncCheckChanged, this, &SpeakerRoom::refreshSyncCheck);
    connect(&remote_, &ViewModel::RemoteControl::syncCheckHintChanged, this, &SpeakerRoom::refreshSyncCheck);
    refreshSyncCheck();
    return syncCheckBox_;
}

void SpeakerRoom::refreshListening()
{
    const QString use = remote_.microphoneUse();
    // The calibration has a meter of its own.
    const bool calibrating = remote_.calibration().value(QStringLiteral("state")) == QLatin1String("running");
    listeningBox_->setVisible(!use.isEmpty() && !calibrating);
    const auto color = use == QLatin1String("listening") ? Theme::IconColor::Accent : Theme::IconColor::InkSecondary;
    listeningIcon_->setPixmap(Theme::icon(QStringLiteral("mic"), color, 16).pixmap(16, 16));
    listeningLevel_->setValue(qRound(remote_.syncCheckLevel() * 1000));
    listeningBox_->setToolTip(remote_.microphoneUseText());
}

void SpeakerRoom::refreshSyncCheck()
{
    syncCheck_->setChecked(remote_.syncCheck());
    syncCheckHint_->setText(remote_.syncCheckHint());
}

void SpeakerRoom::refreshMicrophones()
{
    if (!microphones_)
        return;
    const QSignalBlocker block(microphones_);
    microphones_->clear();
    microphones_->addItem(tr("System default"), QString());
    const QVariantList microphones = remote_.microphones();
    for (const QVariant& item : microphones) {
        const QVariantMap microphone = item.toMap();
        microphones_->addItem(
            microphone.value(QStringLiteral("name")).toString(), microphone.value(QStringLiteral("id")));
    }
    microphones_->setCurrentIndex(qMax(0, microphones_->findData(remote_.microphone())));
}

void SpeakerRoom::refreshCalibration()
{
    const QVariantMap calibration = remote_.calibration();
    const bool running = calibration.value(QStringLiteral("state")) == QLatin1String("running");
    calibrationSeen_ |= running;
    calibrate_->setText(running ? tr("Cancel") : tr("Adjust by microphone"));
    progress_->setVisible(running);
    levelBox_->setVisible(running);
    level_->setValue(qRound(calibration.value(QStringLiteral("level")).toDouble() * 1000));
    progress_->setValue(qRound(calibration.value(QStringLiteral("progress")).toDouble() * 1000));
    if (microphones_)
        microphones_->setVisible(!running);
    if (hint_)
        refresh();
}

void SpeakerRoom::updateHint()
{
    const QString calibrated = calibrationSeen_ ? remote_.calibrationHint() : QString();
    if (remote_.speakers().size() < 2)
        hint_->setText(tr("No speakers yet. Open the remote on another device, then its player, and tap the speaker icon "
                          "at the top."));
    else if (!calibrated.isEmpty())
        hint_->setText(calibrated);
    else if (const QString network = remote_.speakerNetwork().value(QStringLiteral("hint")).toString();
        !network.isEmpty())
        hint_->setText(network);
    else if (chosen_.isEmpty())
        hint_->setText(tr("The others keep in step with this device. If its own sound is heard late, as with a Bluetooth "
                          "speaker, move towards the minus."));
    else
        hint_->setText(tr("If this speaker is heard late, move towards the minus until the echo is gone. Bluetooth "
                          "speakers need it."));
}

} // namespace Ui

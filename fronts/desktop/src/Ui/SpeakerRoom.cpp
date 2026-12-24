#include "SpeakerRoom.h"

#include <QAbstractButton>
#include <QApplication>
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
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <optional>

#include "CalibrationSignal.h"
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
constexpr int kMaxWidth = 440;
// A correction is sent once the number has settled: each one makes the
// speaker start anew.
constexpr int kOffsetSettleMs = 300;

QFont emojiFont()
{
    QFont font = Theme::font(Theme::TextStyle::Body);
    font.setPixelSize(kEmojiPixels);
    return font;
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
    void setSpeakers(const QList<Speaker>& speakers, const QString& chosen)
    {
        speakers_ = speakers;
        chosen_ = chosen;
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
            if (speakers_[i].id == chosen_ && speakers_.size() > 1) {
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
    QString chosen_;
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

    void setSignal(std::optional<double> db)
    {
        if (db_ == db)
            return;
        db_ = db;
        const QString text = !db ? QString()
            : *db > 0            ? tr("Signal over the noise: %1 dB").arg(qRound(*db))
                                 : tr("Not heard over the noise");
        setToolTip(text);
        setAccessibleName(text);
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        if (!db_)
            return;
        constexpr double good = WebRemote::CalibrationSignal::goodSignalDb;
        const double swing = std::clamp(*db_ / (good + 8), 0.0, 1.0);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(*db_ >= good ? Theme::palette().success : Theme::palette().danger);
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
    std::optional<double> db_;
};

SpeakerRoom::SpeakerRoom(ViewModel::RemoteControl& remote, QWidget* parent, Where where)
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
    rowsLayout_->setColumnStretch(1, 1);
    const auto addHeading = [this](const QString& text, int column) {
        auto* label = new QLabel(text, rowsBox_);
        label->setFont(Theme::font(Theme::TextStyle::Caption));
        label->setProperty("hint", true);
        rowsLayout_->addWidget(label, 0, column);
    };
    addHeading(tr("Volume"), 1);
    addHeading(tr("Correction"), 2);
    layout->addWidget(rowsBox_);

    if (remote_.calibrationAvailable())
        layout->addWidget(makeCalibration(where));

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
        for (QWidget* widget : std::initializer_list<QWidget*> { row.who, row.volume, row.offset, row.signal, row.stop }) {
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

        row.volume
            = new ThemedSlider(ThemedSlider::Scheme::Neutral, ThemedSlider::HandleVisibility::Always, rowsBox_);
        row.volume->setObjectName(QStringLiteral("speakerVolume"));
        row.volume->setAccessibleName(tr("Volume"));
        row.volume->setRange(0, 100);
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
        QSpinBox* offset = row.offset;
        auto* settled = new Timing::Debounce(
            kOffsetSettleMs, [this, id, offset]() { remote_.setSpeakerOffset(id, offset->value()); }, offset);
        row.offsetSettled = settled;
        connect(offset, &QSpinBox::valueChanged, settled, [settled]() { settled->trigger(); });

        if (!own) {
            row.stop = new QPushButton(rowsBox_);
            row.stop->setObjectName(QStringLiteral("speakerStop"));
            row.stop->setProperty("variant", "icon");
            row.stop->setIcon(Theme::icon(QStringLiteral("close"), Theme::IconColor::InkSecondary, 16));
            row.stop->setToolTip(tr("Stop"));
            row.stop->setAccessibleName(tr("Stop"));
            connect(row.stop, &QPushButton::clicked, this, [this, id]() { remote_.stopSpeaker(id); });
            rowsLayout_->addWidget(row.stop, line, 4);
        }
        rowsLayout_->addWidget(row.who, line, 0, Qt::AlignLeft | Qt::AlignVCenter);
        rowsLayout_->addWidget(row.volume, line, 1);
        rowsLayout_->addWidget(row.offset, line, 2);
        if (calibrationBox_) {
            row.signal = new SignalWave(rowsBox_);
            rowsLayout_->addWidget(row.signal, line, 3, Qt::AlignVCenter);
        }
        for (QWidget* widget : std::initializer_list<QWidget*> { row.who, row.volume, row.offset, row.signal, row.stop }) {
            if (widget)
                widget->show();
        }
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
    for (int i = 0; i < speakers.size(); ++i) {
        const QVariantMap speaker = speakers[i].toMap();
        const Row& row = rows_[i];
        if (!speaker.value(QStringLiteral("own")).toBool())
            row.who->setText(speaker.value(QStringLiteral("emoji")).toString());
        row.who->setChecked(row.id == chosen_);
        if (!row.volume->isSliderDown()) {
            const QSignalBlocker block(row.volume);
            row.volume->setValue(speaker.value(QStringLiteral("volume")).toInt());
        }
        if (!row.offsetSettled->isPending()) {
            const QSignalBlocker block(row.offset);
            row.offset->setValue(qRound(speaker.value(QStringLiteral("offsetMs")).toDouble()));
        }
        row.volume->setEnabled(!calibrating);
        row.offset->setEnabled(!calibrating);
        if (row.signal) {
            const auto signal = measured.constFind(row.id);
            row.signal->setSignal(
                calibrationSeen_ && signal != measured.cend() ? std::optional(signal->toDouble()) : std::nullopt);
        }
    }

    for (Place* place : std::as_const(places_)) {
        QList<Place::Speaker> here;
        bool chosenHere = false;
        for (const QVariant& item : speakers) {
            const QVariantMap speaker = item.toMap();
            if (speaker.value(QStringLiteral("place")).toString() != place->place())
                continue;
            here.append({ speaker.value(QStringLiteral("id")).toString(),
                speaker.value(QStringLiteral("emoji")).toString() });
            chosenHere |= here.last().id == chosen_;
        }
        place->setSpeakers(here, chosen_);
        place->setChecked(chosenHere);
        place->setEnabled(!calibrating);
    }

    const bool guests = speakers.size() > 1;
    rowsBox_->setVisible(guests);
    if (calibrationBox_)
        calibrationBox_->setVisible(guests);
    updateHint();
    if (!sameRows)
        emit rowsChanged();
}

void SpeakerRoom::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if (microphones_)
        remote_.refreshMicrophones();
}

QWidget* SpeakerRoom::makeCalibration(Where where)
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
        if (remote_.calibration().value(QStringLiteral("state")) == QLatin1String("running"))
            remote_.cancelCalibration();
        else
            remote_.startCalibration();
    });
    row->addWidget(calibrate_);
    if (where == Where::Page) {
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
    }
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
    level_ = new QProgressBar(levelBox_);
    level_->setObjectName(QStringLiteral("speakerMicrophoneLevel"));
    level_->setAccessibleName(tr("Microphone"));
    level_->setRange(0, 1000);
    level_->setTextVisible(false);
    level_->setProperty("themed", true);
    level_->setProperty("meter", true);
    level_->setProperty("level", true);
    level_->setFixedHeight(Theme::Metrics::meterHeight);
    levelRow->addWidget(level_, 1);
    auto* bars = new QVBoxLayout;
    bars->setSpacing(Theme::Spacing::space1);
    bars->addWidget(levelBox_);
    bars->addWidget(progress_);
    row->addLayout(bars, 1);
    if (where == Where::InPopup)
        row->addStretch();
    connect(&remote_, &ViewModel::RemoteControl::calibrationChanged, this, &SpeakerRoom::refreshCalibration);
    refreshMicrophones();
    refreshCalibration();
    return calibrationBox_;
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
    const QVariantList speakers = remote_.speakers();
    const QVariantMap calibration = remote_.calibration();
    const QString state = calibrationSeen_ ? calibration.value(QStringLiteral("state")).toString() : QString();
    const QString error = calibration.value(QStringLiteral("error")).toString();
    const auto named = [&](const QString& key) {
        QStringList names;
        const QStringList ids = calibration.value(key).toStringList();
        for (const QVariant& item : speakers) {
            const QVariantMap speaker = item.toMap();
            if (ids.contains(speaker.value(QStringLiteral("id")).toString()))
                names.append(speaker.value(QStringLiteral("own")).toBool()
                        ? tr("This device")
                        : speaker.value(QStringLiteral("emoji")).toString());
        }
        return names.join(QStringLiteral(", "));
    };
    // Those of them the noise got in the way of.
    const auto noisy = [&](const QString& key) {
        const QVariantMap measured = calibration.value(QStringLiteral("signals")).toMap();
        const QStringList ids = calibration.value(key).toStringList();
        return std::any_of(ids.cbegin(), ids.cend(), [&](const QString& id) {
            return measured.value(id).toDouble() < WebRemote::CalibrationSignal::goodSignalDb;
        });
    };
    const auto tooNoisy = [&](const QString& key) {
        return tr("Too much noise to measure this one: %1. Make it quieter around, turn it up or bring the microphone "
                  "closer, and adjust again.")
            .arg(named(key));
    };
    if (speakers.size() < 2)
        hint_->setText(tr("No speakers yet. Open the remote on another device, then its player, and tap the speaker icon "
                          "at the top."));
    else if ((state == QLatin1String("running") || error == QLatin1String("not_heard"))
        && calibration.value(QStringLiteral("silent")).toBool())
        hint_->setText(tr("Nothing at all comes from the microphone. Check that it's on and not muted, or choose "
                          "another one in Settings, Web remote."));
    else if (state == QLatin1String("running"))
        hint_->setText(tr("Keep the microphone where you listen, and quiet around. Each speaker chirps in turn."));
    else if (state == QLatin1String("done") && !named(QStringLiteral("quiet")).isEmpty())
        hint_->setText(tr("Adjusted, but this one is too quiet: %1. Turn up its own volume and adjust again.")
                .arg(named(QStringLiteral("quiet"))));
    else if (state == QLatin1String("done") && calibration.value(QStringLiteral("loud")).toBool())
        hint_->setText(tr("The delays are adjusted. For the volumes the sound was too loud for the microphone: turn it "
                          "down or move the microphone away, and adjust again."));
    else if (state == QLatin1String("done") && noisy(QStringLiteral("uneven")))
        hint_->setText(tooNoisy(QStringLiteral("uneven")));
    else if (state == QLatin1String("done") && !named(QStringLiteral("uneven")).isEmpty())
        hint_->setText(tr("The delays are adjusted, but the loudness of this one kept changing: %1. Keep quiet and "
                          "adjust again, or set its volume by hand.")
                .arg(named(QStringLiteral("uneven"))));
    else if (state == QLatin1String("done"))
        hint_->setText(tr("Adjusted: all the speakers are heard together and equally loud where the microphone is."));
    else if (state == QLatin1String("failed") && error == QLatin1String("no_track"))
        hint_->setText(tr("Play something first: the chirps sound in place of the music."));
    else if (state == QLatin1String("failed") && error == QLatin1String("no_microphone"))
        hint_->setText(tr("No microphone found."));
    else if (state == QLatin1String("failed") && error == QLatin1String("microphone_denied"))
        hint_->setText(tr("The system doesn't let CloudMus use the microphone."));
    else if (state == QLatin1String("failed") && error == QLatin1String("not_heard"))
        hint_->setText(tr("Not heard: %1. Turn it up or bring the microphone closer, and try again.").arg(named(QStringLiteral("speakers"))));
    else if (state == QLatin1String("failed") && error == QLatin1String("unsteady") && noisy(QStringLiteral("speakers")))
        hint_->setText(tooNoisy(QStringLiteral("speakers")));
    else if (state == QLatin1String("failed") && error == QLatin1String("unsteady"))
        hint_->setText(tr("The delay keeps changing: %1. Try again, or set the correction by hand.").arg(named(QStringLiteral("speakers"))));
    else if (state == QLatin1String("failed") && error == QLatin1String("interrupted"))
        hint_->setText(tr("Interrupted: nothing was changed."));
    else if (chosen_.isEmpty())
        hint_->setText(tr("The others keep in step with this device. If its own sound is heard late, as with a Bluetooth "
                          "speaker, move towards the minus."));
    else
        hint_->setText(tr("If this speaker is heard late, move towards the minus until the echo is gone. Bluetooth "
                          "speakers need it."));
}

} // namespace Ui

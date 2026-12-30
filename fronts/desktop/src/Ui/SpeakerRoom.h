#pragma once

#include <QList>
#include <QString>
#include <QVariantMap>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QGridLayout;
class QLabel;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QVariantAnimation;

namespace Timing {
class Debounce;
}

namespace ViewModel {
class RemoteControl;
}

namespace Ui {

class ThemedSlider;

// Who plays what in the room (docs/web-remote.md, "Guest speakers"): the
// room's nine places with this device and the guests in them, and under it a
// row for each with its volume and its correction in time, so that all are
// adjusted side by side. A speaker is dragged to its place, or pressed (there
// or in its row) and then the place.
class SpeakerRoom : public QWidget {
    Q_OBJECT

public:
    explicit SpeakerRoom(ViewModel::RemoteControl& remote, QWidget* parent = nullptr);
    ~SpeakerRoom() override;

signals:
    // Somebody came or left: its height is another one.
    void rowsChanged();

protected:
    void showEvent(QShowEvent* event) override;

private:
    class Place;
    class SignalWave;
    // One speaker's controls.
    struct Row {
        QString id; // a guest's; empty: this device
        QPushButton* who = nullptr;
        ThemedSlider* volume = nullptr;
        QSpinBox* offset = nullptr;
        // They move to what the calibration tries.
        QVariantAnimation* volumeGlide = nullptr;
        QVariantAnimation* offsetGlide = nullptr;
        Timing::Debounce* offsetSettled = nullptr;
        SignalWave* signal = nullptr;
        QLabel* limited = nullptr;
        QPushButton* reset = nullptr; // the correction, to zero
        QPushButton* test = nullptr;
    };

    void refresh();
    void rebuildRows(const QVariantList& speakers);
    void choose(const QString& id);
    // While a speaker is dragged over the places; its glyph goes along.
    void dragTo(const QString& id, const QPoint& pos);
    void drop(const QString& id, const QPoint& pos);
    Place* placeAt(const QPoint& pos) const;

    // How busy the network is with the sound: the worst of the guests on the
    // bar, each one's under it.
    QWidget* makeNetwork();
    void refreshNetwork();
    void refreshCalibration();
    void refreshMicrophones();
    QWidget* makeCalibration();
    // What the microphone hears, on a bar.
    QProgressBar* makeLevel(QWidget* parent);
    QWidget* makeSyncCheck();
    void refreshSyncCheck();
    void refreshListening();
    // What the line at the bottom says: the calibration's outcome or how to
    // go about the corrections.
    void updateHint();

    ViewModel::RemoteControl& remote_;
    QString chosen_; // a guest's id; empty: this device
    QList<Place*> places_;
    QLabel* dragged_ = nullptr;
    QWidget* rowsBox_ = nullptr;
    QGridLayout* rowsLayout_ = nullptr;
    QList<Row> rows_;
    QWidget* networkBox_ = nullptr;
    QProgressBar* network_ = nullptr;
    QLabel* networkText_ = nullptr;
    QLabel* loads_ = nullptr;
    QWidget* calibrationBox_ = nullptr; // null: no microphone here
    QPushButton* calibrate_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QWidget* levelBox_ = nullptr;
    QProgressBar* level_ = nullptr;
    QComboBox* microphones_ = nullptr;
    QWidget* syncCheckBox_ = nullptr;
    QCheckBox* syncCheck_ = nullptr;
    QWidget* listeningBox_ = nullptr;
    QLabel* listeningIcon_ = nullptr;
    QProgressBar* listeningLevel_ = nullptr;
    QLabel* syncCheckHint_ = nullptr;
    QLabel* hint_ = nullptr;
    // One has run since this is up: its outcome is worth telling.
    bool calibrationSeen_ = false;
};

} // namespace Ui

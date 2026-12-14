#pragma once

#include <QLoggingCategory>
#include <QObject>
Q_DECLARE_LOGGING_CATEGORY(lcSystemPowerSaver)

#ifdef Q_OS_WIN
#include <QAbstractNativeEventFilter>
#endif
#ifdef Q_OS_LINUX
#include <QStringList>
#include <QVariant>
#endif

namespace Integration {

// Whether the operating system is in its own power saving mode, which the
// battery saver's "Auto" mode follows. Every desktop platform has its own
// source: power-profiles-daemon or tuned-ppd over D-Bus on Linux, Windows'
// power setting notifications for "battery saver" and "energy saver", and
// macOS' Low Power Mode. The mode is the OS's, not this app's: a front only
// reads it and decides what to slow down.
// clang-format off
class SystemPowerSaver : public QObject
#ifdef Q_OS_WIN
    , public QAbstractNativeEventFilter
#endif
{
    // clang-format on
    Q_OBJECT

public:
    explicit SystemPowerSaver(QObject* parent = nullptr);
    ~SystemPowerSaver() override;

    // The one instance everything shares: one watch, and on Windows one
    // message-only window.
    static SystemPowerSaver& instance();

    // The OS is in its power saving mode right now.
    bool saving() const { return saving_; }

    // The OS reports its power saving mode at all. When it doesn't, saving()
    // stays false; a front should then say so instead of pretending it is off.
    bool supported() const { return supported_; }

#ifdef Q_OS_WIN
    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override;
#endif

signals:
    void changed();

private:
    void set(bool saving);

#ifdef Q_OS_LINUX
private slots:
    // PropertiesChanged from org.freedesktop.DBus.Properties on the profile
    // service's object.
    void onPropertiesChanged(const QString& interface, const QVariantMap& changed, const QStringList& invalidated);

private:
    void read();
    QString service_;
    QString path_;
    QString interface_;
#endif

    bool saving_ = false;
    bool supported_ = false;

#ifdef Q_OS_WIN
    void* window_ = nullptr; // the message-only HWND
    void* batteryNotification_ = nullptr; // the HPOWERNOTIFY registrations
    void* energyNotification_ = nullptr;
    // Either one on means the system is saving power.
    bool batterySaver_ = false;
    bool energySaver_ = false;
#endif
};

} // namespace Integration

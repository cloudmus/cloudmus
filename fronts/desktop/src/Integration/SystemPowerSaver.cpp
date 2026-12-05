#include "SystemPowerSaver.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QLoggingCategory>

Q_LOGGING_CATEGORY(lcSystemPowerSaver, "cloudmus.integration.powersaver")

namespace Integration {

namespace {

const QString kPropertiesInterface = QStringLiteral("org.freedesktop.DBus.Properties");
const QString kProperty = QStringLiteral("ActiveProfile");
const QString kSaverProfile = QStringLiteral("power-saver");

struct ProfileService {
    QString service;
    QString path;
    QString interface;
};

// power-profiles-daemon and tuned-ppd answer to the UPower name now; releases
// before the rename only have the old net.hadess one, where the interface is
// net.hadess too. The property is the same on both.
const ProfileService kServices[] = {
    { QStringLiteral("org.freedesktop.UPower.PowerProfiles"), QStringLiteral("/org/freedesktop/UPower/PowerProfiles"),
        QStringLiteral("org.freedesktop.UPower.PowerProfiles") },
    { QStringLiteral("net.hadess.PowerProfiles"), QStringLiteral("/net/hadess/PowerProfiles"),
        QStringLiteral("net.hadess.PowerProfiles") },
};

} // namespace

SystemPowerSaver::SystemPowerSaver(QObject* parent)
    : QObject(parent)
{
    QDBusConnection bus = QDBusConnection::systemBus();
    QDBusConnectionInterface* iface = bus.interface();
    if (!bus.isConnected() || iface == nullptr) {
        qCDebug(lcSystemPowerSaver) << "No system bus; the system's power saving mode is unknown";
        return;
    }

    for (const ProfileService& profile : kServices) {
        if (!iface->isServiceRegistered(profile.service).value())
            continue;
        supported_ = true;
        service_ = profile.service;
        path_ = profile.path;
        interface_ = profile.interface;
        // The property has no change signal of its own; PropertiesChanged on
        // the object is all there is.
        bus.connect(service_, path_, kPropertiesInterface, QStringLiteral("PropertiesChanged"), this,
            SLOT(onPropertiesChanged(QString, QVariantMap, QStringList)));
        read();
        qCDebug(lcSystemPowerSaver) << "Watching" << service_;
        return;
    }

    // A machine without a power profile daemon (a desktop with the profile
    // fixed to balanced): nothing to follow, and no error either.
    qCDebug(lcSystemPowerSaver) << "No power profiles service; the system's power saving mode is unknown";
}

SystemPowerSaver::~SystemPowerSaver() = default;

SystemPowerSaver& SystemPowerSaver::instance()
{
    static SystemPowerSaver instance;
    return instance;
}

void SystemPowerSaver::read()
{
    QDBusMessage call = QDBusMessage::createMethodCall(service_, path_, kPropertiesInterface, QStringLiteral("Get"));
    call << interface_ << kProperty;
    auto* watcher = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher* done) {
        done->deleteLater();
        const QDBusPendingReply<QDBusVariant> reply = *done;
        if (reply.isError()) {
            qCDebug(lcSystemPowerSaver) << "ActiveProfile:" << reply.error().message();
            return;
        }
        set(reply.value().variant().toString() == kSaverProfile);
    });
}

void SystemPowerSaver::onPropertiesChanged(
    const QString& interface, const QVariantMap& changed, const QStringList& invalidated)
{
    if (interface != interface_)
        return;
    const auto it = changed.constFind(kProperty);
    if (it == changed.constEnd()) {
        // Invalidated without a new value: ask for it again.
        if (invalidated.contains(kProperty))
            read();
        return;
    }
    QVariant value = it.value();
    // As with the portal, the value can arrive wrapped in a variant.
    if (value.canConvert<QDBusVariant>())
        value = value.value<QDBusVariant>().variant();
    set(value.toString() == kSaverProfile);
}

void SystemPowerSaver::set(bool saving)
{
    if (saving == saving_)
        return;
    saving_ = saving;
    qCDebug(lcSystemPowerSaver) << "Power saving mode:" << (saving ? "on" : "off");
    emit changed();
}

} // namespace Integration

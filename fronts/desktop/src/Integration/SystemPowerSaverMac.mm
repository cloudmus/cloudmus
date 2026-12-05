#include "SystemPowerSaver.h"

#include <QLoggingCategory>
#include <QMetaObject>

#import <Foundation/Foundation.h>

Q_LOGGING_CATEGORY(lcSystemPowerSaver, "cloudmus.integration.powersaver")

namespace Integration {

namespace {

    // The notification center retains the block until the observer is removed.
    id gObserver = nil;

} // namespace

SystemPowerSaver::SystemPowerSaver(QObject* parent)
    : QObject(parent)
{
    // Low Power Mode arrived in macOS 12; older systems can't report it, so
    // the mode stays unsupported rather than pretending it's off.
    if (@available(macOS 12.0, *)) {
        supported_ = true;
        saving_ = NSProcessInfo.processInfo.lowPowerModeEnabled;

        SystemPowerSaver* saver = this;
        gObserver = [NSNotificationCenter.defaultCenter addObserverForName:NSProcessInfoPowerStateDidChangeNotification
                                                                    object:nil
                                                                     queue:nil
                                                                usingBlock:^(NSNotification*) {
                                                                    // Delivered on an arbitrary thread: read
                                                                    // the state there, apply it on ours.
                                                                    const bool saving
                                                                        = NSProcessInfo.processInfo.lowPowerModeEnabled;
                                                                    QMetaObject::invokeMethod(
                                                                        saver, [saver, saving] { saver->set(saving); },
                                                                        Qt::QueuedConnection);
                                                                }];
    }
}

SystemPowerSaver::~SystemPowerSaver()
{
    if (gObserver != nil) {
        [NSNotificationCenter.defaultCenter removeObserver:gObserver];
        gObserver = nil;
    }
}

SystemPowerSaver& SystemPowerSaver::instance()
{
    static SystemPowerSaver instance;
    return instance;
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

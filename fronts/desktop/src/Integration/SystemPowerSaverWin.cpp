#include "SystemPowerSaver.h"

#include <QCoreApplication>
#include <QLoggingCategory>

#include <cstring>

#include <windows.h>

Q_LOGGING_CATEGORY(lcSystemPowerSaver, "cloudmus.integration.powersaver")

namespace Integration {

namespace {

constexpr wchar_t kWindowClass[] = L"CloudMusSystemPowerSaver";
constexpr UINT kPowerSettingChanged = WM_APP + 1;

// Windows has two settings, each blind to the other: "battery saver", which
// needs a battery (Windows 10 and early 11), and "energy saver" (Windows 11
// 24H2 on), which also runs on mains and leaves the older one off. MinGW
// doesn't declare them all, and only the values matter, so they are spelled
// out here.
const GUID kPowerSavingStatus = { 0xe00958c0, 0xc213, 0x4ace, { 0xac, 0x77, 0xfe, 0xcc, 0xed, 0x2e, 0xee, 0xa5 } };
// GUID_ENERGY_SAVER_STATUS. It looks like a documentation placeholder, but
// it is the value Microsoft publishes.
const GUID kEnergySaverStatus = { 0x550e8400, 0xe29b, 0x41d4, { 0xa7, 0x16, 0x44, 0x66, 0x55, 0x44, 0x00, 0x00 } };

enum Source : WPARAM {
    BatterySaver,
    EnergySaver
};

LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_POWERBROADCAST && wParam == PBT_POWERSETTINGCHANGE && lParam != 0) {
        const auto* setting = reinterpret_cast<const POWERBROADCAST_SETTING*>(lParam);
        const bool energy = IsEqualGUID(setting->PowerSetting, kEnergySaverStatus);
        if (energy || IsEqualGUID(setting->PowerSetting, kPowerSavingStatus)) {
            // A DWORD for both: 0 is off. Energy saver has two "on" levels.
            DWORD value = 0;
            if (setting->DataLength >= sizeof(value))
                std::memcpy(&value, setting->Data, sizeof(value));
            // Power broadcasts can be sent rather than posted, and messages
            // sent to the window bypass the event dispatcher's filters:
            // re-post the value as one the filter does see.
            PostMessageW(hwnd, kPowerSettingChanged, energy ? EnergySaver : BatterySaver, value);
            return TRUE;
        }
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

} // namespace

SystemPowerSaver::SystemPowerSaver(QObject* parent)
    : QObject(parent)
{
    // Windows also sends each setting's current value on registration, but
    // that only arrives once the event loop runs.
    SYSTEM_POWER_STATUS status { };
    if (GetSystemPowerStatus(&status))
        batterySaver_ = status.SystemStatusFlag == 1;
    saving_ = batterySaver_;

    // A message-only window: it's never shown and only exists to receive
    // WM_POWERBROADCAST from RegisterPowerSettingNotification.
    const HINSTANCE module = GetModuleHandleW(nullptr);
    WNDCLASSEXW windowClass { };
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = module;
    windowClass.lpszClassName = kWindowClass;
    RegisterClassExW(&windowClass);

    window_ = CreateWindowExW(0, kWindowClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, module, nullptr);
    if (window_ == nullptr)
        return;

    batteryNotification_ = RegisterPowerSettingNotification(
        static_cast<HWND>(window_), &kPowerSavingStatus, DEVICE_NOTIFY_WINDOW_HANDLE);
    energyNotification_ = RegisterPowerSettingNotification(
        static_cast<HWND>(window_), &kEnergySaverStatus, DEVICE_NOTIFY_WINDOW_HANDLE);
    if (batteryNotification_ == nullptr && energyNotification_ == nullptr)
        return;

    supported_ = true;
    if (QCoreApplication::instance() != nullptr)
        QCoreApplication::instance()->installNativeEventFilter(this);
}

SystemPowerSaver::~SystemPowerSaver()
{
    if (QCoreApplication::instance() != nullptr)
        QCoreApplication::instance()->removeNativeEventFilter(this);
    for (void* notification : { batteryNotification_, energyNotification_ }) {
        if (notification != nullptr)
            UnregisterPowerSettingNotification(static_cast<HPOWERNOTIFY>(notification));
    }
    if (window_ != nullptr)
        DestroyWindow(static_cast<HWND>(window_));
}

SystemPowerSaver& SystemPowerSaver::instance()
{
    static SystemPowerSaver instance;
    return instance;
}

bool SystemPowerSaver::nativeEventFilter(const QByteArray& eventType, void* message, qintptr*)
{
    // A message-only window belongs to no Qt window, so the message comes
    // through the dispatcher path.
    if (eventType != "windows_generic_MSG" && eventType != "windows_dispatcher_MSG")
        return false;
    const MSG* msg = static_cast<const MSG*>(message);
    if (msg->hwnd != static_cast<HWND>(window_) || msg->message != kPowerSettingChanged)
        return false;
    const bool on = msg->lParam != 0;
    qCDebug(lcSystemPowerSaver) << (msg->wParam == EnergySaver ? "Energy saver:" : "Battery saver:") << msg->lParam;
    (msg->wParam == EnergySaver ? energySaver_ : batterySaver_) = on;
    set(batterySaver_ || energySaver_);
    return true;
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

#include "moc_SystemPowerSaver.cpp"

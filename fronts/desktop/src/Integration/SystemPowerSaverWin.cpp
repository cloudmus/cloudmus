#include "SystemPowerSaver.h"

#include <QCoreApplication>
#include <QLoggingCategory>

#include <cstring>

#include <windows.h>

Q_LOGGING_CATEGORY(lcSystemPowerSaver, "cloudmus.integration.powersaver")

namespace Integration {

namespace {

constexpr wchar_t kWindowClass[] = L"CloudMusSystemPowerSaver";
constexpr UINT kPowerSavingChanged = WM_APP + 1;

// GUID_POWER_SAVING_STATUS, the power setting Windows calls "battery saver"
// on 10 and "energy saver" on 11. MinGW doesn't always declare it, and only
// the value matters, so the constant is spelled out here.
const GUID kPowerSavingStatus = { 0xe00958c0, 0xc213, 0x4ace, { 0xac, 0x77, 0xfe, 0xcc, 0xed, 0x2e, 0xee, 0xa5 } };

// Reads the battery saver state out of a PBT_POWERSETTINGCHANGE message.
bool powerSavingState(UINT message, WPARAM wParam, LPARAM lParam, bool* saving)
{
    if (message != WM_POWERBROADCAST || wParam != PBT_POWERSETTINGCHANGE)
        return false;
    const auto* setting = reinterpret_cast<const POWERBROADCAST_SETTING*>(lParam);
    if (setting == nullptr || !IsEqualGUID(setting->PowerSetting, kPowerSavingStatus))
        return false;
    // The setting's data is a DWORD: 1 while the battery saver is on.
    DWORD enabled = 0;
    if (setting->DataLength >= sizeof(enabled))
        std::memcpy(&enabled, setting->Data, sizeof(enabled));
    *saving = enabled != 0;
    return true;
}

LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    bool saving = false;
    if (powerSavingState(message, wParam, lParam, &saving)) {
        // Power broadcasts can be sent rather than posted, and messages sent
        // to the window bypass the event dispatcher's filters: re-post the
        // state as one the filter does see.
        PostMessageW(hwnd, kPowerSavingChanged, saving ? 1 : 0, 0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

} // namespace

SystemPowerSaver::SystemPowerSaver(QObject* parent)
    : QObject(parent)
{
    // The start-up value has no notification; the change below is the only
    // event.
    SYSTEM_POWER_STATUS status { };
    if (GetSystemPowerStatus(&status))
        saving_ = status.SystemStatusFlag == 1;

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

    notification_ = RegisterPowerSettingNotification(
        static_cast<HWND>(window_), &kPowerSavingStatus, DEVICE_NOTIFY_WINDOW_HANDLE);
    if (notification_ == nullptr)
        return;

    supported_ = true;
    if (QCoreApplication::instance() != nullptr)
        QCoreApplication::instance()->installNativeEventFilter(this);
}

SystemPowerSaver::~SystemPowerSaver()
{
    if (QCoreApplication::instance() != nullptr)
        QCoreApplication::instance()->removeNativeEventFilter(this);
    if (notification_ != nullptr)
        UnregisterPowerSettingNotification(static_cast<HPOWERNOTIFY>(notification_));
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
    if (msg->hwnd != static_cast<HWND>(window_))
        return false;
    // windowProc() turns a sent PBT_POWERSETTINGCHANGE into this posted one.
    if (msg->message == kPowerSavingChanged) {
        set(msg->wParam != 0);
        return true;
    }
    bool saving = false;
    if (!powerSavingState(msg->message, msg->wParam, msg->lParam, &saving))
        return false;
    set(saving);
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

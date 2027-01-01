#include "MicrophoneCapture.h"

#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS) || defined(Q_OS_WIN)

#include <QLoggingCategory>
#include <QVariantMap>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <utility>

#ifdef Q_OS_MACOS
#include <CoreAudio/CoreAudio.h>
#elif defined(Q_OS_WIN)
// Before cfgmgr32.h, which is built on its types.
#include <windows.h>

#include <cfgmgr32.h>
#endif

#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_ENGINE
#define MA_NO_GENERATION
#define MA_NO_NODE_GRAPH
#define MA_NO_RESOURCE_MANAGER
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

namespace WebRemote {

namespace {

Q_LOGGING_CATEGORY(lcMicrophone, "cloudmus.webremote.microphone")

using Clock = Playback::SoundTimeline::Clock;
constexpr int kSampleRate = 48000;

struct Input {
    ma_device_id nativeId;
    QString id;
    QString name;
    bool bluetooth;
    bool systemDefault;
    bool monitor = false;
};

#ifdef Q_OS_MACOS
bool bluetoothTransport(const ma_device_id& id)
{
    auto uid = CFStringCreateWithCString(nullptr, id.coreaudio, kCFStringEncodingUTF8);
    if (!uid)
        return false;
    AudioObjectPropertyAddress property { kAudioHardwarePropertyTranslateUIDToDevice, kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain };
    AudioDeviceID device = kAudioObjectUnknown;
    UInt32 size = sizeof(device);
    const auto found
        = AudioObjectGetPropertyData(kAudioObjectSystemObject, &property, sizeof(uid), &uid, &size, &device);
    CFRelease(uid);
    if (found != noErr || device == kAudioObjectUnknown)
        return false;

    property.mSelector = kAudioDevicePropertyTransportType;
    UInt32 transport = 0;
    size = sizeof(transport);
    return AudioObjectGetPropertyData(device, &property, 0, nullptr, &size, &transport) == noErr
        && (transport == kAudioDeviceTransportTypeBluetooth || transport == kAudioDeviceTransportTypeBluetoothLE);
}
#elif defined(Q_OS_WIN)
bool bluetoothTransport(const ma_device_id& id)
{
    auto endpoint = (QStringLiteral("SWD\\MMDEVAPI\\") + QString::fromWCharArray(id.wasapi)).toStdWString();
    DEVINST device;
    if (CM_Locate_DevNodeW(&device, endpoint.data(), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS)
        return false;
    do {
        wchar_t instance[MAX_DEVICE_ID_LEN] { };
        if (CM_Get_Device_IDW(device, instance, MAX_DEVICE_ID_LEN, 0) == CR_SUCCESS) {
            if (QString::fromWCharArray(instance).startsWith(u"BTH", Qt::CaseInsensitive))
                return true;
        }
    } while (CM_Get_Parent(&device, device, 0) == CR_SUCCESS);
    return false;
}
#endif

class DeviceCapture final : public MicrophoneCapture {
public:
    explicit DeviceCapture(Access access)
        : access_(std::move(access))
    {
    }

    ~DeviceCapture() override
    {
        stop();
        if (contextReady_)
            ma_context_uninit(&context_);
    }

#ifdef Q_OS_MACOS
    bool requiresPermission() const override { return true; }
#endif

    QVariantList devices() override
    {
        QVariantList result;
        for (const auto& input : inputs()) {
            // An output's own sound isn't what is heard in the room.
            if (input.monitor)
                continue;
            result.append(QVariantMap { { "id", input.id }, { "name", input.name }, { "bluetooth", input.bluetooth } });
        }
        return result;
    }

    QString start(const QString& id, double maximumSeconds) override
    {
        if (const auto refused = access_.refusal ? access_.refusal() : QString(); !refused.isEmpty())
            return refused;
        const auto available = inputs();
        auto selected = std::find_if(
            available.cbegin(), available.cend(), [&](const Input& input) { return id.isEmpty() ? input.systemDefault : input.id == id; });
        if (id.isEmpty() && (selected == available.cend() || selected->bluetooth)) {
            const auto other = std::find_if(
                available.cbegin(), available.cend(), [](const Input& input) { return !input.bluetooth && !input.monitor; });
            if (other != available.cend())
                selected = other;
        }
        if (id.isEmpty() && selected == available.cend() && !available.isEmpty())
            selected = available.cbegin();
        if (selected == available.cend())
            return QStringLiteral("no_microphone");

        recording_ = { };
        recording_.samples.resize(size_t(std::ceil(maximumSeconds * kSampleRate)));
        recording_.sampleRate = kSampleRate;
        written_ = 0;
        lastEnd_ = { };
        interruption_ = nullptr;
        peak_ = 0;
        const auto nativeId = selected->nativeId;
        const auto described = QStringLiteral("%1 (%2)").arg(selected->name, selected->id);
        auto config = ma_device_config_init(ma_device_type_capture);
        config.capture.pDeviceID = &nativeId;
        config.capture.format = ma_format_f32;
        config.capture.channels = 1;
        config.sampleRate = kSampleRate;
        config.periodSizeInMilliseconds = 10;
        config.noFixedSizedCallback = MA_TRUE;
        config.dataCallback = read;
        config.notificationCallback = notify;
        config.pUserData = this;
#ifdef Q_OS_ANDROID
        // The way that leaves the level alone: no automatic gain, no noise
        // suppression.
        config.aaudio.inputPreset = ma_aaudio_input_preset_voice_recognition;
        config.opensl.recordingPreset = ma_opensl_recording_preset_voice_recognition;
        // Not Android's fast capture: a GWM head unit wires that to its radio
        // tuner, which is silent (docs/plans/gwm-head-unit.md, "Microphone").
        // The microphone's delay doesn't matter to whoever listens here.
        config.performanceProfile = ma_performance_profile_conservative;
#elif defined(Q_OS_LINUX)
        config.pulse.pStreamNameCapture = "CloudMus speaker calibration";
#endif
        // Ordinary capture streams use the device's audio path without
        // opting into communications or voice processing modes.
        const auto opened = ma_device_init(&context_, &config, &device_);
        if (opened != MA_SUCCESS) {
            qCWarning(lcMicrophone) << "can't open" << described << ma_result_description(opened);
            recording_ = { };
            return error(opened);
        }
        deviceReady_ = true;
        const auto started = ma_device_start(&device_);
        if (started != MA_SUCCESS) {
            qCWarning(lcMicrophone) << "can't start" << described << ma_result_description(started);
            stop();
            return error(started);
        }
        qCInfo(lcMicrophone) << "listening to" << described << "by" << ma_get_backend_name(context_.backend) << "rate"
                             << device_.capture.internalSampleRate << "channels" << device_.capture.internalChannels;
        return { };
    }

    bool interrupted() const override { return interruption_.load(std::memory_order_relaxed); }

    float takePeak() override { return peak_.exchange(0, std::memory_order_relaxed); }

    Recording recorded() const override
    {
        const auto count = written_.load(std::memory_order_acquire);
        if (!count)
            return { };
        const auto first = recording_.samples.begin();
        return { { first, first + qsizetype(count) }, recording_.firstSample, recording_.sampleRate, false };
    }

    Recording stop() override
    {
        if (!deviceReady_)
            return { };
        // Quiesce the capture callback before touching its buffer.
        stopping_ = true;
        ma_device_uninit(&device_);
        stopping_ = false;
        deviceReady_ = false;
        recording_.samples.resize(written_);
        const double elapsed = std::chrono::duration<double>(lastEnd_ - recording_.firstSample).count();
        // Android went over to silence without a word if the app has left the
        // screen meanwhile.
        const auto refused = access_.refusal ? access_.refusal() : QString();
        const double length = double(written_) / kSampleRate;
        const char* reason = interruption_;
        if (!reason && !written_)
            reason = "nothing came";
        if (!reason && std::abs(elapsed - length) > 0.12)
            reason = "samples are missing";
        recording_.interrupted = reason || !refused.isEmpty();
        // On a device nobody can debug on, the log is all that tells silence
        // from a quiet room and one interruption from another.
        float loudest = 0;
        for (const float sample : recording_.samples)
            loudest = std::max(loudest, std::abs(sample));
        qCInfo(lcMicrophone) << "recorded s" << length << "loudest" << loudest << "interrupted by"
                             << (reason ? reason : "-") << refused;
        return std::exchange(recording_, { });
    }

private:
    QList<Input> inputs()
    {
        if (!contextReady_) {
#if defined(Q_OS_WIN)
            ma_backend backends[] { ma_backend_wasapi };
#elif defined(Q_OS_MACOS)
            ma_backend backends[] { ma_backend_coreaudio };
#elif defined(Q_OS_ANDROID)
            ma_backend backends[] { ma_backend_aaudio, ma_backend_opensl };
#else
            ma_backend backends[] { ma_backend_pulseaudio, ma_backend_alsa };
#endif
            ma_context_config config = ma_context_config_init();
            config.pulse.pApplicationName = "CloudMus";
            if (ma_context_init(backends, std::size(backends), &config, &context_) != MA_SUCCESS)
                return { };
            contextReady_ = true;
            ma_log_register_callback(ma_context_get_log(&context_), ma_log_callback_init(log, this));
        }

#ifdef Q_OS_ANDROID
        // The native libraries know only the default one.
        QList<Input> result;
        const auto listed = access_.inputs();
        for (const auto& item : listed) {
            const auto input = item.toMap();
            ma_device_id nativeId { };
            if (context_.backend == ma_backend_aaudio)
                nativeId.aaudio = input.value("nativeId").toInt();
            else
                nativeId.opensl = SL_DEFAULTDEVICEID_AUDIOINPUT;
            result.append({ nativeId, input.value("id").toString(), input.value("name").toString(),
                input.value("bluetooth").toBool(), result.isEmpty() });
        }
        return result;
#else
        ma_device_info* devices = nullptr;
        ma_uint32 count = 0;
        if (ma_context_get_devices(&context_, nullptr, nullptr, &devices, &count) != MA_SUCCESS)
            return { };

        QList<Input> result;
        for (ma_uint32 index = 0; index < count; ++index) {
            const auto& device = devices[index];
            const auto name = QString::fromUtf8(device.name);
            QString id;
            bool bluetooth = name.contains(u"Bluetooth", Qt::CaseInsensitive);
            bool monitor = false;
#if defined(Q_OS_WIN)
            id = QString::fromWCharArray(device.id.wasapi);
            bluetooth |= bluetoothTransport(device.id);
#elif defined(Q_OS_MACOS)
            id = QString::fromUtf8(device.id.coreaudio);
            bluetooth |= bluetoothTransport(device.id);
#else
            const bool pulse = context_.backend == ma_backend_pulseaudio;
            id = QString::fromUtf8(pulse ? device.id.pulse : device.id.alsa);
            bluetooth |= id.startsWith(u"bluez", Qt::CaseInsensitive);
            // A sink monitor is useful for a deliberate loopback measurement
            // but should not win over a microphone when avoiding Bluetooth.
            monitor = pulse && id.endsWith(u".monitor");
#endif
            result.append({ device.id, id, name, bluetooth, bool(device.isDefault), monitor });
        }
        return result;
#endif
    }

    static QString error(ma_result result)
    {
        return result == MA_ACCESS_DENIED ? QStringLiteral("microphone_denied") : QStringLiteral("no_microphone");
    }

    static void read(ma_device* device, void*, const void* input, ma_uint32 frames)
    {
        auto& capture = *static_cast<DeviceCapture*>(device->pUserData);
        if (!input || frames > capture.recording_.samples.size() - capture.written_) {
            capture.interruption_ = input ? "it ran too long" : "no samples";
            return;
        }
        capture.lastEnd_ = Clock::now();
        if (!capture.written_) {
            capture.recording_.firstSample = capture.lastEnd_
                - std::chrono::duration_cast<Clock::duration>(
                    std::chrono::duration<double>(double(frames) / kSampleRate));
        }
        std::memcpy(capture.recording_.samples.data() + capture.written_, input, frames * sizeof(float));
        // The samples before it can be read from now on.
        capture.written_.fetch_add(frames, std::memory_order_release);
        const auto* samples = static_cast<const float*>(input);
        // Only this thread raises it; a reading taken in between may be
        // repeated once, which a meter doesn't mind.
        float peak = capture.peak_.load(std::memory_order_relaxed);
        for (ma_uint32 frame = 0; frame < frames; ++frame)
            peak = std::max(peak, std::abs(samples[frame]));
        capture.peak_.store(peak, std::memory_order_relaxed);
    }

    static void notify(const ma_device_notification* notification)
    {
        auto& capture = *static_cast<DeviceCapture*>(notification->pDevice->pUserData);
        if (!capture.stopping_
            && (notification->type == ma_device_notification_type_stopped
                || notification->type == ma_device_notification_type_rerouted
                || notification->type == ma_device_notification_type_interruption_began)) {
            capture.interruption_ = notification->type == ma_device_notification_type_stopped ? "the stream stopped"
                : notification->type == ma_device_notification_type_rerouted                    ? "another input took over"
                                                                                                : "the system";
        }
    }

    static void log(void* user, ma_uint32, const char* message)
    {
        // miniaudio drops lost backend buffers before the data callback. Its
        // backend diagnostics distinguish holes and overruns from quiet audio.
        if (std::strstr(message, "Hole.") || std::strstr(message, "EPIPE (read)")
            || std::strstr(message, "Data discontinuity") || std::strstr(message, "capture overrun")
            || std::strstr(message, "capture PCM frames")) {
            static_cast<DeviceCapture*>(user)->interruption_ = "a hole in the sound";
        }
    }

    Access access_;
    ma_context context_ { };
    ma_device device_ { };
    Recording recording_;
    Clock::time_point lastEnd_;
    std::atomic<size_t> written_ = 0;
    std::atomic<float> peak_ = 0;
    // What broke the recording off, for the log; null: nothing did.
    std::atomic<const char*> interruption_ = nullptr;
    std::atomic_bool stopping_ = false;
    bool contextReady_ = false;
    bool deviceReady_ = false;
};

} // namespace

std::unique_ptr<MicrophoneCapture> MicrophoneCapture::create(Access access)
{
#ifdef Q_OS_ANDROID
    if (!access.inputs || !access.refusal)
        return { };
#endif
    return std::make_unique<DeviceCapture>(std::move(access));
}

} // namespace WebRemote

#else

std::unique_ptr<WebRemote::MicrophoneCapture> WebRemote::MicrophoneCapture::create(Access) { return { }; }

#endif

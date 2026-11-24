#include "faider/windows/WasapiStream.h"

#define NOMINMAX
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <avrt.h>
#include <ksmedia.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <vector>

namespace faider::windows {
namespace {

template <typename T>
struct Com {
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() {
        if (p) p->Release();
    }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
};

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

// ActivateAudioInterfaceAsync reports back through this; the stream thread waits for it.
class ActivationHandler
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, Microsoft::WRL::FtmBase,
                                          IActivateAudioInterfaceCompletionHandler> {
public:
    ActivationHandler() { done = CreateEventW(nullptr, TRUE, FALSE, nullptr); }
    ~ActivationHandler() override { CloseHandle(done); }
    STDMETHOD(ActivateCompleted)(IActivateAudioInterfaceAsyncOperation* operation) override {
        Microsoft::WRL::ComPtr<IUnknown> unknown;
        HRESULT result = E_FAIL;
        if (SUCCEEDED(operation->GetActivateResult(&result, &unknown)) && SUCCEEDED(result)) unknown.As(&client);
        SetEvent(done);
        return S_OK;
    }
    HANDLE done = nullptr;
    Microsoft::WRL::ComPtr<IAudioClient> client;
};

std::string hr(const char* what, HRESULT h) {
    char buffer[96];
    snprintf(buffer, sizeof buffer, "%s failed (0x%08lX)", what, static_cast<unsigned long>(h));
    return buffer;
}

}  // namespace

bool WasapiStream::open(const std::string& deviceId, Mode mode, Callback callback, std::string& error) {
    return openStream(deviceId, 0, mode, std::move(callback), error);
}

bool WasapiStream::openApp(uint32_t processId, Callback callback, std::string& error) {
    return openStream({}, processId, Mode::App, std::move(callback), error);
}

bool WasapiStream::openStream(const std::string& deviceId, uint32_t processId, Mode mode, Callback callback, std::string& error) {
    close();
    callback_ = std::move(callback);
    stop_ = false;
    go_ = false;
    lost_ = false;
    state_ = 0;
    thread_ = std::thread([this, deviceId, processId, mode] { run(deviceId, processId, mode); });
    while (state_.load() == 0) std::this_thread::yield();
    if (state_.load() == 2) {
        error = error_;
        thread_.join();
        return false;
    }
    return true;
}

void WasapiStream::start() { go_ = true; }

void WasapiStream::close() {
    stop_ = true;
    go_ = true;
    if (thread_.joinable()) thread_.join();
}

void WasapiStream::run(std::string deviceId, uint32_t processId, Mode mode) {
    const bool comMine = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    auto fail = [&](std::string message) {
        error_ = std::move(message);
        state_ = 2;
    };
    // The COM objects live in this lambda, so they're released before CoUninitialize.
    [&] {
        Com<IAudioClient> client;
        WAVEFORMATEXTENSIBLE want{};
        HRESULT h = S_OK;
        if (mode == Mode::App) {
            // Process loopback has no device and no mix format of its own: 48 kHz float stereo,
            // which Windows converts to.
            AUDIOCLIENT_ACTIVATION_PARAMS params{};
            params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
            params.ProcessLoopbackParams.TargetProcessId = processId;
            params.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
            PROPVARIANT activation{};
            activation.vt = VT_BLOB;
            activation.blob.cbSize = sizeof(params);
            activation.blob.pBlobData = reinterpret_cast<BYTE*>(&params);
            auto handler = Microsoft::WRL::Make<ActivationHandler>();
            Microsoft::WRL::ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
            h = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &activation,
                                            handler.Get(), &operation);
            if (FAILED(h) || WaitForSingleObject(handler->done, 3000) != WAIT_OBJECT_0 || !handler->client)
                return fail("Windows refused app capture (it needs Windows 10 2004 or later)");
            client.p = handler->client.Detach();
            want.Format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
            want.Format.nChannels = 2;
            want.Format.nSamplesPerSec = 48000;
            want.Format.wBitsPerSample = 32;
            want.Format.nBlockAlign = 8;
            want.Format.nAvgBytesPerSec = 48000 * 8;
        } else {
            Com<IMMDeviceEnumerator> enumerator;
            Com<IMMDevice> device;
            h = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                 reinterpret_cast<void**>(&enumerator));
            if (FAILED(h)) return fail(hr("Creating the device enumerator", h));
            const EDataFlow flow = mode == Mode::Capture ? eCapture : eRender;
            if (deviceId.empty()) h = enumerator->GetDefaultAudioEndpoint(flow, eConsole, &device);
            else h = enumerator->GetDevice(widen(deviceId).c_str(), &device);
            if (FAILED(h)) return fail(hr("Finding the device", h));
            h = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
            if (FAILED(h)) return fail(hr("Opening the device", h));

            WAVEFORMATEX* mix = nullptr;
            h = client->GetMixFormat(&mix);
            if (FAILED(h)) return fail(hr("Reading the device's format", h));
            // Float32 at the device's own rate and channel count; Windows converts if its mix differs.
            want.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
            want.Format.nChannels = mix->nChannels;
            want.Format.nSamplesPerSec = mix->nSamplesPerSec;
            want.Format.wBitsPerSample = 32;
            want.Format.nBlockAlign = static_cast<WORD>(4 * mix->nChannels);
            want.Format.nAvgBytesPerSec = want.Format.nSamplesPerSec * want.Format.nBlockAlign;
            want.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
            want.Samples.wValidBitsPerSample = 32;
            want.dwChannelMask =
                mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE ? reinterpret_cast<WAVEFORMATEXTENSIBLE*>(mix)->dwChannelMask : 0;
            want.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
            CoTaskMemFree(mix);
        }

        const bool render = mode == Mode::Render;
        DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        if (render) flags |= AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
        if (mode == Mode::Loopback || mode == Mode::App) flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
        const REFERENCE_TIME duration = render ? 0 : 200000;  // capture: a 20 ms buffer, polled every 5 ms
        h = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, duration, 0, &want.Format, nullptr);
        if (FAILED(h)) return fail(hr("Starting the device", h));

        UINT32 bufferFrames = 0;
        client->GetBufferSize(&bufferFrames);
        HANDLE event = render ? CreateEventW(nullptr, FALSE, FALSE, nullptr) : nullptr;
        if (render) client->SetEventHandle(event);
        Com<IAudioRenderClient> renderClient;
        Com<IAudioCaptureClient> captureClient;
        h = render ? client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&renderClient))
                   : client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&captureClient));
        if (FAILED(h)) {
            if (event) CloseHandle(event);
            return fail(hr("Reaching the device's buffer", h));
        }

        format_ = {static_cast<double>(want.Format.nSamplesPerSec), want.Format.nChannels, bufferFrames};
        state_ = 1;
        while (!go_.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));

        DWORD taskIndex = 0;
        HANDLE task = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);
        std::vector<float> silence(static_cast<size_t>(bufferFrames) * format_.channels, 0.0f);
        if (!stop_.load()) {
            state_ = 3;
            client->Start();
            while (!stop_.load()) {
                if (render) {
                    if (WaitForSingleObject(event, 200) != WAIT_OBJECT_0) continue;
                    UINT32 padding = 0;
                    if (FAILED(client->GetCurrentPadding(&padding))) break;  // the device went away
                    const UINT32 frames = bufferFrames - padding;
                    if (frames == 0) continue;
                    BYTE* data = nullptr;
                    if (FAILED(renderClient->GetBuffer(frames, &data))) break;
                    callback_(reinterpret_cast<float*>(data), frames, format_.channels);
                    renderClient->ReleaseBuffer(frames, 0);
                    ++callbacks_;
                    frames_ += frames;
                } else {
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    UINT32 packet = 0;
                    bool gone = false;
                    while (true) {
                        if (FAILED(captureClient->GetNextPacketSize(&packet))) {
                            gone = true;  // the device (or the app's session) went away
                            break;
                        }
                        if (packet == 0) break;
                        BYTE* data = nullptr;
                        UINT32 frames = 0;
                        DWORD status = 0;
                        if (FAILED(captureClient->GetBuffer(&data, &frames, &status, nullptr, nullptr))) {
                            gone = true;
                            break;
                        }
                        const bool quiet = (status & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || frames > bufferFrames;
                        if (frames > 0)
                            callback_(quiet ? silence.data() : reinterpret_cast<float*>(data), std::min(frames, bufferFrames),
                                      format_.channels);
                        captureClient->ReleaseBuffer(frames);
                        ++callbacks_;
                        frames_ += frames;
                    }
                    if (gone) break;
                }
            }
            if (!stop_.load()) lost_ = true;  // left the loop on its own: the device is gone
            client->Stop();
        }
        if (task) AvRevertMmThreadCharacteristics(task);
        if (event) CloseHandle(event);
    }();
    if (comMine) CoUninitialize();
}

}  // namespace faider::windows

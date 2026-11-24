#include "faider/windows/WindowsDevices.h"

#define NOMINMAX
#include <windows.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>

namespace {

// Windows' own interface behind the Sound settings: choosing the default device. It isn't in the
// SDK's headers (sound utilities use it widely); its layout has been the same since Windows 7.
struct DECLSPEC_UUID("f8679f50-850a-41cf-9c72-430f290290c8") IPolicyConfig : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, WAVEFORMATEX*, WAVEFORMATEX*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR deviceId, ERole role) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR deviceId, INT visible) = 0;
};
class DECLSPEC_UUID("870af99c-171d-4f9e-af0d-e63df40c2bc9") CPolicyConfigClient;

template <typename T>
struct Com {  // releases on the way out
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() {
        if (p) p->Release();
    }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

struct ComThread {
    const bool mine;
    ComThread() : mine(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {}
    ~ComThread() {
        if (mine) CoUninitialize();
    }
};

std::string narrow(const wchar_t* w) {
    if (!w || !*w) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

bool enumerator(Com<IMMDeviceEnumerator>& e) {
    return SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                      reinterpret_cast<void**>(&e)));
}

std::string idOf(IMMDevice* device) {
    LPWSTR id = nullptr;
    if (FAILED(device->GetId(&id))) return {};
    std::string s = narrow(id);
    CoTaskMemFree(id);
    return s;
}

std::string nameOf(IMMDevice* device) {
    Com<IPropertyStore> props;
    if (FAILED(device->OpenPropertyStore(STGM_READ, &props))) return {};
    PROPVARIANT v;
    PropVariantInit(&v);
    std::string name;
    if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR) name = narrow(v.pwszVal);
    PropVariantClear(&v);
    return name;
}

bool open(const std::string& id, Com<IMMDevice>& device) {
    Com<IMMDeviceEnumerator> e;
    if (!enumerator(e)) return false;
    const std::wstring w = widen(id);
    return SUCCEEDED(e->GetDevice(w.c_str(), &device));
}

bool volumeOf(const std::string& id, Com<IAudioEndpointVolume>& volume) {
    Com<IMMDevice> device;
    if (!open(id, device)) return false;
    DWORD state = 0;
    if (FAILED(device->GetState(&state)) || state != DEVICE_STATE_ACTIVE) return false;
    return SUCCEEDED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&volume)));
}

EDataFlow flowOf(IMMDevice* device) {
    Com<IMMEndpoint> endpoint;
    EDataFlow flow = eRender;
    if (SUCCEEDED(device->QueryInterface(__uuidof(IMMEndpoint), reinterpret_cast<void**>(&endpoint))))
        endpoint->GetDataFlow(&flow);
    return flow;
}

constexpr ERole kRoles[] = {eConsole, eMultimedia, eCommunications};  // devices::Role's order

}  // namespace

namespace faider::windows {

std::vector<devices::DeviceInfo> WindowsDevices::list() const {
    const ComThread com;
    std::vector<devices::DeviceInfo> out;
    Com<IMMDeviceEnumerator> e;
    if (!enumerator(e)) return out;
    Com<IMMDeviceCollection> collection;
    if (FAILED(e->EnumAudioEndpoints(eAll, DEVICE_STATE_ACTIVE | DEVICE_STATE_DISABLED | DEVICE_STATE_UNPLUGGED, &collection)))
        return out;
    UINT count = 0;
    collection->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        Com<IMMDevice> device;
        if (FAILED(collection->Item(i, &device))) continue;
        DWORD state = 0;
        device->GetState(&state);
        out.push_back({idOf(device.p), nameOf(device.p),
                       flowOf(device.p) == eCapture ? devices::Flow::Capture : devices::Flow::Render,
                       state == DEVICE_STATE_ACTIVE});
    }
    return out;
}

std::optional<devices::DeviceState> WindowsDevices::state(const std::string& id) const {
    const ComThread com;
    Com<IAudioEndpointVolume> volume;
    if (!volumeOf(id, volume)) return std::nullopt;
    devices::DeviceState s;
    BOOL muted = FALSE;
    if (FAILED(volume->GetMasterVolumeLevelScalar(&s.volume)) || FAILED(volume->GetMute(&muted))) return std::nullopt;
    s.muted = muted != FALSE;

    Com<IMMDevice> device;
    Com<IMMDeviceEnumerator> e;
    if (open(id, device) && enumerator(e)) {
        const EDataFlow flow = flowOf(device.p);
        for (size_t r = 0; r < devices::kRoleCount; ++r) {
            Com<IMMDevice> def;
            s.defaultFor[r] = SUCCEEDED(e->GetDefaultAudioEndpoint(flow, kRoles[r], &def)) && idOf(def.p) == id;
        }
    }
    return s;
}

bool WindowsDevices::setVolume(const std::string& id, float v) {
    const ComThread com;
    Com<IAudioEndpointVolume> volume;
    return volumeOf(id, volume) && SUCCEEDED(volume->SetMasterVolumeLevelScalar(v, nullptr));
}

bool WindowsDevices::setMuted(const std::string& id, bool muted) {
    const ComThread com;
    Com<IAudioEndpointVolume> volume;
    return volumeOf(id, volume) && SUCCEEDED(volume->SetMute(muted ? TRUE : FALSE, nullptr));
}

bool WindowsDevices::setDefault(const std::string& id, devices::Role role) {
    const ComThread com;
    Com<IPolicyConfig> policy;
    if (FAILED(CoCreateInstance(__uuidof(CPolicyConfigClient), nullptr, CLSCTX_ALL, __uuidof(IPolicyConfig),
                                reinterpret_cast<void**>(&policy))))
        return false;
    const std::wstring w = widen(id);
    return SUCCEEDED(policy->SetDefaultEndpoint(w.c_str(), kRoles[static_cast<size_t>(role)]));
}

}  // namespace faider::windows

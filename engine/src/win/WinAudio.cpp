// WASAPI implementation. See WinAudio.h for what each piece does.
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include "WinAudio.h"

#include <windows.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <avrt.h>
#include <timeapi.h>
#include <propkeydef.h> // DEFINE_PROPERTYKEY (not pulled in with WIN32_LEAN_AND_MEAN)
#include <functiondiscoverykeys_devpkey.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <tlhelp32.h>
#include <roapi.h>       // sendAppToDevice: Windows' per-app output device
#include <winstring.h>
#include <inspectable.h>

#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <iterator>
#include <set>
#include <unordered_map>

#if defined(_MSC_VER)
 #pragma comment(lib, "ole32.lib")
 #pragma comment(lib, "avrt.lib")
 #pragma comment(lib, "uuid.lib")
 #pragma comment(lib, "user32.lib")
 #pragma comment(lib, "runtimeobject.lib")
#endif

// ---- Process-loopback declarations (only in newer Windows SDKs) -------------------------------
#if __has_include(<audioclientactivationparams.h>)
 #include <audioclientactivationparams.h>
#else
typedef enum AUDIOCLIENT_ACTIVATION_TYPE {
    AUDIOCLIENT_ACTIVATION_TYPE_DEFAULT = 0,
    AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK = 1
} AUDIOCLIENT_ACTIVATION_TYPE;
typedef enum PROCESS_LOOPBACK_MODE {
    PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE = 0,
    PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE = 1
} PROCESS_LOOPBACK_MODE;
typedef struct AUDIOCLIENT_PROCESS_LOOPBACK_PARAMS {
    DWORD TargetProcessId;
    PROCESS_LOOPBACK_MODE ProcessLoopbackMode;
} AUDIOCLIENT_PROCESS_LOOPBACK_PARAMS;
typedef struct AUDIOCLIENT_ACTIVATION_PARAMS {
    AUDIOCLIENT_ACTIVATION_TYPE ActivationType;
    union {
        AUDIOCLIENT_PROCESS_LOOPBACK_PARAMS ProcessLoopbackParams;
    };
} AUDIOCLIENT_ACTIVATION_PARAMS;
 #define VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK L"VAD\\Process_Loopback"
#endif

namespace jm::win {
namespace {

// Small COM smart pointer so every early return releases what it got.
template <typename T>
struct Com {
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() { reset(); }
    void reset() {
        if (p) p->Release();
        p = nullptr;
    }
    T** put() {
        reset();
        return &p;
    }
    void** putVoid() { return reinterpret_cast<void**>(put()); }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

const CLSID kEnumeratorClsid = __uuidof(MMDeviceEnumerator);
const IID kEnumeratorIid = __uuidof(IMMDeviceEnumerator);

std::string hr(const char* what, HRESULT h) {
    char b[96];
    snprintf(b, sizeof b, "%s failed (0x%08lX)", what, static_cast<unsigned long>(h));
    return b;
}

bool enumerator(Com<IMMDeviceEnumerator>& e) {
    return SUCCEEDED(CoCreateInstance(kEnumeratorClsid, nullptr, CLSCTX_ALL, kEnumeratorIid, e.putVoid()));
}

std::wstring friendlyName(IMMDevice* d) {
    std::wstring out;
    Com<IPropertyStore> ps;
    if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, ps.put()))) {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal) out = v.pwszVal;
        PropVariantClear(&v);
    }
    return out;
}

/** The device's own format, as Windows' Sound settings shows it ("20 channels, 32 bit, 48000 Hz").
    Read from the property store, so it works even where activating an audio client doesn't. 0 if unknown. */
int deviceFormatChannels(IMMDevice* d) {
    // PKEY_AudioEngine_DeviceFormat {f19f064d-082c-4e27-bc73-6882a1bb8e4c}, 0 (defined here so no INITGUID is needed)
    static const PROPERTYKEY kDeviceFormat{{0xf19f064d, 0x082c, 0x4e27, {0xbc, 0x73, 0x68, 0x82, 0xa1, 0xbb, 0x8e, 0x4c}}, 0};
    int out = 0;
    Com<IPropertyStore> ps;
    if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, ps.put()))) {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(ps->GetValue(kDeviceFormat, &v)) && v.vt == VT_BLOB && v.blob.pBlobData && v.blob.cbSize >= sizeof(WAVEFORMATEX))
            out = reinterpret_cast<const WAVEFORMATEX*>(v.blob.pBlobData)->nChannels;
        PropVariantClear(&v);
    }
    return out;
}

std::wstring idOf(IMMDevice* d) {
    std::wstring out;
    LPWSTR s = nullptr;
    if (SUCCEEDED(d->GetId(&s)) && s) {
        out = s;
        CoTaskMemFree(s);
    }
    return out;
}

WAVEFORMATEXTENSIBLE floatStereo() {
    WAVEFORMATEXTENSIBLE f{};
    f.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    f.Format.nChannels = 2;
    f.Format.nSamplesPerSec = kRate;
    f.Format.wBitsPerSample = 32;
    f.Format.nBlockAlign = 8;
    f.Format.nAvgBytesPerSec = kRate * 8;
    f.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    f.Samples.wValidBitsPerSample = 32;
    f.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    f.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    return f;
}

WAVEFORMATEX pcm16Stereo() {
    WAVEFORMATEX f{};
    f.wFormatTag = WAVE_FORMAT_PCM;
    f.nChannels = 2;
    f.nSamplesPerSec = kRate;
    f.wBitsPerSample = 16;
    f.nBlockAlign = 4;
    f.nAvgBytesPerSec = kRate * 4;
    return f;
}

bool openDevice(const std::wstring& id, Com<IMMDevice>& dev) {
    Com<IMMDeviceEnumerator> e;
    return enumerator(e) && SUCCEEDED(e->GetDevice(id.c_str(), dev.put()));
}

/** Raise the calling thread to the "Pro Audio" scheduling class (what DAWs use). */
struct ProAudioThread {
    HANDLE h = nullptr;
    ProAudioThread() {
        DWORD task = 0;
        h = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
        if (!h) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    }
    ~ProAudioThread() {
        if (h) AvRevertMmThreadCharacteristics(h);
    }
};

// ---- ActivateAudioInterfaceAsync plumbing for per-process capture ------------------------------
class ActivationHandler final : public IActivateAudioInterfaceCompletionHandler, public IAgileObject {
public:
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HRESULT result = E_FAIL;
    IAudioClient* client = nullptr;

    ~ActivationHandler() {
        if (client) client->Release();
        if (done) CloseHandle(done);
    }
    STDMETHODIMP QueryInterface(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IActivateAudioInterfaceCompletionHandler)) {
            *out = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
        } else if (riid == __uuidof(IAgileObject)) {
            *out = static_cast<IAgileObject*>(this);
        } else {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&refs); }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG n = InterlockedDecrement(&refs);
        if (n == 0) delete this;
        return n;
    }
    STDMETHODIMP ActivateCompleted(IActivateAudioInterfaceAsyncOperation* op) override {
        HRESULT activateHr = E_FAIL;
        IUnknown* unk = nullptr;
        result = op->GetActivateResult(&activateHr, &unk);
        if (SUCCEEDED(result)) result = activateHr;
        if (SUCCEEDED(result) && unk) result = unk->QueryInterface(__uuidof(IAudioClient), reinterpret_cast<void**>(&client));
        if (unk) unk->Release();
        SetEvent(done);
        return S_OK;
    }

private:
    LONG refs = 1;
};

using ActivateFn = HRESULT(WINAPI*)(LPCWSTR, REFIID, PROPVARIANT*, IActivateAudioInterfaceCompletionHandler*, IActivateAudioInterfaceAsyncOperation**);

ActivateFn activateFn() {
    static ActivateFn fn = [] {
        HMODULE m = LoadLibraryExW(L"Mmdevapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return m ? reinterpret_cast<ActivateFn>(reinterpret_cast<void*>(GetProcAddress(m, "ActivateAudioInterfaceAsync"))) : nullptr;
    }();
    return fn;
}

HRESULT activateProcessLoopback(uint32_t pid, Com<IAudioClient>& out) {
    ActivateFn fn = activateFn();
    if (!fn) return E_NOTIMPL;
    AUDIOCLIENT_ACTIVATION_PARAMS params{};
    params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    params.ProcessLoopbackParams.TargetProcessId = pid;
    params.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
    PROPVARIANT pv;
    PropVariantInit(&pv);
    pv.vt = VT_BLOB;
    pv.blob.cbSize = sizeof(params);
    pv.blob.pBlobData = reinterpret_cast<BYTE*>(&params);

    auto* handler = new ActivationHandler();
    IActivateAudioInterfaceAsyncOperation* op = nullptr;
    HRESULT h = fn(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &pv, handler, &op);
    if (SUCCEEDED(h)) {
        if (WaitForSingleObject(handler->done, 5000) != WAIT_OBJECT_0) h = HRESULT_FROM_WIN32(WAIT_TIMEOUT);
        else if (FAILED(handler->result)) h = handler->result;
        else {
            out.reset();
            out.p = handler->client;
            handler->client = nullptr;
        }
    }
    if (op) op->Release();
    handler->Release();
    return h;
}

std::wstring lower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return s;
}

} // namespace

// =============================================================================================
ComScope::ComScope() { ok = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)); }
ComScope::~ComScope() {
    if (ok) CoUninitialize();
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::vector<DeviceInfo> listDevices(bool capture) {
    std::vector<DeviceInfo> out;
    Com<IMMDeviceEnumerator> e;
    if (!enumerator(e)) return out;
    const std::wstring def = defaultDevice(capture);
    Com<IMMDeviceCollection> col;
    if (FAILED(e->EnumAudioEndpoints(capture ? eCapture : eRender, DEVICE_STATE_ACTIVE, col.put()))) return out;
    UINT n = 0;
    col->GetCount(&n);
    for (UINT i = 0; i < n; ++i) {
        Com<IMMDevice> d;
        if (FAILED(col->Item(i, d.put()))) continue;
        DeviceInfo info;
        info.id = idOf(d.p);
        info.name = friendlyName(d.p);
        info.isDefault = info.id == def;
        if (capture) {
            Com<IAudioClient> ac;
            WAVEFORMATEX* mf = nullptr;
            int mix = 0;
            if (SUCCEEDED(d->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, ac.putVoid())) && SUCCEEDED(ac->GetMixFormat(&mf)) && mf) {
                mix = mf->nChannels;
                CoTaskMemFree(mf);
            }
            // Some multitrack interfaces (the RODECaster Duo's Main Multitrack) report 20 channels in Sound settings
            // while the client query above comes back short, so trust whichever says more.
            info.channels = std::clamp<int>(std::max(mix, deviceFormatChannels(d.p)), 1, 32);
        }
        out.push_back(std::move(info));
    }
    std::sort(out.begin(), out.end(), [](const DeviceInfo& a, const DeviceInfo& b) { return a.name < b.name; });
    return out;
}

std::wstring defaultDevice(bool capture) {
    Com<IMMDeviceEnumerator> e;
    Com<IMMDevice> d;
    if (!enumerator(e) || FAILED(e->GetDefaultAudioEndpoint(capture ? eCapture : eRender, eConsole, d.put()))) return {};
    return idOf(d.p);
}

std::wstring deviceName(const std::wstring& id) {
    Com<IMMDevice> d;
    return openDevice(id, d) ? friendlyName(d.p) : std::wstring();
}

// IPolicyConfig: undocumented but stable since Windows 7; it's what the Sound control panel itself uses.
// Only SetDefaultEndpoint is called; the other slots are declared to keep the vtable layout right.
MIDL_INTERFACE("f8679f50-850a-41cf-9c72-430f290290c8")
IPolicyConfig : public IUnknown {
public:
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
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR, ERole) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};

bool setDefaultDevice(const std::wstring& id) {
    static const CLSID clsid = {0x870af99c, 0x171d, 0x4f9e, {0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9}};
    static const IID iid = {0xf8679f50, 0x850a, 0x41cf, {0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8}};
    Com<IPolicyConfig> pc;
    if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_ALL, iid, pc.putVoid()))) return false;
    bool ok = true;
    for (ERole r : {eConsole, eMultimedia, eCommunications}) ok = SUCCEEDED(pc->SetDefaultEndpoint(id.c_str(), r)) && ok;
    return ok;
}

std::wstring exePathForPid(uint32_t pid) {
    std::wstring out;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return out;
    wchar_t path[MAX_PATH * 2];
    DWORD len = DWORD(std::size(path));
    if (QueryFullProcessImageNameW(h, 0, path, &len)) out = lower(std::wstring(path, len));
    CloseHandle(h);
    return out;
}

std::wstring exeForPid(uint32_t pid) {
    const std::wstring p = exePathForPid(pid);
    const size_t slash = p.find_last_of(L"\\/");
    return slash == std::wstring::npos ? p : p.substr(slash + 1);
}

uint32_t parentPid(uint32_t pid) {
    uint32_t parent = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof pe;
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        if (pe.th32ProcessID == pid) {
            parent = pe.th32ParentProcessID;
            break;
        }
    }
    CloseHandle(snap);
    return parent;
}

std::vector<std::pair<uint32_t, uint32_t>> processParents() {
    std::vector<std::pair<uint32_t, uint32_t>> out;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof pe;
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) out.emplace_back(pe.th32ProcessID, pe.th32ParentProcessID);
    CloseHandle(snap);
    return out;
}

std::vector<ProcessRow> processTable() {
    std::vector<ProcessRow> out;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof pe;
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
        out.push_back({pe.th32ProcessID, pe.th32ParentProcessID, lower(pe.szExeFile)});
    CloseHandle(snap);
    return out;
}

std::vector<RunningApp> listWindowApps() {
    struct Ctx {
        std::vector<RunningApp> out;
        std::set<std::wstring> seen;
        std::unordered_map<uint32_t, std::wstring> names;
        DWORD self = 0;
    } ctx;
    ctx.self = GetCurrentProcessId();
    for (auto& r : processTable()) ctx.names[r.pid] = r.exe;
    EnumWindows(
        [](HWND w, LPARAM lp) -> BOOL {
            auto& c = *reinterpret_cast<Ctx*>(lp);
            if (c.out.size() >= 200) return FALSE;
            if (!IsWindowVisible(w) || GetWindow(w, GW_OWNER) || (GetWindowLongW(w, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) return TRUE;
            wchar_t title[200];
            const int n = GetWindowTextW(w, title, int(std::size(title)));
            if (n <= 0) return TRUE;
            DWORD pid = 0;
            GetWindowThreadProcessId(w, &pid);
            if (!pid || pid == c.self) return TRUE;
            RunningApp a;
            a.pid = pid;
            a.path = exePathForPid(pid);
            if (a.path.rfind(L"c:\\windows\\", 0) == 0) return TRUE; // Explorer, Settings and the like
            const size_t slash = a.path.find_last_of(L"\\/");
            a.exe = a.path.empty() ? c.names[pid] : (slash == std::wstring::npos ? a.path : a.path.substr(slash + 1));
            if (a.exe.empty() || !c.seen.insert(a.exe).second) return TRUE;
            a.title.assign(title, size_t(n));
            c.out.push_back(std::move(a));
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));
    std::sort(ctx.out.begin(), ctx.out.end(), [](const RunningApp& a, const RunningApp& b) { return a.exe < b.exe; });
    return ctx.out;
}

// IAudioPolicyConfigFactory: undocumented, the interface Windows' own Volume mixer uses for an app's
// "Output device". Only SetPersistedDefaultAudioEndpoint is called; the other slots keep the vtable layout.
// Windows 10 21H2 and later use the first IID, earlier builds the second; the layout is the same.
struct IAudioPolicyConfigFactory : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE add_CtxVolumeChange() = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_CtxVolumeChanged() = 0;
    virtual HRESULT STDMETHODCALLTYPE add_RingerVibrateStateChanged() = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_RingerVibrateStateChange() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetVolumeGroupGainForId() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetVolumeGroupGainForId() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetActiveVolumeGroupForEndpointId() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetVolumeGroupsForEndpoint() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCurrentVolumeContext() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetVolumeGroupMuteForId() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetVolumeGroupMuteForId() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetRingerVibrateState() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetRingerVibrateState() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPreferredChatApplication() = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetPreferredChatApplication() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPreferredChatApplication() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCurrentChatApplications() = 0;
    virtual HRESULT STDMETHODCALLTYPE add_ChatContextChanged() = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_ChatContextChanged() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPersistedDefaultAudioEndpoint(UINT processId, EDataFlow flow, ERole role, HSTRING deviceId) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPersistedDefaultAudioEndpoint(UINT processId, EDataFlow flow, ERole role, HSTRING* deviceId) = 0;
    virtual HRESULT STDMETHODCALLTYPE ClearAllPersistedApplicationDefaultEndpoints() = 0;
};

bool sendAppToDevice(uint32_t pid, const std::wstring& renderId) {
    if (!pid || renderId.empty() || renderId.size() > 200) return false;
    static const wchar_t kClass[] = L"Windows.Media.Internal.AudioPolicyConfig";
    static const GUID kIids[] = {{0xab3d4648, 0xe242, 0x459f, {0xb0, 0x2f, 0x54, 0x1c, 0x70, 0x30, 0x63, 0x24}},
                                 {0x2a59116d, 0x6c4f, 0x45e0, {0xa7, 0x4f, 0x70, 0x7e, 0x3f, 0xef, 0x92, 0x58}}};
    HSTRING cls = nullptr;
    if (FAILED(WindowsCreateString(kClass, UINT32(std::size(kClass) - 1), &cls))) return false;
    IAudioPolicyConfigFactory* f = nullptr;
    for (auto& iid : kIids)
        if (SUCCEEDED(RoGetActivationFactory(cls, iid, reinterpret_cast<void**>(&f))) && f) break;
    WindowsDeleteString(cls);
    if (!f) return false;
    // The factory wants the device's interface path, not the plain endpoint id.
    const std::wstring path = L"\\\\?\\SWD#MMDEVAPI#" + renderId + L"#{e6327cad-dcec-4949-ae8a-991e976a79d2}";
    HSTRING dev = nullptr;
    bool ok = SUCCEEDED(WindowsCreateString(path.c_str(), UINT32(path.size()), &dev));
    if (ok)
        for (ERole r : {eConsole, eMultimedia}) ok = SUCCEEDED(f->SetPersistedDefaultAudioEndpoint(UINT(pid), eRender, r, dev)) && ok;
    if (dev) WindowsDeleteString(dev);
    f->Release();
    return ok;
}

std::vector<AudioSession> listSessions(const std::wstring& renderId) {
    std::vector<AudioSession> out;
    Com<IMMDevice> dev;
    if (!openDevice(renderId, dev)) return out;
    Com<IAudioSessionManager2> mgr;
    if (FAILED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, mgr.putVoid()))) return out;
    Com<IAudioSessionEnumerator> en;
    if (FAILED(mgr->GetSessionEnumerator(en.put()))) return out;
    int n = 0;
    en->GetCount(&n);
    const DWORD self = GetCurrentProcessId();
    std::unordered_map<uint32_t, std::wstring> names; // filled once, only if a process can't be opened
    auto nameFromSnapshot = [&](uint32_t pid) {
        if (names.empty())
            for (auto& r : processTable()) names[r.pid] = r.exe;
        auto it = names.find(pid);
        return it == names.end() ? std::wstring() : it->second;
    };
    for (int i = 0; i < n; ++i) {
        Com<IAudioSessionControl> c;
        if (FAILED(en->GetSession(i, c.put()))) continue;
        Com<IAudioSessionControl2> c2;
        if (FAILED(c->QueryInterface(__uuidof(IAudioSessionControl2), c2.putVoid()))) continue;
        if (c2->IsSystemSoundsSession() == S_OK) continue;
        AudioSessionState st = AudioSessionStateExpired;
        c2->GetState(&st);
        if (st == AudioSessionStateExpired) continue;
        DWORD pid = 0;
        if (FAILED(c2->GetProcessId(&pid)) || pid == 0 || pid == self) continue;
        AudioSession s;
        s.pid = pid;
        s.active = st == AudioSessionStateActive;
        s.path = exePathForPid(pid);
        const size_t slash = s.path.find_last_of(L"\\/");
        s.exe = slash == std::wstring::npos ? s.path : s.path.substr(slash + 1);
        if (s.exe.empty()) s.exe = nameFromSnapshot(pid); // elevated or protected (some games): Windows still gives its name
        LPWSTR name = nullptr;
        if (SUCCEEDED(c2->GetDisplayName(&name)) && name) {
            if (name[0] != L'@') s.display = name; // "@%SystemRoot%..." resource strings aren't friendly
            CoTaskMemFree(name);
        }
        if (s.exe.empty()) continue; // gone
        out.push_back(std::move(s));
    }
    return out;
}

// =============================================================================================
CaptureStream::CaptureStream(Kind k, std::wstring i, uint32_t p, Sink s, int f, int n, Peaks pk)
    : kind(k), id(std::move(i)), pid(p), sink(std::move(s)), first(f), count(n), peaks(std::move(pk)) {
    wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    thread = std::thread([this] { run(); });
}

std::unique_ptr<CaptureStream> CaptureStream::device(const std::wstring& id, Sink sink, int first, int count) {
    auto* c = new CaptureStream(Kind::Device, id, 0, std::move(sink), first, std::clamp(count, 1, 2));
    return std::unique_ptr<CaptureStream>(c);
}
std::unique_ptr<CaptureStream> CaptureStream::probe(const std::wstring& id, Peaks p) {
    return std::unique_ptr<CaptureStream>(new CaptureStream(Kind::Device, id, 0, [](const float*, uint32_t, bool) {}, -2, 2, std::move(p)));
}
std::unique_ptr<CaptureStream> CaptureStream::loopback(const std::wstring& renderId, Sink sink) {
    return std::unique_ptr<CaptureStream>(new CaptureStream(Kind::Loopback, renderId, 0, std::move(sink)));
}
std::unique_ptr<CaptureStream> CaptureStream::process(uint32_t pid, Sink sink) {
    return std::unique_ptr<CaptureStream>(new CaptureStream(Kind::Process, {}, pid, std::move(sink)));
}

CaptureStream::~CaptureStream() {
    quit = true;
    if (wake) SetEvent(static_cast<HANDLE>(wake));
    if (thread.joinable()) thread.join();
    if (wake) CloseHandle(static_cast<HANDLE>(wake));
}

void CaptureStream::run() {
    ComScope com;
    ProAudioThread prio;
    auto fail = [this](std::string e) {
        err = std::move(e);
        state = 2;
    };

    Com<IAudioClient> client;
    HRESULT h = S_OK;
    if (kind == Kind::Process) {
        h = activateProcessLoopback(pid, client);
        if (FAILED(h)) return fail(hr("Per-app capture", h));
    } else {
        Com<IMMDevice> dev;
        if (!openDevice(id, dev)) return fail("Device not found");
        h = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.putVoid());
        if (FAILED(h)) return fail(hr("Activate", h));
    }

    DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    if (kind != Kind::Device) flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
    const REFERENCE_TIME bufferDuration = 200000; // 20 ms
    WAVEFORMATEXTENSIBLE fmt = floatStereo();
    bool pcm16 = false;
    int devCh = 2;
    if (kind == Kind::Device && first != -1) { // all of the device's channels, so we can pick some
        WAVEFORMATEX* mf = nullptr;
        if (SUCCEEDED(client->GetMixFormat(&mf)) && mf) {
            devCh = std::clamp<int>(mf->nChannels, 1, 32);
            DWORD mask = 0;
            if (mf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mf->cbSize >= 22) mask = reinterpret_cast<WAVEFORMATEXTENSIBLE*>(mf)->dwChannelMask;
            CoTaskMemFree(mf);
            fmt.Format.nChannels = WORD(devCh);
            fmt.Format.nBlockAlign = WORD(devCh * 4);
            fmt.Format.nAvgBytesPerSec = kRate * devCh * 4;
            fmt.dwChannelMask = mask;
        }
        if (first >= 0 && first + count > devCh) first = -1, devCh = 2, fmt = floatStereo(); // channel not there: fall back
    }
    h = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, bufferDuration, 0, &fmt.Format, nullptr);
    if (FAILED(h) && kind == Kind::Process) { // some builds only take integer PCM for per-app capture
        WAVEFORMATEX f16 = pcm16Stereo();
        h = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, bufferDuration, 0, &f16, nullptr);
        pcm16 = SUCCEEDED(h);
    }
    if (FAILED(h)) return fail(hr("Initialize", h));
    if (FAILED(h = client->SetEventHandle(static_cast<HANDLE>(wake)))) return fail(hr("SetEventHandle", h));
    Com<IAudioCaptureClient> cap;
    if (FAILED(h = client->GetService(__uuidof(IAudioCaptureClient), cap.putVoid()))) return fail(hr("GetService", h));
    if (FAILED(h = client->Start())) return fail(hr("Start", h));
    state = 1;

    std::vector<float> conv;
    while (!quit) {
        // Loopback of an idle device delivers no events; the timeout keeps us responsive to quit.
        WaitForSingleObject(static_cast<HANDLE>(wake), 100);
        if (quit) break;
        UINT32 packet = 0;
        while (SUCCEEDED(h = cap->GetNextPacketSize(&packet)) && packet > 0) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD fl = 0;
            if (FAILED(h = cap->GetBuffer(&data, &frames, &fl, nullptr, nullptr))) break;
            const bool silent = (fl & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
            if (devCh != 2 || first >= 0 || first == -2) { // picking channels out of a multichannel stream
                const float* src = reinterpret_cast<const float*>(data);
                if (first == -2) { // probe: per-channel peaks, about 10 a second
                    if (probePk.size() != size_t(devCh)) probePk.assign(size_t(devCh), 0.0f);
                    if (!silent)
                        for (UINT32 i = 0; i < frames; ++i)
                            for (int c = 0; c < devCh; ++c) probePk[size_t(c)] = std::max(probePk[size_t(c)], std::abs(src[size_t(i) * devCh + c]));
                    probeFrames += frames;
                    if (probeFrames >= 4800) {
                        if (peaks) peaks(probePk);
                        std::fill(probePk.begin(), probePk.end(), 0.0f);
                        probeFrames = 0;
                    }
                } else if (silent) {
                    sink(nullptr, frames, true);
                } else {
                    conv.resize(size_t(frames) * 2);
                    const int a = std::max(0, first), b = count == 2 ? a + 1 : a;
                    for (UINT32 i = 0; i < frames; ++i) {
                        conv[size_t(i) * 2] = src[size_t(i) * devCh + a];
                        conv[size_t(i) * 2 + 1] = src[size_t(i) * devCh + b];
                    }
                    sink(conv.data(), frames, false);
                }
            } else if (pcm16 && !silent) {
                conv.resize(size_t(frames) * 2);
                const int16_t* s = reinterpret_cast<const int16_t*>(data);
                for (size_t i = 0; i < conv.size(); ++i) conv[i] = float(s[i]) / 32768.0f;
                sink(conv.data(), frames, false);
            } else {
                sink(reinterpret_cast<const float*>(data), frames, silent);
            }
            cap->ReleaseBuffer(frames);
        }
        if (FAILED(h)) { // usually AUDCLNT_E_DEVICE_INVALIDATED: unplugged or format changed
            client->Stop();
            return fail(hr("Capture", h));
        }
    }
    client->Stop();
    state = 2;
}

// =============================================================================================
RenderStream::RenderStream(std::wstring i, Source s, uint32_t ms) : id(std::move(i)), source(std::move(s)), bufferMs(ms) {
    wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    thread = std::thread([this] { run(); });
}

std::unique_ptr<RenderStream> RenderStream::open(const std::wstring& id, Source source, uint32_t bufferMs) {
    return std::unique_ptr<RenderStream>(new RenderStream(id, std::move(source), std::clamp<uint32_t>(bufferMs, 3, 200)));
}

RenderStream::~RenderStream() {
    quit = true;
    if (wake) SetEvent(static_cast<HANDLE>(wake));
    if (thread.joinable()) thread.join();
    if (wake) CloseHandle(static_cast<HANDLE>(wake));
}

void preciseTimers() {
    timeBeginPeriod(1); // held until the process exits
#ifdef PROCESS_POWER_THROTTLING_CURRENT_VERSION
#ifndef PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION
#define PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION 0x4
#endif
    // Microsoft's documented opt-out: ControlMask names the policies, StateMask 0 turns them off.
    PROCESS_POWER_THROTTLING_STATE st{};
    st.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    st.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
    st.StateMask = 0;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &st, sizeof st);
#endif
}

void RenderStream::run() {
    ComScope com;
    ProAudioThread prio;
    auto fail = [this](std::string e) {
        err = std::move(e);
        state = 2;
    };
    Com<IMMDevice> dev;
    if (!openDevice(id, dev)) return fail("Device not found");
    Com<IAudioClient> client;
    HRESULT h = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.putVoid());
    if (FAILED(h)) return fail(hr("Activate", h));
    WAVEFORMATEXTENSIBLE fmt = floatStereo();
    const DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    h = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, REFERENCE_TIME(bufferMs) * 10000, 0, &fmt.Format, nullptr);
    if (FAILED(h)) return fail(hr("Initialize", h));
    if (FAILED(h = client->SetEventHandle(static_cast<HANDLE>(wake)))) return fail(hr("SetEventHandle", h));
    UINT32 total = 0;
    client->GetBufferSize(&total);
    REFERENCE_TIME defPeriod = 0, minPeriod = 0;
    client->GetDevicePeriod(&defPeriod, &minPeriod);
    period = std::max<uint32_t>(32, uint32_t(defPeriod * kRate / 10000000));
    Com<IAudioRenderClient> rc;
    if (FAILED(h = client->GetService(__uuidof(IAudioRenderClient), rc.putVoid()))) return fail(hr("GetService", h));

    // Pre-fill with silence so the device starts cleanly.
    BYTE* data = nullptr;
    if (SUCCEEDED(rc->GetBuffer(total, &data))) rc->ReleaseBuffer(total, AUDCLNT_BUFFERFLAGS_SILENT);
    if (FAILED(h = client->Start())) return fail(hr("Start", h));
    state = 1;

    uint32_t wakes = 0;
    while (!quit) {
        if (WaitForSingleObject(static_cast<HANDLE>(wake), 200) != WAIT_OBJECT_0) continue;
        if (quit) break;
        UINT32 padding = 0;
        if (FAILED(h = client->GetCurrentPadding(&padding))) break;
        if (wakes < 20) ++wakes; // the first wakes after Start can legitimately find it empty
        else if (padding == 0) dry.fetch_add(1, std::memory_order_relaxed); // it played everything we gave it: a gap
        const UINT32 avail = total - padding;
        if (avail == 0) continue;
        if (FAILED(h = rc->GetBuffer(avail, &data))) break;
        source(reinterpret_cast<float*>(data), avail);
        rc->ReleaseBuffer(avail, 0);
    }
    client->Stop();
    if (FAILED(h)) return fail(hr("Render", h));
    state = 2;
}

// =============================================================================================
struct DeviceWatcher::Impl final : public IMMNotificationClient {
    std::function<void()> cb;
    Com<IMMDeviceEnumerator> e;
    LONG refs = 1;

    STDMETHODIMP QueryInterface(REFIID riid, void** out) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMMNotificationClient)) {
            *out = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&refs); }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG n = InterlockedDecrement(&refs);
        if (n == 0) delete this;
        return n;
    }
    STDMETHODIMP OnDeviceStateChanged(LPCWSTR, DWORD) override { return fire(); }
    STDMETHODIMP OnDeviceAdded(LPCWSTR) override { return fire(); }
    STDMETHODIMP OnDeviceRemoved(LPCWSTR) override { return fire(); }
    STDMETHODIMP OnDefaultDeviceChanged(EDataFlow, ERole role, LPCWSTR) override { return role == eConsole ? fire() : S_OK; }
    STDMETHODIMP OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
    HRESULT fire() {
        if (cb) cb();
        return S_OK;
    }
};

DeviceWatcher::DeviceWatcher(std::function<void()> onChange) {
    impl = new Impl();
    impl->cb = std::move(onChange);
    if (!enumerator(impl->e) || FAILED(impl->e->RegisterEndpointNotificationCallback(impl))) {
        impl->Release();
        impl = nullptr;
    }
}

DeviceWatcher::~DeviceWatcher() {
    if (!impl) return;
    impl->e->UnregisterEndpointNotificationCallback(impl);
    impl->cb = nullptr;
    impl->Release();
}

} // namespace jm::win

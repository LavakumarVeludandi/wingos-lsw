// dwm-test.exe: can a program in the session get a window's own picture from
// DWM, DirectX parts included, with no graphics card? Tries
//   dwm-shared: DwmGetDxSharedSurface (undocumented, user32)
//   wgc-poll:   Windows.Graphics.Capture, free-threaded pool, polled (the helper's way)
//   wgc-dxgi:   the same, the texture asked for as IDXGISurface first
//   wgc-event:  the same, frames taken in the FrameArrived handler
// on the biggest visible window whose title has argv[1] in it. Each runs on a
// thread of its own with a time limit, so a hang is reported, not waited for.
// Prints for each: what happened, frames a second, and how dark the top 60
// rows are (a DirectX title or tool bar left black shows as "dark 100%").
// Built and run by share/dwm-test.ps1 (see tools/lab/README.md).
#include <windows.h>
#include <dwmapi.h>
#include <d3d10.h>
#include <d3d11.h>
#include <dxgi.h>
#include <roapi.h>
#include <winstring.h>
#include <wrl/client.h>
#define ____FIReference_1_boolean_INTERFACE_DEFINED__
#include <windows.graphics.capture.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cwchar>
#include <string>

namespace wgc = ABI::Windows::Graphics::Capture;
namespace wdx = ABI::Windows::Graphics::DirectX;
using Microsoft::WRL::ComPtr;

MIDL_INTERFACE("A9B3D012-3DF2-4EE3-B8D1-8695F457D3C1")
IDirect3DDxgiInterfaceAccess : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID iid, void **p) = 0;
};
const IID accessId = {0xa9b3d012, 0x3df2, 0x4ee3, {0xb8, 0xd1, 0x86, 0x95, 0xf4, 0x57, 0xd3, 0xc1}};

HWND target;
std::string result;  // Written by the test thread.
std::atomic<const char *> stage{"start"};

ComPtr<ID3D11Device> device;
ComPtr<ID3D11DeviceContext> context;

bool makeDevice()
{
    const D3D_DRIVER_TYPE kinds[] = {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP};
    for (D3D_DRIVER_TYPE kind : kinds) {
        device.Reset();
        context.Reset();
        if (SUCCEEDED(D3D11CreateDevice(nullptr, kind, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context))) {
            ComPtr<ID3D10Multithread> guarded;
            if (SUCCEEDED(device.As(&guarded))) {
                guarded->SetMultithreadProtected(TRUE);
            }
            return true;
        }
    }
    return false;
}

// How dark the top rows of a texture are, in percent; -1 if it can't be read.
int darkTop(ID3D11Texture2D *texture)
{
    stage = "reading";
    D3D11_TEXTURE2D_DESC d{};
    texture->GetDesc(&d);
    D3D11_TEXTURE2D_DESC s = d;
    s.Height = std::min<UINT>(d.Height, 60);
    s.MipLevels = s.ArraySize = 1;
    s.SampleDesc = {1, 0};
    s.Usage = D3D11_USAGE_STAGING;
    s.BindFlags = 0;
    s.MiscFlags = 0;
    s.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device->CreateTexture2D(&s, nullptr, &staging))) {
        return -1;
    }
    const D3D11_BOX box = {0, 0, 0, s.Width, s.Height, 1};
    context->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, texture, 0, &box);
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) {
        return -1;
    }
    long dark = 0, all = 0;
    for (UINT y = 0; y < s.Height; ++y) {
        const auto *row = reinterpret_cast<const uint32_t *>(static_cast<const char *>(m.pData) + size_t(y) * m.RowPitch);
        for (UINT x = 0; x < s.Width; x += 2) {
            const uint32_t p = row[x];
            dark += ((p >> 16 & 255) + (p >> 8 & 255) + (p & 255)) < 3 * 24;
            ++all;
        }
    }
    context->Unmap(staging.Get(), 0);
    return all ? int(dark * 100 / all) : -1;
}

ComPtr<wgc::IDirect3D11CaptureFramePool> pool;
ComPtr<wgc::IGraphicsCaptureSession> session;
ComPtr<wdx::Direct3D11::IDirect3DDevice> winrt;

bool startCapture()
{
    stage = "device";
    using Make = HRESULT(WINAPI *)(IDXGIDevice *, IInspectable **);
    const auto make = reinterpret_cast<Make>(reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"d3d11.dll"), "CreateDirect3D11DeviceFromDXGIDevice")));
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IInspectable> inspectable;
    if (!makeDevice() || !make || FAILED(device.As(&dxgi)) || FAILED(make(dxgi.Get(), &inspectable)) || FAILED(inspectable.As(&winrt))) {
        return false;
    }
    stage = "factories";
    static const wchar_t poolClass[] = L"Windows.Graphics.Capture.Direct3D11CaptureFramePool", itemClass[] = L"Windows.Graphics.Capture.GraphicsCaptureItem";
    HSTRING_HEADER h1, h2;
    HSTRING poolName = nullptr, itemName = nullptr;
    ComPtr<wgc::IDirect3D11CaptureFramePoolStatics2> pools;
    ComPtr<IGraphicsCaptureItemInterop> items;
    if (FAILED(WindowsCreateStringReference(poolClass, UINT32(wcslen(poolClass)), &h1, &poolName))
        || FAILED(WindowsCreateStringReference(itemClass, UINT32(wcslen(itemClass)), &h2, &itemName))
        || FAILED(RoGetActivationFactory(poolName, IID_PPV_ARGS(&pools))) || FAILED(RoGetActivationFactory(itemName, IID_PPV_ARGS(&items)))) {
        return false;
    }
    stage = "item";
    ComPtr<wgc::IGraphicsCaptureItem> item;
    ABI::Windows::Graphics::SizeInt32 size{};
    if (FAILED(items->CreateForWindow(target, IID_PPV_ARGS(&item))) || FAILED(item->get_Size(&size))) {
        return false;
    }
    stage = "pool";
    if (FAILED(pools->CreateFreeThreaded(winrt.Get(), wdx::DirectXPixelFormat_B8G8R8A8UIntNormalized, 2, size, &pool)) || FAILED(pool->CreateCaptureSession(item.Get(), &session))) {
        return false;
    }
    ComPtr<wgc::IGraphicsCaptureSession2> two;
    if (SUCCEEDED(session.As(&two))) {
        two->put_IsCursorCaptureEnabled(false);
    }
    ComPtr<wgc::IGraphicsCaptureSession3> three;
    if (SUCCEEDED(session.As(&three))) {
        three->put_IsBorderRequired(false);
    }
    stage = "start capture";
    return SUCCEEDED(session->StartCapture());
}

// A frame's texture: through IDirect3DDxgiInterfaceAccess, or (dxgiFirst)
// by asking the surface for IDXGISurface straight away.
HRESULT textureOf(wgc::IDirect3D11CaptureFrame *frame, bool dxgiFirst, ComPtr<ID3D11Texture2D> &texture)
{
    stage = "surface";
    ComPtr<wdx::Direct3D11::IDirect3DSurface> surface;
    HRESULT hr = frame->get_Surface(&surface);
    if (FAILED(hr)) {
        return hr;
    }
    if (dxgiFirst) {
        stage = "QueryInterface IDXGISurface";
        ComPtr<IDXGISurface> dxgi;
        hr = surface->QueryInterface(IID_PPV_ARGS(&dxgi));
        if (SUCCEEDED(hr)) {
            stage = "IDXGISurface to texture";
            return dxgi.As(&texture);
        }
    }
    stage = "QueryInterface access";
    ComPtr<IDirect3DDxgiInterfaceAccess> access;
    hr = surface->QueryInterface(accessId, reinterpret_cast<void **>(access.GetAddressOf()));
    if (FAILED(hr)) {
        return hr;
    }
    stage = "GetInterface";
    return access->GetInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void **>(texture.ReleaseAndGetAddressOf()));
}

std::string hex(HRESULT hr)
{
    char s[16];
    std::snprintf(s, sizeof(s), "%08lx", static_cast<unsigned long>(hr));
    return s;
}

DWORD WINAPI wgcPoll(void *arg)
{
    const bool dxgiFirst = arg != nullptr;
    RoInitialize(RO_INIT_MULTITHREADED);
    if (!startCapture()) {
        result = std::string("failed at ") + stage.load();
        return 0;
    }
    int frames = 0, dark = -1;
    const ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < 3000) {
        stage = "TryGetNextFrame";
        ComPtr<wgc::IDirect3D11CaptureFrame> frame;
        if (FAILED(pool->TryGetNextFrame(&frame)) || !frame) {
            Sleep(2);
            continue;
        }
        ComPtr<ID3D11Texture2D> texture;
        const HRESULT hr = textureOf(frame.Get(), dxgiFirst, texture);
        if (FAILED(hr)) {
            result = std::string("texture failed at ") + stage.load() + " " + hex(hr);
            return 0;
        }
        if (frames++ == 0) {
            dark = darkTop(texture.Get());
        }
    }
    result = "works: " + std::to_string(frames) + " frames in 3 s (only when it changes), top dark " + std::to_string(dark) + "%";
    return 0;
}

// FrameArrived, handled where Windows raises it.
using ArrivedHandler = ABI::Windows::Foundation::ITypedEventHandler<wgc::Direct3D11CaptureFramePool *, IInspectable *>;
struct Arrived : ArrivedHandler
{
    std::atomic<int> frames{0}, dark{-1};
    std::string failed;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **p) override
    {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(ArrivedHandler) || iid == __uuidof(IAgileObject)) {
            *p = this;
            return S_OK;
        }
        *p = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }  // Lives as long as the program.
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE Invoke(wgc::IDirect3D11CaptureFramePool *from, IInspectable *) override
    {
        ComPtr<wgc::IDirect3D11CaptureFrame> frame;
        if (FAILED(from->TryGetNextFrame(&frame)) || !frame) {
            return S_OK;
        }
        ComPtr<ID3D11Texture2D> texture;
        if (FAILED(textureOf(frame.Get(), false, texture))) {
            failed = stage.load();
            return S_OK;
        }
        if (frames++ == 0) {
            dark = darkTop(texture.Get());
        }
        return S_OK;
    }
} arrived;

DWORD WINAPI wgcEvent(void *)
{
    RoInitialize(RO_INIT_MULTITHREADED);
    if (!startCapture()) {
        result = std::string("failed at ") + stage.load();
        return 0;
    }
    EventRegistrationToken token{};
    stage = "add_FrameArrived";
    if (FAILED(pool->add_FrameArrived(&arrived, &token))) {
        result = "add_FrameArrived failed";
        return 0;
    }
    stage = "waiting for frames";
    Sleep(3000);
    result = arrived.failed.empty() ? "works: " + std::to_string(arrived.frames.load()) + " frames in 3 s, top dark " + std::to_string(arrived.dark.load()) + "%"
                                    : "a frame came, then stopped at " + arrived.failed;
    return 0;
}

DWORD WINAPI dwmShared(void *)
{
    using Get = BOOL(WINAPI *)(HWND, HANDLE *, LUID *, ULONG *, ULONG *, ULONGLONG *);
    const auto get = reinterpret_cast<Get>(reinterpret_cast<void *>(GetProcAddress(LoadLibraryW(L"user32.dll"), "DwmGetDxSharedSurface")));
    if (!get) {
        result = "user32 has no DwmGetDxSharedSurface";
        return 0;
    }
    stage = "DwmGetDxSharedSurface";
    HANDLE handle = nullptr;
    LUID adapter{};
    ULONG format = 0, flags = 0;
    ULONGLONG update = 0;
    if (!get(target, &handle, &adapter, &format, &flags, &update) || !handle) {
        result = "no shared surface for this window (error " + std::to_string(GetLastError()) + ")";
        return 0;
    }
    stage = "device";
    if (!device && !makeDevice()) {
        result = "no device";
        return 0;
    }
    stage = "OpenSharedResource";
    ComPtr<ID3D11Texture2D> texture;
    const HRESULT hr = device->OpenSharedResource(handle, IID_PPV_ARGS(&texture));
    if (FAILED(hr)) {
        result = "OpenSharedResource failed " + hex(hr);
        return 0;
    }
    const int dark = darkTop(texture.Get());
    int reads = 0;
    const ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < 1000) {
        darkTop(texture.Get());
        ++reads;
    }
    result = "works: top dark " + std::to_string(dark) + "%, " + std::to_string(reads) + " reads a second";
    return 0;
}

BOOL CALLBACK pick(HWND w, LPARAM text)
{
    wchar_t title[256] = {};
    RECT r{};
    static long best = 0;
    if (IsWindowVisible(w) && GetWindowTextW(w, title, 256) && std::wcsstr(title, reinterpret_cast<const wchar_t *>(text)) && GetWindowRect(w, &r)
        && (r.right - r.left) * (r.bottom - r.top) > best) {
        best = (r.right - r.left) * (r.bottom - r.top);
        target = w;
    }
    return TRUE;
}

int wmain(int argc, wchar_t **argv)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const wchar_t *want = argc > 1 ? argv[1] : L"Notepad";
    for (int i = 0; i < 100 && !target; ++i) {
        EnumWindows(pick, reinterpret_cast<LPARAM>(want));
        Sleep(target ? 0 : 200);
    }
    if (!target) {
        std::printf("no window\n");
        return 1;
    }
    struct Test
    {
        const char *name;
        LPTHREAD_START_ROUTINE run;
        void *arg;
    } tests[] = {{"dwm-shared", dwmShared, nullptr}, {"wgc-poll", wgcPoll, nullptr}, {"wgc-dxgi", wgcPoll, reinterpret_cast<void *>(1)}, {"wgc-event", wgcEvent, nullptr}};
    for (const Test &t : tests) {
        result.clear();
        stage = "start";
        HANDLE thread = CreateThread(nullptr, 0, t.run, t.arg, 0, nullptr);
        const bool hung = WaitForSingleObject(thread, 10000) == WAIT_TIMEOUT;
        std::printf("%s: %s\n", t.name, hung ? (std::string("HUNG at ") + stage.load()).c_str() : result.c_str());
        std::fflush(stdout);
        if (hung) {
            break;  // What it holds may hang the rest.
        }
        pool.Reset();
        session.Reset();
    }
    ExitProcess(0);
}

// lsw-capture.exe: windows' pictures as DWM composes them (Windows.Graphics.Capture,
// so what DirectX draws too), for lsw-bridge to send over the fast lane.
// lsw-bridge starts it with its standard output on a pipe and reads from there;
// it ends when that pipe closes, or with lsw-bridge (a job). It is a program of
// its own because inside lsw-bridge the same calls fault. It sends every window
// shown, as often as it changes, each time only the rectangle that changed:
// u32 window, u16 width and height of the window, u16 x, y, width and height of
// the rectangle, then its rows of BGRA.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <windows.h>
#include <dwmapi.h>
#include <d3d10.h>
#include <d3d11.h>
#include <dxgi.h>
#include <roapi.h>
#include <winstring.h>
#include <wrl/client.h>
// MinGW's windows.foundation.h defines IReference<unsigned char> twice (as
// boolean and as UINT8); the boolean one is skipped, nothing here uses it.
#define ____FIReference_1_boolean_INTERFACE_DEFINED__
#include <windows.graphics.capture.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <map>
#include <memory>
#include <string>
#include <vector>

// Not in MinGW's headers. Outside the anonymous namespace: in it, GCC sees that
// nothing here implements GetInterface and turns the call into a jump to nowhere.
MIDL_INTERFACE("A9B3D012-3DF2-4EE3-B8D1-8695F457D3C1")
IDirect3DDxgiInterfaceAccess : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID iid, void **p) = 0;
};

// Windows 11 24H2 and later (not in MinGW's headers either): how often at most
// a capture hands over frames. Left alone, it gives about 36 a second where
// Remote Desktop shows 60 (the id as FFmpeg's vsrc_gfxcapture has it).
namespace ABI::Windows::Graphics::Capture
{
MIDL_INTERFACE("67C0EA62-1F85-5061-925A-239BE0AC09CB")
IGraphicsCaptureSession5 : public IInspectable
{
    virtual HRESULT STDMETHODCALLTYPE get_MinUpdateInterval(ABI::Windows::Foundation::TimeSpan *value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_MinUpdateInterval(ABI::Windows::Foundation::TimeSpan value) = 0;
};
}
__CRT_UUID_DECL(ABI::Windows::Graphics::Capture::IGraphicsCaptureSession5, 0x67c0ea62, 0x1f85, 0x5061, 0x92, 0x5a, 0x23, 0x9b, 0xe0, 0xac, 0x09, 0xcb)

namespace
{
namespace wgc = ABI::Windows::Graphics::Capture;
namespace wdx = ABI::Windows::Graphics::DirectX;
using Microsoft::WRL::ComPtr;

const IID accessId = {0xa9b3d012, 0x3df2, 0x4ee3, {0xb8, 0xd1, 0x86, 0x95, 0xf4, 0x57, 0xd3, 0xc1}};

FILE *logFile = nullptr;
// Where the time goes, reported each minute: frames, bytes, and ticks spent.
LARGE_INTEGER tickRate;
long long frames = 0, bytesSent = 0, inCopy = 0, inCompare = 0, inWrite = 0;
long long ticks()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}

void say(const std::string &what)
{
    if (logFile) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        std::fprintf(logFile, "%02d:%02d:%02d %s\n", t.wHour, t.wMinute, t.wSecond, what.c_str());
        std::fflush(logFile);
    }
}

// One Direct3D device (Windows' basic one where there is no graphics card) for every window.
ComPtr<ID3D11Device> device;
ComPtr<ID3D11DeviceContext> context;
ComPtr<wdx::Direct3D11::IDirect3DDevice> winrt;
ComPtr<wgc::IDirect3D11CaptureFramePoolStatics2> pools;
ComPtr<IGraphicsCaptureItemInterop> items;

bool startDevice()
{
    const D3D_DRIVER_TYPE kinds[] = {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP};
    for (D3D_DRIVER_TYPE kind : kinds) {
        if (!device && FAILED(D3D11CreateDevice(nullptr, kind, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context))) {
            device.Reset();
        }
    }
    ComPtr<ID3D10Multithread> guarded;
    if (device && SUCCEEDED(device.As(&guarded))) {
        guarded->SetMultithreadProtected(TRUE);  // Windows' capture threads use it too.
    }
    using Make = HRESULT(WINAPI *)(IDXGIDevice *, IInspectable **);
    const auto make = reinterpret_cast<Make>(reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"d3d11.dll"), "CreateDirect3D11DeviceFromDXGIDevice")));
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IInspectable> inspectable;
    if (!device || !make || FAILED(device.As(&dxgi)) || FAILED(make(dxgi.Get(), &inspectable)) || FAILED(inspectable.As(&winrt))) {
        return false;
    }
    static const wchar_t poolClass[] = L"Windows.Graphics.Capture.Direct3D11CaptureFramePool", itemClass[] = L"Windows.Graphics.Capture.GraphicsCaptureItem";
    HSTRING_HEADER h1, h2;
    HSTRING poolName = nullptr, itemName = nullptr;
    return SUCCEEDED(WindowsCreateStringReference(poolClass, UINT32(wcslen(poolClass)), &h1, &poolName))
        && SUCCEEDED(WindowsCreateStringReference(itemClass, UINT32(wcslen(itemClass)), &h2, &itemName))
        && SUCCEEDED(RoGetActivationFactory(poolName, IID_PPV_ARGS(&pools))) && SUCCEEDED(RoGetActivationFactory(itemName, IID_PPV_ARGS(&items)));
}

// A window being captured, and what was sent of it last.
struct Captured
{
    HWND window = nullptr;
    ComPtr<wgc::IGraphicsCaptureItem> item;
    ComPtr<wgc::IDirect3D11CaptureFramePool> pool;
    ComPtr<wgc::IGraphicsCaptureSession> session;
    ComPtr<ID3D11Texture2D> staging;
    ABI::Windows::Graphics::SizeInt32 poolSize{};
    int w = 0, h = 0;
    std::vector<uint32_t> before;
    bool restart = false;  // It changed size: started again, the next time round.

    explicit Captured(HWND to) : window(to) {}
    Captured(const Captured &) = delete;
    Captured &operator=(const Captured &) = delete;
    ~Captured()
    {
        ComPtr<ABI::Windows::Foundation::IClosable> closable;
        if (session && SUCCEEDED(session.As(&closable))) {
            closable->Close();
        }
        if (pool && SUCCEEDED(pool.As(&closable))) {
            closable->Close();
        }
    }

    bool start()
    {
        if (FAILED(items->CreateForWindow(window, IID_PPV_ARGS(&item))) || FAILED(item->get_Size(&poolSize))
            || FAILED(pools->CreateFreeThreaded(winrt.Get(), wdx::DirectXPixelFormat_B8G8R8A8UIntNormalized, 2, poolSize, &pool))
            || FAILED(pool->CreateCaptureSession(item.Get(), &session))) {
            return false;
        }
        ComPtr<wgc::IGraphicsCaptureSession2> two;
        if (SUCCEEDED(session.As(&two))) {
            two->put_IsCursorCaptureEnabled(false);  // Linux draws the pointer.
        }
        ComPtr<wgc::IGraphicsCaptureSession3> three;
        if (SUCCEEDED(session.As(&three))) {
            three->put_IsBorderRequired(false);  // No yellow frame round it (Windows 11).
        }
        ComPtr<wgc::IGraphicsCaptureSession5> five;
        if (SUCCEEDED(session.As(&five))) {
            five->put_MinUpdateInterval(ABI::Windows::Foundation::TimeSpan{40000});  // 4 ms, in 100 ns steps.
        }
        return SUCCEEDED(session->StartCapture());
    }
};

HANDLE out = nullptr;

bool writeOut(const void *data, size_t size)
{
    for (auto *p = static_cast<const char *>(data); size > 0;) {
        DWORD wrote = 0;
        if (!WriteFile(out, p, DWORD(std::min<size_t>(size, 1 << 20)), &wrote, nullptr) || wrote == 0) {
            return false;
        }
        p += wrote;
        size -= wrote;
    }
    return true;
}

// Sends what changed in the window since last time, if Windows composed it
// anew (then sets `changed`); false once lsw-bridge has gone.
bool sendChanges(Captured &k, bool &changed)
{
    ComPtr<wgc::IDirect3D11CaptureFrame> frame;
    if (FAILED(k.pool->TryGetNextFrame(&frame)) || !frame) {
        return true;
    }
    ComPtr<wdx::Direct3D11::IDirect3DSurface> surface;
    ComPtr<IDirect3DDxgiInterfaceAccess> access;
    ComPtr<ID3D11Texture2D> texture;
    if (FAILED(frame->get_Surface(&surface)) || FAILED(surface->QueryInterface(accessId, reinterpret_cast<void **>(access.GetAddressOf())))
        || FAILED(access->GetInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void **>(texture.GetAddressOf())))) {
        return true;
    }
    ABI::Windows::Graphics::SizeInt32 size{};
    if (FAILED(frame->get_ContentSize(&size))) {
        return true;
    }
    if (size.Width != k.poolSize.Width || size.Height != k.poolSize.Height) {
        k.restart = true;  // A pool of the new size; this frame is skipped.
        return true;
    }
    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    const int w = std::min(int(desc.Width), size.Width), h = std::min(int(desc.Height), size.Height);
    if (w < 1 || h < 1 || w > 0xffff || h > 0xffff) {
        return true;
    }
    if (w != k.w || h != k.h) {
        D3D11_TEXTURE2D_DESC s{};
        s.Width = UINT(w);
        s.Height = UINT(h);
        s.MipLevels = s.ArraySize = 1;
        s.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        s.SampleDesc.Count = 1;
        s.Usage = D3D11_USAGE_STAGING;
        s.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        k.staging.Reset();
        if (FAILED(device->CreateTexture2D(&s, nullptr, &k.staging))) {
            k.w = k.h = 0;
            return true;
        }
        k.w = w;
        k.h = h;
        k.before.assign(size_t(w) * h, 0x01020304);  // So all of it goes the first time.
    }
    ++frames;
    const long long t0 = ticks();
    const D3D11_BOX box = {0, 0, 0, UINT(w), UINT(h), 1};
    context->CopySubresourceRegion(k.staging.Get(), 0, 0, 0, 0, texture.Get(), 0, &box);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(k.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
        return true;
    }
    const long long t1 = ticks();
    inCopy += t1 - t0;
    auto row = [&](int y) { return reinterpret_cast<const uint32_t *>(static_cast<const char *>(mapped.pData) + size_t(y) * mapped.RowPitch); };
    uint32_t *before = k.before.data();
    int top = 0, bottom = h;
    while (top < h && !std::memcmp(row(top), before + size_t(top) * w, size_t(w) * 4)) {
        ++top;
    }
    while (bottom > top && !std::memcmp(row(bottom - 1), before + size_t(bottom - 1) * w, size_t(w) * 4)) {
        --bottom;
    }
    int left = w, right = 0;
    for (int y = top; y < bottom; ++y) {
        const uint32_t *a = row(y), *b = before + size_t(y) * w;
        for (int x = 0; x < left; ++x) {
            if (a[x] != b[x]) {
                left = x;
                break;
            }
        }
        for (int x = w - 1; x >= right; --x) {
            if (a[x] != b[x]) {
                right = x + 1;
                break;
            }
        }
    }
    if (top == h || right <= left) {
        context->Unmap(k.staging.Get(), 0);
        return true;
    }
    std::vector<uint32_t> picture(4 + size_t(right - left) * (bottom - top));  // The head, then the rows.
    uint16_t head[8];
    const auto id = uint32_t(reinterpret_cast<uintptr_t>(k.window));
    std::memcpy(head, &id, 4);
    head[2] = uint16_t(w), head[3] = uint16_t(h), head[4] = uint16_t(left), head[5] = uint16_t(top), head[6] = uint16_t(right - left), head[7] = uint16_t(bottom - top);
    std::memcpy(picture.data(), head, sizeof(head));
    for (int y = top; y < bottom; ++y) {
        std::memcpy(picture.data() + 4 + size_t(y - top) * (right - left), row(y) + left, size_t(right - left) * 4);
        std::memcpy(before + size_t(y) * w + left, row(y) + left, size_t(right - left) * 4);
    }
    context->Unmap(k.staging.Get(), 0);
    changed = true;
    const long long t2 = ticks();
    inCompare += t2 - t1;
    const bool ok = writeOut(picture.data(), picture.size() * 4);
    inWrite += ticks() - t2;
    bytesSent += picture.size() * 4;
    return ok;
}

BOOL CALLBACK listShown(HWND window, LPARAM to)
{
    BOOL cloaked = FALSE;
    RECT r{};
    if (IsWindowVisible(window) && !IsIconic(window) && GetWindowRect(window, &r) && r.right - r.left > 1 && r.bottom - r.top > 1
        && !(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)) == S_OK && cloaked)) {
        reinterpret_cast<std::vector<HWND> *>(to)->push_back(window);
    }
    return TRUE;
}
}  // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);  // Pictures at the real size.
    wchar_t temp[MAX_PATH];
    const DWORD n = GetTempPathW(MAX_PATH, temp);
    if (n > 0 && n < MAX_PATH - 20) {
        logFile = _wfopen((std::wstring(temp) + L"lsw-capture.log").c_str(), L"a");
    }
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!out || out == INVALID_HANDLE_VALUE || GetFileType(out) != FILE_TYPE_PIPE) {
        say("not started by lsw-bridge: no pipe");
        return 2;
    }
    QueryPerformanceFrequency(&tickRate);
    RoInitialize(RO_INIT_MULTITHREADED);
    if (!startDevice()) {
        say("Windows.Graphics.Capture doesn't work here");
        return 1;
    }
    say("started");
    std::map<HWND, std::unique_ptr<Captured>> shown;
    // Sleep() steps in 15.6 ms (64 a second); this timer doesn't.
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    LARGE_INTEGER frequency, last{}, now, busy{};
    QueryPerformanceFrequency(&frequency);
    bool open = true;
    for (unsigned tick = 0; open; ++tick) {
        // Every 2 ms for a moment after something changed (a frame is then at
        // most that old when it goes), else every 8. Windows hands a frame over
        // only when the window changed, so asking costs next to nothing.
        QueryPerformanceCounter(&now);
        const bool quick = now.QuadPart - busy.QuadPart < frequency.QuadPart / 5;
        const LONGLONG wait = last.QuadPart + frequency.QuadPart / (quick ? 500 : 120) - now.QuadPart;
        if (wait > 0) {
            LARGE_INTEGER due;
            due.QuadPart = -(wait * 10000000 / frequency.QuadPart);
            if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
                WaitForSingleObject(timer, INFINITE);
            } else {
                Sleep(1);
            }
        }
        QueryPerformanceCounter(&last);
        if (tick % 16 == 0) {  // New windows and gone ones, about 10 times a second.
            std::vector<HWND> windows;
            EnumWindows(listShown, reinterpret_cast<LPARAM>(&windows));
            for (auto it = shown.begin(); it != shown.end();) {
                it = std::find(windows.begin(), windows.end(), it->first) == windows.end() ? shown.erase(it) : std::next(it);
            }
            for (HWND window : windows) {
                if (!shown.count(window)) {
                    auto k = std::make_unique<Captured>(window);
                    if (k->start()) {
                        shown.emplace(window, std::move(k));
                    }
                }
            }
        }
        static long long told = ticks();
        if (ticks() - told >= 60 * tickRate.QuadPart && frames) {
            const double ms = 1000.0 / double(tickRate.QuadPart) / double(std::max(frames, 1LL));
            char line[160];
            std::snprintf(line, sizeof(line), "%lld frames in a minute, %.1f MB/s; per frame ms: copy %.2f, compare %.2f, write %.2f", frames, bytesSent / 60e6, inCopy * ms,
                          inCompare * ms, inWrite * ms);
            say(line);
            frames = bytesSent = inCopy = inCompare = inWrite = 0;
            told = ticks();
        }
        bool changed = false;
        for (auto &[window, k] : shown) {
            if (k->restart) {
                k = std::make_unique<Captured>(window);
                if (!k->start()) {
                    k->restart = true;  // Tried again the next time round.
                    continue;
                }
            }
            if (!sendChanges(*k, changed)) {
                say("lsw-bridge stopped reading, error " + std::to_string(GetLastError()));
                open = false;
                break;
            }
        }
        if (changed) {
            QueryPerformanceCounter(&busy);
        }
    }
    say("ended");
    return 0;
}

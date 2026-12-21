// d3d-spin.exe: a window titled lsw-lab drawn with Direct3D 11 (flip model,
// one present per refresh) for 12 seconds, a bar moving across it: does a
// DirectX window get more than the ~33 pictures a second a GDI one does?
// Writes its presents a second to \\tsclient\lab\out.txt.
#include <windows.h>
#include <d3d11.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <initializer_list>
#include <cstdio>

int WINAPI wWinMain(HINSTANCE self, HINSTANCE, PWSTR, int)
{
    WNDCLASSW c{};
    c.lpfnWndProc = DefWindowProcW;
    c.hInstance = self;
    c.lpszClassName = L"d3d-spin";
    RegisterClassW(&c);
    HWND w = CreateWindowW(L"d3d-spin", L"lsw-lab", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 900, 600, nullptr, nullptr, self, nullptr);
    ID3D11Device *device = nullptr;
    ID3D11DeviceContext *context = nullptr;
    for (D3D_DRIVER_TYPE kind : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
        if (!device) {
            D3D11CreateDevice(nullptr, kind, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context);
        }
    }
    IDXGIDevice *dxgi = nullptr;
    IDXGIAdapter *adapter = nullptr;
    IDXGIFactory2 *factory = nullptr;
    IDXGISwapChain1 *chain = nullptr;
    DXGI_SWAP_CHAIN_DESC1 d{};
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 2;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    if (!device || FAILED(device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void **>(&dxgi))) || FAILED(dxgi->GetAdapter(&adapter))
        || FAILED(adapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void **>(&factory))) || FAILED(factory->CreateSwapChainForHwnd(device, w, &d, nullptr, nullptr, &chain))) {
        return 1;
    }
    const DWORD start = GetTickCount();
    unsigned n = 0;
    for (MSG m; GetTickCount() - start < 12000; ++n) {
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            DispatchMessageW(&m);
        }
        ID3D11Texture2D *back = nullptr;
        ID3D11RenderTargetView *view = nullptr;
        chain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void **>(&back));
        device->CreateRenderTargetView(back, nullptr, &view);
        const float white[4] = {1, 1, 1, 1}, black[4] = {0, 0, 0, 1};
        context->ClearRenderTargetView(view, white);
        // A bar: cleared black through a scissor-less trick, a second view on a box.
        D3D11_RECT box = {LONG(n * 7 % 800), 200, LONG(n * 7 % 800 + 40), 240};
        ID3D11DeviceContext1 *one = nullptr;
        if (SUCCEEDED(context->QueryInterface(__uuidof(ID3D11DeviceContext1), reinterpret_cast<void **>(&one)))) {
            one->ClearView(view, black, &box, 1);
            one->Release();
        }
        chain->Present(1, 0);
        view->Release();
        back->Release();
    }
    FILE *o = _wfopen(L"\\\\tsclient\\lab\\out.txt", L"w");
    if (o) {
        std::fprintf(o, "presents a second: %u\ndone\n", n / 12);
        std::fclose(o);
    }
    return 0;
}

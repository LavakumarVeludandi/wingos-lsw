// dwm-rate.exe: what Windows' compositor (DWM) thinks the refresh rate is, and
// how many frames it composes and shows a second, from its own counters; and
// each display's mode. Writes to \\tsclient\lab\out.txt. Run while something
// redraws (heavy.ps1), to see where the ~32 frames a second come from.
#include <windows.h>
#include <dwmapi.h>
#include <cstdio>
#include <cwchar>

int wmain()
{
    FILE *o = _wfopen(L"\\\\tsclient\\lab\\out.txt", L"w");
    if (!o) {
        return 1;
    }
    for (DWORD i = 0;; ++i) {
        DISPLAY_DEVICEW d{};
        d.cb = sizeof(d);
        if (!EnumDisplayDevicesW(nullptr, i, &d, 0)) {
            break;
        }
        DEVMODEW m{};
        m.dmSize = sizeof(m);
        if (EnumDisplaySettingsW(d.DeviceName, ENUM_CURRENT_SETTINGS, &m)) {
            std::fwprintf(o, L"display %ls (%ls)%ls: %lux%lu at %lu Hz\n", d.DeviceName, d.DeviceString,
                          (d.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) ? L" on the desktop" : L"", m.dmPelsWidth, m.dmPelsHeight, m.dmDisplayFrequency);
        }
    }
    DWM_TIMING_INFO a{}, b{};
    a.cbSize = b.cbSize = sizeof(DWM_TIMING_INFO);
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    HRESULT hr = DwmGetCompositionTimingInfo(nullptr, &a);
    Sleep(3000);
    hr = SUCCEEDED(hr) ? DwmGetCompositionTimingInfo(nullptr, &b) : hr;
    if (FAILED(hr)) {
        std::fwprintf(o, L"DwmGetCompositionTimingInfo failed: %08lx\n", static_cast<unsigned long>(hr));
    } else {
        const double s = double(b.qpcRefreshPeriod) / double(f.QuadPart);
        std::fwprintf(o, L"DWM: refresh rate %u/%u, refresh period %.2f ms\n", b.rateRefresh.uiNumerator, b.rateRefresh.uiDenominator, s * 1000);
        std::fwprintf(o, L"DWM in 3 s: refreshes %llu, frames composed %llu, frames shown %llu, dropped %llu, missed %llu\n",
                      static_cast<unsigned long long>(b.cRefresh - a.cRefresh), static_cast<unsigned long long>(b.cFrame - a.cFrame),
                      static_cast<unsigned long long>(b.cFramesDisplayed - a.cFramesDisplayed), static_cast<unsigned long long>(b.cFramesDropped - a.cFramesDropped),
                      static_cast<unsigned long long>(b.cFramesMissed - a.cFramesMissed));
        std::fwprintf(o, L"DWM: composition rate %u/%u\n", b.rateCompose.uiNumerator, b.rateCompose.uiDenominator);
    }
    BOOL on = FALSE;
    DwmIsCompositionEnabled(&on);
    std::fwprintf(o, L"composition %d, remote session %d\ndone\n", on, GetSystemMetrics(SM_REMOTESESSION));
    std::fclose(o);
    return 0;
}

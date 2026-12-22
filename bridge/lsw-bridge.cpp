// lsw-bridge: WingOS – Linux Subsystem for Windows' helper inside Windows.
// It talks to lsw-client over the LSWBRG channel of the RDP connection (see
// client/src/bridgeproto.h for the message format) and waits for the next
// connection when one ends. One per session; no window.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <bcrypt.h>
#include <appmodel.h>
#include <knownfolders.h>
#include <ole2.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <shldisp.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <wtsapi32.h>
#include <dwmapi.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <atomic>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <deque>
#include <vector>
#include <string>

namespace
{
constexpr char channelName[] = "LSWBRG";
constexpr uint32_t maxFrame = 48u * 1024 * 1024;
// Raised when the helper changes: an older one running is replaced.
constexpr char version[] = "86";
constexpr wchar_t mutexName[] = L"Local\\lsw-bridge";
constexpr wchar_t quitName[] = L"Local\\lsw-bridge-quit";
constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t runValue[] = L"WingOS lsw-bridge";

enum Type : uint8_t { Hello = 1, ClipHtml = 2, AppList = 3, Watch = 4, Ended = 5, DropFiles = 6, DropDone = 7, DragProbe = 8, DragOffer = 9, DragCopied = 10, DragEnd = 11, Folders = 12, FoldersDone = 13, OpenInLinux = 14, Links = 15,
                   Attention = 16, ForceQuit = 17, Theme = 18, LinuxApps = 19, Notify = 20,
                   Disks = 21, TunnelOpen = 22, TunnelData = 23, TunnelAck = 24, TunnelClose = 25, Details = 26, AppTypes = 27,
                   Lane = 28, LaneOpen = 29, LaneFailed = 30, Pointer = 31, LaneFiles = 32, ClipFiles = 33, ClipRead = 34, AppsAgain = 35, Pictures = 36, PointerNow = 37 };
constexpr size_t maxHtml = 32u * 1024 * 1024;
constexpr DWORD pendingMs = 60 * 1000;
constexpr UINT tryPending = WM_APP + 1;

// The connection now, shared by the channel thread and the clipboard's.
CRITICAL_SECTION channelLock;
HANDLE current = nullptr;
HWND listener = nullptr;
UINT htmlFormat = 0;

// HTML from Linux for the copy whose text has pendingHash.
CRITICAL_SECTION pendingLock;
std::string pendingHtml;
uint64_t pendingHash = 0;
DWORD pendingAt = 0;
// The clipboard after our own change, not to be read as a new copy.
DWORD ownSequence = 0;

FILE *logFile = nullptr;
// Set when a connection starts: the app list goes to it.
HANDLE connectedEvent = nullptr;

void say(const char *what, const char *detail = "")
{
    if (!logFile) {
        return;
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    std::fprintf(logFile, "%02d:%02d:%02d %s%s\n", t.wHour, t.wMinute, t.wSecond, what, detail);
    std::fflush(logFile);
}

uint64_t textHash(const wchar_t *text, size_t units)
{
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < units && text[i]; ++i) {
        for (const unsigned char c : {(unsigned char)(text[i] & 0xff), (unsigned char)(text[i] >> 8)}) {
            h ^= c;
            h *= 1099511628211ull;
        }
    }
    return h;
}

std::string withHash(uint64_t hash, const std::string &payload)
{
    std::string out;
    for (int i = 0; i < 8; ++i) {
        out.push_back(char((hash >> (8 * i)) & 0xff));
    }
    return out + payload;
}

bool sendFrame(HANDLE channel, uint8_t type, const std::string &payload)
{
    const uint32_t n = uint32_t(payload.size()) + 1;
    std::string out;
    out.reserve(n + 4);
    for (int i = 0; i < 4; ++i) {
        out.push_back(char((n >> (8 * i)) & 0xff));
    }
    out.push_back(char(type));
    out += payload;
    static const HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);  // Writes are one at a time (channelLock).
    size_t at = 0;
    while (at < out.size()) {
        DWORD written = 0;
        OVERLAPPED io{};
        io.hEvent = done;
        if (!WriteFile(channel, out.data() + at, DWORD(std::min<size_t>(out.size() - at, 64 * 1024)), nullptr, &io) && GetLastError() != ERROR_IO_PENDING) {
            return false;
        }
        if (!GetOverlappedResult(channel, &io, &written, TRUE) || written == 0) {
            return false;
        }
        at += written;
    }
    return true;
}

bool sendNow(uint8_t type, const std::string &payload)
{
    EnterCriticalSection(&channelLock);
    const bool ok = current && sendFrame(current, type, payload);
    LeaveCriticalSection(&channelLock);
    return ok;
}

DWORD WINAPI watchThread(void *arg);
DWORD WINAPI dropThread(void *arg);
uint8_t pointerShape();
void renew();
DWORD WINAPI foldersThread(void *arg);
void sendLinksToLinux(bool on);
void forceQuit(uint32_t pid, const std::string &storeApp);
DWORD WINAPI linuxAppsThread(void *arg);
void setTheme(bool dark);
void sendDisks();
void copiedInLinuxNow(const std::string &payload);
// Puts Linux's copied files on the clipboard over the fast lane (copiedLoop).
DWORD WINAPI copiedLoop(void *);
DWORD WINAPI clipReadThread(void *arg);
DWORD copiedThread = 0;
constexpr UINT copiedMessage = WM_APP + 4;
void tunnel(uint8_t type, const std::string &payload);
void closeTunnels();
void setLane(const std::string &payload);
DWORD WINAPI laneThread(void *arg);
void startPictures(const std::string &number);
DWORD WINAPI detailsThread(void *arg);
std::string utf8(const std::wstring &w);
std::wstring lower(std::wstring s);
uint64_t fileTime(const FILETIME &t);
// The drag-out thread and what it is told (see "drags out").
DWORD dragOutThread = 0;
constexpr UINT probeMessage = WM_APP + 2;
std::atomic<uint32_t> dragLane{0};  // Where that drag's files go over the fast lane.
uint32_t numberAt(const std::string &in, size_t at);
std::string withNumber(uint32_t number, const std::string &rest);
constexpr UINT endMessage = WM_APP + 3;

void handle(HANDLE, uint8_t type, const std::string &payload)
{
    static std::string laneFiles;  // For the drop or drag that comes next.
    if (type == LaneFiles && payload.size() == 4) {
        laneFiles = payload;
        return;
    }
    if (type == DropFiles && payload.size() > 8 && payload.size() < 1024 * 1024) {
        CloseHandle(CreateThread(nullptr, 0, dropThread, new std::pair<std::string, std::string>(payload, laneFiles), 0, nullptr));
        laneFiles.clear();
        return;
    }
    if (type == ClipRead && payload.size() == 4) {
        CloseHandle(CreateThread(nullptr, 0, clipReadThread, new std::string(payload), 0, nullptr));
        return;
    }
    if (type == ClipFiles && payload.size() >= 4 && payload.size() < 512 * 1024) {
        copiedInLinuxNow(payload);
        return;
    }
    // The list itself is in \\tsclient\lsw-setup\linux-apps.
    if (type == LinuxApps && payload == "ready") {
        CloseHandle(CreateThread(nullptr, 0, linuxAppsThread, nullptr, 0, nullptr));
        return;
    }
    if (type == Pictures && payload.size() == 4) {
        startPictures(payload);
        return;
    }
    if (type == AppsAgain) {
        SetEvent(connectedEvent);  // appsThread lists them as when a connection starts.
        return;
    }
    if (type == ForceQuit && payload.size() >= 4 && payload.size() < 4 + 512) {
        uint32_t pid = 0;
        std::memcpy(&pid, payload.data(), 4);
        forceQuit(pid, payload.substr(4));
        return;
    }
    if (type == Theme && (payload == "dark" || payload == "light")) {
        setTheme(payload == "dark");
        return;
    }
    if (type == Details && (payload == "facts" || payload == "usage")) {
        CloseHandle(CreateThread(nullptr, 0, detailsThread, new std::string(payload), 0, nullptr));
        return;
    }
    if (type == Lane && payload.size() >= 36 && payload.size() < 100) {
        setLane(payload);
        return;
    }
    if (type == LaneOpen && payload.size() == 4) {
        CloseHandle(CreateThread(nullptr, 0, laneThread, new std::string(payload), 0, nullptr));
        return;
    }
    if (type == Disks) {
        sendDisks();
        return;
    }
    if (type >= TunnelOpen && type <= TunnelClose && payload.size() >= 4) {
        tunnel(type, payload);
        return;
    }
    if (type == Links && (payload == "on" || payload == "off")) {
        sendLinksToLinux(payload == "on");
        return;
    }
    if (type == Folders && !payload.empty() && payload.size() < 64 * 1024) {
        CloseHandle(CreateThread(nullptr, 0, foldersThread, new std::string(payload), 0, nullptr));
        return;
    }
    if (type == DragProbe && payload.size() == 8 && dragOutThread) {
        int32_t at[2];
        std::memcpy(at, payload.data(), 8);
        dragLane = laneFiles.empty() ? 0 : numberAt(laneFiles, 0);
        laneFiles.clear();
        PostThreadMessageW(dragOutThread, probeMessage, WPARAM(at[0]), LPARAM(at[1]));
        return;
    }
    if (type == DragEnd && payload.size() == 5 && dragOutThread) {
        uint32_t number = 0;
        std::memcpy(&number, payload.data(), 4);
        PostThreadMessageW(dragOutThread, endMessage, WPARAM(number), LPARAM(payload[4] ? 1 : 0));
        return;
    }
    if (type == Watch && payload.size() > 4 && payload.size() < 4 + MAX_PATH) {
        CloseHandle(CreateThread(nullptr, 0, watchThread, new std::string(payload), 0, nullptr));
        return;
    }
    if (type == Hello) {
        say("lsw-client says hello, version ", payload.substr(0, 16).c_str());
        if (std::atoi(payload.substr(0, 16).c_str()) > std::atoi(version)) {
            renew();
        }
    } else if (type == Pointer && payload.size() == 4) {
        sendNow(Pointer, payload + char(pointerShape()));
    } else if (type == ClipHtml && payload.size() > 8 && payload.size() - 8 <= maxHtml) {
        uint64_t hash = 0;
        for (int i = 0; i < 8; ++i) {
            hash |= uint64_t((unsigned char)payload[i]) << (8 * i);
        }
        EnterCriticalSection(&pendingLock);
        pendingHash = hash;
        pendingHtml = payload.substr(8);
        pendingAt = GetTickCount();
        LeaveCriticalSection(&pendingLock);
        PostMessageW(listener, tryPending, 0, 0);
    }
}

// The program that owns the clipboard's copy is rdpclip: it is Linux's.
bool copiedInLinux()
{
    HWND owner = GetClipboardOwner();
    DWORD pid = 0;
    if (!owner || !GetWindowThreadProcessId(owner, &pid)) {
        return false;
    }
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) {
        return false;
    }
    wchar_t image[MAX_PATH];
    DWORD n = MAX_PATH;
    const bool got = QueryFullProcessImageNameW(process, 0, image, &n);
    CloseHandle(process);
    if (!got) {
        return false;
    }
    const wchar_t *name = wcsrchr(image, L'\\');
    return _wcsicmp(name ? name + 1 : image, L"rdpclip.exe") == 0;
}

bool openClipboard()
{
    for (int i = 0; i < 10; ++i) {
        if (OpenClipboard(listener)) {
            return true;
        }
        Sleep(30);
    }
    return false;
}

// A copy made in Windows: its HTML to Linux, which Windows' own channel won't take.
void sendCopy()
{
    if (!IsClipboardFormatAvailable(htmlFormat) || !IsClipboardFormatAvailable(CF_UNICODETEXT) || !openClipboard()) {
        return;
    }
    std::string payload;
    if (HANDLE text = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto *units = static_cast<const wchar_t *>(GlobalLock(text))) {
            const uint64_t hash = textHash(units, GlobalSize(text) / sizeof(wchar_t));
            GlobalUnlock(text);
            if (HANDLE html = GetClipboardData(htmlFormat)) {
                const size_t size = GlobalSize(html);
                if (const auto *bytes = static_cast<const char *>(GlobalLock(html))) {
                    if (size > 0 && size <= maxHtml) {
                        payload = withHash(hash, std::string(bytes, strnlen(bytes, size)));
                    }
                    GlobalUnlock(html);
                }
            }
        }
    }
    CloseClipboard();
    if (payload.size() > 8) {
        sendNow(ClipHtml, payload);
    }
}

// Linux's copy has arrived: the HTML for it goes with it.
void addPending()
{
    EnterCriticalSection(&pendingLock);
    const bool fresh = !pendingHtml.empty() && GetTickCount() - pendingAt < pendingMs;
    const uint64_t hash = pendingHash;
    const std::string html = fresh ? pendingHtml : std::string();
    if (!fresh) {
        pendingHtml.clear();
    }
    LeaveCriticalSection(&pendingLock);
    if (html.empty() || !copiedInLinux() || IsClipboardFormatAvailable(htmlFormat)
        || !IsClipboardFormatAvailable(CF_UNICODETEXT) || !openClipboard()) {
        return;
    }
    bool added = false;
    // Asks rdpclip for the text, which it fetches from Linux.
    if (HANDLE text = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto *units = static_cast<const wchar_t *>(GlobalLock(text))) {
            const bool same = textHash(units, GlobalSize(text) / sizeof(wchar_t)) == hash;
            GlobalUnlock(text);
            HGLOBAL copy = same ? GlobalAlloc(GMEM_MOVEABLE, html.size() + 1) : nullptr;
            if (void *to = copy ? GlobalLock(copy) : nullptr) {
                memcpy(to, html.data(), html.size());
                static_cast<char *>(to)[html.size()] = 0;
                GlobalUnlock(copy);
                added = SetClipboardData(htmlFormat, copy) != nullptr;
                if (!added) {
                    GlobalFree(copy);
                }
            }
        }
    }
    CloseClipboard();
    if (added) {
        ownSequence = GetClipboardSequenceNumber();
        EnterCriticalSection(&pendingLock);
        if (pendingHash == hash) {
            pendingHtml.clear();
        }
        LeaveCriticalSection(&pendingLock);
    }
}

DWORD WINAPI openThread(void *arg);

LRESULT CALLBACK listen(HWND window, UINT message, WPARAM w, LPARAM l)
{
    // "Open in Linux", "Show in Linux Files" or a link, from a copy of this
    // program started by Explorer's menu or as the browser: kind, then path.
    if (message == WM_COPYDATA) {
        const auto *data = reinterpret_cast<const COPYDATASTRUCT *>(l);
        if (data && data->dwData <= 4 && data->cbData > 0 && data->cbData < 64 * 1024 && data->cbData % 2 == 0) {
            auto *job = new std::pair<uint8_t, std::wstring>(uint8_t(data->dwData),
                                                             std::wstring(static_cast<const wchar_t *>(data->lpData), data->cbData / 2));
            while (!job->second.empty() && job->second.back() == L'\0') {
                job->second.pop_back();
            }
            CloseHandle(CreateThread(nullptr, 0, openThread, job, 0, nullptr));
            return TRUE;
        }
        return FALSE;
    }
    if (message == WM_CLIPBOARDUPDATE) {
        if (GetClipboardSequenceNumber() == ownSequence) {
            return 0;
        }
        if (copiedInLinux()) {
            addPending();
            PostThreadMessageW(copiedThread, copiedMessage, 0, 0);
        } else {
            sendCopy();
        }
        return 0;
    }
    if (message == tryPending) {
        addPending();
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}

void serve(HANDLE channel);

// The channel as a file, to read and write at the same time:
// WTSVirtualChannelRead loses what it was about to receive when another
// thread writes meanwhile.
HANDLE channelFile(HANDLE channel)
{
    void *data = nullptr;
    DWORD size = 0;
    HANDLE file = nullptr;
    if (WTSVirtualChannelQuery(channel, WTSVirtualFileHandle, &data, &size) && data && size >= sizeof(HANDLE)) {
        if (!DuplicateHandle(GetCurrentProcess(), *static_cast<HANDLE *>(data), GetCurrentProcess(), &file, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
            file = nullptr;
        }
    }
    if (data) {
        WTSFreeMemory(data);
    }
    return file;
}

DWORD WINAPI channelThread(void *)
{
    for (;;) {
        HANDLE channel = WTSVirtualChannelOpen(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, const_cast<char *>(channelName));
        if (!channel) {
            // Not connected, or connected by a client without the channel.
            static DWORD lastError = 0;
            if (GetLastError() != lastError) {
                lastError = GetLastError();
                say("no channel yet, error ", std::to_string(lastError).c_str());
            }
            Sleep(3000);
            continue;
        }
        HANDLE file = channelFile(channel);
        if (file) {
            say("connected");
            serve(file);
            closeTunnels();
            copiedInLinuxNow({});
        } else {
            say("the channel can't be read, error ", std::to_string(GetLastError()).c_str());
        }
        EnterCriticalSection(&channelLock);
        current = nullptr;
        if (file) {
            CloseHandle(file);
        }
        WTSVirtualChannelClose(channel);
        LeaveCriticalSection(&channelLock);
        say("connection ended");
        Sleep(1000);
    }
}

// One connection: hello, then messages until the channel closes.
void serve(HANDLE channel)
{
    EnterCriticalSection(&channelLock);
    current = channel;
    const bool hello = sendFrame(channel, Hello, version);
    LeaveCriticalSection(&channelLock);
    if (!hello) {
        say("could not write to the channel");
        return;
    }
    SetEvent(connectedEvent);
    std::string buffer;
    std::string chunk(64 * 1024, '\0');
    static const HANDLE arrived = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    for (;;) {
        DWORD got = 0;
        OVERLAPPED io{};
        io.hEvent = arrived;
        if ((!ReadFile(channel, chunk.data(), DWORD(chunk.size()), nullptr, &io) && GetLastError() != ERROR_IO_PENDING)
            || !GetOverlappedResult(channel, &io, &got, TRUE)) {
            say("read ended, error ", std::to_string(GetLastError()).c_str());
            return;  // The connection ended.
        }
        buffer.append(chunk.data(), got);
        size_t at = 0;
        while (buffer.size() - at >= 4) {
            const auto *p = reinterpret_cast<const unsigned char *>(buffer.data() + at);
            const uint32_t n = uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
            if (n == 0 || n > maxFrame) {
                say("lsw-client sent something that isn't a message; waiting for the next connection");
                return;
            }
            if (buffer.size() - at - 4 < n) {
                break;
            }
            handle(channel, p[4], buffer.substr(at + 5, n - 1));
            at += 4 + n;
        }
        buffer.erase(0, at);
    }
}

// ---------------------------------------------------------------- details

// What this Windows is and what it uses, for the machine's pages in Linux.

std::wstring windowsValue(const wchar_t *name)
{
    wchar_t text[200];
    DWORD size = sizeof(text);
    const LSTATUS r = RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", name, RRF_RT_REG_SZ, nullptr, text, &size);
    return r == ERROR_SUCCESS ? std::wstring(text) : std::wstring();
}

// 1 activated, 0 not, -1 unknown.
int activated()
{
    struct Status {
        GUID sku;
        int status;  // SL_LICENSING_STATUS_LICENSED is 1.
        DWORD grace;
        DWORD graceDays;
        HRESULT reason;
        UINT64 validUntil;
    };
    const GUID windows = {0x55c92734, 0xd682, 0x4d71, {0x98, 0x3e, 0xd6, 0xec, 0x3f, 0x16, 0x05, 0x9f}};
    HMODULE slc = LoadLibraryExW(L"slc.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!slc) {
        return -1;
    }
    const auto open = reinterpret_cast<HRESULT(WINAPI *)(void **)>(reinterpret_cast<void *>(GetProcAddress(slc, "SLOpen")));
    const auto close = reinterpret_cast<HRESULT(WINAPI *)(void *)>(reinterpret_cast<void *>(GetProcAddress(slc, "SLClose")));
    const auto ask = reinterpret_cast<HRESULT(WINAPI *)(void *, const GUID *, const GUID *, const wchar_t *, UINT *, Status **)>(
        reinterpret_cast<void *>(GetProcAddress(slc, "SLGetLicensingStatusInformation")));
    int result = -1;
    void *handle = nullptr;
    if (open && close && ask && SUCCEEDED(open(&handle))) {
        UINT count = 0;
        Status *all = nullptr;
        if (SUCCEEDED(ask(handle, &windows, nullptr, nullptr, &count, &all))) {
            result = 0;
            for (UINT i = 0; i < count; ++i) {
                result = all[i].status == 1 ? 1 : result;
            }
            LocalFree(all);
        }
        close(handle);
    }
    FreeLibrary(slc);
    return result;
}

// Between quotes in JSON; control characters have no place in these names.
std::string quoted(const std::wstring &text)
{
    std::string out = "\"";
    for (const char c : utf8(text)) {
        if (c == '"' || c == '\\') {
            out.push_back('\\');
        }
        if ((unsigned char)c >= 0x20) {
            out.push_back(c);
        }
    }
    return out + "\"";
}

std::string facts()
{
    HKEY waiting = nullptr;
    const bool restart = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\WindowsUpdate\\Auto Update\\RebootRequired", 0,
                                       KEY_READ | KEY_WOW64_64KEY, &waiting) == ERROR_SUCCESS;
    if (waiting) {
        RegCloseKey(waiting);
    }
    const int active = activated();
    return "{\"facts\":{\"edition\":" + quoted(windowsValue(L"EditionID")) + ",\"version\":" + quoted(windowsValue(L"DisplayVersion"))
        + ",\"build\":" + quoted(windowsValue(L"CurrentBuild")) + ",\"activated\":" + (active < 0 ? "null" : active ? "true" : "false")
        + ",\"restart\":" + (restart ? "true" : "false") + "}}";
}

std::string usage()
{
    static uint64_t lastIdle = 0, lastAll = 0;
    FILETIME idle, kernel, user;
    GetSystemTimes(&idle, &kernel, &user);  // Kernel time has the idle time in it.
    const uint64_t nowIdle = fileTime(idle), nowAll = fileTime(kernel) + fileTime(user);
    const uint64_t all = nowAll - lastAll, rest = nowIdle - lastIdle;
    const int cpu = lastAll && all ? int(100 - std::min<uint64_t>(100, rest * 100 / all)) : -1;
    lastIdle = nowIdle;
    lastAll = nowAll;
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    GlobalMemoryStatusEx(&memory);
    ULARGE_INTEGER free{}, total{};
    GetDiskFreeSpaceExW(L"C:\\", nullptr, &total, &free);
    // This account's programs; Windows' own are part of the whole above.
    std::map<std::wstring, uint64_t> programs;
    HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W p{};
    p.dwSize = sizeof(p);
    for (BOOL more = list != INVALID_HANDLE_VALUE && Process32FirstW(list, &p); more; more = Process32NextW(list, &p)) {
        if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.th32ProcessID)) {
            PROCESS_MEMORY_COUNTERS_EX counters{};
            if (GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&counters), sizeof(counters))) {
                programs[lower(p.szExeFile)] += counters.PrivateUsage;
            }
            CloseHandle(process);
        }
    }
    if (list != INVALID_HANDLE_VALUE) {
        CloseHandle(list);
    }
    std::vector<std::pair<uint64_t, std::wstring>> most;
    for (const auto &[name, bytes] : programs) {
        most.push_back({bytes, name});
    }
    std::sort(most.rbegin(), most.rend());
    const auto mb = [](uint64_t bytes) { return std::to_string(bytes >> 20); };
    std::string out = "{\"usage\":{\"cpu\":" + (cpu < 0 ? std::string("null") : std::to_string(cpu)) + ",\"memory\":" + mb(memory.ullTotalPhys - memory.ullAvailPhys)
        + ",\"memoryTotal\":" + mb(memory.ullTotalPhys) + ",\"disk\":" + mb(total.QuadPart - free.QuadPart) + ",\"diskTotal\":" + mb(total.QuadPart) + ",\"programs\":[";
    for (size_t i = 0; i < most.size() && i < 6; ++i) {
        out += (i ? ",[" : "[") + quoted(most[i].second) + "," + mb(most[i].first) + "]";
    }
    return out + "]}}";
}

DWORD WINAPI detailsThread(void *arg)
{
    const std::unique_ptr<std::string> what(static_cast<std::string *>(arg));
    if (*what == "facts") {
        sendNow(Details, facts());
        return 0;
    }
    static std::atomic_flag busy = ATOMIC_FLAG_INIT;  // One at a time: it keeps the last reading.
    if (!busy.test_and_set()) {
        const std::string now = usage();
        busy.clear();
        sendNow(Details, now);
    }
    return 0;
}

// ---------------------------------------------------------------- disks

// Windows' disks for Linux: its own file sharing, reached from here and
// carried to lsw-client. Only that: the address is fixed.

struct Tunnel {
    uint32_t id = 0;
    SOCKET socket = INVALID_SOCKET;
    CRITICAL_SECTION lock;
    CONDITION_VARIABLE wake;
    std::deque<std::string> out;  // From Linux, for Windows.
    size_t waiting = 0;           // Bytes in out.
    uint32_t unacked = 0;         // Sent to Linux, not yet taken there.
    bool closed = false;

    Tunnel()
    {
        InitializeCriticalSection(&lock);
        InitializeConditionVariable(&wake);
    }
    ~Tunnel()
    {
        if (socket != INVALID_SOCKET) {
            closesocket(socket);
        }
        DeleteCriticalSection(&lock);
    }
};
using TunnelRef = std::shared_ptr<Tunnel>;
constexpr uint32_t tunnelWindow = 1024 * 1024;
CRITICAL_SECTION tunnelsLock;
std::map<uint32_t, TunnelRef> tunnels;

void number32(std::string &out, uint32_t n)
{
    for (int i = 0; i < 4; ++i) {
        out.push_back(char((n >> (8 * i)) & 0xff));
    }
}

uint32_t numberAt(const std::string &in, size_t at)
{
    uint32_t n = 0;
    for (int i = 0; i < 4; ++i) {
        n |= uint32_t((unsigned char)in[at + size_t(i)]) << (8 * i);
    }
    return n;
}

void sendDisks()
{
    std::string letters;
    const DWORD drives = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        const wchar_t root[] = {wchar_t(L'A' + i), L':', L'\\', 0};
        const UINT type = drives & (1u << i) ? GetDriveTypeW(root) : DRIVE_NO_ROOT_DIR;
        if ((type == DRIVE_FIXED || type == DRIVE_REMOVABLE) && GetDiskFreeSpaceExW(root, nullptr, nullptr, nullptr)) {
            letters.push_back(char('A' + i));
        }
    }
    say(sendNow(Disks, letters) ? "disks: " : "disks, not sent: ", letters.c_str());
}

void endTunnel(const TunnelRef &t, bool tell)
{
    EnterCriticalSection(&tunnelsLock);
    tunnels.erase(t->id);
    LeaveCriticalSection(&tunnelsLock);
    EnterCriticalSection(&t->lock);
    const bool first = !t->closed;
    t->closed = true;
    if (t->socket != INVALID_SOCKET) {
        shutdown(t->socket, SD_BOTH);
    }
    LeaveCriticalSection(&t->lock);
    WakeAllConditionVariable(&t->wake);
    if (first && tell) {
        std::string id;
        number32(id, t->id);
        sendNow(TunnelClose, id);
    }
}

// Windows' answers to Linux.
DWORD WINAPI tunnelReadThread(void *arg)
{
    const TunnelRef t = *static_cast<TunnelRef *>(arg);
    delete static_cast<TunnelRef *>(arg);
    std::string buffer(32 * 1024, '\0');
    for (;;) {
        EnterCriticalSection(&t->lock);
        while (!t->closed && t->unacked >= tunnelWindow) {
            SleepConditionVariableCS(&t->wake, &t->lock, INFINITE);
        }
        const bool closed = t->closed;
        LeaveCriticalSection(&t->lock);
        const int n = closed ? 0 : recv(t->socket, buffer.data(), int(buffer.size()), 0);
        if (n <= 0) {
            break;
        }
        EnterCriticalSection(&t->lock);
        t->unacked += uint32_t(n);
        LeaveCriticalSection(&t->lock);
        std::string message;
        number32(message, t->id);
        message.append(buffer, 0, size_t(n));
        if (!sendNow(TunnelData, message)) {
            break;
        }
    }
    endTunnel(t, true);
    return 0;
}

// Connects, then passes Linux's requests on.
DWORD WINAPI tunnelWriteThread(void *arg)
{
    const TunnelRef t = *static_cast<TunnelRef *>(arg);
    delete static_cast<TunnelRef *>(arg);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(445);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(t->socket, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0) {
        say("disks: Windows' file sharing doesn't answer, error ", std::to_string(WSAGetLastError()).c_str());
        endTunnel(t, true);
        return 0;
    }
    const BOOL now = TRUE;
    setsockopt(t->socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&now), sizeof(now));
    CloseHandle(CreateThread(nullptr, 0, tunnelReadThread, new TunnelRef(t), 0, nullptr));
    for (;;) {
        std::string bytes;
        EnterCriticalSection(&t->lock);
        while (!t->closed && t->out.empty()) {
            SleepConditionVariableCS(&t->wake, &t->lock, INFINITE);
        }
        const bool closed = t->closed;
        if (!closed) {
            // All that waits, in one go.
            for (const std::string &s : t->out) {
                bytes += s;
            }
            t->out.clear();
            t->waiting = 0;
        }
        LeaveCriticalSection(&t->lock);
        if (closed) {
            return 0;
        }
        for (size_t at = 0; at < bytes.size();) {
            const int n = send(t->socket, bytes.data() + at, int(bytes.size() - at), 0);
            if (n <= 0) {
                endTunnel(t, true);
                return 0;
            }
            at += size_t(n);
        }
        std::string ack;
        number32(ack, t->id);
        number32(ack, uint32_t(bytes.size()));
        sendNow(TunnelAck, ack);
    }
}

void tunnel(uint8_t type, const std::string &payload)
{
    const uint32_t id = numberAt(payload, 0);
    EnterCriticalSection(&tunnelsLock);
    const auto it = tunnels.find(id);
    TunnelRef t = it == tunnels.end() ? nullptr : it->second;
    const size_t open = tunnels.size();
    LeaveCriticalSection(&tunnelsLock);
    if (type == TunnelOpen) {
        if (t || open >= 32) {
            return;
        }
        t = std::make_shared<Tunnel>();
        t->id = id;
        t->socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        EnterCriticalSection(&tunnelsLock);
        tunnels[id] = t;
        LeaveCriticalSection(&tunnelsLock);
        CloseHandle(CreateThread(nullptr, 0, tunnelWriteThread, new TunnelRef(t), 0, nullptr));
        return;
    }
    if (!t) {
        return;
    }
    if (type == TunnelClose) {
        endTunnel(t, false);
        return;
    }
    bool tooMuch = false;
    EnterCriticalSection(&t->lock);
    if (type == TunnelData) {
        t->waiting += payload.size() - 4;
        tooMuch = t->waiting > 4 * tunnelWindow;  // lsw-client never sends that far ahead.
        if (!tooMuch) {
            t->out.push_back(payload.substr(4));
        }
    } else if (type == TunnelAck && payload.size() == 8) {
        t->unacked -= std::min(t->unacked, numberAt(payload, 4));
    }
    LeaveCriticalSection(&t->lock);
    WakeAllConditionVariable(&t->wake);
    if (tooMuch) {
        endTunnel(t, true);
    }
}

// The fast lane (client/src/lane.h): a connection of our own to lsw-client
// where both are on one computer, joined to Windows' file sharing.

CRITICAL_SECTION laneLock;
std::string laneSecret, laneAddress;
uint32_t lanePort = 0;

void setLane(const std::string &payload)
{
    EnterCriticalSection(&laneLock);
    lanePort = numberAt(payload, 0);
    laneSecret = payload.substr(4, 32);
    laneAddress = payload.substr(36);
    LeaveCriticalSection(&laneLock);
}

// Where Windows sends what isn't in its own network: the computer it runs on.
std::string gateway()
{
    std::vector<char> buffer(16 * 1024);
    ULONG size = ULONG(buffer.size());
    auto *list = reinterpret_cast<IP_ADAPTER_INFO *>(buffer.data());
    if (GetAdaptersInfo(list, &size) != ERROR_SUCCESS) {
        return {};
    }
    for (; list; list = list->Next) {
        const std::string address = list->GatewayList.IpAddress.String;
        if (!address.empty() && address != "0.0.0.0") {
            return address;
        }
    }
    return {};
}

std::string hmac(const std::string &key, const std::string &text)
{
    std::string out(32, '\0');
    const auto *k = reinterpret_cast<const UCHAR *>(key.data());
    const auto *t = reinterpret_cast<const UCHAR *>(text.data());
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    const bool ok = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) >= 0
        && BCryptCreateHash(algorithm, &hash, nullptr, 0, const_cast<UCHAR *>(k), ULONG(key.size()), 0) >= 0
        && BCryptHashData(hash, const_cast<UCHAR *>(t), ULONG(text.size()), 0) >= 0
        && BCryptFinishHash(hash, reinterpret_cast<UCHAR *>(out.data()), 32, 0) >= 0;
    if (hash) {
        BCryptDestroyHash(hash);
    }
    if (algorithm) {
        BCryptCloseAlgorithmProvider(algorithm, 0);
    }
    return ok ? out : std::string();
}

bool sendAll(SOCKET s, const char *from, size_t size)
{
    while (size > 0) {
        const int n = send(s, from, int(std::min<size_t>(size, 1 << 20)), 0);
        if (n <= 0) {
            return false;
        }
        from += n;
        size -= size_t(n);
    }
    return true;
}

std::string receive(SOCKET s, size_t size)
{
    std::string out(size, '\0');
    for (size_t at = 0; at < size;) {
        const int n = recv(s, out.data() + at, int(size - at), 0);
        if (n <= 0) {
            return {};
        }
        at += size_t(n);
    }
    return out;
}

SOCKET connectTo(const std::string &address, uint32_t port, DWORD waitMs)
{
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(u_short(port));
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET || InetPtonA(AF_INET, address.c_str(), &to.sin_addr) != 1) {
        closesocket(s);
        return INVALID_SOCKET;
    }
    // Room for many of the large packets at once, and each confirmed at once:
    // with Windows' defaults one is sent, then 40 ms waited for its answer.
    const int room = 4 << 20;
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char *>(&room), sizeof(room));
    setsockopt(s, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char *>(&room), sizeof(room));
    DWORD every = 1, got = 0;
    WSAIoctl(s, _WSAIOW(IOC_VENDOR, 23), &every, sizeof(every), nullptr, 0, &got, nullptr, nullptr);  // SIO_TCP_SET_ACK_FREQUENCY
    u_long later = 1;
    ioctlsocket(s, FIONBIO, &later);
    connect(s, reinterpret_cast<sockaddr *>(&to), sizeof(to));
    fd_set done, wrong;
    FD_ZERO(&done);
    FD_ZERO(&wrong);
    FD_SET(s, &done);
    FD_SET(s, &wrong);
    const timeval limit{long(waitMs / 1000), long(waitMs % 1000) * 1000};
    if (select(0, nullptr, &done, &wrong, &limit) != 1 || !FD_ISSET(s, &done)) {
        closesocket(s);
        return INVALID_SOCKET;
    }
    later = 0;
    ioctlsocket(s, FIONBIO, &later);
    const BOOL now = TRUE;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&now), sizeof(now));
    return s;
}

struct Carried {
    SOCKET lane, files;
    std::string sealKey, openKey;

    void abort() const
    {
        shutdown(lane, SD_BOTH);
        shutdown(files, SD_BOTH);
    }
};

// Says which connection this is for, checks lsw-client and proves itself.
bool greet(SOCKET s, const std::string &id, const std::string &secret, Carried &keys)
{
    const DWORD limit = 5000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&limit), sizeof(limit));
    std::string mine(32, '\0');
    if (BCryptGenRandom(nullptr, reinterpret_cast<UCHAR *>(mine.data()), 32, BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) {
        return false;
    }
    const std::string first = id + mine;
    if (!sendAll(s, first.data(), first.size())) {
        return false;
    }
    const std::string answer = receive(s, 64);
    if (answer.size() != 64) {
        return false;
    }
    const std::string theirs = answer.substr(0, 32), expected = hmac(secret, "linux" + mine + theirs + id);
    unsigned char differs = expected.size() == 32 ? 0 : 1;
    for (size_t i = 0; i < expected.size(); ++i) {
        differs |= (unsigned char)(expected[i] ^ answer[32 + i]);
    }
    if (differs) {
        return false;
    }
    const std::string proof = hmac(secret, "windows" + theirs + mine + id);
    keys.openKey = hmac(secret, "linux key" + theirs + mine + id);
    keys.sealKey = hmac(secret, "windows key" + mine + theirs + id);
    const DWORD none = 0;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&none), sizeof(none));
    return proof.size() == 32 && sendAll(s, proof.data(), proof.size());
}

// AES-256-GCM as in client/src/lanecipher.h: frames of a u32 length, the
// bytes and a tag, each with its number; an empty one is the end.
constexpr uint32_t frameMost = 256 * 1024;

class LaneCipher
{
public:
    explicit LaneCipher(const std::string &key)
    {
        m_ok = key.size() == 32 && BCryptOpenAlgorithmProvider(&m_algorithm, BCRYPT_AES_ALGORITHM, nullptr, 0) >= 0
            && BCryptSetProperty(m_algorithm, BCRYPT_CHAINING_MODE, reinterpret_cast<UCHAR *>(const_cast<wchar_t *>(BCRYPT_CHAIN_MODE_GCM)),
                                 sizeof(BCRYPT_CHAIN_MODE_GCM), 0) >= 0
            && BCryptGenerateSymmetricKey(m_algorithm, &m_key, nullptr, 0, reinterpret_cast<UCHAR *>(const_cast<char *>(key.data())), 32, 0) >= 0;
    }
    ~LaneCipher()
    {
        if (m_key) {
            BCryptDestroyKey(m_key);
        }
        if (m_algorithm) {
            BCryptCloseAlgorithmProvider(m_algorithm, 0);
        }
    }
    LaneCipher(const LaneCipher &) = delete;
    LaneCipher &operator=(const LaneCipher &) = delete;

    // Seals or opens a frame in place; false for good once one is wrong.
    bool run(char *frame, uint32_t n, bool seal)
    {
        if (!m_ok || n > frameMost) {
            return m_ok = false;
        }
        UCHAR nonce[12] = {};
        for (int i = 0; i < 8; ++i) {
            nonce[i] = UCHAR((m_number >> (8 * i)) & 0xff);
        }
        ++m_number;
        auto *data = reinterpret_cast<UCHAR *>(frame) + 4;
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = nonce;
        info.cbNonce = sizeof(nonce);
        info.pbAuthData = reinterpret_cast<UCHAR *>(frame);
        info.cbAuthData = 4;
        info.pbTag = data + n;
        info.cbTag = 16;
        ULONG done = 0;
        m_ok = (seal ? BCryptEncrypt(m_key, data, n, &info, nullptr, 0, data, n, &done, 0) : BCryptDecrypt(m_key, data, n, &info, nullptr, 0, data, n, &done, 0)) >= 0;
        return m_ok;
    }

private:
    BCRYPT_ALG_HANDLE m_algorithm = nullptr;
    BCRYPT_KEY_HANDLE m_key = nullptr;
    uint64_t m_number = 0;
    bool m_ok = false;
};

bool receiveInto(SOCKET s, char *to, size_t size)
{
    while (size > 0) {
        const int n = recv(s, to, int(size), 0);
        if (n <= 0) {
            return false;
        }
        to += n;
        size -= size_t(n);
    }
    return true;
}

DWORD WINAPI sealThread(void *arg)
{
    const auto *c = static_cast<Carried *>(arg);
    LaneCipher cipher(c->sealKey);
    std::vector<char> frame(4 + frameMost + 16);
    for (;;) {
        const int n = recv(c->files, frame.data() + 4, int(frameMost), 0);
        const uint32_t size = n > 0 ? uint32_t(n) : 0;
        for (int i = 0; i < 4; ++i) {
            frame[size_t(i)] = char((size >> (8 * i)) & 0xff);
        }
        if (!cipher.run(frame.data(), size, true) || !sendAll(c->lane, frame.data(), 4 + size + 16)) {
            c->abort();
            return 0;
        }
        if (size == 0) {
            shutdown(c->lane, SD_SEND);
            return 0;
        }
    }
}

void openFrames(const Carried &c)
{
    LaneCipher cipher(c.openKey);
    std::vector<char> frame(4 + frameMost + 16);
    for (;;) {
        uint32_t size = 0;
        if (receiveInto(c.lane, frame.data(), 4)) {
            size = numberAt(std::string(frame.data(), 4), 0);
        } else {
            break;
        }
        if (size > frameMost || !receiveInto(c.lane, frame.data() + 4, size + 16)) {
            break;
        }
        if (!cipher.run(frame.data(), size, false)) {
            say("fast lane: what came isn't what Linux sent");
            break;
        }
        if (size == 0) {
            shutdown(c.files, SD_SEND);
            return;
        }
        if (!sendAll(c.files, frame.data() + 4, size)) {
            break;
        }
    }
    c.abort();
}

DWORD WINAPI laneThread(void *arg)
{
    const std::unique_ptr<std::string> id(static_cast<std::string *>(arg));
    EnterCriticalSection(&laneLock);
    const std::string secret = laneSecret, address = laneAddress;
    const uint32_t port = lanePort;
    LeaveCriticalSection(&laneLock);
    SOCKET files = INVALID_SOCKET, lane = INVALID_SOCKET;
    const char *wrong = nullptr;
    Carried carried;
    if (secret.empty() || (lane = connectTo(address.empty() ? gateway() : address, port, 2000)) == INVALID_SOCKET) {
        wrong = "fast lane: can't connect";
    } else if ((files = connectTo("127.0.0.1", 445, 2000)) == INVALID_SOCKET) {
        wrong = "fast lane: Windows' file sharing doesn't answer";
    } else if (!greet(lane, *id, secret, carried)) {
        wrong = "fast lane: not lsw-client at the other end";
    }
    if (wrong) {
        say(wrong);
        sendNow(LaneFailed, *id);
    } else {
        carried.lane = lane;
        carried.files = files;
        HANDLE other = CreateThread(nullptr, 0, sealThread, &carried, 0, nullptr);
        openFrames(carried);
        WaitForSingleObject(other, INFINITE);
        CloseHandle(other);
    }
    closesocket(lane);
    closesocket(files);
    return 0;
}

void closeTunnels()
{
    EnterCriticalSection(&tunnelsLock);
    const std::map<uint32_t, TunnelRef> all = tunnels;
    LeaveCriticalSection(&tunnelsLock);
    for (const auto &[id, t] : all) {
        endTunnel(t, false);
    }
}

// ---------------------------------------------------------------- apps

std::string utf8(const std::wstring &w)
{
    if (w.empty()) {
        return {};
    }
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size_t(n > 0 ? n : 0), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring lower(std::wstring s)
{
    CharLowerBuffW(s.data(), DWORD(s.size()));
    return s;
}

constexpr int iconSide = 64;

// The shortcut's icon as Explorer draws it: BGRA, premultiplied, top row first.
std::string iconOf(const std::wstring &path)
{
    IShellItemImageFactory *factory = nullptr;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&factory)))) {
        return {};
    }
    HBITMAP bitmap = nullptr;
    const HRESULT got = factory->GetImage({iconSide, iconSide}, SIIGBF_ICONONLY, &bitmap);
    factory->Release();
    if (FAILED(got) || !bitmap) {
        return {};
    }
    std::string pixels(size_t(iconSide) * iconSide * 4, '\0');
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = iconSide;
    info.bmiHeader.biHeight = -iconSide;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    HDC dc = GetDC(nullptr);
    const int rows = GetDIBits(dc, bitmap, 0, iconSide, pixels.data(), &info, DIB_RGB_COLORS);
    ReleaseDC(nullptr, dc);
    DeleteObject(bitmap);
    return rows == iconSide ? pixels : std::string();
}

struct FoundApp {
    std::wstring name;
    std::wstring program;
    std::wstring shortcut;
};

// Shortcuts to programs under a Start menu folder: no uninstallers, no
// links to documents or web pages, and none that need arguments.
void scanFolder(const std::wstring &folder, IShellLinkW *link, std::map<std::wstring, FoundApp> &found)
{
    WIN32_FIND_DATAW entry;
    HANDLE find = FindFirstFileW((folder + L"\\*").c_str(), &entry);
    if (find == INVALID_HANDLE_VALUE) {
        return;
    }
    do {
        const std::wstring name = entry.cFileName;
        const std::wstring path = folder + L"\\" + name;
        if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (name != L"." && name != L"..") {
                scanFolder(path, link, found);
            }
            continue;
        }
        const std::wstring low = lower(name);
        if (low.size() < 5 || low.compare(low.size() - 4, 4, L".lnk") != 0 || low.find(L"uninstall") != std::wstring::npos) {
            continue;
        }
        IPersistFile *file = nullptr;
        if (FAILED(link->QueryInterface(IID_PPV_ARGS(&file)))) {
            continue;
        }
        const bool loaded = SUCCEEDED(file->Load(path.c_str(), STGM_READ));
        file->Release();
        wchar_t target[MAX_PATH] = {}, args[1024] = {};
        if (!loaded || FAILED(link->GetPath(target, MAX_PATH, nullptr, 0)) || FAILED(link->GetArguments(args, 1024)) || args[0]) {
            continue;
        }
        const std::wstring program = target;
        const std::wstring key = lower(program);
        if (key.size() < 5 || key.compare(key.size() - 4, 4, L".exe") != 0 || key.find(L"unins") != std::wstring::npos
            || GetFileAttributesW(program.c_str()) == INVALID_FILE_ATTRIBUTES || found.count(key)) {
            continue;
        }
        found[key] = {name.substr(0, name.size() - 4), program, path};
    } while (FindNextFileW(find, &entry));
    FindClose(find);
}

std::wstring knownFolder(REFKNOWNFOLDERID id)
{
    wchar_t *path = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path))) {
        out = path;
    }
    CoTaskMemFree(path);
    return out;
}

// Store apps, which have no shortcut: Windows' own list of apps names them by
// their id, Package_publisher!App. Parts of Windows' shell aren't apps.
void scanStoreApps(std::map<std::wstring, FoundApp> &found)
{
    IShellItem *folder = nullptr;
    IEnumShellItems *items = nullptr;
    if (FAILED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&folder)))) {
        say("can't list the Store apps");
        return;
    }
    if (SUCCEEDED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&items)))) {
        IShellItem *item = nullptr;
        while (items->Next(1, &item, nullptr) == S_OK) {
            wchar_t *id = nullptr, *name = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, &id)) && SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &name))
                && wcschr(id, L'!') && lower(id).rfind(L"microsoftwindows.client.", 0) != 0) {
                const std::wstring path = std::wstring(L"shell:AppsFolder\\") + id;
                found[lower(path)] = {name, path, path};
            }
            CoTaskMemFree(id);
            CoTaskMemFree(name);
            item->Release();
        }
        items->Release();
    }
    folder->Release();
}

// The program a kind of file opens with, lower case; "" when that is unclear.
// A Store app's kinds name the app by its id, as the list of apps does.
std::wstring programOf(const wchar_t *kind)
{
    wchar_t id[256];
    DWORD bytes = sizeof(id);
    if (RegGetValueW(HKEY_CLASSES_ROOT, (std::wstring(kind) + L"\\Application").c_str(), L"AppUserModelID", RRF_RT_REG_SZ, nullptr, id, &bytes) == ERROR_SUCCESS && wcschr(id, L'!')) {
        return lower(std::wstring(L"shell:AppsFolder\\") + id);
    }
    wchar_t program[MAX_PATH * 2];
    DWORD size = MAX_PATH * 2;
    return AssocQueryStringW(ASSOCF_INIT_IGNOREUNKNOWN, ASSOCSTR_EXECUTABLE, kind, L"open", program, &size) == S_OK ? lower(program) : L"";
}

// All kinds an extension (".png") may open with, besides its own.
std::vector<std::wstring> otherKinds(const std::wstring &ext)
{
    std::vector<std::wstring> kinds;
    wchar_t kind[256];
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CLASSES_ROOT, (ext + L"\\OpenWithProgids").c_str(), 0, KEY_READ, &key) == ERROR_SUCCESS) {
        for (DWORD n = 0, length = 256; n < 64 && RegEnumValueW(key, n, kind, &length, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS; ++n, length = 256) {
            if (kind[0]) {
                kinds.push_back(kind);
            }
        }
        RegCloseKey(key);
    }
    return kinds;
}

// Which files programs say they open, for Linux's "Open With": a line each,
// the program, a tab and its extensions, txt;csv. From what Windows has
// registered for every extension: its kind, and the others it may open with.
std::string appTypes()
{
    std::map<std::wstring, std::wstring> programs;  // By kind, asked once.
    std::map<std::wstring, std::set<std::wstring>> types;
    wchar_t ext[16];
    for (DWORD i = 0;; ++i) {
        DWORD size = 16;
        const LSTATUS r = RegEnumKeyExW(HKEY_CLASSES_ROOT, i, ext, &size, nullptr, nullptr, nullptr, nullptr);
        if (r == ERROR_NO_MORE_ITEMS) {
            break;
        }
        if (r != ERROR_SUCCESS || ext[0] != L'.' || size < 2) {
            continue;  // Longer names than fit are no extensions.
        }
        std::vector<std::wstring> kinds;
        wchar_t kind[256];
        DWORD bytes = sizeof(kind);
        if (RegGetValueW(HKEY_CLASSES_ROOT, ext, nullptr, RRF_RT_REG_SZ, nullptr, kind, &bytes) == ERROR_SUCCESS && kind[0]) {
            kinds.push_back(kind);
        }
        const std::vector<std::wstring> others = otherKinds(ext);
        kinds.insert(kinds.end(), others.begin(), others.end());
        for (const std::wstring &k : kinds) {
            const auto known = programs.find(k);
            const std::wstring program = known != programs.end() ? known->second : (programs[k] = programOf(k.c_str()));
            if (!program.empty()) {
                types[program].insert(lower(ext + 1));
            }
        }
    }
    std::string out;
    for (const auto &[program, exts] : types) {
        out += utf8(program) + '\t';
        size_t n = 0;
        for (const std::wstring &e : exts) {
            if (++n > 200) {
                break;
            }
            out += (n > 1 ? ";" : "") + utf8(e);
        }
        out += '\n';
    }
    return out;
}

// As Explorer's "Open with" does: for classic programs in a Store package (Paint).
bool openAsKind(const std::wstring &app, const wchar_t *file)
{
    for (const std::wstring &kind : otherKinds(PathFindExtensionW(file))) {
        if (programOf(kind.c_str()) == app) {
            SHELLEXECUTEINFOW run{};
            run.cbSize = sizeof(run);
            run.fMask = SEE_MASK_CLASSNAME | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
            run.lpClass = kind.c_str();
            run.lpFile = file;
            run.nShow = SW_SHOWNORMAL;
            return ShellExecuteExW(&run);
        }
    }
    return false;
}

// Opens files with a Store app, by its id. These take no command line: Windows
// hands them the files, and only of the kinds they say they open.
int openWithStoreApp(const wchar_t *id, int count, wchar_t **files)
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::vector<PIDLIST_ABSOLUTE> items;
    for (int i = 0; i < count; ++i) {
        if (const PIDLIST_ABSOLUTE item = ILCreateFromPathW(files[i])) {
            items.push_back(item);
        }
    }
    IShellItemArray *all = nullptr;
    IApplicationActivationManager *apps = nullptr;
    HRESULT r = int(items.size()) == count ? SHCreateShellItemArrayFromIDLists(UINT(items.size()), const_cast<PCIDLIST_ABSOLUTE_ARRAY>(items.data()), &all) : HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    if (SUCCEEDED(r)) {
        r = CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&apps));
    }
    if (SUCCEEDED(r)) {
        CoAllowSetForegroundWindow(apps, nullptr);
        DWORD pid = 0;
        r = apps->ActivateForFile(id, all, nullptr, &pid);
    }
    if (FAILED(r) && all && std::all_of(files, files + count, [&](const wchar_t *f) { return openAsKind(lower(std::wstring(L"shell:AppsFolder\\") + id), f); })) {
        r = S_OK;
    }
    say("files opened with a Store app, result ", std::to_string(r).c_str());
    if (FAILED(r)) {
        wchar_t why[512] = L"";
        FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, DWORD(r), 0, why, 512, nullptr);
        MessageBoxW(nullptr, (std::wstring(L"This app can't open the file.\n\n") + why).c_str(), L"WingOS", MB_OK | MB_ICONWARNING);
    }
    return SUCCEEDED(r) ? 0 : 1;
}

// Marks every file in a folder as from the internet, as Windows does with what
// it unpacks: the checks then cover what a program brings along, too.
bool markFromInternet(const std::wstring &folder)
{
    WIN32_FIND_DATAW found;
    const HANDLE look = FindFirstFileW((folder + L"\\*").c_str(), &found);
    if (look == INVALID_HANDLE_VALUE) {
        return false;
    }
    bool ok = true;
    do {
        const std::wstring name = found.cFileName, path = folder + L"\\" + name;
        if (name == L"." || name == L"..") {
            continue;
        }
        if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            ok = !(found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && markFromInternet(path);
            continue;
        }
        SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);  // Read-only in Linux is here, too.
        const HANDLE mark = CreateFileW((path + L":Zone.Identifier").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        const char zone[] = "[ZoneTransfer]\r\nZoneId=3\r\n";
        DWORD wrote = 0;
        ok = mark != INVALID_HANDLE_VALUE && WriteFile(mark, zone, sizeof(zone) - 1, &wrote, nullptr) && wrote == sizeof(zone) - 1;
        if (mark != INVALID_HANDLE_VALUE) {
            CloseHandle(mark);
        }
    } while (ok && FindNextFileW(look, &found));
    ok = ok && GetLastError() == ERROR_NO_MORE_FILES;
    FindClose(look);
    return ok;
}

// Opens a program or installer that is in Linux, as if it had been downloaded
// here: copied first, since one that runs as administrator may not see Linux'
// files, and marked as from the internet, so Windows checks it as it does those.
int openProgram(const std::wstring &file, bool withFolder)
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t temp[MAX_PATH];
    const size_t slash = file.rfind(L'\\');
    if (!GetTempPathW(MAX_PATH, temp) || slash == std::wstring::npos) {
        return 1;
    }
    const std::wstring root = std::wstring(temp) + L"WingOS programs\\";
    CreateDirectoryW(root.c_str(), nullptr);
    // What was opened more than a day ago goes, except what is still running.
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    auto ticks = [](const FILETIME &t) { return (uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    WIN32_FIND_DATAW found;
    const HANDLE look = FindFirstFileW((root + L"*").c_str(), &found);
    for (BOOL more = look != INVALID_HANDLE_VALUE; more; more = FindNextFileW(look, &found)) {
        if (found.cFileName[0] != L'.' && ticks(found.ftCreationTime) + 24ull * 3600 * 10000000 < ticks(now)) {
            std::wstring old = root + found.cFileName + L'\0';
            SHFILEOPSTRUCTW op{};
            op.wFunc = FO_DELETE;
            op.pFrom = old.c_str();
            op.fFlags = FOF_NO_UI;
            SHFileOperationW(&op);
        }
    }
    if (look != INVALID_HANDLE_VALUE) {
        FindClose(look);
    }
    const std::wstring folder = root + std::to_wstring(ticks(now)), name = file.substr(slash + 1);
    CreateDirectoryW(folder.c_str(), nullptr);
    // Windows shows how far it is, and says what went wrong.
    std::wstring from = (withFolder ? file.substr(0, slash) + L"\\*" : file) + L'\0', to = folder + L'\0';
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_COPY;
    op.pFrom = from.c_str();
    op.pTo = to.c_str();
    op.fFlags = FOF_NOCONFIRMMKDIR;
    if (const int failed = SHFileOperationW(&op); failed || op.fAnyOperationsAborted) {
        say("program not copied, error ", std::to_string(failed).c_str());
        return 1;
    }
    const std::wstring copy = folder + L"\\" + name;
    if (!markFromInternet(folder)) {
        say("program from Linux not opened: its files could not be marked");
        MessageBoxW(nullptr, L"The program was copied, but not opened: Windows could not mark it as coming from outside, so it would not be checked.", L"WingOS", MB_OK | MB_ICONWARNING);
        return 1;
    }
    SHELLEXECUTEINFOW run{};
    run.cbSize = sizeof(run);
    run.fMask = SEE_MASK_NOASYNC;  // Windows says why when it won't open.
    if (lower(PathFindExtensionW(copy.c_str())) == L".msi") {  // Whatever else says it opens these.
        run.fMask |= SEE_MASK_CLASSNAME;
        run.lpClass = L"Msi.Package";
    }
    run.lpFile = copy.c_str();
    run.lpDirectory = folder.c_str();
    run.nShow = SW_SHOWNORMAL;
    const bool ok = ShellExecuteExW(&run);
    say("program from Linux opened, error ", std::to_string(ok ? 0 : GetLastError()).c_str());
    return ok ? 0 : 1;
}

// The AppList payload (client/src/bridgeproto.h, parseApps).
std::string appList(const std::wstring folders[2])
{
    std::map<std::wstring, FoundApp> found;
    IShellLinkW *link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) {
        return {};
    }
    for (int i = 0; i < 2; ++i) {
        if (!folders[i].empty()) {
            scanFolder(folders[i], link, found);
        }
    }
    link->Release();
    scanStoreApps(found);
    auto number = [](std::string &out, uint32_t n, int bytes) {
        for (int i = 0; i < bytes; ++i) {
            out.push_back(char((n >> (8 * i)) & 0xff));
        }
    };
    std::string out;
    number(out, uint32_t(found.size()), 4);
    for (const auto &[key, app] : found) {
        const std::string name = utf8(app.name).substr(0, 1000), program = utf8(app.program).substr(0, 4000);
        number(out, uint32_t(name.size()), 2);
        out += name;
        number(out, uint32_t(program.size()), 2);
        out += program;
        const std::string icon = iconOf(app.shortcut);
        number(out, icon.empty() ? 0 : iconSide, 2);
        out += icon;
    }
    return out;
}

// ---------------------------------------------------------------- edges

// Windows 11 rounds every window's corners and draws a 1 px border round it.
// A RemoteApp window's picture has both, with black where the corners are cut
// off: on Linux they make a dark frame no Linux window has. Square corners and
// no border, as each window shows (Windows 10 knows neither and ignores it).
void squareEdges(HWND w)
{
    if (GetAncestor(w, GA_ROOT) != w || (GetWindowLongPtrW(w, GWL_STYLE) & WS_CHILD)) {
        return;
    }
    const DWORD corners = 1;              // DWMWCP_DONOTROUND
    const COLORREF border = 0xFFFFFFFE;   // DWMWA_COLOR_NONE
    DwmSetWindowAttribute(w, 33, &corners, sizeof(corners));  // DWMWA_WINDOW_CORNER_PREFERENCE
    DwmSetWindowAttribute(w, 34, &border, sizeof(border));    // DWMWA_BORDER_COLOR
}

void CALLBACK windowShown(HWINEVENTHOOK, DWORD, HWND w, LONG object, LONG child, DWORD, DWORD)
{
    if (w && object == OBJID_WINDOW && child == CHILDID_SELF) {
        squareEdges(w);
    }
}

DWORD WINAPI edgesThread(void *)
{
    EnumWindows([](HWND w, LPARAM) -> BOOL { squareEdges(w); return TRUE; }, 0);
    SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, windowShown, 0, 0, WINEVENT_OUTOFCONTEXT);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        DispatchMessageW(&m);
    }
    return 0;
}

// Sends the app list when a connection starts, and again when the Start
// menu changes (an app installed or removed) while connected.
DWORD WINAPI appsThread(void *)
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const std::wstring folders[2] = {knownFolder(FOLDERID_CommonPrograms), knownFolder(FOLDERID_Programs)};
    HANDLE waits[4] = {connectedEvent, INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE};
    DWORD count = 1;
    for (const std::wstring &f : folders) {
        HANDLE h = f.empty() ? INVALID_HANDLE_VALUE
                             : FindFirstChangeNotificationW(f.c_str(), TRUE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE);
        if (h != INVALID_HANDLE_VALUE) {
            waits[count++] = h;
        }
    }
    // A Store app leaves the Start menu's folders alone, but has one here.
    const std::wstring packages = knownFolder(FOLDERID_LocalAppData) + L"\\Packages";
    HANDLE h = FindFirstChangeNotificationW(packages.c_str(), FALSE, FILE_NOTIFY_CHANGE_DIR_NAME);
    if (h != INVALID_HANDLE_VALUE) {
        waits[count++] = h;
    }
    std::string last;
    for (;;) {
        const DWORD woke = WaitForMultipleObjects(count, waits, FALSE, INFINITE);
        const bool connected = woke == WAIT_OBJECT_0;
        if (!connected) {
            if (woke < WAIT_OBJECT_0 + 1 || woke >= WAIT_OBJECT_0 + count) {
                Sleep(5000);
                continue;
            }
            FindNextChangeNotification(waits[woke - WAIT_OBJECT_0]);
            // Installers write many files: wait until they are done.
            for (;;) {
                const DWORD more = WaitForMultipleObjects(count - 1, waits + 1, FALSE, 5000);
                if (more == WAIT_TIMEOUT || more >= WAIT_OBJECT_0 + count - 1) {
                    break;
                }
                FindNextChangeNotification(waits[1 + more - WAIT_OBJECT_0]);
            }
        }
        const std::string list = appList(folders);
        const std::string types = appTypes();
        if (list.empty() || (!connected && list + types == last)) {
            continue;
        }
        if (sendNow(AppTypes, types) && sendNow(AppList, list)) {
            last = list + types;
            say("sent the app list, bytes ", std::to_string(list.size()).c_str());
        }
    }
}

// ---------------------------------------------------------------- drops

// The drag's source: it lets go once the cursor has been over the target a
// moment. The mouse button plays no part, so the app under the point sees
// only a drag arriving and a drop, as from Explorer.
class DropSource : public IDropSource
{
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override
    {
        if (id == IID_IUnknown || id == IID_IDropSource) {
            *out = static_cast<IDropSource *>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { return --refs; }
    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape, DWORD) override
    {
        if (escape || GetTickCount() - started > 5000) {
            return DRAGDROP_S_CANCEL;
        }
        return ++asked > 3 && GetTickCount() - started > 300 ? DRAGDROP_S_DROP : S_OK;
    }
    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }

    ULONG refs = 1;
    int asked = 0;
    DWORD started = GetTickCount();
};

struct Nudge {
    int x;
    int y;
    DWORD thread;
};

// Turns the drag's loop: a mouse move posted to the window the drag
// captured the mouse with, while the cursor stands on the point. Posted,
// not real input, which Windows gives only to the program in front.
DWORD WINAPI nudgeThread(void *arg)
{
    const Nudge at = *static_cast<Nudge *>(arg);
    delete static_cast<Nudge *>(arg);
    bool found = false;
    for (int i = 0; i <= 60; ++i) {
        Sleep(50);
        GUITHREADINFO info{};
        info.cbSize = sizeof(info);
        if (!GetGUIThreadInfo(at.thread, &info) || !info.hwndCapture) {
            continue;
        }
        if (!found) {
            found = true;
            say("the drag has the mouse");
        }
        SetCursorPos(at.x + (i % 2 && i < 60 ? 1 : 0), at.y);
        POINT p{at.x, at.y};
        ScreenToClient(info.hwndCapture, &p);
        PostMessageW(info.hwndCapture, WM_MOUSEMOVE, 0, MAKELPARAM(p.x, p.y));
    }
    if (!found) {
        say("the drag never took the mouse");
    }
    return 0;
}

std::wstring wide(const std::string &s)
{
    std::wstring out(s.size(), L'\0');
    out.resize(size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), out.data(), int(out.size()))));
    return out;
}

// One connection over the fast lane that ends here rather than at Windows'
// file sharing, for files (client/src/lanefiles.h).
class LaneLink
{
public:
    explicit LaneLink(const std::string &id)
    {
        EnterCriticalSection(&laneLock);
        const std::string secret = laneSecret, address = laneAddress;
        const uint32_t port = lanePort;
        LeaveCriticalSection(&laneLock);
        Carried keys;
        if (secret.empty() || (m_socket = connectTo(address.empty() ? gateway() : address, port, 2000)) == INVALID_SOCKET || !greet(m_socket, id, secret, keys)) {
            return;
        }
        m_seal = std::make_unique<LaneCipher>(keys.sealKey);
        m_open = std::make_unique<LaneCipher>(keys.openKey);
        ok = true;
    }
    ~LaneLink() { closesocket(m_socket); }
    LaneLink(const LaneLink &) = delete;
    LaneLink &operator=(const LaneLink &) = delete;

    bool write(const void *from, size_t size)
    {
        for (auto *p = static_cast<const char *>(from); ok && size > 0;) {
            const auto n = uint32_t(std::min<size_t>(size, frameMost));
            std::memcpy(m_out.data(), &n, 4);
            std::memcpy(m_out.data() + 4, p, n);
            ok = m_seal->run(m_out.data(), n, true) && sendAll(m_socket, m_out.data(), 4 + n + 16);
            p += n;
            size -= n;
        }
        return ok;
    }
    bool read(void *to, size_t size)
    {
        for (auto *p = static_cast<char *>(to); ok && size > 0;) {
            if (m_at == m_have) {
                uint32_t n = 0;
                ok = receiveInto(m_socket, m_in.data(), 4) && (std::memcpy(&n, m_in.data(), 4), n > 0 && n <= frameMost) && receiveInto(m_socket, m_in.data() + 4, n + 16)
                    && m_open->run(m_in.data(), n, false);
                m_at = 0;
                m_have = ok ? n : 0;
                continue;
            }
            const size_t n = std::min(size, m_have - m_at);
            std::memcpy(p, m_in.data() + 4 + m_at, n);
            m_at += n;
            p += n;
            size -= n;
        }
        return ok;
    }

    bool ok = false;

private:
    SOCKET m_socket = INVALID_SOCKET;
    std::unique_ptr<LaneCipher> m_seal, m_open;
    std::vector<char> m_in = std::vector<char>(4 + frameMost + 16), m_out = std::vector<char>(4 + frameMost + 16);
    size_t m_at = 0, m_have = 0;
};

// Files in Linux, read over the fast lane.
struct LentFiles {
    struct File {
        std::wstring path;
        bool folder;
        uint64_t size;
        int64_t changed;  // Seconds since 1970.
    };
    std::string id;
    std::vector<File> files;
    std::unique_ptr<LaneLink> spare;  // Between two files.
    DWORD lastRead = GetTickCount();
    std::set<uint32_t> unread;  // Files not read to their end since the list was made.

    // A connection that is about to send a file from `from` on, `left` bytes of it.
    std::unique_ptr<LaneLink> ask(uint32_t number, uint64_t from, int64_t &left)
    {
        lastRead = GetTickCount();
        char out[12];
        std::memcpy(out, &number, 4);
        std::memcpy(out + 4, &from, 8);
        for (int i = 0; i < 2; ++i) {
            std::unique_ptr<LaneLink> link = spare ? std::move(spare) : std::make_unique<LaneLink>(id);
            if (link->ok && link->write(out, sizeof(out)) && link->read(&left, sizeof(left))) {
                return left < 0 ? nullptr : std::move(link);
            }
        }
        return nullptr;
    }

    // Files copied in Linux can be pasted again later, with others in their
    // folder by then. Not while a paste may still read by the numbers of this list.
    bool mayRenew() const
    {
        const size_t all = size_t(std::count_if(files.begin(), files.end(), [](const File &f) { return !f.folder; }));
        return unread.empty() || unread.size() == all || GetTickCount() - lastRead > 10 * 60 * 1000;
    }

    // Keeps the one it has when it can't be had.
    bool list(bool anew = false)
    {
        std::vector<File> found;
        int64_t size = 0;
        auto link = ask(0xffffffff, anew ? 1 : 0, size);
        if (!link || size > 64 * 1024 * 1024) {
            return false;
        }
        std::string text(size_t(size), '\0');
        if (!link->read(text.data(), text.size())) {
            return false;
        }
        spare = std::move(link);
        for (size_t at = 0; at < text.size();) {
            const size_t end = std::min(text.find('\n', at), text.size()), one = text.find('\t', at), two = text.find('\t', one + 1), three = text.find('\t', two + 1);
            if (three == std::string::npos || three > end) {
                return false;
            }
            File f{wide(text.substr(three + 1, end - three - 1)), text[at] == 'D', std::strtoull(text.c_str() + one, nullptr, 10), std::strtoll(text.c_str() + two, nullptr, 10)};
            if (f.path.size() >= MAX_PATH) {
                return false;  // Longer than a drag can name.
            }
            found.push_back(std::move(f));
            at = end + 1;
        }
        if (found.empty()) {
            return false;
        }
        files = std::move(found);
        unread.clear();
        for (uint32_t i = 0; i < files.size(); ++i) {
            if (!files[i].folder) {
                unread.insert(i);
            }
        }
        return true;
    }
};

// One of them, as whoever takes the drop reads it.
class LentStream : public IStream
{
public:
    LentStream(std::shared_ptr<LentFiles> from, uint32_t number) : m_from(std::move(from)), m_number(number), m_size(m_from->files[number].size) {}
    virtual ~LentStream()
    {
        if (m_link && m_link->ok && m_left == 0) {
            m_from->spare = std::move(m_link);
        }
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override
    {
        if (id == IID_IUnknown || id == IID_ISequentialStream || id == IID_IStream) {
            *out = static_cast<IStream *>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_refs; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG left = --m_refs;
        if (left == 0) {
            delete this;
        }
        return left;
    }
    HRESULT STDMETHODCALLTYPE Read(void *to, ULONG size, ULONG *got) override
    {
        if (got) {
            *got = 0;
        }
        if (!m_link && !(m_link = m_from->ask(m_number, m_at, m_left))) {
            return STG_E_READFAULT;
        }
        const auto n = ULONG(std::min<int64_t>(size, m_left));
        if (!m_link->read(to, n)) {
            return STG_E_READFAULT;  // Cut off: never taken for the end.
        }
        m_from->lastRead = GetTickCount();
        m_left -= n;
        m_at += n;
        if (m_left == 0) {
            m_from->unread.erase(m_number);
        }
        if (got) {
            *got = n;
        }
        return n == size ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Seek(LARGE_INTEGER by, DWORD origin, ULARGE_INTEGER *now) override
    {
        const int64_t to = by.QuadPart + (origin == STREAM_SEEK_CUR ? int64_t(m_at) : origin == STREAM_SEEK_END ? int64_t(m_size) : 0);
        if (to < 0) {
            return STG_E_INVALIDFUNCTION;
        }
        if (uint64_t(to) != m_at) {
            m_at = uint64_t(to);
            m_link.reset();
        }
        if (now) {
            now->QuadPart = m_at;
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Stat(STATSTG *about, DWORD) override
    {
        *about = {};
        about->type = STGTY_STREAM;
        about->cbSize.QuadPart = m_size;
        about->grfMode = STGM_READ;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Write(const void *, ULONG, ULONG *) override { return STG_E_ACCESSDENIED; }
    HRESULT STDMETHODCALLTYPE SetSize(ULARGE_INTEGER) override { return STG_E_ACCESSDENIED; }
    HRESULT STDMETHODCALLTYPE CopyTo(IStream *, ULARGE_INTEGER, ULARGE_INTEGER *, ULARGE_INTEGER *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Commit(DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Revert() override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return STG_E_INVALIDFUNCTION; }
    HRESULT STDMETHODCALLTYPE UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return STG_E_INVALIDFUNCTION; }
    HRESULT STDMETHODCALLTYPE Clone(IStream **) override { return E_NOTIMPL; }

private:
    std::shared_ptr<LentFiles> m_from;
    uint32_t m_number;
    uint64_t m_size;
    std::unique_ptr<LaneLink> m_link;
    uint64_t m_at = 0;
    int64_t m_left = 0;
    std::atomic<ULONG> m_refs{1};
};

// What is dragged: the files by name, and each one's contents when asked.
// Explorer copies them in the background, with its own progress.
class LentData : public IDataObject, public IDataObjectAsyncCapability
{
public:
    explicit LentData(std::shared_ptr<LentFiles> from) : m_from(std::move(from)) {}
    // For the clipboard, with the text copied with the files.
    LentData(std::shared_ptr<LentFiles> from, std::wstring text) : m_from(std::move(from)), m_text(std::move(text)), m_copied(true) {}
    virtual ~LentData() = default;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override
    {
        if (id == IID_IUnknown || id == IID_IDataObject) {
            *out = static_cast<IDataObject *>(this);
        } else if (id == __uuidof(IDataObjectAsyncCapability)) {
            *out = static_cast<IDataObjectAsyncCapability *>(this);
        } else {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_refs; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG left = --m_refs;
        if (left == 0) {
            delete this;
        }
        return left;
    }

    HRESULT STDMETHODCALLTYPE GetData(FORMATETC *want, STGMEDIUM *out) override
    {
        *out = {};
        const HRESULT known = QueryGetData(want);
        if (known != S_OK) {
            return known;
        }
        if (want->cfFormat == contents()) {
            if (want->lindex < 0 || size_t(want->lindex) >= m_from->files.size() || m_from->files[size_t(want->lindex)].folder) {
                return DV_E_LINDEX;
            }
            out->tymed = TYMED_ISTREAM;
            out->pstm = new LentStream(m_from, uint32_t(want->lindex));
            return S_OK;
        }
        if (want->cfFormat == CF_UNICODETEXT) {
            const size_t bytes = (m_text.size() + 1) * sizeof(wchar_t);
            out->hGlobal = GlobalAlloc(GHND, bytes);
            if (!out->hGlobal) {
                return E_OUTOFMEMORY;
            }
            out->tymed = TYMED_HGLOBAL;
            std::memcpy(GlobalLock(out->hGlobal), m_text.c_str(), bytes);
            GlobalUnlock(out->hGlobal);
            return S_OK;
        }
        const bool names = want->cfFormat == group();
        if (names && m_copied && m_from->mayRenew()) {
            m_from->list(true);
        }
        const size_t size = names ? sizeof(FILEGROUPDESCRIPTORW) + (m_from->files.size() - 1) * sizeof(FILEDESCRIPTORW) : sizeof(DWORD);
        out->hGlobal = GlobalAlloc(GHND, size);
        if (!out->hGlobal) {
            return E_OUTOFMEMORY;
        }
        out->tymed = TYMED_HGLOBAL;
        void *at = GlobalLock(out->hGlobal);
        if (names) {
            auto *all = static_cast<FILEGROUPDESCRIPTORW *>(at);
            all->cItems = UINT(m_from->files.size());
            for (size_t i = 0; i < m_from->files.size(); ++i) {
                const LentFiles::File &f = m_from->files[i];
                FILEDESCRIPTORW &d = all->fgd[i];
                d.dwFlags = DWORD(FD_ATTRIBUTES | FD_WRITESTIME | FD_PROGRESSUI | FD_UNICODE | (f.folder ? 0 : FD_FILESIZE));
                d.dwFileAttributes = f.folder ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
                d.nFileSizeHigh = DWORD(f.size >> 32);
                d.nFileSizeLow = DWORD(f.size);
                const uint64_t time = uint64_t(f.changed + 11644473600) * 10000000;
                d.ftLastWriteTime = {DWORD(time), DWORD(time >> 32)};
                std::wcsncpy(d.cFileName, f.path.c_str(), MAX_PATH - 1);
            }
        } else {
            // The others say no with a zero, or only have to be there.
            *static_cast<DWORD *>(at) = want->cfFormat == effect() ? DROPEFFECT_COPY : 0;
        }
        GlobalUnlock(out->hGlobal);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC *want) override
    {
        if (want->dwAspect != DVASPECT_CONTENT) {
            return DV_E_DVASPECT;
        }
        if (want->cfFormat == contents()) {
            return want->tymed & TYMED_ISTREAM ? S_OK : DV_E_TYMED;
        }
        const std::vector<CLIPFORMAT> all = formats();
        if (std::find(all.begin(), all.end(), want->cfFormat) != all.end()) {
            return want->tymed & TYMED_HGLOBAL ? S_OK : DV_E_TYMED;
        }
        return DV_E_FORMATETC;
    }
    HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD way, IEnumFORMATETC **out) override
    {
        if (way != DATADIR_GET) {
            return E_NOTIMPL;
        }
        std::vector<FORMATETC> all{{contents(), nullptr, DVASPECT_CONTENT, -1, TYMED_ISTREAM}};
        for (const CLIPFORMAT format : formats()) {
            all.push_back({format, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL});
        }
        return SHCreateStdEnumFmtEtc(UINT(all.size()), all.data(), out);
    }
    HRESULT STDMETHODCALLTYPE SetData(FORMATETC *, STGMEDIUM *, BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC *, STGMEDIUM *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC *, FORMATETC *out) override
    {
        out->ptd = nullptr;
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC *, DWORD, IAdviseSink *, DWORD *) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA **) override { return OLE_E_ADVISENOTSUPPORTED; }

    HRESULT STDMETHODCALLTYPE SetAsyncMode(BOOL) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetAsyncMode(BOOL *is) override
    {
        *is = TRUE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE StartOperation(IBindCtx *) override
    {
        copying = true;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE InOperation(BOOL *is) override
    {
        *is = copying;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE EndOperation(HRESULT, IBindCtx *, DWORD) override
    {
        copying = false;
        return S_OK;
    }

    bool copying = false;

private:
    static CLIPFORMAT group() { return CLIPFORMAT(RegisterClipboardFormatW(L"FileGroupDescriptorW")); }
    static CLIPFORMAT contents() { return CLIPFORMAT(RegisterClipboardFormatW(L"FileContents")); }
    static CLIPFORMAT effect() { return CLIPFORMAT(RegisterClipboardFormatW(L"Preferred DropEffect")); }
    // All but the contents.
    std::vector<CLIPFORMAT> formats() const
    {
        std::vector<CLIPFORMAT> all{group(), effect()};
        if (m_copied) {
            // lsw-client isn't to take it for a copy made in Windows; and it
            // is to stay out of Windows' clipboard history and cloud.
            for (const wchar_t *name : {L"lsw-lent", L"CanIncludeInClipboardHistory", L"CanUploadToCloudClipboard"}) {
                all.push_back(CLIPFORMAT(RegisterClipboardFormatW(name)));
            }
            if (!m_text.empty()) {
                all.push_back(CF_UNICODETEXT);
            }
        }
        return all;
    }

    std::shared_ptr<LentFiles> m_from;
    std::wstring m_text;
    bool m_copied = false;
    std::atomic<ULONG> m_refs{1};
};

HWND windowAt(const int32_t *point)
{
    return GetAncestor(WindowFromPoint({point[0], point[1]}), GA_ROOT);
}

// The files last copied in Linux (ClipFiles): number and text. None: 0.
std::mutex copiedLock;
uint32_t copiedNumber = 0;
std::wstring copiedText;

void copiedInLinuxNow(const std::string &payload)
{
    {
        std::lock_guard lock(copiedLock);
        copiedNumber = payload.size() >= 4 ? numberAt(payload, 0) : 0;
        copiedText = payload.size() > 4 ? wide(payload.substr(4)) : std::wstring();
    }
    PostThreadMessageW(copiedThread, copiedMessage, 0, 0);
}

// rdpclip's copy of them reads over the Remote Desktop connection. Once both
// that and the number have come, in either order, ours takes its place.
void lendCopied()
{
    static LentData *given = nullptr;
    std::unique_lock lock(copiedLock);
    const uint32_t number = copiedNumber;
    const std::wstring text = copiedText;
    lock.unlock();
    if (!number) {
        // Nobody is there to read from any more.
        if (given && OleIsCurrentClipboard(given) == S_OK) {
            OleSetClipboard(nullptr);
        }
        return;
    }
    const UINT mark = RegisterClipboardFormatA(("lsw-files-" + std::to_string(number % 16)).c_str());
    const auto there = [&] { return IsClipboardFormatAvailable(mark) && copiedInLinux(); };
    if (!there()) {
        return;
    }
    const auto from = std::make_shared<LentFiles>();
    from->id = withNumber(number, "");
    if (!from->list()) {
        say("the copied files aren't on the fast lane");
        return;
    }
    if (!there()) {
        return;  // Something else was copied meanwhile.
    }
    auto *data = new LentData(from, text);
    HRESULT done = E_FAIL;
    for (int i = 0; i < 10 && FAILED(done = OleSetClipboard(data)); ++i) {
        Sleep(30);  // Another program has it open.
    }
    if (FAILED(done)) {
        data->Release();
        say("the clipboard can't be set, error ", std::to_string(done).c_str());
        return;
    }
    if (given) {
        given->Release();
    }
    given = data;
    say("copied files are on the fast lane, files ", std::to_string(from->files.size()).c_str());
}

// Whoever pastes them reads through this thread.
DWORD WINAPI copiedLoop(void *)
{
    OleInitialize(nullptr);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (!m.hwnd && m.message == copiedMessage) {
            lendCopied();
        } else {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    return 0;
}

// The real files and folders on the clipboard now.
std::vector<std::wstring> copiedHere()
{
    std::vector<std::wstring> paths;
    if (!IsClipboardFormatAvailable(CF_HDROP) || !openClipboard()) {
        return paths;
    }
    if (auto *drop = static_cast<HDROP>(GetClipboardData(CF_HDROP))) {
        const UINT count = DragQueryFileW(drop, 0xffffffff, nullptr, 0);
        for (UINT i = 0; i < count; ++i) {
            std::wstring path(DragQueryFileW(drop, i, nullptr, 0) + 1, L'\0');
            path.resize(DragQueryFileW(drop, i, path.data(), UINT(path.size())));
            paths.push_back(path);
        }
    }
    CloseClipboard();
    return paths;
}

// One of them, or a file in one, as the list for Linux names it; only if it is
// the one listed, by its size and time: two copies can hold files of one name.
HANDLE openCopied(const std::vector<std::wstring> &paths, const std::wstring &name, int64_t size, uint64_t changed)
{
    const size_t end = std::min(name.find(L'\\'), name.size());
    const std::wstring top = lower(name.substr(0, end)), rest = name.substr(end);
    if (top.empty() || name.find_first_of(L"/:") != std::wstring::npos || (rest + L"\\").find(L"\\..\\") != std::wstring::npos) {
        return INVALID_HANDLE_VALUE;
    }
    for (const std::wstring &path : paths) {
        if (lower(path.substr(path.find_last_of(L'\\') + 1)) != top) {
            continue;
        }
        const HANDLE file = CreateFileW((path + rest).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        BY_HANDLE_FILE_INFORMATION about{};
        if (file != INVALID_HANDLE_VALUE && GetFileInformationByHandle(file, &about) && (int64_t(about.nFileSizeHigh) << 32 | about.nFileSizeLow) == size
            && fileTime(about.ftLastWriteTime) == changed) {
            return file;
        }
        if (file != INVALID_HANDLE_VALUE) {
            CloseHandle(file);
        }
    }
    return INVALID_HANDLE_VALUE;
}

// Files copied here, read by lsw while they are pasted in Linux (CopiedFiles in lanefiles.h).
DWORD WINAPI clipReadThread(void *arg)
{
    const std::unique_ptr<std::string> id(static_cast<std::string *>(arg));
    const std::vector<std::wstring> paths = copiedHere();
    if (paths.empty()) {
        return 0;  // An app's own, such as a mail's attachment: as without a lane.
    }
    LaneLink link(*id);
    std::string open;  // What the file in hand was asked for by.
    HANDLE file = INVALID_HANDLE_VALUE;
    std::vector<char> out;
    uint16_t length = 0;
    while (link.ok && link.read(&length, 2)) {
        std::string which(size_t(length) + 16, '\0');  // Name, size and time.
        uint64_t from = 0;
        uint32_t count = 0;
        if (!link.read(which.data(), which.size()) || !link.read(&from, 8) || !link.read(&count, 4) || count > 8 * 1024 * 1024) {
            break;
        }
        if (which != open) {
            if (file != INVALID_HANDLE_VALUE) {
                CloseHandle(file);
            }
            int64_t size = 0;
            uint64_t changed = 0;
            std::memcpy(&size, which.data() + length, 8);
            std::memcpy(&changed, which.data() + length + 8, 8);
            file = openCopied(paths, wide(which.substr(0, length)), size, changed);
            open = which;
        }
        out.resize(8 + size_t(count));
        OVERLAPPED at{};
        at.Offset = DWORD(from);
        at.OffsetHigh = DWORD(from >> 32);
        DWORD got = 0;
        const bool ok = file != INVALID_HANDLE_VALUE && (ReadFile(file, out.data() + 8, count, &got, &at) || GetLastError() == ERROR_HANDLE_EOF);
        const int64_t size = ok ? int64_t(got) : -1;
        std::memcpy(out.data(), &size, 8);
        if (!link.write(out.data(), 8 + size_t(ok ? got : 0))) {
            break;
        }
    }
    if (file != INVALID_HANDLE_VALUE) {
        CloseHandle(file);
    }
    return 0;
}

// Whether it is Explorer or the desktop, which take files that are not on a
// disk yet; most other apps want a path.
bool onExplorer(HWND top)
{
    wchar_t name[64] = {};
    GetClassNameW(top, name, 64);
    const std::wstring kind = name;
    return kind == L"CabinetWClass" || kind == L"Progman" || kind == L"WorkerW";
}

// Over the fast lane onto Explorer, if that is `target`. False when that can't be, with nothing dropped.
bool dropLent(const int32_t *point, HWND target, const std::string &id, bool &taken)
{
    if (id.empty() || !onExplorer(target)) {
        return false;
    }
    const auto from = std::make_shared<LentFiles>();
    from->id = id;
    if (!from->list()) {
        say("the dropped files aren't on the fast lane");
        return false;
    }
    if (windowAt(point) != target) {
        return false;  // dropThread says so.
    }
    auto *data = new LentData(from);
    SetCursorPos(point[0], point[1]);
    CloseHandle(CreateThread(nullptr, 0, nudgeThread, new Nudge{point[0], point[1], GetCurrentThreadId()}, 0, nullptr));
    DropSource source;
    DWORD effect = DROPEFFECT_NONE;
    const HRESULT done = DoDragDrop(data, &source, DROPEFFECT_COPY, &effect);
    taken = done == DRAGDROP_S_DROP && (effect != DROPEFFECT_NONE || data->copying);
    say(taken ? "drop taken over the fast lane, files " : "drop not taken over the fast lane, files ", std::to_string(from->files.size()).c_str());
    sendNow(DropDone, std::string(1, taken ? '\1' : '\0'));
    // Explorer reads the files through this thread, until it has them all; it
    // may first wait for an answer ("Replace the file?").
    while (data->copying && GetTickCount() - from->lastRead < 60 * 60 * 1000) {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 1000, QS_ALLINPUT);
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    say("the drop is copied");
    data->Release();
    return true;
}

// A video for an app that wants a path (PowerPoint): copied to this computer's
// temporary folder over the fast lane first, as reading it from \\\\tsclient
// takes minutes. Only large videos: an app may open what it is given and save
// to it, and that has to reach the file in Linux. Empty when it can't be.
std::vector<std::wstring> videosHere(const std::string &id, const std::vector<std::wstring> &lines)
{
    static const std::set<std::wstring> kinds{L"mp4", L"m4v", L"mov", L"avi", L"mkv", L"wmv", L"webm", L"mpg", L"mpeg", L"m2ts", L"mts", L"3gp"};
    for (size_t i = 1; i < lines.size(); ++i) {
        if (!kinds.count(lower(lines[i].substr(lines[i].find_last_of(L'.') + 1)))) {
            return {};
        }
    }
    LentFiles from;
    from.id = id;
    if (id.empty() || !from.list() || from.files.size() != lines.size() - 1) {
        say("the dropped videos aren't on the fast lane");
        return {};
    }
    uint64_t all = 0;
    for (const auto &f : from.files) {
        if (f.folder || f.path.find_first_of(L"\\/:") != std::wstring::npos) {
            return {};
        }
        all += f.size;
    }
    wchar_t temp[MAX_PATH + 1] = {};
    ULARGE_INTEGER room{};
    if (all < 16 * 1024 * 1024) {
        return {};
    }
    if (!GetTempPathW(MAX_PATH, temp) || !GetDiskFreeSpaceExW(temp, &room, nullptr, nullptr) || room.QuadPart < all + (uint64_t(1) << 30)) {
        say("no room in Windows to copy the dropped videos first, free MB ", std::to_string(room.QuadPart >> 20).c_str());
        return {};
    }
    const std::wstring base = std::wstring(temp) + L"lsw-drop";
    CreateDirectoryW(base.c_str(), nullptr);
    // Those of earlier days; what an app still has open stays.
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    const auto remove = [](std::wstring folder) {
        folder.push_back(L'\0');
        SHFILEOPSTRUCTW op{};
        op.wFunc = FO_DELETE;
        op.pFrom = folder.c_str();
        op.fFlags = FOF_NO_UI;
        SHFileOperationW(&op);
    };
    WIN32_FIND_DATAW old;
    if (const HANDLE find = FindFirstFileW((base + L"\\*").c_str(), &old); find != INVALID_HANDLE_VALUE) {
        do {
            if (old.cFileName[0] != L'.' && fileTime(now) > fileTime(old.ftCreationTime) + 24 * uint64_t(36000000000)) {
                remove(base + L"\\" + old.cFileName);
            }
        } while (FindNextFileW(find, &old));
        FindClose(find);
    }
    const std::wstring folder = base + L"\\" + lines[0];
    if (!CreateDirectoryW(folder.c_str(), nullptr)) {
        say("no folder for the dropped videos, error ", std::to_string(GetLastError()).c_str());
        return {};
    }
    std::vector<std::wstring> paths;
    std::vector<char> block(1024 * 1024);
    for (uint32_t i = 0; i < from.files.size(); ++i) {
        paths.push_back(folder + L"\\" + from.files[i].path);
        const HANDLE file = CreateFileW(paths.back().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        int64_t left = 0;
        auto link = file == INVALID_HANDLE_VALUE ? nullptr : from.ask(i, 0, left);
        bool ok = link != nullptr;
        while (ok && left > 0) {
            const auto n = DWORD(std::min<int64_t>(left, int64_t(block.size())));
            DWORD done = 0;
            ok = link->read(block.data(), n) && WriteFile(file, block.data(), n, &done, nullptr) && done == n;
            left -= n;
        }
        if (file != INVALID_HANDLE_VALUE) {
            CloseHandle(file);
        }
        if (!ok) {
            say("a dropped video couldn't be copied over the fast lane");
            remove(folder);
            return {};
        }
        from.spare = std::move(link);
    }
    say("videos copied over the fast lane, files ", std::to_string(paths.size()).c_str());
    return paths;
}

DWORD WINAPI dropThread(void *arg)
{
    const auto [payload, laneId] = *static_cast<std::pair<std::string, std::string> *>(arg);
    delete static_cast<std::pair<std::string, std::string> *>(arg);
    int32_t point[2];
    std::memcpy(point, payload.data(), 8);
    std::vector<std::wstring> lines;
    size_t at = 8;
    while (at <= payload.size()) {
        const size_t end = std::min(payload.find('\n', at), payload.size());
        lines.push_back(wide(payload.substr(at, end - at)));
        at = end + 1;
    }
    bool taken = false;
    say("drop asked for, files ", std::to_string(lines.size() - 1).c_str());
    const HRESULT ole = OleInitialize(nullptr);
    if (FAILED(ole)) {
        say("OLE didn't start, error ", std::to_string(ole).c_str());
    }
    // Getting the files ready can take a while; they are for this window only.
    const HWND target = windowAt(point);
    if (dropLent(point, target, laneId, taken)) {
        OleUninitialize();
        return 0;
    }
    std::vector<std::wstring> paths = videosHere(laneId, lines);
    if (paths.empty()) {
        for (size_t i = 1; i < lines.size(); ++i) {
            paths.push_back(L"\\\\tsclient\\lsw-drop\\" + lines[0] + L"\\" + lines[i]);
        }
    }
    std::vector<PIDLIST_ABSOLUTE> items;
    for (const std::wstring &path : paths) {
        if (PIDLIST_ABSOLUTE item = ILCreateFromPathW(path.c_str())) {
            items.push_back(item);
        } else {
            say("can't reach a dropped file, error ", std::to_string(GetLastError()).c_str());
        }
    }
    IShellItemArray *array = nullptr;
    IDataObject *data = nullptr;
    if (!items.empty() && SUCCEEDED(SHCreateShellItemArrayFromIDLists(UINT(items.size()), const_cast<PCIDLIST_ABSOLUTE_ARRAY>(items.data()), &array))
        && SUCCEEDED(array->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data))) && windowAt(point) != target) {
        say("another window is there now; not dropped");
    } else if (data) {
        say("dragging to ", (std::to_string(point[0]) + "," + std::to_string(point[1])).c_str());
        SetCursorPos(point[0], point[1]);
        CloseHandle(CreateThread(nullptr, 0, nudgeThread, new Nudge{point[0], point[1], GetCurrentThreadId()}, 0, nullptr));
        DropSource source;
        DWORD effect = DROPEFFECT_NONE;
        const HRESULT done = DoDragDrop(data, &source, DROPEFFECT_COPY | DROPEFFECT_LINK, &effect);
        taken = done == DRAGDROP_S_DROP && effect != DROPEFFECT_NONE;
        say(taken ? "drop taken, files " : "drop not taken, files ", std::to_string(items.size()).c_str());
    }
    if (data) {
        data->Release();
    }
    if (array) {
        array->Release();
    }
    for (PIDLIST_ABSOLUTE item : items) {
        ILFree(item);
    }
    OleUninitialize();
    sendNow(DropDone, std::string(1, taken ? '\1' : '\0'));
    return 0;
}

// ---------------------------------------------------------------- drags out

std::string withNumber(uint32_t number, const std::string &rest)
{
    std::string out(4, '\0');
    std::memcpy(out.data(), &number, 4);
    return out + rest;
}

std::wstring outFolder(uint32_t number)
{
    return L"\\\\tsclient\\lsw-out\\" + std::to_wstring(number);
}

// One file or folder, and what is in it, over the fast lane (lanefiles.h).
// `ahead`: how many steps lsw hasn't said it has.
bool sendTree(LaneLink &link, const std::wstring &path, const std::string &as, int &ahead)
{
    WIN32_FILE_ATTRIBUTE_DATA about{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &about) || as.size() > 0xffff) {
        return false;
    }
    const bool folder = about.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
    HANDLE file = INVALID_HANDLE_VALUE;
    LARGE_INTEGER size{};
    if (!folder) {
        file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (file == INVALID_HANDLE_VALUE || !GetFileSizeEx(file, &size)) {
            CloseHandle(file);
            return false;
        }
    }
    const auto length = uint16_t(as.size());
    const int64_t facts[2] = {size.QuadPart, int64_t(fileTime(about.ftLastWriteTime) / 10000000) - 11644473600};
    std::string head(1, folder ? 'D' : 'F');
    head.append(reinterpret_cast<const char *>(&length), 2);
    head += as;
    head.append(reinterpret_cast<const char *>(facts), sizeof(facts));
    bool ok = link.write(head.data(), head.size());
    if (!folder) {
        std::vector<char> block(256 * 1024);
        for (int64_t left = size.QuadPart; ok && left > 0;) {
            const auto step = DWORD(std::min<int64_t>(left, int64_t(block.size())));
            DWORD got = 0;
            ok = ReadFile(file, block.data(), step, &got, nullptr) && got == step && link.write(block.data(), got);
            left -= got;
            char has = 0;
            if (ok && ++ahead > 8) {
                ok = link.read(&has, 1) && has == 2;
                --ahead;
            }
        }
        CloseHandle(file);
        return ok;
    }
    WIN32_FIND_DATAW entry;
    HANDLE find = ok ? FindFirstFileW((path + L"\\*").c_str(), &entry) : INVALID_HANDLE_VALUE;
    if (find == INVALID_HANDLE_VALUE) {
        return false;
    }
    do {
        const std::wstring name = entry.cFileName;
        // A link to a folder may lead back to this one.
        if (name == L"." || name == L".." || ((entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))) {
            continue;
        }
        ok = sendTree(link, path + L"\\" + name, as + "/" + utf8(name), ahead);
    } while (ok && FindNextFileW(find, &entry));
    FindClose(find);
    return ok;
}

// The dragged files (each path ends in a zero) over the fast lane; false
// when that can't be, or didn't work to the end.
bool sendFiles(uint32_t laneId, uint32_t number, const std::wstring &paths)
{
    if (!laneId) {
        return false;
    }
    LaneLink link(withNumber(laneId, ""));
    bool ok = link.ok && link.write(&number, 4);
    int ahead = 0;
    for (size_t at = 0; ok && at < paths.size() && paths[at];) {
        const std::wstring path = paths.c_str() + at;
        ok = sendTree(link, path, utf8(path.substr(path.find_last_of(L'\\') + 1)), ahead);
        at += path.size() + 1;
    }
    char answer = 2;
    ok = ok && link.write("E", 1);
    while (ok && answer == 2) {
        ok = link.read(&answer, 1);
    }
    return ok && answer == 1;
}

// A test of sending windows' pictures over the fast lane instead of Remote
// Desktop. lsw-capture.exe, beside this program, takes them (DWM's, DirectX
// parts too, as Windows.Graphics.Capture gives them; in this process those
// calls fault) and writes them to a pipe; they go on from there over the lane
// in `number`, one write each. A picture is a u32 window, u16 width and height
// of the window, u16 x, y, width and height of the rectangle, then its rows of
// BGRA. It ends when the lane or the capture ends; a new start ends the old one.
// What the pointer is now, for PointerNow: Windows' Remote Desktop stops
// showing it while lsw-capture.exe captures. An app's own goes as its picture.
std::string pointerNow(const CURSORINFO &info)
{
    if (!(info.flags & CURSOR_SHOWING) || !info.hCursor) {
        return std::string(1, char(255));
    }
    const uint8_t shape = pointerShape();
    if (shape) {
        return std::string(1, char(shape));
    }
    ICONINFO icon{};
    if (!GetIconInfo(info.hCursor, &icon)) {
        return std::string(1, char(1));  // An arrow, rather than nothing.
    }
    BITMAP b{};
    GetObjectW(icon.hbmColor ? icon.hbmColor : icon.hbmMask, sizeof(b), &b);
    const int w = b.bmWidth, h = icon.hbmColor ? b.bmHeight : b.bmHeight / 2;  // A black and white one: its mask, then its picture.
    std::string out(1, char(0));
    if (w > 0 && h > 0 && w <= 256 && h <= 256) {
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -(icon.hbmColor ? h : 2 * h);  // Top row first.
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        HDC dc = GetDC(nullptr);
        std::vector<uint32_t> mask(size_t(w) * h * 2), colour(size_t(w) * h);
        GetDIBits(dc, icon.hbmMask, 0, UINT(icon.hbmColor ? h : 2 * h), mask.data(), &bi, DIB_RGB_COLORS);
        if (icon.hbmColor) {
            GetDIBits(dc, icon.hbmColor, 0, UINT(h), colour.data(), &bi, DIB_RGB_COLORS);
        }
        ReleaseDC(nullptr, dc);
        bool alpha = false;
        for (uint32_t p : colour) {
            alpha |= (p >> 24) != 0;
        }
        for (size_t i = 0; i < colour.size(); ++i) {
            const bool clear = mask[i] & 0xffffff;  // The AND mask: where the screen shows through.
            if (!icon.hbmColor) {
                const bool white = mask[colour.size() + i] & 0xffffff;
                colour[i] = clear && !white ? 0 : white && !clear ? 0xffffffffu : 0xff000000u;  // Inverting: black.
            } else if (!alpha) {
                colour[i] = clear ? 0 : colour[i] | 0xff000000u;
            }
        }
        const uint16_t head[4] = {uint16_t(w), uint16_t(h), uint16_t(icon.xHotspot), uint16_t(icon.yHotspot)};
        out.append(reinterpret_cast<const char *>(head), sizeof(head)).append(reinterpret_cast<const char *>(colour.data()), colour.size() * 4);
    }
    if (icon.hbmColor) {
        DeleteObject(icon.hbmColor);
    }
    DeleteObject(icon.hbmMask);
    return out.size() > 1 ? out : std::string(1, char(1));
}

std::atomic<bool> pointerWatched{false};

// While pictures go: the pointer, each time it changes (about 60 looks a second).
DWORD WINAPI pointerThread(void *)
{
    HCURSOR last = nullptr;
    DWORD lastFlags = ~0u;
    for (;; Sleep(16)) {
        if (!pointerWatched) {
            last = nullptr;
            lastFlags = ~0u;  // Sent anew when it starts again.
            continue;
        }
        CURSORINFO info{};
        info.cbSize = sizeof(info);
        if (GetCursorInfo(&info) && (info.hCursor != last || (info.flags & CURSOR_SHOWING) != lastFlags)) {
            last = info.hCursor;
            lastFlags = info.flags & CURSOR_SHOWING;
            sendNow(PointerNow, pointerNow(info));
        }
    }
}

void drawSixtyPictures();

// Fast Pictures: Windows composes thirty pictures a second unless told
// otherwise, which takes an administrator. Asked once (Windows' own prompt);
// whatever the answer, not again. Works from Windows' next start.
void askForSixtyPictures()
{
    const wchar_t key[] = L"SYSTEM\\CurrentControlSet\\Control\\Terminal Server\\WinStations";
    DWORD value = 0, size = sizeof(value);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"DWMFRAMEINTERVAL", RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS) {
        return;
    }
    size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\WingOS", L"AskedSixtyPictures", RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS) {
        return;
    }
    const DWORD asked = 1;
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\WingOS", L"AskedSixtyPictures", REG_DWORD, &asked, sizeof(asked));
    wchar_t self[MAX_PATH] = {};
    if (!GetModuleFileNameW(nullptr, self, MAX_PATH)) {
        return;
    }
    SHELLEXECUTEINFOW run{};
    run.cbSize = sizeof(run);
    run.lpVerb = L"runas";
    run.lpFile = self;
    run.lpParameters = L"--sixty-pictures";
    run.nShow = SW_HIDE;
    say(ShellExecuteExW(&run) ? "sixty pictures a second: asked for an administrator" : "sixty pictures a second: not allowed");
}

void startPictures(const std::string &number)
{
    static std::once_flag asked;
    std::call_once(asked, [] {  // The prompt waits for an answer; pictures don't.
        CloseHandle(CreateThread(nullptr, 0, [](void *) -> DWORD { askForSixtyPictures(); return 0; }, nullptr, 0, nullptr));
    });
    static const bool watching = (CloseHandle(CreateThread(nullptr, 0, pointerThread, nullptr, 0, nullptr)), true);
    (void)watching;
    static HANDLE job = nullptr, child = nullptr;
    if (child) {
        TerminateProcess(child, 0);  // Its pipe breaks, so its forwarder ends too.
        CloseHandle(child);
        child = nullptr;
    }
    if (!job && (job = CreateJobObjectW(nullptr, nullptr))) {  // It ends with the helper.
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    }
    wchar_t self[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring program(self, n);
    program = program.substr(0, program.find_last_of(L'\\') + 1) + L"lsw-capture.exe";
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    if (n == 0 || n >= MAX_PATH || !CreatePipe(&read, &write, &inherit, 1 << 20)) {
        return;
    }
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    // Only the pipe goes to it, none of the helper's other handles.
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<char> room(size);
    auto *list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
    STARTUPINFOEXW start{};
    start.StartupInfo.cb = sizeof(start);
    start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    start.StartupInfo.hStdOutput = write;
    PROCESS_INFORMATION made{};
    std::wstring line = L"\"" + program + L"\"";
    const bool ok = InitializeProcThreadAttributeList(list, 1, 0, &size) && UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &write, sizeof(write), nullptr, nullptr)
        && (start.lpAttributeList = list, CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr,
                                                         nullptr, &start.StartupInfo, &made));
    if (start.lpAttributeList) {
        DeleteProcThreadAttributeList(list);
    }
    CloseHandle(write);  // Its copy is the only one now: the pipe breaks when it ends.
    if (!ok) {
        CloseHandle(read);
        say("pictures over the fast lane: can't start lsw-capture.exe, error ", std::to_string(GetLastError()).c_str());
        return;
    }
    if (job) {
        AssignProcessToJobObject(job, made.hProcess);
    }
    ResumeThread(made.hThread);
    CloseHandle(made.hThread);
    child = made.hProcess;
    struct Forward
    {
        HANDLE from;
        std::string number;
    };
    CloseHandle(CreateThread(nullptr, 0, [](void *arg) -> DWORD {
        const std::unique_ptr<Forward> f(static_cast<Forward *>(arg));
        auto readAll = [&](void *to, size_t size) {
            for (auto *p = static_cast<char *>(to); size > 0;) {
                DWORD got = 0;
                if (!ReadFile(f->from, p, DWORD(std::min<size_t>(size, 1 << 20)), &got, nullptr) || got == 0) {
                    return false;
                }
                p += got;
                size -= got;
            }
            return true;
        };
        LaneLink link(f->number);
        say(link.ok ? "pictures over the fast lane: started" : "pictures over the fast lane: no lane");
        pointerWatched = link.ok;
        std::vector<char> picture;
        unsigned sent = 0;
        for (uint16_t head[8]; link.ok && readAll(head, sizeof(head));) {
            picture.resize(sizeof(head) + size_t(head[6]) * head[7] * 4);
            std::memcpy(picture.data(), head, sizeof(head));
            if (!readAll(picture.data() + sizeof(head), picture.size() - sizeof(head)) || !link.write(picture.data(), picture.size())) {
                break;
            }
            ++sent;
        }
        pointerWatched = false;
        sendNow(PointerNow, std::string());  // Remote Desktop's pointer again.
        CloseHandle(f->from);  // Ends lsw-capture.exe, if the lane went first.
        say("pictures over the fast lane: ended, pictures sent ", std::to_string(sent).c_str());
        return 0;
    }, new Forward{read, number}, 0, nullptr));
}

// Real files (Explorer, most apps): copied with the shell, folders and all.
DWORD WINAPI copyFilesThread(void *arg)
{
    auto *job = static_cast<std::pair<uint32_t, std::wstring> *>(arg);
    if (sendFiles(dragLane, job->first, job->second)) {
        say("dragged out over the fast lane, drag ", std::to_string(job->first).c_str());
        sendNow(DragCopied, withNumber(job->first, "\1"));
        delete job;
        return 0;
    }
    const std::wstring to = outFolder(job->first);
    CreateDirectoryW(to.c_str(), nullptr);
    const std::wstring target = to + L'\0';
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_COPY;
    op.pFrom = job->second.c_str();  // Each path ends in a zero, the list in two.
    op.pTo = target.c_str();
    op.fFlags = FOF_NO_UI;
    const bool ok = SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
    say(ok ? "dragged out and copied, drag " : "copying a drag out failed, drag ", std::to_string(job->first).c_str());
    sendNow(DragCopied, withNumber(job->first, std::string(1, ok ? '\1' : '\0')));
    delete job;
    return 0;
}

// Files that exist only inside the app (an Outlook attachment, a zip's
// entry): each read from the drag itself and written out.
bool copyVirtualFiles(IDataObject *data, const FILEGROUPDESCRIPTORW *group, uint32_t number)
{
    const std::wstring to = outFolder(number);
    CreateDirectoryW(to.c_str(), nullptr);
    const CLIPFORMAT contents = CLIPFORMAT(RegisterClipboardFormatW(L"FileContents"));
    for (UINT i = 0; i < group->cItems; ++i) {
        const FILEDESCRIPTORW &d = group->fgd[i];
        std::wstring name = d.cFileName;
        if (name.find(L"..") != std::wstring::npos || name.find(L':') != std::wstring::npos) {
            return false;
        }
        const std::wstring path = to + L"\\" + name;
        if ((d.dwFlags & FD_ATTRIBUTES) && (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            SHCreateDirectoryExW(nullptr, path.c_str(), nullptr);
            continue;
        }
        FORMATETC f{contents, nullptr, DVASPECT_CONTENT, LONG(i), TYMED_ISTREAM | TYMED_HGLOBAL};
        STGMEDIUM m{};
        if (FAILED(data->GetData(&f, &m))) {
            return false;
        }
        HANDLE out = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        bool ok = out != INVALID_HANDLE_VALUE;
        if (ok && m.tymed == TYMED_ISTREAM) {
            char buffer[64 * 1024];
            ULONG got = 0;
            while (ok && SUCCEEDED(m.pstm->Read(buffer, sizeof(buffer), &got)) && got > 0) {
                DWORD written = 0;
                ok = WriteFile(out, buffer, got, &written, nullptr) && written == got;
            }
        } else if (ok && m.tymed == TYMED_HGLOBAL) {
            const SIZE_T size = (d.dwFlags & FD_FILESIZE) ? SIZE_T(d.nFileSizeLow) : GlobalSize(m.hGlobal);
            const void *bytes = GlobalLock(m.hGlobal);
            DWORD written = 0;
            ok = bytes && WriteFile(out, bytes, DWORD(size), &written, nullptr) && written == size;
            GlobalUnlock(m.hGlobal);
        }
        if (out != INVALID_HANDLE_VALUE) {
            CloseHandle(out);
        }
        ReleaseStgMedium(&m);
        if (!ok) {
            return false;
        }
    }
    return true;
}

// A drop target that takes nothing: it stands under the pointer when it
// leaves the Windows apps with a button held, and a drag arriving on it is
// offered to Linux.
class OutTarget : public IDropTarget
{
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override
    {
        if (id == IID_IUnknown || id == IID_IDropTarget) {
            *out = static_cast<IDropTarget *>(this);
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject *data, DWORD, POINTL, DWORD *effect) override
    {
        *effect = DROPEFFECT_COPY;
        if (waiting) {
            waiting = false;
            offer(data);
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD *effect) override
    {
        *effect = DROPEFFECT_COPY;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject *, DWORD, POINTL, DWORD *effect) override
    {
        // Copied when Linux took it; otherwise the app keeps it as it was.
        *effect = droppedInLinux ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        ShowWindow(window, SW_HIDE);
        return S_OK;
    }

    void offer(IDataObject *data)
    {
        number = GetTickCount();
        FORMATETC hdrop{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        STGMEDIUM m{};
        if (SUCCEEDED(data->GetData(&hdrop, &m))) {
            auto *drop = static_cast<HDROP>(m.hGlobal);
            const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            std::string names;
            std::wstring from;
            for (UINT i = 0; i < count; ++i) {
                wchar_t path[MAX_PATH * 4];
                if (DragQueryFileW(drop, i, path, UINT(std::size(path)))) {
                    from += path;
                    from += L'\0';
                    names += utf8(PathName(path)) + "\n";
                }
            }
            ReleaseStgMedium(&m);
            sendNow(DragOffer, withNumber(number, names));
            if (!from.empty()) {
                CloseHandle(CreateThread(nullptr, 0, copyFilesThread, new std::pair<uint32_t, std::wstring>(number, from + L'\0'), 0, nullptr));
            }
            return;
        }
        FORMATETC group{CLIPFORMAT(RegisterClipboardFormatW(L"FileGroupDescriptorW")), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        if (SUCCEEDED(data->GetData(&group, &m))) {
            const auto *files = static_cast<const FILEGROUPDESCRIPTORW *>(GlobalLock(m.hGlobal));
            std::string names;
            std::vector<std::wstring> top;
            for (UINT i = 0; files && i < files->cItems; ++i) {
                std::wstring name = files->fgd[i].cFileName;
                name = name.substr(0, name.find(L'\\'));
                if (std::find(top.begin(), top.end(), name) == top.end()) {
                    top.push_back(name);
                    names += utf8(name) + "\n";
                }
            }
            sendNow(DragOffer, withNumber(number, names));
            const bool ok = files && copyVirtualFiles(data, files, number);
            say(ok ? "dragged out and copied, drag " : "copying a drag out failed, drag ", std::to_string(number).c_str());
            sendNow(DragCopied, withNumber(number, std::string(1, ok ? '\1' : '\0')));
            GlobalUnlock(m.hGlobal);
            ReleaseStgMedium(&m);
            return;
        }
        sendNow(DragOffer, withNumber(0, ""));  // Text or a picture: not files.
    }

    static std::wstring PathName(const wchar_t *path)
    {
        const wchar_t *slash = std::wcsrchr(path, L'\\');
        return slash ? slash + 1 : path;
    }

    HWND window = nullptr;
    bool waiting = false;
    bool droppedInLinux = false;
    uint32_t number = 0;
};

DWORD WINAPI dragOutLoop(void *)
{
    OleInitialize(nullptr);
    WNDCLASSW kind{};
    kind.lpfnWndProc = DefWindowProcW;
    kind.lpszClassName = L"lsw-bridge-drag-out";
    RegisterClassW(&kind);
    OutTarget target;
    // Nearly see-through, so it is a window Windows drops on, yet never seen.
    target.window = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kind.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1,
                                    nullptr, nullptr, nullptr, nullptr);
    SetLayeredWindowAttributes(target.window, 0, 1, LWA_ALPHA);
    if (!target.window || FAILED(RegisterDragDrop(target.window, &target))) {
        say("can't take drags out of Windows");
        return 0;
    }
    constexpr UINT_PTR noDrag = 1, giveUp = 2;
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (m.message == probeMessage) {
            target.waiting = true;
            target.droppedInLinux = false;
            SetWindowPos(target.window, HWND_TOPMOST, int(int32_t(m.wParam)) - 40, int(int32_t(m.lParam)) - 40, 80, 80, SWP_NOACTIVATE | SWP_SHOWWINDOW);
            SetTimer(target.window, noDrag, 1000, nullptr);
            SetTimer(target.window, giveUp, 5 * 60 * 1000, nullptr);
            continue;
        }
        if (m.message == endMessage) {
            if (uint32_t(m.wParam) == target.number) {
                target.droppedInLinux = m.lParam != 0;
            }
            continue;
        }
        if (m.message == WM_TIMER && m.hwnd == target.window) {
            KillTimer(target.window, m.wParam);
            if (m.wParam == giveUp || target.waiting) {
                if (target.waiting) {
                    sendNow(DragOffer, withNumber(0, ""));  // Nothing came: no drag.
                }
                target.waiting = false;
                ShowWindow(target.window, SW_HIDE);
            }
            continue;
        }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return 0;
}

// ---------------------------------------------------------------- same folders

struct SameFolder {
    const char *name;
    const KNOWNFOLDERID *id;
};
const SameFolder sameFolders[] = {{"Desktop", &FOLDERID_Desktop}, {"Documents", &FOLDERID_Documents}, {"Downloads", &FOLDERID_Downloads},
                                  {"Pictures", &FOLDERID_Pictures}, {"Music", &FOLDERID_Music},     {"Videos", &FOLDERID_Videos}};
// Where each folder was before it became Linux's, to point it back.
constexpr wchar_t foldersKey[] = L"Software\\WingOS\\lsw-bridge\\Folders";

std::wstring storedFolder(const std::wstring &name)
{
    wchar_t value[MAX_PATH * 2] = {};
    DWORD size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, foldersKey, name.c_str(), RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS ? value : L"";
}

// What was copied from a Windows folder into its Linux one.
struct Copied {
    struct File {
        std::wstring from, to;
        FILETIME written;
        DWORD low, high;
    };
    std::vector<File> files;
    std::vector<std::wstring> made;  // Folders new in Linux.
    std::vector<std::wstring> left;  // Folders in Windows, the innermost first.
    DWORD error = 0;
};

// Copies what is in a folder into another. Folders of the same name become
// one; a file whose name is taken gets a new one ("name (2)"), so nothing
// is overwritten. False as soon as something can't be copied.
bool copyContents(const std::wstring &from, const std::wstring &to, Copied &done)
{
    WIN32_FIND_DATAW entry;
    HANDLE find = FindFirstFileW((from + L"\\*").c_str(), &entry);
    if (find == INVALID_HANDLE_VALUE) {
        done.error = GetLastError();
        return false;
    }
    bool ok = true;
    do {
        const std::wstring name = entry.cFileName, source = from + L"\\" + name;
        // desktop.ini is how Windows shows the folder; the hidden links
        // (Documents\My Music and the like) are no files of anyone's.
        if (name == L"." || name == L".." || lower(name) == L"desktop.ini" || (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
            continue;
        }
        std::wstring target = to + L"\\" + name;
        if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (CreateDirectoryW(target.c_str(), nullptr)) {
                done.made.push_back(target);
            } else {
                const DWORD there = GetFileAttributesW(target.c_str());
                ok = there != INVALID_FILE_ATTRIBUTES && (there & FILE_ATTRIBUTE_DIRECTORY);
                done.error = ok ? 0 : ERROR_ALREADY_EXISTS;
            }
            ok = ok && copyContents(source, target, done);
            done.left.push_back(source);
            continue;
        }
        const size_t dot = name.rfind(L'.');
        const std::wstring stem = dot == std::wstring::npos || dot == 0 ? name : name.substr(0, dot), end = name.substr(stem.size());
        ok = false;
        for (int n = 2; !ok && n < 1000; ++n) {
            ok = CopyFileW(source.c_str(), target.c_str(), TRUE);
            if (!ok) {
                done.error = GetLastError();
                if (done.error != ERROR_FILE_EXISTS && done.error != ERROR_ALREADY_EXISTS) {
                    break;
                }
                target = to + L"\\" + stem + L" (" + std::to_wstring(n) + L")" + end;
            }
        }
        if (ok) {
            done.files.push_back({source, target, entry.ftLastWriteTime, entry.nFileSizeLow, entry.nFileSizeHigh});
        }
    } while (ok && FindNextFileW(find, &entry));
    FindClose(find);
    return ok;
}

// Takes the copies away again: the folder stays in Windows as it was.
void undoCopy(const Copied &done)
{
    for (const Copied::File &f : done.files) {
        SetFileAttributesW(f.to.c_str(), FILE_ATTRIBUTE_NORMAL);
        DeleteFileW(f.to.c_str());
    }
    for (auto folder = done.made.rbegin(); folder != done.made.rend(); ++folder) {
        RemoveDirectoryW(folder->c_str());  // Only when empty.
    }
}

// The originals go once the folder is Linux's; one changed since stays.
void finishMove(const Copied &done)
{
    for (const Copied::File &f : done.files) {
        WIN32_FILE_ATTRIBUTE_DATA now;
        if (GetFileAttributesExW(f.from.c_str(), GetFileExInfoStandard, &now) && CompareFileTime(&now.ftLastWriteTime, &f.written) == 0
            && now.nFileSizeLow == f.low && now.nFileSizeHigh == f.high) {
            SetFileAttributesW(f.from.c_str(), FILE_ATTRIBUTE_NORMAL);
            DeleteFileW(f.from.c_str());
        }
    }
    for (const std::wstring &folder : done.left) {
        const std::wstring ini = folder + L"\\desktop.ini";
        WIN32_FIND_DATAW entry;
        int others = 0;
        HANDLE find = FindFirstFileW((folder + L"\\*").c_str(), &entry);
        if (find != INVALID_HANDLE_VALUE) {
            do {
                const std::wstring name = lower(entry.cFileName);
                others += name != L"." && name != L".." && name != L"desktop.ini";
            } while (FindNextFileW(find, &entry));
            FindClose(find);
        }
        if (others == 0) {
            SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_NORMAL);
            DeleteFileW(ini.c_str());
            SetFileAttributesW(folder.c_str(), FILE_ATTRIBUTE_NORMAL);
            RemoveDirectoryW(folder.c_str());
        }
    }
}

// Windows' Desktop, Documents and the rest become the Linux folders named
// (what is in them moves over first), or, given "off", point back to where
// they were.
DWORD WINAPI foldersThread(void *arg)
{
    const std::string payload = *static_cast<std::string *>(arg);
    delete static_cast<std::string *>(arg);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::string report;
    for (const SameFolder &f : sameFolders) {
        const std::wstring name = wide(f.name);
        const std::wstring current = knownFolder(*f.id);
        if (payload == "off") {
            const std::wstring back = storedFolder(name);
            if (!back.empty()) {
                CreateDirectoryW(back.c_str(), nullptr);
                if (SUCCEEDED(SHSetKnownFolderPath(*f.id, 0, nullptr, back.c_str()))) {
                    RegDeleteKeyValueW(HKEY_CURRENT_USER, foldersKey, name.c_str());
                    report += std::string(f.name) + " back in Windows; ";
                }
            }
            continue;
        }
        const std::string prefix = std::string(f.name) + "=";
        const size_t at = payload.find(prefix);
        if (at == std::string::npos || (at > 0 && payload[at - 1] != '\n')) {
            continue;
        }
        const std::wstring target = wide(payload.substr(at + prefix.size(), payload.find('\n', at) - at - prefix.size()));
        const DWORD attributes = GetFileAttributesW(target.c_str());
        if (target.empty() || attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
            report += std::string(f.name) + ": Linux folder not reachable; ";
            continue;
        }
        if (lower(current) == lower(target)) {
            continue;  // Already Linux's.
        }
        if (lower(current).find(L"\\onedrive") != std::wstring::npos) {
            report += std::string(f.name) + " is in OneDrive, left alone; ";
            continue;
        }
        if (storedFolder(name).empty()) {
            RegSetKeyValueW(HKEY_CURRENT_USER, foldersKey, name.c_str(), REG_SZ, current.c_str(), DWORD((current.size() + 1) * sizeof(wchar_t)));
        }
        Copied copied;
        if (!copyContents(current, target, copied)) {
            undoCopy(copied);
            report += std::string(f.name) + ": something in it can't be moved (error " + std::to_string(copied.error) + "), left as it was; ";
            continue;
        }
        if (FAILED(SHSetKnownFolderPath(*f.id, 0, nullptr, target.c_str()))) {
            undoCopy(copied);
            report += std::string(f.name) + ": Windows refused; ";
            continue;
        }
        finishMove(copied);
        report += std::string(f.name) + " is Linux's; ";
    }
    say("folders: ", report.c_str());
    sendNow(FoldersDone, report.empty() ? "nothing to change" : report);
    CoUninitialize();
    return 0;
}

// ---------------------------------------------------------------- living together

// Ends a frozen program: only one of this user in this session, never
// Windows' own (they run in session 0 or as another user).
// In the helper's log and Linux's.
void tell(const char *what)
{
    say(what);
    sendNow(FoldersDone, what);
}

// Ends a Store app by its id. Its window belongs to a program of Windows'
// that holds every Store app's, which must stay.
void quitStoreApp(const std::string &storeApp)
{
    std::wstring want(storeApp.size(), L'\0');
    want.resize(size_t(MultiByteToWideChar(CP_UTF8, 0, storeApp.data(), int(storeApp.size()), want.data(), int(want.size()))));
    want = lower(want);
    DWORD mine = 0, session = 0;
    HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (all == INVALID_HANDLE_VALUE || !ProcessIdToSessionId(GetCurrentProcessId(), &mine)) {
        return;
    }
    int ended = 0;
    PROCESSENTRY32W p{};
    p.dwSize = sizeof(p);
    for (BOOL more = Process32FirstW(all, &p); more; more = Process32NextW(all, &p)) {
        if (!ProcessIdToSessionId(p.th32ProcessID, &session) || session != mine) {
            continue;
        }
        HANDLE process = OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.th32ProcessID);
        if (!process) {
            continue;
        }
        wchar_t id[130];  // APPLICATION_USER_MODEL_ID_MAX_LENGTH, which MinGW lacks.
        UINT32 size = 130;
        if (GetApplicationUserModelId(process, &size, id) == ERROR_SUCCESS && lower(id) == want && TerminateProcess(process, 1)) {
            ++ended;
        }
        CloseHandle(process);
    }
    CloseHandle(all);
    tell(("force quit: a Store app, programs ended: " + std::to_string(ended)).c_str());
}

void forceQuit(uint32_t pid, const std::string &storeApp)
{
    if (!storeApp.empty()) {
        quitStoreApp(storeApp);
        return;
    }
    DWORD session = 0, mine = 0;
    if (pid == 0 || pid == GetCurrentProcessId() || !ProcessIdToSessionId(pid, &session) || !ProcessIdToSessionId(GetCurrentProcessId(), &mine)
        || session != mine) {
        tell("force quit: not a program of this session");
        return;
    }
    HANDLE process = OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) {
        tell(("force quit: can't open it, error " + std::to_string(GetLastError())).c_str());
        return;
    }
    wchar_t image[MAX_PATH];
    DWORD size = MAX_PATH;
    const bool named = QueryFullProcessImageNameW(process, 0, image, &size);
    const std::wstring name = named ? lower(image) : L"";
    // Ending these would end the session, not an app.
    for (const wchar_t *keep : {L"\\explorer.exe", L"\\rdpshell.exe", L"\\rdpinit.exe", L"\\dwm.exe", L"\\csrss.exe", L"\\winlogon.exe", L"\\applicationframehost.exe"}) {
        if (name.size() > wcslen(keep) && name.compare(name.size() - wcslen(keep), std::wstring::npos, keep) == 0) {
            tell("force quit: a part of Windows, left running");
            CloseHandle(process);
            return;
        }
    }
    tell(TerminateProcess(process, 1) ? "force quit: ended" : "force quit: Windows refused");
    CloseHandle(process);
}

// Light or dark, as GNOME is: apps and Windows' own parts.
void setTheme(bool dark)
{
    const DWORD light = dark ? 0 : 1;
    const wchar_t *key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
    for (const wchar_t *name : {L"AppsUseLightTheme", L"SystemUsesLightTheme"}) {
        RegSetKeyValueW(HKEY_CURRENT_USER, key, name, REG_DWORD, &light, sizeof(light));
    }
    DWORD_PTR result = 0;
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"ImmersiveColorSet"), SMTO_ABORTIFHUNG, 2000, &result);
    say(dark ? "theme: dark" : "theme: light");
}

// The session shows Linux's time zone, which the RDP client sends: Windows
// uses it once this policy is set (from the next connection on).
void useClientTimeZone()
{
    const DWORD on = 1;
    DWORD now = 0, size = sizeof(now);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows NT\\Terminal Services", L"fEnableTimeZoneRedirection",
                     RRF_RT_REG_DWORD, nullptr, &now, &size) == ERROR_SUCCESS && now == on) {
        return;  // lsw's setup did it.
    }
    const LSTATUS r = RegSetKeyValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows NT\\Terminal Services",
                                      L"fEnableTimeZoneRedirection", REG_DWORD, &on, sizeof(on));
    if (r != ERROR_SUCCESS) {
        say("time zone: Windows needs an administrator for that, error ", std::to_string(r).c_str());
    }
}

// Remote Desktop draws thirty pictures a second unless told otherwise; sixty
// make resizing and scrolling smooth. Windows reads this when it starts.
void drawSixtyPictures()
{
    const wchar_t key[] = L"SYSTEM\\CurrentControlSet\\Control\\Terminal Server\\WinStations";
    const DWORD wanted = 15;
    DWORD now = 0, size = sizeof(now);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"DWMFRAMEINTERVAL", RRF_RT_REG_DWORD, nullptr, &now, &size) == ERROR_SUCCESS) {
        return;  // Set already, perhaps by the user to something else.
    }
    const LSTATUS r = RegSetKeyValueW(HKEY_LOCAL_MACHINE, key, L"DWMFRAMEINTERVAL", REG_DWORD, &wanted, sizeof(wanted));
    say(r == ERROR_SUCCESS ? "sixty pictures a second from Windows' next start" : "pictures a second: Windows needs an administrator for that");
}

// Windows flashes a taskbar button when an app wants attention; there is no
// taskbar here, so Linux is told instead. Shell messages need a top-level
// window (never shown).
UINT shellHookMessage = 0;

LRESULT CALLBACK shellListen(HWND window, UINT message, WPARAM w, LPARAM l)
{
    if (message == shellHookMessage && w == HSHELL_FLASH) {  // 0x8006: HSHELL_REDRAW with the flash bit.
        say("a window wants attention");
        const uint32_t id = uint32_t(reinterpret_cast<uintptr_t>(reinterpret_cast<HWND>(l)));
        sendNow(Attention, std::string(reinterpret_cast<const char *>(&id), 4));
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}

// Which of Windows' standard pointers is up, so Linux can show its own: the
// place in this list (bridgeproto.h), 0 for one an app drew itself.
uint8_t pointerShape()
{
    // IDC_ARROW, IBEAM, WAIT, CROSS, UPARROW, SIZENWSE, SIZENESW, SIZEWE, SIZENS, SIZEALL, NO, HAND, APPSTARTING, HELP
    static const WORD standard[] = {32512, 32513, 32514, 32515, 32516, 32642, 32643, 32644, 32645, 32646, 32648, 32649, 32650, 32651};
    CURSORINFO info{};
    info.cbSize = sizeof(info);
    if (!GetCursorInfo(&info) || !info.hCursor) {
        return 0;
    }
    // Windows hands out the same shared one each time.
    const auto at = std::find_if(std::begin(standard), std::end(standard), [&](WORD id) { return LoadCursorW(nullptr, MAKEINTRESOURCEW(id)) == info.hCursor; });
    return at == std::end(standard) ? 0 : uint8_t(at - standard + 1);
}

void watchAttention()
{
    WNDCLASSW kind{};
    kind.lpfnWndProc = shellListen;
    kind.lpszClassName = L"lsw-bridge-shell";
    RegisterClassW(&kind);
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW, kind.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, nullptr, nullptr);
    shellHookMessage = RegisterWindowMessageW(L"SHELLHOOK");
    if (!window || !RegisterShellHookWindow(window)) {
        say("can't watch for apps wanting attention");
    } else {
        say("watching for apps wanting attention");
    }
}

// ---------------------------------------------------------------- open in Linux

// 3: a Linux app (its id); 4: a file with a Linux app ("id\npath").
enum OpenKind : uint8_t { OpenLinuxFile = 0, ShowLinuxFile = 1, OpenLinuxLink = 2, StartLinuxApp = 3, OpenWithLinuxApp = 4 };

// A Windows file Linux can't see is copied to \\tsclient\lsw-out first;
// one in a shared folder goes as it is. Linux works out where it is.
DWORD WINAPI openThread(void *arg)
{
    auto *job = static_cast<std::pair<uint8_t, std::wstring> *>(arg);
    std::wstring path = job->second;
    std::wstring app;  // Open with: the Linux app, then the file as for Open in Linux.
    if (job->first == OpenWithLinuxApp) {
        const size_t cut = path.find(L'\n');
        app = path.substr(0, cut);
        path = cut == std::wstring::npos ? L"" : path.substr(cut + 1);
    }
    const bool shared = lower(path).rfind(L"\\\\tsclient\\", 0) == 0;
    if ((job->first == OpenLinuxFile || job->first == OpenWithLinuxApp) && !shared) {
        const DWORD attributes = GetFileAttributesW(path.c_str());
        const wchar_t *slash = std::wcsrchr(path.c_str(), L'\\');
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY) || !slash) {
            say("only files in Windows can be opened in Linux");
            delete job;
            return 0;
        }
        const std::wstring folder = outFolder(GetTickCount());
        CreateDirectoryW(folder.c_str(), nullptr);
        const std::wstring copy = folder + slash;
        if (!CopyFileW(path.c_str(), copy.c_str(), FALSE)) {
            say("couldn't copy the file to Linux, error ", std::to_string(GetLastError()).c_str());
            delete job;
            return 0;
        }
        path = copy;
    } else if (job->first == ShowLinuxFile && !shared) {
        say("only files Linux shares can be shown in its Files");
        delete job;
        return 0;
    }
    if (job->first == OpenWithLinuxApp) {
        path = app + L"\n" + path;
    }
    if (!sendNow(OpenInLinux, std::string(1, char(job->first)) + utf8(path))) {
        say("not connected: nothing opened in Linux");
    }
    delete job;
    return 0;
}

// Hands a path or link to the helper running in this session.
int askHelper(OpenKind kind, const wchar_t *what)
{
    HWND helper = FindWindowExW(HWND_MESSAGE, nullptr, L"lsw-bridge", nullptr);
    if (!helper || !what || !*what) {
        return 1;
    }
    COPYDATASTRUCT data{kind, DWORD((wcslen(what) + 1) * sizeof(wchar_t)), const_cast<wchar_t *>(what)};
    return SendMessageW(helper, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data)) ? 0 : 1;
}

void setValue(const std::wstring &key, const wchar_t *name, const std::wstring &value)
{
    RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, value.c_str(), DWORD((value.size() + 1) * sizeof(wchar_t)));
}

constexpr wchar_t classes[] = L"Software\\Classes\\";
const wchar_t *const menuKeys[] = {L"*\\shell\\WingOS.OpenInLinux", L"*\\shell\\WingOS.ShowInLinux", L"Directory\\shell\\WingOS.ShowInLinux"};

// Explorer's menu entries, and this program as a browser Windows can be set
// to use (Settings, Default apps): links then open in Linux.
void registerShell(const std::wstring &exe)
{
    const std::wstring q = L"\"" + exe + L"\"";
    // Shown only for what lives in Linux: Windows' own files have nothing to show there.
    const std::wstring inLinux = L"System.ItemPathDisplay:~<\"\\\\tsclient\\\"";
    struct Entry {
        const wchar_t *key, *label, *option;
        bool linuxOnly;
    } entries[] = {{menuKeys[0], L"Open in Linux", L"--open-in-linux", false},
                   {menuKeys[1], L"Show in Linux Files", L"--show-in-linux", true},
                   {menuKeys[2], L"Show in Linux Files", L"--show-in-linux", true}};
    for (const Entry &e : entries) {
        const std::wstring key = std::wstring(classes) + e.key;
        setValue(key, nullptr, e.label);
        setValue(key, L"Icon", exe);
        if (e.linuxOnly) {
            setValue(key, L"AppliesTo", inLinux);
        }
        setValue(key + L"\\command", nullptr, q + L" " + e.option + L" \"%1\"");
    }
    const std::wstring url = std::wstring(classes) + L"WingOS.Link";
    setValue(url, nullptr, L"Link opened in Linux");
    setValue(url, L"URL Protocol", L"");
    setValue(url + L"\\DefaultIcon", nullptr, exe);
    setValue(url + L"\\shell\\open\\command", nullptr, q + L" --open-url \"%1\"");
    const std::wstring caps = L"Software\\WingOS\\Capabilities";
    setValue(caps, L"ApplicationName", L"Linux browser (WingOS)");
    setValue(caps, L"ApplicationDescription", L"Opens links in the browser and mail app of Linux");
    for (const wchar_t *scheme : {L"http", L"https", L"mailto"}) {
        setValue(caps + L"\\URLAssociations", scheme, L"WingOS.Link");
    }
    setValue(L"Software\\RegisteredApplications", L"WingOS", caps);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

// Every start of Edge goes to this program instead (Windows' Image File
// Execution Options), which hands its link or file to Linux: Outlook, Teams
// and the rest open links in Edge whatever the default browser is.
constexpr wchar_t edgeKey[] = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\msedge.exe";

std::wstring installFolder();

// The copy Edge's starts run: under Program Files, where only administrators
// can write; the key is Windows-wide, so it must not run a file the user can swap.
std::wstring edgeCopy()
{
    const std::wstring folder = knownFolder(FOLDERID_ProgramFiles);
    return folder.empty() ? L"" : folder + L"\\WingOS\\lsw-edge.exe";
}

// This user's choice, which Edge's starts look at. Windows may be set up for
// them already (--links-ready, as administrator) where the helper isn't one.
constexpr wchar_t linksKey[] = L"Software\\WingOS";
constexpr wchar_t linksValue[] = L"LinksInLinux";

std::wstring edgeCommand()
{
    return L"\"" + edgeCopy() + L"\" --edge";
}

bool linksReady()
{
    wchar_t command[MAX_PATH * 2];
    DWORD size = sizeof(command);
    return RegGetValueW(HKEY_LOCAL_MACHINE, edgeKey, L"Debugger", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, command, &size) == ERROR_SUCCESS
        && edgeCommand() == command && GetFileAttributesW(edgeCopy().c_str()) != INVALID_FILE_ATTRIBUTES;
}

void sendLinksToLinux(bool on)
{
    HKEY key = nullptr;
    LSTATUS r;
    const std::wstring copy = edgeCopy();
    const DWORD chosen = on;
    RegSetKeyValueW(HKEY_CURRENT_USER, linksKey, linksValue, REG_DWORD, &chosen, sizeof(chosen));
    const bool ready = linksReady();
    if (on) {
        wchar_t self[MAX_PATH];
        const DWORD n = GetModuleFileNameW(nullptr, self, MAX_PATH);
        CreateDirectoryW(copy.substr(0, copy.rfind(L'\\')).c_str(), nullptr);
        r = copy.empty() || n == 0 || n >= MAX_PATH ? ERROR_PATH_NOT_FOUND
            : CopyFileW(self, copy.c_str(), FALSE)  ? ERROR_SUCCESS
                                                    : LSTATUS(GetLastError());
        // An older copy still running for an Edge start is fine to keep.
        if (r == ERROR_SHARING_VIOLATION && GetFileAttributesW(copy.c_str()) != INVALID_FILE_ATTRIBUTES) {
            r = ERROR_SUCCESS;
        }
        const std::wstring command = edgeCommand();
        if (r == ERROR_SUCCESS) {
            r = RegCreateKeyExW(HKEY_LOCAL_MACHINE, edgeKey, 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &key, nullptr);
        }
        if (r == ERROR_SUCCESS) {
            r = RegSetValueExW(key, L"Debugger", 0, REG_SZ, reinterpret_cast<const BYTE *>(command.c_str()),
                               DWORD((command.size() + 1) * sizeof(wchar_t)));
            RegCloseKey(key);
        }
    } else {
        r = RegOpenKeyExW(HKEY_LOCAL_MACHINE, edgeKey, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &key);
        if (r == ERROR_SUCCESS) {
            r = RegDeleteValueW(key, L"Debugger");
            RegCloseKey(key);
        }
        if (r == ERROR_FILE_NOT_FOUND) {
            r = ERROR_SUCCESS;
        }
        if (r == ERROR_SUCCESS && !copy.empty()) {
            DeleteFileW(copy.c_str());
            RemoveDirectoryW(copy.substr(0, copy.rfind(L'\\')).c_str());
        }
    }
    if (r != ERROR_SUCCESS && (ready || !on)) {
        r = ERROR_SUCCESS;  // Set up already, or never: this user's choice is enough.
    }
    const std::string report = r == ERROR_SUCCESS ? (on ? "links: Edge's links open in Linux" : "links: Edge is back")
                               : r == ERROR_ACCESS_DENIED ? "links: Windows needs an administrator for that; nothing changed"
                                                          : "links: couldn't change Windows, error " + std::to_string(r);
    say(report.c_str());
    sendNow(FoldersDone, report);
}

std::wstring percentDecoded(const std::wstring &s)
{
    std::string bytes;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'%' && i + 2 < s.size() && iswxdigit(s[i + 1]) && iswxdigit(s[i + 2])) {
            bytes += char(std::stoi(utf8(s.substr(i + 1, 2)), nullptr, 16));
            i += 2;
        } else {
            bytes += utf8(std::wstring(1, s[i]));
        }
    }
    return wide(bytes);
}

// Edge itself, for whoever has no helper running (another user, or nobody
// connected): started as a debuggee, which Windows doesn't send back here,
// then let go.
int realEdge(const wchar_t *image)
{
    // Only Edge itself, named to Windows outright: nothing re-read from the line.
    const wchar_t *slash = std::wcsrchr(image, L'\\');
    if (!slash || lower(slash + 1) != L"msedge.exe" || GetFileAttributesW(image) == INVALID_FILE_ATTRIBUTES) {
        return 1;
    }
    const wchar_t *line = GetCommandLineW();
    const wchar_t *at = std::wcsstr(line, L" --edge ");
    if (!at) {
        return 1;
    }
    std::wstring edge = at + 8;  // Edge's own command line, as Windows gave it.
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(image, edge.data(), nullptr, nullptr, FALSE, DEBUG_ONLY_THIS_PROCESS, nullptr, nullptr, &si, &pi)) {
        return 1;
    }
    DebugSetProcessKillOnExit(FALSE);
    DebugActiveProcessStop(pi.dwProcessId);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}

// Started by Windows in place of Edge: argv is Edge's own command line.
int asEdge(int argc, wchar_t **argv)
{
    DWORD chosen = 1, size = sizeof(chosen);
    RegGetValueW(HKEY_CURRENT_USER, linksKey, linksValue, RRF_RT_REG_DWORD, nullptr, &chosen, &size);
    if (!chosen || !FindWindowExW(HWND_MESSAGE, nullptr, L"lsw-bridge", nullptr)) {
        return argc > 2 ? realEdge(argv[2]) : 1;  // No helper of this user here: Edge as usual.
    }
    for (int i = 3; i < argc; ++i) {
        std::wstring a = argv[i];
        if (a.rfind(L"--", 0) == 0) {
            continue;
        }
        if (lower(a).rfind(L"microsoft-edge:", 0) == 0) {
            a = a.substr(15);
            if (!a.empty() && a[0] == L'?') {  // microsoft-edge:?launchContext1=...&url=https%3A...
                const size_t at = lower(a).find(L"url=");
                a = at == std::wstring::npos ? L"" : percentDecoded(a.substr(at + 4, a.find(L'&', at) - at - 4));
            }
        }
        const std::wstring l = lower(a);
        if (l.rfind(L"http://", 0) == 0 || l.rfind(L"https://", 0) == 0) {
            return askHelper(OpenLinuxLink, a.c_str());
        }
        if (l.rfind(L"file:///", 0) == 0) {
            a = percentDecoded(a.substr(8));
            std::replace(a.begin(), a.end(), L'/', L'\\');
        }
        const DWORD attributes = GetFileAttributesW(a.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
            return askHelper(OpenLinuxFile, a.c_str());
        }
    }
    return 0;  // Edge on its own, or its background start: nothing to open.
}

// ---------------------------------------------------------------- notifications

// Windows' notifications (toasts) as GNOME's: Windows keeps them in each
// user's wpndatabase.db, read here with Windows' own SQLite (winsqlite3.dll)
// every 2 seconds. Only packaged apps may listen for them otherwise.
std::string xmlUnescape(std::string s)
{
    const std::pair<const char *, const char *> entities[] = {{"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&amp;", "&"}};
    for (const auto &[from, to] : entities) {
        for (size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + strlen(to))) {
            s.replace(at, strlen(from), to);
        }
    }
    return s;
}

// The <text> elements of a toast: title first, then the lines of its body.
std::vector<std::string> toastTexts(const std::string &xml)
{
    std::vector<std::string> out;
    for (size_t at = xml.find("<text"); at != std::string::npos && out.size() < 8; at = xml.find("<text", at + 5)) {
        const size_t open = xml.find('>', at);
        if (open == std::string::npos || xml[open - 1] == '/') {
            continue;
        }
        const size_t close = xml.find("</text>", open);
        if (close == std::string::npos) {
            break;
        }
        std::string text = xmlUnescape(xml.substr(open + 1, close - open - 1));
        if (!text.empty()) {
            out.push_back(text.substr(0, 1000));
        }
    }
    return out;
}

// A function of a DLL, as the type it is.
template <class T> T function(HMODULE module, const char *name)
{
    return reinterpret_cast<T>(reinterpret_cast<void *>(GetProcAddress(module, name)));
}

DWORD WINAPI notificationsThread(void *)
{
    using Open = int (*)(const char *, void **, int, const char *);
    using Prepare = int (*)(void *, const char *, int, void **, const char **);
    using Step = int (*)(void *);
    using Int64 = long long (*)(void *, int);
    using Bind = int (*)(void *, int, long long);
    using Blob = const void *(*)(void *, int);
    using Bytes = int (*)(void *, int);
    using Finalize = int (*)(void *);
    using Close = int (*)(void *);
    HMODULE sqlite = LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!sqlite) {
        say("notifications: no winsqlite3.dll");
        return 0;
    }
    auto open = function<Open>(sqlite, "sqlite3_open_v2");
    auto prepare = function<Prepare>(sqlite, "sqlite3_prepare_v2");
    auto step = function<Step>(sqlite, "sqlite3_step");
    auto int64 = function<Int64>(sqlite, "sqlite3_column_int64");
    auto bind = function<Bind>(sqlite, "sqlite3_bind_int64");
    auto blob = function<Blob>(sqlite, "sqlite3_column_blob");
    auto bytes = function<Bytes>(sqlite, "sqlite3_column_bytes");
    auto finalize = function<Finalize>(sqlite, "sqlite3_finalize");
    auto close = function<Close>(sqlite, "sqlite3_close");
    if (!open || !prepare || !step || !int64 || !bind || !blob || !bytes || !finalize || !close) {
        say("notifications: winsqlite3.dll lacks what is needed");
        return 0;
    }
    wchar_t base[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        return 0;
    }
    const std::string path = utf8(std::wstring(base) + L"\\Microsoft\\Windows\\Notifications\\wpndatabase.db");
    long long last = -1;  // Those already there when the helper starts are not shown.
    for (;; Sleep(2000)) {
        void *db = nullptr;
        if (open(path.c_str(), &db, 1 /* SQLITE_OPEN_READONLY */, nullptr) != 0) {
            if (db) {
                close(db);
            }
            continue;
        }
        void *query = nullptr;
        const char *sql = last < 0 ? "SELECT IFNULL(MAX(Id), 0) FROM Notification"
                                   : "SELECT n.Id, h.PrimaryId, n.Payload FROM Notification n JOIN NotificationHandler h ON n.HandlerId = h.RecordId "
                                     "WHERE n.Type = 'toast' AND n.Id > ? ORDER BY n.Id LIMIT 20";
        if (prepare(db, sql, -1, &query, nullptr) == 0) {
            if (last < 0) {
                if (step(query) == 100 /* SQLITE_ROW */) {
                    last = int64(query, 0);
                }
            } else {
                bind(query, 1, last);
                while (step(query) == 100) {
                    last = std::max(last, int64(query, 0));
                    const auto *app = static_cast<const char *>(blob(query, 1));
                    const std::string appId = app ? std::string(app, size_t(bytes(query, 1))) : "";
                    const auto *payload = static_cast<const char *>(blob(query, 2));
                    const std::vector<std::string> texts = toastTexts(payload ? std::string(payload, size_t(bytes(query, 2))) : "");
                    if (texts.empty()) {
                        continue;
                    }
                    std::string body;
                    for (size_t i = 1; i < texts.size(); ++i) {
                        body += (i > 1 ? "\n" : "") + texts[i];
                    }
                    auto u16 = [](const std::string &s) {
                        const uint16_t len = uint16_t(std::min<size_t>(s.size(), 65535));
                        return std::string(reinterpret_cast<const char *>(&len), 2) + s.substr(0, len);
                    };
                    sendNow(Notify, u16(appId) + u16(texts[0]) + u16(body));
                }
            }
            finalize(query);
        }
        close(db);
    }
}

// ---------------------------------------------------------------- Linux apps

// A PNG as a one-picture .ico (Windows takes PNG inside since Vista).
bool writeIco(const std::wstring &path, const std::string &png)
{
    if (png.size() < 24) {
        return false;
    }
    auto be32 = [&](size_t at) { return uint32_t(uint8_t(png[at])) << 24 | uint32_t(uint8_t(png[at + 1])) << 16 | uint32_t(uint8_t(png[at + 2])) << 8 | uint8_t(png[at + 3]); };
    const uint32_t w = be32(16), h = be32(20);
    std::string ico("\0\0\1\0\1\0", 6);
    ico += char(w >= 256 ? 0 : w);
    ico += char(h >= 256 ? 0 : h);
    ico += std::string("\0\0\1\0\x20\0", 6);
    const uint32_t size = uint32_t(png.size()), offset = 22;
    ico.append(reinterpret_cast<const char *>(&size), 4);
    ico.append(reinterpret_cast<const char *>(&offset), 4);
    ico += png;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    const bool ok = WriteFile(f, ico.data(), DWORD(ico.size()), &written, nullptr) && written == ico.size();
    CloseHandle(f);
    return ok;
}

constexpr wchar_t linuxAppsKey[] = L"Software\\WingOS\\lsw-bridge\\LinuxApps";

// Takes the Linux apps out of "Open with": each ProgID and the extensions
// it was listed under (kept in linuxAppsKey).
void forgetLinuxApps()
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, linuxAppsKey, 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return;
    }
    std::vector<std::pair<std::wstring, std::wstring>> old;
    wchar_t name[512];
    std::vector<wchar_t> data(64 * 1024);
    for (DWORD i = 0;; ++i) {
        DWORD nameSize = 512, dataSize = DWORD(data.size() * sizeof(wchar_t)), type = 0;
        if (RegEnumValueW(key, i, name, &nameSize, nullptr, &type, reinterpret_cast<BYTE *>(data.data()), &dataSize) != ERROR_SUCCESS) {
            break;
        }
        old.emplace_back(name, type == REG_SZ ? std::wstring(data.data()) : L"");
    }
    RegCloseKey(key);
    for (const auto &[progId, exts] : old) {
        size_t at = 0;
        while (at < exts.size()) {
            const size_t end = std::min(exts.find(L';', at), exts.size());
            const std::wstring ext = exts.substr(at, end - at);
            if (!ext.empty()) {
                RegDeleteKeyValueW(HKEY_CURRENT_USER, (std::wstring(classes) + L"." + ext + L"\\OpenWithProgids").c_str(), progId.c_str());
            }
            at = end + 1;
        }
        RegDeleteTreeW(HKEY_CURRENT_USER, (std::wstring(classes) + progId).c_str());
    }
    RegDeleteTreeW(HKEY_CURRENT_USER, linuxAppsKey);
}

std::string readWhole(const std::wstring &path, size_t limit)
{
    std::string out;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        return out;
    }
    char chunk[64 * 1024];
    DWORD got = 0;
    while (out.size() < limit && ReadFile(f, chunk, sizeof(chunk), &got, nullptr) && got > 0) {
        out.append(chunk, got);
    }
    CloseHandle(f);
    return out.size() <= limit ? out : std::string();
}

// Linux's apps in the Start menu (a "Linux" folder) and in "Open with" for
// their file types, as Linux left them in \\tsclient\lsw-setup\linux-apps:
// apps.txt, a line "id<TAB>name<TAB>pdf;png" each, and id.png icons. What
// was there before is replaced.
DWORD WINAPI linuxAppsThread(void *)
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const std::wstring from = L"\\\\tsclient\\lsw-setup\\linux-apps\\";
    const std::string list = readWhole(from + L"apps.txt", 1024 * 1024);
    const std::wstring exe = installFolder() + L"\\lsw-bridge.exe";
    const std::wstring icons = installFolder() + L"\\linux-icons";
    const std::wstring menu = knownFolder(FOLDERID_Programs) + L"\\Linux";
    CreateDirectoryW(icons.c_str(), nullptr);
    CreateDirectoryW(menu.c_str(), nullptr);
    forgetLinuxApps();
    // The old shortcuts go; the new ones are made afresh.
    WIN32_FIND_DATAW entry;
    HANDLE find = FindFirstFileW((menu + L"\\*.lnk").c_str(), &entry);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            DeleteFileW((menu + L"\\" + entry.cFileName).c_str());
        } while (FindNextFileW(find, &entry));
        FindClose(find);
    }
    size_t at = 0, made = 0, count = 0;
    while (at < list.size() && count < 1000) {
        const size_t end = std::min(list.find('\n', at), list.size());
        const std::string line = list.substr(at, end - at);
        at = end + 1;
        const size_t t1 = line.find('\t'), t2 = t1 == std::string::npos ? t1 : line.find('\t', t1 + 1);
        if (t2 == std::string::npos) {
            continue;
        }
        ++count;
        const std::string id = line.substr(0, t1), name = line.substr(t1 + 1, t2 - t1 - 1), exts = line.substr(t2 + 1);
        // Ids are Linux's desktop file names: letters, digits, . _ + -
        if (id.empty() || id.size() > 200 || id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._+-") != std::string::npos) {
            continue;
        }
        const std::wstring wid = wide(id);
        const std::string png = readWhole(from + wid + L".png", 1024 * 1024);
        std::wstring label = wide(name);
        for (wchar_t &c : label) {
            if (wcschr(L"\\/:*?\"<>|", c) || c < 32) {
                c = L'_';
            }
        }
        const std::wstring ico = icons + L"\\" + wid + L".ico";
        const bool haveIcon = writeIco(ico, png);
        IShellLinkW *link = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast<void **>(&link)))) {
            link->SetPath(exe.c_str());
            link->SetArguments((L"--linux-app " + wid).c_str());
            link->SetDescription((label + L" (Linux)").c_str());
            link->SetIconLocation(haveIcon ? ico.c_str() : exe.c_str(), 0);
            IPersistFile *file = nullptr;
            if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void **>(&file)))) {
                if (SUCCEEDED(file->Save((menu + L"\\" + label + L".lnk").c_str(), TRUE))) {
                    ++made;
                }
                file->Release();
            }
            link->Release();
        }
        if (exts.empty()) {
            continue;
        }
        const std::wstring progId = L"WingOS.Linux." + wid;
        const std::wstring key = std::wstring(classes) + progId;
        setValue(key, nullptr, label + L" (Linux)");
        setValue(key + L"\\Application", L"ApplicationName", label + L" (Linux)");
        setValue(key + L"\\Application", L"ApplicationIcon", haveIcon ? ico : exe);
        setValue(key + L"\\DefaultIcon", nullptr, haveIcon ? ico : exe);
        setValue(key + L"\\shell\\open\\command", nullptr, L"\"" + exe + L"\" --linux-open " + wid + L" \"%1\"");
        const std::wstring wexts = wide(exts);
        size_t from = 0;
        while (from < wexts.size()) {
            const size_t end = std::min(wexts.find(L';', from), wexts.size());
            const std::wstring ext = wexts.substr(from, end - from);
            if (!ext.empty() && ext.size() < 16 && ext.find_first_of(L"\\/.") == std::wstring::npos) {
                RegSetKeyValueW(HKEY_CURRENT_USER, (std::wstring(classes) + L"." + ext + L"\\OpenWithProgids").c_str(), progId.c_str(), REG_NONE, nullptr, 0);
            }
            from = end + 1;
        }
        setValue(linuxAppsKey, progId.c_str(), wexts);
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    tell(("Linux apps: " + std::to_string(made) + " in the Start menu").c_str());
    CoUninitialize();
    return 0;
}

void unregisterShell()
{
    sendLinksToLinux(false);
    forgetLinuxApps();
    // The Start menu's Linux folder and its shortcuts.
    const std::wstring menu = knownFolder(FOLDERID_Programs) + L"\\Linux";
    WIN32_FIND_DATAW entry;
    HANDLE find = FindFirstFileW((menu + L"\\*.lnk").c_str(), &entry);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            DeleteFileW((menu + L"\\" + entry.cFileName).c_str());
        } while (FindNextFileW(find, &entry));
        FindClose(find);
    }
    RemoveDirectoryW(menu.c_str());
    for (const wchar_t *key : menuKeys) {
        RegDeleteTreeW(HKEY_CURRENT_USER, (std::wstring(classes) + key).c_str());
    }
    RegDeleteTreeW(HKEY_CURRENT_USER, (std::wstring(classes) + L"WingOS.Link").c_str());
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\WingOS\\Capabilities");
    RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\RegisteredApplications", L"WingOS");
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

// ---------------------------------------------------------------- launches

uint64_t fileTime(const FILETIME &t)
{
    return uint64_t(t.dwHighDateTime) << 32 | t.dwLowDateTime;
}

// How many processes run this program, started since `since` (FILETIME units).
int running(const std::wstring &exe, uint64_t since)
{
    HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (all == INVALID_HANDLE_VALUE) {
        return -1;
    }
    int count = 0;
    PROCESSENTRY32W p{};
    p.dwSize = sizeof(p);
    for (BOOL more = Process32FirstW(all, &p); more; more = Process32NextW(all, &p)) {
        if (lstrcmpiW(p.szExeFile, exe.c_str()) != 0) {
            continue;
        }
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.th32ProcessID);
        FILETIME created, exited, kernel, user;
        if (process && GetProcessTimes(process, &created, &exited, &kernel, &user) && fileTime(created) >= since) {
            ++count;
        }
        if (process) {
            CloseHandle(process);
        }
    }
    CloseHandle(all);
    return count;
}

// A program lsw-client asked Windows to start: tells it when that program has
// ended, so its loading window stops waiting. A launcher like iexplore.exe
// hands over to another program and ends without a window of its own.
DWORD WINAPI watchThread(void *arg)
{
    const std::string payload = *static_cast<std::string *>(arg);
    delete static_cast<std::string *>(arg);
    std::wstring exe(payload.size() - 4, L'\0');
    exe.resize(size_t(MultiByteToWideChar(CP_UTF8, 0, payload.data() + 4, int(payload.size() - 4), exe.data(), int(exe.size()))));
    if (exe.find(L'.') == std::wstring::npos) {
        exe += L".exe";
    }
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    // Started up to two minutes ago: the first app of a connection starts
    // before the helper hears of it.
    const uint64_t since = fileTime(now) - 120ull * 10000000ull;
    bool seen = false;
    for (int tick = 0; tick < 20 * 60 * 2; ++tick) {  // Half-second steps; ten minutes at most.
        const int n = running(exe, since);
        seen = seen || n > 0;
        // Gone, or never seen in ten seconds: it won't open a window now.
        if (n == 0 && (seen || tick >= 20)) {
            sendNow(Ended, payload.substr(0, 4));
            return 0;
        }
        Sleep(500);
    }
    return 0;
}

// Asks the helper running in this session to quit, and waits until it has.
// Other sessions' (the whole desktop has one of its own) only to uninstall.
void stopRunning(bool everywhere)
{
    DWORD here = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &here);
    if (HANDLE quit = OpenEventW(EVENT_MODIFY_STATE, FALSE, quitName)) {
        SetEvent(quit);
        CloseHandle(quit);
    }
    // Helper 3 and older can hang on the way out, still holding their file:
    // what hasn't ended in three seconds is ended here.
    HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (all == INVALID_HANDLE_VALUE) {
        return;
    }
    PROCESSENTRY32W p{};
    p.dwSize = sizeof(p);
    for (BOOL more = Process32FirstW(all, &p); more; more = Process32NextW(all, &p)) {
        DWORD session = 0;
        if (p.th32ProcessID == GetCurrentProcessId() || lstrcmpiW(p.szExeFile, L"lsw-bridge.exe") != 0
            || (!everywhere && ProcessIdToSessionId(p.th32ProcessID, &session) && session != here)) {
            continue;
        }
        HANDLE old = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, p.th32ProcessID);
        if (!old) {
            say("can't reach the old helper, error ", std::to_string(GetLastError()).c_str());
        }
        if (old) {
            if (WaitForSingleObject(old, 3000) == WAIT_TIMEOUT) {
                say("ending the helper that didn't quit, process ", std::to_string(p.th32ProcessID).c_str());
                if (!TerminateProcess(old, 1) || WaitForSingleObject(old, 3000) != WAIT_OBJECT_0) {
                    say("it didn't end, error ", std::to_string(GetLastError()).c_str());
                }
            }
            CloseHandle(old);
        }
    }
    CloseHandle(all);
}

std::wstring installFolder()
{
    wchar_t base[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        return {};
    }
    return std::wstring(base) + L"\\WingOS";
}

// The installed program, as it was when this one started.
FILETIME installedAt()
{
    WIN32_FILE_ATTRIBUTE_DATA data{};
    GetFileAttributesExW((installFolder() + L"\\lsw-bridge.exe").c_str(), GetFileExInfoStandard, &data);
    return data.ftLastWriteTime;
}
FILETIME startedFrom{};

// A newer helper was installed from another session: it takes over here too.
void renew()
{
    const FILETIME now = installedAt();
    if (now.dwLowDateTime == 0 || CompareFileTime(&now, &startedFrom) == 0) {
        return;  // Nothing newer there: it would only start this one again.
    }
    say("a newer helper is installed; it takes over");
    const std::wstring target = installFolder() + L"\\lsw-bridge.exe";
    std::wstring line = L"\"" + target + L"\" --renew";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(target.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

// Copies this program to the user's own folder, starts it at sign-in and
// now; an older one running gives way. No administrator rights needed.
int install()
{
    const std::wstring folder = installFolder();
    if (folder.empty()) {
        return 1;
    }
    CreateDirectoryW(folder.c_str(), nullptr);
    const std::wstring target = folder + L"\\lsw-bridge.exe";
    wchar_t self[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, self, MAX_PATH)) {
        return 1;
    }
    say("installing, version ", version);
    stopRunning(false);
    // What an earlier update moved out of the way, once nothing runs from it.
    WIN32_FIND_DATAW old{};
    if (HANDLE find = FindFirstFileW((folder + L"\\lsw-bridge-old-*.exe").c_str(), &old); find != INVALID_HANDLE_VALUE) {
        do {
            DeleteFileW((folder + L"\\" + old.cFileName).c_str());
        } while (FindNextFileW(find, &old));
        FindClose(find);
    }
    bool copied = false;
    for (int i = 0; i < 20 && !copied; ++i) {
        copied = CopyFileW(self, target.c_str(), FALSE);
        if (!copied) {
            Sleep(250);
            stopRunning(false);  // At sign-in Windows may have started the old one just now.
            // Another session's runs from it: a running program can't be
            // overwritten, but it can be renamed.
            MoveFileW(target.c_str(), (folder + L"\\lsw-bridge-old-" + std::to_wstring(GetTickCount()) + L".exe").c_str());
        }
    }
    if (!copied) {
        say("could not copy the helper in, error ", std::to_string(GetLastError()).c_str());
        return 1;
    }
    // lsw-capture.exe, beside it where it came with it. One a capture runs from is set aside.
    std::wstring capture(self);
    capture = capture.substr(0, capture.find_last_of(L'\\') + 1) + L"lsw-capture.exe";
    const std::wstring captureTarget = folder + L"\\lsw-capture.exe";
    if (GetFileAttributesW(capture.c_str()) != INVALID_FILE_ATTRIBUTES && !CopyFileW(capture.c_str(), captureTarget.c_str(), FALSE)
        && !(MoveFileW(captureTarget.c_str(), (folder + L"\\lsw-bridge-old-" + std::to_wstring(GetTickCount()) + L"-capture.exe").c_str())
             && CopyFileW(capture.c_str(), captureTarget.c_str(), FALSE))) {
        say("could not copy lsw-capture.exe in, error ", std::to_string(GetLastError()).c_str());
    }
    const std::wstring command = L"\"" + target + L"\"";
    RegSetKeyValueW(HKEY_CURRENT_USER, runKey, runValue, REG_SZ, command.c_str(), DWORD((command.size() + 1) * sizeof(wchar_t)));
    registerShell(target);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring line = command;
    if (!CreateProcessW(target.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, folder.c_str(), &si, &pi)) {
        return 1;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}

int uninstall()
{
    stopRunning(true);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, runValue);
    unregisterShell();
    const std::wstring folder = installFolder();
    if (!folder.empty()) {
        DeleteFileW((folder + L"\\lsw-bridge.exe").c_str());
        RemoveDirectoryW(folder.c_str());
    }
    return 0;
}
}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
    // Points are real pixels, as lsw-client sends them: unsaid, Windows
    // stretches them for this program on a scaled screen, and drops land elsewhere.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    char path[MAX_PATH];
    const DWORD n = GetTempPathA(MAX_PATH, path);
    if (n > 0 && n < MAX_PATH - 20) {
        std::strcat(path, "lsw-bridge.log");
        logFile = std::fopen(path, "a");
    }
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc > 1 && wcscmp(argv[1], L"--install") == 0) {
        return install();
    }
    if (argv && argc > 1 && wcscmp(argv[1], L"--links-ready") == 0) {
        InitializeCriticalSection(&channelLock);
        sendLinksToLinux(true);  // Once, as administrator, by lsw's setup.
        return linksReady() ? 0 : 1;
    }
    if (argv && argc > 1 && wcscmp(argv[1], L"--uninstall") == 0) {
        return uninstall();
    }
    if (argv && argc > 1 && wcscmp(argv[1], L"--sixty-pictures") == 0) {
        drawSixtyPictures();  // As administrator, from askForSixtyPictures().
        return 0;
    }
    if (argv && argc > 2) {
        if (wcscmp(argv[1], L"--open-store") == 0 && argc > 3) {
            return openWithStoreApp(argv[2], argc - 3, argv + 3);
        }
        if (wcscmp(argv[1], L"--open-program") == 0) {
            return openProgram(argv[argc - 1], wcscmp(argv[2], L"--with-folder") == 0);
        }
        if (wcscmp(argv[1], L"--open-in-linux") == 0) {
            return askHelper(OpenLinuxFile, argv[2]);
        }
        if (wcscmp(argv[1], L"--show-in-linux") == 0) {
            return askHelper(ShowLinuxFile, argv[2]);
        }
        if (wcscmp(argv[1], L"--open-url") == 0) {
            return askHelper(OpenLinuxLink, argv[2]);
        }
        if (wcscmp(argv[1], L"--linux-app") == 0) {
            return askHelper(StartLinuxApp, argv[2]);
        }
        if (wcscmp(argv[1], L"--linux-open") == 0 && argc > 3) {
            const std::wstring what = std::wstring(argv[2]) + L"\n" + argv[3];
            return askHelper(OpenWithLinuxApp, what.c_str());
        }
        if (wcscmp(argv[1], L"--edge") == 0) {
            return asEdge(argc, argv);
        }
    }
    if (argv && argc > 1 && wcscmp(argv[1], L"--renew") == 0) {
        stopRunning(false);
    }
    startedFrom = installedAt();
    // One per session.
    HANDLE single = CreateMutexW(nullptr, TRUE, mutexName);
    if (!single || GetLastError() == ERROR_ALREADY_EXISTS) {
        return 0;
    }
    say("started, version ", version);
    InitializeCriticalSection(&channelLock);
    InitializeCriticalSection(&pendingLock);
    InitializeCriticalSection(&tunnelsLock);
    InitializeCriticalSection(&laneLock);
    WSADATA sockets;
    WSAStartup(MAKEWORD(2, 2), &sockets);
    htmlFormat = RegisterClipboardFormatW(L"HTML Format");
    WNDCLASSW kind{};
    kind.lpfnWndProc = listen;
    kind.lpszClassName = L"lsw-bridge";
    RegisterClassW(&kind);
    listener = CreateWindowExW(0, kind.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (!listener || !AddClipboardFormatListener(listener)) {
        say("could not watch the clipboard");
    }
    watchAttention();
    useClientTimeZone();
    drawSixtyPictures();
    CloseHandle(CreateThread(nullptr, 0, notificationsThread, nullptr, 0, nullptr));
    connectedEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    CloseHandle(CreateThread(nullptr, 0, copiedLoop, nullptr, 0, &copiedThread));
    CloseHandle(CreateThread(nullptr, 0, channelThread, nullptr, 0, nullptr));
    CloseHandle(CreateThread(nullptr, 0, appsThread, nullptr, 0, nullptr));
    CloseHandle(CreateThread(nullptr, 0, edgesThread, nullptr, 0, nullptr));
    CloseHandle(CreateThread(nullptr, 0, dragOutLoop, nullptr, 0, &dragOutThread));
    // A newer helper being installed asks this one to make way.
    HANDLE quit = CreateEventW(nullptr, TRUE, FALSE, quitName);
    for (;;) {
        const DWORD woke = MsgWaitForMultipleObjects(quit ? 1 : 0, &quit, FALSE, INFINITE, QS_ALLINPUT);
        if (quit && woke == WAIT_OBJECT_0) {
            say("asked to quit");
            if (logFile) {
                std::fflush(logFile);
            }
            // At once: the channel thread's waiting read would hold up a normal exit.
            TerminateProcess(GetCurrentProcess(), 0);
        }
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) {
                return 0;
            }
            DispatchMessageW(&m);
        }
    }
    ReleaseMutex(single);
    CloseHandle(single);
    return 0;
}

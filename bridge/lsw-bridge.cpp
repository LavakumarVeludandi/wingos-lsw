// lsw-bridge: WingOS – Linux Subsystem for Windows' helper inside Windows.
// It talks to lsw-client over the LSWBRG channel of the RDP connection (see
// client/src/bridgeproto.h for the message format) and waits for the next
// connection when one ends. One per session; no window.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <windows.h>
#include <psapi.h>
#include <wtsapi32.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace
{
constexpr char channelName[] = "LSWBRG";
constexpr uint32_t maxFrame = 48u * 1024 * 1024;
// Raised when the helper changes: an older one running is replaced.
constexpr char version[] = "2";
constexpr wchar_t mutexName[] = L"Local\\lsw-bridge";
constexpr wchar_t quitName[] = L"Local\\lsw-bridge-quit";
constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t runValue[] = L"WingOS lsw-bridge";

enum Type : uint8_t { Hello = 1, ClipHtml = 2 };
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
    size_t at = 0;
    while (at < out.size()) {
        ULONG written = 0;
        if (!WTSVirtualChannelWrite(channel, const_cast<char *>(out.data() + at), ULONG(out.size() - at), &written) || written == 0) {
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

void handle(HANDLE, uint8_t type, const std::string &payload)
{
    if (type == Hello) {
        say("lsw-client says hello, version ", payload.substr(0, 16).c_str());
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

LRESULT CALLBACK listen(HWND window, UINT message, WPARAM w, LPARAM l)
{
    if (message == WM_CLIPBOARDUPDATE) {
        if (GetClipboardSequenceNumber() == ownSequence) {
            return 0;
        }
        if (copiedInLinux()) {
            addPending();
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
        say("connected");
        serve(channel);
        EnterCriticalSection(&channelLock);
        current = nullptr;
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
    std::string buffer;
    std::string chunk(64 * 1024, '\0');
    for (;;) {
        ULONG got = 0;
        if (!WTSVirtualChannelRead(channel, INFINITE, chunk.data(), ULONG(chunk.size()), &got)) {
            // A write from the clipboard's thread cuts a waiting read short.
            if (GetLastError() == ERROR_IO_INCOMPLETE) {
                continue;
            }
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

// Asks the helper running in this session to quit, and waits until it has.
void stopRunning()
{
    if (HANDLE quit = OpenEventW(EVENT_MODIFY_STATE, FALSE, quitName)) {
        SetEvent(quit);
        CloseHandle(quit);
    }
    for (int i = 0; i < 50; ++i) {
        HANDLE running = OpenMutexW(SYNCHRONIZE, FALSE, mutexName);
        if (!running) {
            return;
        }
        CloseHandle(running);
        Sleep(100);
    }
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
    stopRunning();
    bool copied = false;
    for (int i = 0; i < 20 && !copied; ++i) {
        copied = CopyFileW(self, target.c_str(), FALSE);
        if (!copied) {
            Sleep(250);
        }
    }
    if (!copied) {
        return 1;
    }
    const std::wstring command = L"\"" + target + L"\"";
    RegSetKeyValueW(HKEY_CURRENT_USER, runKey, runValue, REG_SZ, command.c_str(), DWORD((command.size() + 1) * sizeof(wchar_t)));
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
    stopRunning();
    RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, runValue);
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
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc > 1 && wcscmp(argv[1], L"--install") == 0) {
        return install();
    }
    if (argv && argc > 1 && wcscmp(argv[1], L"--uninstall") == 0) {
        return uninstall();
    }
    // One per session.
    HANDLE single = CreateMutexW(nullptr, TRUE, mutexName);
    if (!single || GetLastError() == ERROR_ALREADY_EXISTS) {
        return 0;
    }
    char path[MAX_PATH];
    const DWORD n = GetTempPathA(MAX_PATH, path);
    if (n > 0 && n < MAX_PATH - 20) {
        std::strcat(path, "lsw-bridge.log");
        logFile = std::fopen(path, "a");
    }
    say("started, version ", version);
    InitializeCriticalSection(&channelLock);
    InitializeCriticalSection(&pendingLock);
    htmlFormat = RegisterClipboardFormatW(L"HTML Format");
    WNDCLASSW kind{};
    kind.lpfnWndProc = listen;
    kind.lpszClassName = L"lsw-bridge";
    RegisterClassW(&kind);
    listener = CreateWindowExW(0, kind.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (!listener || !AddClipboardFormatListener(listener)) {
        say("could not watch the clipboard");
    }
    CloseHandle(CreateThread(nullptr, 0, channelThread, nullptr, 0, nullptr));
    // A newer helper being installed asks this one to make way.
    HANDLE quit = CreateEventW(nullptr, TRUE, FALSE, quitName);
    for (;;) {
        const DWORD woke = MsgWaitForMultipleObjects(quit ? 1 : 0, &quit, FALSE, INFINITE, QS_ALLINPUT);
        if (quit && woke == WAIT_OBJECT_0) {
            say("asked to quit");
            break;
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

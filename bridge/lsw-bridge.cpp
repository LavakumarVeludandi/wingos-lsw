// lsw-bridge: WingOS – Linux Subsystem for Windows' helper inside Windows.
// It talks to lsw-client over the LSWBRG channel of the RDP connection (see
// client/src/bridgeproto.h for the message format) and waits for the next
// connection when one ends. One per session; no window.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <windows.h>
#include <wtsapi32.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace
{
constexpr char channelName[] = "LSWBRG";
constexpr uint32_t maxFrame = 48u * 1024 * 1024;
constexpr char version[] = "1";

enum Type : uint8_t { Hello = 1 };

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

void handle(HANDLE, uint8_t type, const std::string &payload)
{
    if (type == Hello) {
        say("lsw-client says hello, version ", payload.substr(0, 16).c_str());
    }
}

// One connection: hello, then messages until the channel closes.
void serve(HANDLE channel)
{
    if (!sendFrame(channel, Hello, version)) {
        say("could not write to the channel");
        return;
    }
    std::string buffer;
    std::string chunk(64 * 1024, '\0');
    for (;;) {
        ULONG got = 0;
        if (!WTSVirtualChannelRead(channel, INFINITE, chunk.data(), ULONG(chunk.size()), &got)) {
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
}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
    // One per session.
    HANDLE single = CreateMutexA(nullptr, TRUE, "Local\\lsw-bridge");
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
        WTSVirtualChannelClose(channel);
        say("connection ended");
        Sleep(1000);
    }
}

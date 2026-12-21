#pragma once

// The messages lsw-client and lsw-bridge (inside Windows) send each other
// over the LSWBRG channel: a 4-byte little-endian length, then a type byte
// and its payload. The channel is a byte stream; frames can span its
// messages or share one.

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

namespace bridgeproto
{
inline constexpr char channelName[] = "LSWBRG";
inline constexpr quint32 maxFrame = 48u * 1024 * 1024;
// The helper this client goes with (bridge/lsw-bridge.cpp's version): an
// older one is replaced.
inline constexpr int helperVersion = 81;

enum Type : quint8 {
    // Both ways, first: the sender's protocol version as text.
    Hello = 1,
    // Both ways: formatted text for a copy, which Windows' own clipboard
    // channel drops. textHash() of the copy's plain text (8 bytes, little
    // endian), then Windows' "HTML Format" as it is on its clipboard. Only
    // added to the copy whose text has that hash.
    ClipHtml = 2,
    // Helper to client: the programs in Windows' Start menu, sent when a
    // connection starts and when the Start menu changes (see parseApps).
    AppList = 3,
    // Client to helper: a u32 token (little endian), then the file name of a
    // program asked to start, like iexplore.exe.
    Watch = 4,
    // Helper to client: the u32 token of a Watch whose program has ended (or
    // never started); its loading window has nothing more to wait for.
    Ended = 5,
    // Client to helper: files dropped on a Windows app. The point in
    // Windows' screen (two i32), then UTF-8 lines: the drop's folder in
    // \\tsclient\lsw-drop, then each file's name in it. The helper drags
    // them there as Explorer would.
    DropFiles = 6,
    // Helper to client: a byte, 1 when the app under the point took the
    // drop, 0 when it refused it or nothing was there.
    DropDone = 7,
    // Client to helper: the pointer left the Windows apps with a button
    // held, at this point of Windows' screen (two i32). The helper puts a
    // drop target there to see whether a drag is under way.
    DragProbe = 8,
    // Helper to client: a u32 drag number, then UTF-8 lines naming what is
    // dragged; no lines when nothing is. The helper then copies it into
    // \\tsclient\lsw-out\<number>.
    DragOffer = 9,
    // Helper to client: the u32 drag number and a byte, 1 when the copy is
    // complete, 0 when it failed.
    DragCopied = 10,
    // Client to helper: the u32 drag number and a byte, 1 when it was
    // dropped in Linux. The client lets go of the button in Windows next,
    // which ends Windows' drag on the helper's target.
    DragEnd = 11,
    // Client to helper: Windows' own folders to become Linux's, as UTF-8
    // lines like Documents=\\tsclient\home\Documents (Desktop, Documents,
    // Downloads, Pictures, Music, Videos); or "off" to point them back. What
    // is in them moves over first.
    Folders = 12,
    // Helper to client: what it did, in a line of text.
    FoldersDone = 13,
    // Helper to client: Windows asks Linux to open something. A byte (0 open
    // a file, 1 show it in Files, 2 open a link), then the Windows path
    // (\\tsclient\...) or the link, UTF-8. lsw decides what it may open.
    OpenInLinux = 14,
    // Client to helper: "on" sends every start of Edge (so every link, the
    // default browser's or Edge's own) to Linux; "off" gives Edge back.
    Links = 15,
    // Helper to client: a window (u32 id) wants attention; Windows would
    // flash its taskbar button.
    Attention = 16,
    // Client to helper: end the program with this process id (u32), frozen
    // or not closing; only one of the session's own. A Store app's id may
    // follow (UTF-8): that app's programs are ended instead.
    ForceQuit = 17,
    // Client to helper: "dark" or "light", as GNOME is.
    Theme = 18,
    // Client to helper: "ready": Linux's apps for Windows' Start menu and
    // "Open with" are in \\tsclient\lsw-setup\linux-apps (apps.txt, a line
    // "id<TAB>name<TAB>pdf;png" each, and id.png icons). Not in the message:
    // a long message from Linux stalls the channel.
    LinuxApps = 19,
    // Helper to client: a Windows notification: u16-long app id (Windows'
    // own, such as Microsoft.Office.OUTLOOK.EXE.15), title and body, UTF-8.
    Notify = 20,
    // Client to helper, empty: which disks has Windows? Back: their letters, like CD.
    Disks = 21,
    // A connection to Windows' file sharing (port 445 there, and only
    // that), by a u32 number the client picks. Data: the number, then the
    // bytes; Ack: the number and how many bytes were passed on (u32), so
    // neither side sends more than a window ahead.
    TunnelOpen = 22,
    TunnelData = 23,
    TunnelAck = 24,
    TunnelClose = 25,
    // Client to helper: "facts" or "usage". Back: JSON with that one member.
    // facts: edition, version, build, activated, restart (an update waits for
    // one). usage: cpu (percent since last asked), memory and memoryTotal (MB),
    // disk and diskTotal (MB, C:), programs (file name and MB, the largest).
    Details = 26,
    // Helper to client, before an AppList: which files programs open, a line
    // each: the program's path in lower case, a tab, its extensions (txt;csv).
    AppTypes = 27,
    // The fast lane (lane.h). Client to helper: a u32 port, a 32-byte secret
    // and the address, or nothing for Windows' gateway.
    Lane = 28,
    // Client to helper: connect over the lane for this u32 number, and join
    // it to Windows' file sharing.
    LaneOpen = 29,
    // Helper to client: that didn't work, for the u32 number.
    LaneFailed = 30,
    // Client to helper: a u32 number, for each picture of the pointer Windows
    // sends. Back: the number and a byte, which of Windows' standard pointers
    // is up (its place in pointer.cpp's list), 0 for an app's own.
    Pointer = 31,
    // Client to helper, before a DropFiles or a DragProbe: a u32 number to
    // connect over the lane for, where that one's files go (lanefiles.h).
    LaneFiles = 32,
    // Client to helper: the files just copied here. A u32 number to read them
    // for over the lane (lanefiles.h), then the text copied with them (UTF-8).
    // The copy Windows gets over Remote Desktop has a format copiedMark(number):
    // the helper puts its own in place of that one, with the format lentMark,
    // which the client pays no attention to when Windows offers it.
    ClipFiles = 33,
    // Client to helper: connect over the lane for this u32 number, to read the
    // files copied in Windows just now (CopiedFiles in lanefiles.h).
    ClipRead = 34,
    // Client to helper, empty: send AppTypes and AppList now (version 48).
    AppsAgain = 35,
    // Client to helper: connect over the lane for this u32 number and send the
    // foreground window's pictures (a test, LSW_LANE_PICTURES; version 50).
    Pictures = 36,
    // Helper to client, while it sends pictures (Windows' Remote Desktop
    // shows no pointer then): a byte, which of Windows' standard pointers is
    // up (as for Pointer), 255 for none; 0 for an app's own, followed by its
    // u16 width, height, hotspot x and y, then rows of BGRA (version 81).
    PointerNow = 37,
};

inline constexpr char lentMark[] = "lsw-lent";
// A few names used in turn: Windows never forgets one.
inline QByteArray copiedMark(quint32 number)
{
    return "lsw-files-" + QByteArray::number(number % 16);
}

// A readable name from Windows' notification app id: "Outlook" from
// Microsoft.Office.OUTLOOK.EXE.15, "Powershell" from ...\powershell.exe.
inline QString notifierName(const QString &id)
{
    QString s = id.section(u'!', 0, 0).section(u'\\', -1).section(u'_', 0, 0);
    static const QStringList skip = {QStringLiteral("exe"), QStringLiteral("microsoft"), QStringLiteral("windows"), QStringLiteral("office")};
    QString best;
    for (const QString &part : s.split(u'.', Qt::SkipEmptyParts)) {
        bool number = false;
        part.toInt(&number);
        if (!number && !skip.contains(part.toLower()) && !part.startsWith(u'{')) {
            best = part;
        }
    }
    if (best.isEmpty()) {
        return QStringLiteral("Windows");
    }
    return best.at(0).toUpper() + (best == best.toUpper() ? best.mid(1).toLower() : best.mid(1));
}

inline quint16 u16At(const QByteArray &b, qsizetype at)
{
    return quint16(quint8(b[at]) | quint8(b[at + 1]) << 8);
}

inline quint32 u32At(const QByteArray &b, qsizetype at = 0)
{
    if (b.size() < at + 4) {
        return 0;
    }
    return quint32(quint8(b[at])) | quint32(quint8(b[at + 1])) << 8 | quint32(quint8(b[at + 2])) << 16 | quint32(quint8(b[at + 3])) << 24;
}

inline QByteArray point(int x, int y)
{
    QByteArray out;
    for (const qint32 v : {qint32(x), qint32(y)}) {
        for (int i = 0; i < 4; ++i) {
            out.append(char((quint32(v) >> (8 * i)) & 0xff));
        }
    }
    return out;
}

// A DropFiles payload.
inline QByteArray dropFiles(int x, int y, const QString &folder, const QStringList &names)
{
    return point(x, y) + QStringList(QStringList{folder} + names).join(u'\n').toUtf8();
}

inline QByteArray u32(quint32 n)
{
    QByteArray out;
    for (int i = 0; i < 4; ++i) {
        out.append(char((n >> (8 * i)) & 0xff));
    }
    return out;
}

// One app of an AppList. icon: iconSide² pixels, top row first, each
// B, G, R, A with premultiplied alpha; none when iconSide is 0.
struct App {
    QString name;
    QString program;
    int iconSide = 0;
    QByteArray icon;
};

// An AppList's payload: a u32 count, then per app a u16 length and UTF-8
// name, the same for the program's path, a u16 icon side and the pixels;
// numbers little endian. False when it doesn't hold together.
inline bool parseApps(const QByteArray &payload, QList<App> &out)
{
    qsizetype at = 0;
    auto number = [&](int bytes, quint32 &n) {
        if (payload.size() - at < bytes) {
            return false;
        }
        n = 0;
        for (int i = 0; i < bytes; ++i) {
            n |= quint32(quint8(payload[at + i])) << (8 * i);
        }
        at += bytes;
        return true;
    };
    auto bytes = [&](quint32 n, QByteArray &b) {
        if (payload.size() - at < qsizetype(n)) {
            return false;
        }
        b = payload.mid(at, n);
        at += n;
        return true;
    };
    quint32 count = 0;
    if (!number(4, count) || count > 5000) {
        return false;
    }
    out.clear();
    for (quint32 i = 0; i < count; ++i) {
        quint32 n = 0, side = 0;
        QByteArray name, program, icon;
        if (!number(2, n) || !bytes(n, name) || !number(2, n) || !bytes(n, program) || !number(2, side) || side > 256
            || !bytes(side * side * 4, icon)) {
            return false;
        }
        out.append({QString::fromUtf8(name), QString::fromUtf8(program), int(side), icon});
    }
    return at == payload.size();
}

// FNV-1a over UTF-16 text as Windows holds it (CF_UNICODETEXT), up to its
// first zero: the two sides' way to tell they mean the same copy.
inline quint64 textHash(const QByteArray &utf16)
{
    quint64 h = 14695981039346656037ull;
    for (qsizetype i = 0; i + 1 < utf16.size(); i += 2) {
        if (utf16[i] == 0 && utf16[i + 1] == 0) {
            break;
        }
        for (const char c : {utf16[i], utf16[i + 1]}) {
            h ^= quint8(c);
            h *= 1099511628211ull;
        }
    }
    return h;
}

inline QByteArray withHash(quint64 hash, const QByteArray &payload)
{
    QByteArray out;
    for (int i = 0; i < 8; ++i) {
        out.append(char((hash >> (8 * i)) & 0xff));
    }
    return out + payload;
}

inline quint64 hashOf(const QByteArray &payload)
{
    quint64 h = 0;
    for (int i = 0; i < 8 && i < payload.size(); ++i) {
        h |= quint64(quint8(payload[i])) << (8 * i);
    }
    return h;
}

inline QByteArray frame(quint8 type, const QByteArray &payload)
{
    const quint32 n = quint32(payload.size()) + 1;
    QByteArray out;
    out.reserve(int(n) + 4);
    for (int i = 0; i < 4; ++i) {
        out.append(char((n >> (8 * i)) & 0xff));
    }
    out.append(char(type));
    out.append(payload);
    return out;
}

// Collects bytes and hands out whole frames. A frame over maxFrame, or an
// empty one, breaks the stream: false, and nothing more is read.
class Reader
{
public:
    bool add(const QByteArray &bytes, QList<QPair<quint8, QByteArray>> &out)
    {
        if (m_broken) {
            return false;
        }
        m_buffer.append(bytes);
        qsizetype at = 0;
        while (m_buffer.size() - at >= 4) {
            const auto *p = reinterpret_cast<const uchar *>(m_buffer.constData() + at);
            const quint32 n = quint32(p[0]) | quint32(p[1]) << 8 | quint32(p[2]) << 16 | quint32(p[3]) << 24;
            if (n == 0 || n > maxFrame) {
                m_broken = true;
                m_buffer.clear();
                return false;
            }
            if (m_buffer.size() - at - 4 < qsizetype(n)) {
                break;
            }
            out.append({quint8(p[4]), m_buffer.mid(at + 5, qsizetype(n) - 1)});
            at += 4 + qsizetype(n);
        }
        m_buffer.remove(0, at);
        return true;
    }
    void reset()
    {
        m_buffer.clear();
        m_broken = false;
    }

private:
    QByteArray m_buffer;
    bool m_broken = false;
};
}

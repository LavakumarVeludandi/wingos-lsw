#pragma once

// The messages lsw-client and lsw-bridge (inside Windows) send each other
// over the LSWBRG channel: a 4-byte little-endian length, then a type byte
// and its payload. The channel is a byte stream; frames can span its
// messages or share one.

#include <QByteArray>
#include <QList>
#include <QPair>

namespace bridgeproto
{
inline constexpr char channelName[] = "LSWBRG";
inline constexpr quint32 maxFrame = 48u * 1024 * 1024;

enum Type : quint8 {
    // Both ways, first: the sender's protocol version as text.
    Hello = 1,
};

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

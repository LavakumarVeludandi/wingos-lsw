#include "disks.h"
#include "bridgeproto.h"
#include "client.h"
#include "lane.h"

#include <QDateTime>
#include <QFile>
#include <QProcess>
#include <QTcpSocket>
#include <QtEndian>

#include <cstring>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace
{
constexpr qint64 window = 1024 * 1024;  // Bytes on their way at most, each way.
constexpr qint64 piece = 60000;
constexpr qsizetype maxTunnels = 16;

// An address and port as /proc/net/tcp and tcp6 write them: the address as
// 32-bit words in this machine's byte order, all in capital hex.
QByteArray procAddress(const QHostAddress &address, quint16 port)
{
    quint32 words[4];
    int count = 4;
    if (address.protocol() == QAbstractSocket::IPv4Protocol) {
        words[0] = qToBigEndian(address.toIPv4Address());
        count = 1;
    } else {
        const Q_IPV6ADDR v6 = address.toIPv6Address();
        std::memcpy(words, &v6, sizeof(words));
    }
    QByteArray out;
    for (int i = 0; i < count; ++i) {
        out += QByteArray::number(words[i], 16).rightJustified(8, '0');
    }
    return (out + ':' + QByteArray::number(port, 16).rightJustified(4, '0')).toUpper();
}

// Whether the program at the other end of a connection from this computer is
// this account's. Both addresses count: another account can use the same
// port number on another loopback address.
bool mine(int socket)
{
    sockaddr_storage ends[2]{};
    socklen_t sizes[2] = {sizeof(ends[0]), sizeof(ends[1])};
    if (getpeername(socket, reinterpret_cast<sockaddr *>(&ends[0]), &sizes[0]) != 0 || getsockname(socket, reinterpret_cast<sockaddr *>(&ends[1]), &sizes[1]) != 0) {
        return false;
    }
    const auto address = [&](int i) { return QHostAddress(reinterpret_cast<const sockaddr *>(&ends[i])); };
    // The port is at the same place in both kinds of address.
    const auto port = [&](int i) { return qFromBigEndian(reinterpret_cast<const sockaddr_in *>(&ends[i])->sin_port); };
    QFile file(address(0).protocol() == QAbstractSocket::IPv4Protocol ? QStringLiteral("/proc/net/tcp") : QStringLiteral("/proc/net/tcp6"));
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray there = procAddress(address(0), port(0));
    const QByteArray here = procAddress(address(1), port(1));
    const QList<QByteArray> lines = file.readAll().split('\n');
    for (const QByteArray &line : lines) {
        // sl local:port remote:port st tx:rx tr:when retrnsmt uid …
        const QList<QByteArray> f = line.simplified().split(' ');
        if (f.size() > 7 && f[1] == there && f[2] == here) {
            return f[7].toUInt() == getuid();
        }
    }
    return false;
}
}

Disks::Disks(Client *client, Lane *lane, const QString &lsw, const QString &machine) : m_client(client), m_lane(lane), m_lsw(lsw), m_machine(machine)
{
    for (RawServer *server : {&m_server4, &m_server6}) {
        connect(server, &RawServer::arrived, this, &Disks::accept);
    }
}

Disks::~Disks()
{
    if (m_mounted) {
        run({QStringLiteral("unmount-disks"), m_machine}, true);
    }
}

void Disks::ask()
{
    closeAll();  // A helper that says hello knows of none.
    m_client->bridge().send(bridgeproto::Disks, {});
}

void Disks::message(quint8 type, const QByteArray &payload)
{
    if (type == bridgeproto::Disks) {
        if (payload.isEmpty() || payload.size() > 26) {
            return;
        }
        if (!m_server4.isListening() && !listen()) {
            qWarning("lsw-client: Windows' disks: no port for them: %s", qPrintable(m_server4.errorString()));
            return;
        }
        m_mounted = true;
        run({QStringLiteral("mount-disks"), m_machine, QString::number(m_server4.serverPort()), QString::fromLatin1(payload)}, false);
        return;
    }
    if (payload.size() < 4) {
        return;
    }
    const quint32 id = bridgeproto::u32At(payload);
    const auto it = m_tunnels.find(id);
    if (it == m_tunnels.end()) {
        return;
    }
    m_lastTraffic = QDateTime::currentMSecsSinceEpoch();
    if (type == bridgeproto::TunnelData) {
        it->socket->write(payload.mid(4));
    } else if (type == bridgeproto::TunnelAck && payload.size() == 8) {
        it->unacked -= bridgeproto::u32At(payload, 4);
        pump(id);
    } else if (type == bridgeproto::TunnelClose) {
        drop(id, false);
    }
}

// The same port on both loopback addresses: were one left to another
// account's program, Files could end up signing in there.
bool Disks::listen()
{
    for (int i = 0; i < 20 && m_server4.listen(QHostAddress::LocalHost); ++i) {
        if (m_server6.listen(QHostAddress::LocalHostIPv6, m_server4.serverPort())
            || m_server6.serverError() == QAbstractSocket::SocketAddressNotAvailableError
            || m_server6.serverError() == QAbstractSocket::UnsupportedSocketOperationError) {  // No IPv6 here: nobody can have it.
            return true;
        }
        m_server4.close();
    }
    return false;
}

void Disks::accept(qintptr socket)
{
    const int fd = int(socket);
    if (!m_client->bridge().open() || !mine(fd)) {
        ::close(fd);
    } else if (m_lane && m_lane->ready()) {
        m_lane->carry(m_next++, fd, [this](int back) { tunnel(back); });
    } else {
        tunnel(fd);
    }
}

// Through the Remote Desktop connection.
void Disks::tunnel(int fd)
{
    auto *socket = new QTcpSocket(this);
    if (m_tunnels.size() >= maxTunnels || !socket->setSocketDescriptor(fd)) {
        ::close(fd);
        delete socket;
        return;
    }
    const quint32 id = m_next++;
    socket->setReadBufferSize(window);
    m_tunnels.insert(id, {socket, 0});
    connect(socket, &QTcpSocket::readyRead, this, [this, id] { pump(id); });
    connect(socket, &QTcpSocket::bytesWritten, this, [this, id](qint64 n) {
        m_client->bridge().send(bridgeproto::TunnelAck, bridgeproto::u32(id) + bridgeproto::u32(quint32(n)));
    });
    connect(socket, &QTcpSocket::disconnected, this, [this, id] { drop(id, true); });
    m_client->bridge().send(bridgeproto::TunnelOpen, bridgeproto::u32(id));
    pump(id);
}

void Disks::pump(quint32 id)
{
    const auto it = m_tunnels.find(id);
    if (it == m_tunnels.end()) {
        return;
    }
    while (it->unacked < window && it->socket->bytesAvailable() > 0) {
        const QByteArray bytes = it->socket->read(piece);
        if (!m_client->bridge().send(bridgeproto::TunnelData, bridgeproto::u32(id) + bytes)) {
            drop(id, false);
            return;
        }
        it->unacked += bytes.size();
        m_lastTraffic = QDateTime::currentMSecsSinceEpoch();
    }
}

void Disks::drop(quint32 id, bool tell)
{
    const Tunnel tunnel = m_tunnels.take(id);
    if (!tunnel.socket) {
        return;
    }
    tunnel.socket->disconnect(this);
    if (tell) {
        m_client->bridge().send(bridgeproto::TunnelClose, bridgeproto::u32(id));
    }
    tunnel.socket->disconnectFromHost();  // Once what Windows sent is written.
    tunnel.socket->deleteLater();
}

void Disks::closeAll()
{
    const QList<quint32> ids = m_tunnels.keys();
    for (quint32 id : ids) {
        drop(id, false);
    }
}

bool Disks::busy() const
{
    return QDateTime::currentMSecsSinceEpoch() - std::max(m_lastTraffic, m_lane ? m_lane->lastTraffic() : 0) < 60000;
}

void Disks::run(const QStringList &arguments, bool detached)
{
    if (detached) {
        QProcess::startDetached(m_lsw, arguments);
        return;
    }
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
    process->setProcessChannelMode(QProcess::ForwardedChannels);
    process->start(m_lsw, arguments);
}

#include "disks.h"
#include "bridgeproto.h"
#include "client.h"

#include <QDateTime>
#include <QFile>
#include <QProcess>
#include <QTcpSocket>

#include <unistd.h>

namespace
{
constexpr qint64 window = 1024 * 1024;  // Bytes on their way at most, each way.
constexpr qint64 piece = 60000;
constexpr qsizetype maxTunnels = 16;

// Whether the program at the other end of a connection from this computer is this account's.
bool mine(const QTcpSocket *socket)
{
    for (const char *table : {"/proc/net/tcp", "/proc/net/tcp6"}) {
        QFile file(QString::fromLatin1(table));
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QList<QByteArray> lines = file.readAll().split('\n');
        for (const QByteArray &line : lines) {
            // sl local:port remote:port st tx:rx tr:when retrnsmt uid …, ports in hex.
            const QList<QByteArray> f = line.simplified().split(' ');
            if (f.size() > 7 && f[1].mid(f[1].lastIndexOf(':') + 1).toUInt(nullptr, 16) == socket->peerPort()
                && f[2].mid(f[2].lastIndexOf(':') + 1).toUInt(nullptr, 16) == socket->localPort()) {
                return f[7].toUInt() == getuid();
            }
        }
    }
    return false;
}
}

Disks::Disks(Client *client, const QString &lsw, const QString &machine) : m_client(client), m_lsw(lsw), m_machine(machine)
{
    for (QTcpServer *server : {&m_server4, &m_server6}) {
        connect(server, &QTcpServer::newConnection, this, [this, server] { accept(server); });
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
        if (!m_server4.isListening()) {
            if (!m_server4.listen(QHostAddress::LocalHost)) {
                qWarning("lsw-client: Windows' disks: no port: %s", qPrintable(m_server4.errorString()));
                return;
            }
            (void)m_server6.listen(QHostAddress::LocalHostIPv6, m_server4.serverPort());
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

void Disks::accept(QTcpServer *server)
{
    while (QTcpSocket *socket = server->nextPendingConnection()) {
        if (!m_client->bridge().open() || m_tunnels.size() >= maxTunnels || !mine(socket)) {
            socket->abort();
            socket->deleteLater();
            continue;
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
    return QDateTime::currentMSecsSinceEpoch() - m_lastTraffic < 60000;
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

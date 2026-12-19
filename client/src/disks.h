// Windows' disks in Files: Windows' own file sharing (SMB), carried through
// the connection by lsw-bridge. It is offered here on a port of this
// computer alone, to this account alone; lsw mounts it there.
#pragma once

#include <QHash>
#include <QObject>
#include <QTcpServer>

class Client;
class Lane;
class QTcpSocket;

// Hands out each new connection's descriptor, before Qt reads from it.
class RawServer : public QTcpServer
{
    Q_OBJECT
Q_SIGNALS:
    void arrived(qintptr socket);

protected:
    void incomingConnection(qintptr socket) override { Q_EMIT arrived(socket); }
};

class Disks : public QObject
{
    Q_OBJECT
public:
    Disks(Client *client, Lane *lane, const QString &lsw, const QString &machine);
    ~Disks() override;
    // The helper has said hello: asks it which disks there are.
    void ask();
    // The helper's messages (Disks and the Tunnel ones).
    void message(quint8 type, const QByteArray &payload);
    // The connection broke: what went through it is gone.
    void closeAll();
    // Something is being copied, or was a moment ago.
    bool busy() const;

private:
    struct Tunnel {
        QTcpSocket *socket = nullptr;
        qint64 unacked = 0;  // Sent to Windows, not yet taken there.
    };
    bool listen();
    void accept(qintptr socket);
    void tunnel(int socket);
    void pump(quint32 id);
    void drop(quint32 id, bool tell);
    void run(const QStringList &arguments, bool detached);

    Client *m_client;
    Lane *m_lane;  // None without a fast lane.
    QString m_lsw;
    QString m_machine;
    RawServer m_server4;
    RawServer m_server6;
    QHash<quint32, Tunnel> m_tunnels;
    quint32 m_next = 1;
    qint64 m_lastTraffic = 0;
    bool m_mounted = false;
};

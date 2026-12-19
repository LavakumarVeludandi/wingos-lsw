// Windows' disks in Files: Windows' own file sharing (SMB), carried through
// the connection by lsw-bridge. It is offered here on a port of this
// computer alone, to this account alone; lsw mounts it there.
#pragma once

#include <QHash>
#include <QObject>
#include <QTcpServer>

class Client;
class QTcpSocket;

class Disks : public QObject
{
    Q_OBJECT
public:
    Disks(Client *client, const QString &lsw, const QString &machine);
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
    void accept(QTcpServer *server);
    void pump(quint32 id);
    void drop(quint32 id, bool tell);
    void run(const QStringList &arguments, bool detached);

    Client *m_client;
    QString m_lsw;
    QString m_machine;
    QTcpServer m_server4;
    QTcpServer m_server6;
    QHash<quint32, Tunnel> m_tunnels;
    quint32 m_next = 1;
    qint64 m_lastTraffic = 0;
    bool m_mounted = false;
};

// The fast lane: plain TCP between Windows and this client where both are on
// one computer, beside the Remote Desktop connection. lsw opens the socket
// (in the container's own network, or on Docker's bridge); lsw-bridge connects
// out to it. Each side proves it knows a secret that went over the Remote
// Desktop connection before anything else is said, and all that follows is
// encrypted with keys of that one connection (lanecipher.h). Without a lane,
// or when it fails, everything goes through the Remote Desktop connection,
// which is encrypted too.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>

#include <functional>
#include <memory>

class Client;

class Lane : public QObject
{
    Q_OBJECT
public:
    // A listening socket, and where Windows finds it ("" for its gateway).
    Lane(Client *client, int socket, const QString &address);
    ~Lane() override;
    // The helper has said hello: tells it where the lane is, and a new secret.
    void offer();
    bool ready() const;
    // Joins a connection here to one the helper makes for `id`. When none comes, back() gets it again.
    void carry(quint32 id, int socket, std::function<void(int)> back);
    // Gives every connection the helper makes for the number it returns to
    // `service`, on a thread of its own, with a socket to close (lanefiles.h).
    quint32 serve(std::function<void(int)> service);
    // The helper couldn't connect for `id`.
    void failed(quint32 id);
    // Until the next offer().
    void closeAll();
    // When something last went through, in ms since the epoch.
    qint64 lastTraffic() const;

    struct State;

private:
    void arrived();

    Client *m_client;
    int m_listening;
    QString m_address;
    bool m_offered = false;
    int m_failures = 0;
    QHash<quint32, std::function<void(int)>> m_back;
    std::shared_ptr<State> m_state;  // Shared with the threads that carry.
};

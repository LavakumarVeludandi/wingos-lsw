#include "lane.h"
#include "bridgeproto.h"
#include "client.h"

#include <QDateTime>
#include <QMessageAuthenticationCode>
#include <QRandomGenerator>
#include <QSocketNotifier>
#include <QTimer>

#include <atomic>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

namespace
{
constexpr int proofSize = 32;
constexpr int waitMs = 4000;

QByteArray randomBytes()
{
    QByteArray out(proofSize, Qt::Uninitialized);
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(out.data()), proofSize / 4);
    return out;
}

bool readAll(int fd, char *to, size_t size)
{
    while (size > 0) {
        const ssize_t n = recv(fd, to, size, 0);
        if (n <= 0) {
            return false;
        }
        to += n;
        size -= size_t(n);
    }
    return true;
}

bool writeAll(int fd, const char *from, size_t size)
{
    while (size > 0) {
        const ssize_t n = send(fd, from, size, MSG_NOSIGNAL);
        if (n <= 0) {
            return false;
        }
        from += n;
        size -= size_t(n);
    }
    return true;
}

bool same(const QByteArray &a, const QByteArray &b)
{
    unsigned char differs = a.size() == b.size() ? 0 : 1;
    for (qsizetype i = 0; i < std::min(a.size(), b.size()); ++i) {
        differs |= static_cast<unsigned char>(a[i] ^ b[i]);
    }
    return differs == 0;
}
}

struct Lane::State {
    std::mutex lock;
    QByteArray secret;
    QHash<quint32, int> waiting;  // Connections here that wait for Windows' side.
    std::set<int> open;           // Sockets being carried, to end them.
    std::atomic<int> greeting{0};
    std::atomic<qint64> traffic{0};

    void carry(int a, int b);
    void greet(int fd);
};

// Both ways at once, until both ends are done.
void Lane::State::carry(int a, int b)
{
    const auto copy = [this](int from, int to) {
        std::vector<char> buffer(1 << 20);
        for (;;) {
            const ssize_t n = recv(from, buffer.data(), buffer.size(), 0);
            if (n <= 0 || !writeAll(to, buffer.data(), size_t(n))) {
                break;
            }
            traffic = QDateTime::currentMSecsSinceEpoch();
        }
        shutdown(from, SHUT_RD);
        shutdown(to, SHUT_WR);
    };
    std::thread other([&] { copy(b, a); });
    copy(a, b);
    other.join();
    {
        std::lock_guard guard(lock);
        open.erase(a);
        open.erase(b);
    }
    close(a);
    close(b);
}

// Windows' side has connected: who is it, and for which connection here?
void Lane::State::greet(int fd)
{
    const timeval limit{5, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
    QByteArray first(4 + proofSize, '\0'), proof(proofSize, '\0');
    const QByteArray mine = randomBytes();
    QByteArray key;
    {
        std::lock_guard guard(lock);
        key = secret;
    }
    const auto sign = [&](const char *who, const QByteArray &a, const QByteArray &b) {
        return QMessageAuthenticationCode::hash(QByteArray(who) + a + b + first.left(4), key, QCryptographicHash::Sha256);
    };
    int local = -1;
    if (!key.isEmpty() && readAll(fd, first.data(), size_t(first.size()))) {
        const QByteArray theirs = first.mid(4);
        const QByteArray answer = mine + sign("linux", theirs, mine);
        if (writeAll(fd, answer.constData(), size_t(answer.size())) && readAll(fd, proof.data(), proofSize) && same(proof, sign("windows", mine, theirs))) {
            std::lock_guard guard(lock);
            const quint32 id = bridgeproto::u32At(first);
            if (const auto it = waiting.constFind(id); it != waiting.constEnd()) {
                local = it.value();
                waiting.erase(it);
                open.insert({fd, local});
            }
        }
    }
    --greeting;
    if (local < 0) {
        close(fd);
        return;
    }
    const timeval none{0, 0};
    const int now = 1;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &none, sizeof(none));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &none, sizeof(none));
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &now, sizeof(now));
    setsockopt(local, IPPROTO_TCP, TCP_NODELAY, &now, sizeof(now));
    carry(fd, local);
}

Lane::Lane(Client *client, int socket, const QString &address)
    : m_client(client), m_listening(socket), m_address(address), m_state(std::make_shared<State>())
{
    auto *notifier = new QSocketNotifier(socket, QSocketNotifier::Read, this);
    connect(notifier, &QSocketNotifier::activated, this, &Lane::arrived);
}

Lane::~Lane()
{
    closeAll();
    close(m_listening);
}

void Lane::offer()
{
    sockaddr_storage where{};
    socklen_t size = sizeof(where);
    if (getsockname(m_listening, reinterpret_cast<sockaddr *>(&where), &size) != 0 || where.ss_family != AF_INET) {
        return;
    }
    const quint16 port = ntohs(reinterpret_cast<sockaddr_in *>(&where)->sin_port);
    const QByteArray secret = randomBytes();
    {
        std::lock_guard guard(m_state->lock);
        m_state->secret = secret;
    }
    m_failures = 0;
    m_offered = m_client->bridge().send(bridgeproto::Lane, bridgeproto::u32(port) + secret + m_address.toLatin1());
}

void Lane::arrived()
{
    const int fd = accept4(m_listening, nullptr, nullptr, SOCK_CLOEXEC);
    if (fd < 0) {
        return;
    }
    if (m_state->greeting >= 16) {  // Nobody needs that many at once.
        close(fd);
        return;
    }
    ++m_state->greeting;
    std::thread([state = m_state, fd] { state->greet(fd); }).detach();
}

void Lane::carry(quint32 id, int socket, std::function<void(int)> back)
{
    {
        std::lock_guard guard(m_state->lock);
        m_state->waiting.insert(id, socket);
    }
    m_back.insert(id, std::move(back));
    m_client->bridge().send(bridgeproto::LaneOpen, bridgeproto::u32(id));
    QTimer::singleShot(waitMs, this, [this, id] { failed(id); });
}

void Lane::failed(quint32 id)
{
    const auto back = m_back.take(id);
    int socket = -1;
    {
        std::lock_guard guard(m_state->lock);
        if (const auto it = m_state->waiting.constFind(id); it != m_state->waiting.constEnd()) {
            socket = it.value();
            m_state->waiting.erase(it);
        }
    }
    if (socket < 0) {
        m_failures = back ? 0 : m_failures;  // It had come through.
        return;
    }
    if (++m_failures == 3) {
        qInfo("lsw-client: the fast lane to Windows doesn't work here; files go through the connection");
    }
    back ? back(socket) : void(close(socket));
}

void Lane::closeAll()
{
    m_back.clear();
    std::lock_guard guard(m_state->lock);
    for (const int fd : std::as_const(m_state->waiting)) {
        close(fd);
    }
    m_state->waiting.clear();
    for (const int fd : m_state->open) {
        shutdown(fd, SHUT_RDWR);  // Its threads close it.
    }
}

qint64 Lane::lastTraffic() const
{
    return m_state->traffic;
}

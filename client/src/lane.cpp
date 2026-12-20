#include "lane.h"
#include "bridgeproto.h"
#include "client.h"
#include "lanecipher.h"

#include <QDateTime>
#include <QMessageAuthenticationCode>
#include <QRandomGenerator>
#include <QSocketNotifier>
#include <QTimer>

#include <atomic>
#include <map>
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
    std::map<quint32, std::function<void(int)>> services;
    std::set<int> open;           // Sockets being carried, to end them.
    std::atomic<int> greeting{0};
    std::atomic<qint64> traffic{0};
    std::atomic<bool> tampered{false};  // Something came that Windows didn't send: not used again.

    void carry(int lane, int local, const QByteArray &sealKey, const QByteArray &openKey);
    void greet(int fd);
};

// Both ways at once, until both ends are done.
void Lane::State::carry(int lane, int local, const QByteArray &sealKey, const QByteArray &openKey)
{
    constexpr size_t head = LaneCipher::lengthSize, tag = LaneCipher::tagSize, most = LaneCipher::most;
    const auto abort = [&] {
        shutdown(lane, SHUT_RDWR);
        shutdown(local, SHUT_RDWR);
    };
    std::thread out([&] {
        LaneCipher cipher(sealKey.constData(), true);
        std::vector<char> frame(head + most + tag);
        for (;;) {
            const ssize_t n = recv(local, frame.data() + head, most, 0);
            const uint32_t size = n > 0 ? uint32_t(n) : 0;  // Nothing more: an empty frame says so.
            if (!cipher.seal(frame.data(), size) || !writeAll(lane, frame.data(), head + size + tag)) {
                abort();
                return;
            }
            traffic = QDateTime::currentMSecsSinceEpoch();
            if (size == 0) {
                shutdown(lane, SHUT_WR);
                return;
            }
        }
    });
    LaneCipher cipher(openKey.constData(), false);
    std::vector<char> frame(head + most + tag);
    for (;;) {
        if (!readAll(lane, frame.data(), head)) {
            abort();  // Cut off: the end wasn't said.
            break;
        }
        const uint32_t size = LaneCipher::length(frame.data());
        if (size <= most && !readAll(lane, frame.data() + head, size + tag)) {
            abort();
            break;
        }
        if (!cipher.open(frame.data())) {
            tampered = true;
            qWarning("lsw-client: what came over the fast lane isn't what Windows sent; it isn't used any more");
            abort();
            break;
        }
        if (size == 0) {
            shutdown(local, SHUT_WR);
            break;
        }
        if (!writeAll(local, frame.data() + head, size)) {
            abort();
            break;
        }
        traffic = QDateTime::currentMSecsSinceEpoch();
    }
    out.join();
    {
        std::lock_guard guard(lock);
        open.erase(lane);
        open.erase(local);
    }
    close(lane);
    close(local);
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
    QByteArray sealKey, openKey;
    if (!key.isEmpty() && readAll(fd, first.data(), size_t(first.size()))) {
        const QByteArray theirs = first.mid(4);
        const QByteArray answer = mine + sign("linux", theirs, mine);
        if (writeAll(fd, answer.constData(), size_t(answer.size())) && readAll(fd, proof.data(), proofSize) && same(proof, sign("windows", mine, theirs))) {
            sealKey = sign("linux key", mine, theirs);
            openKey = sign("windows key", theirs, mine);
            std::lock_guard guard(lock);
            const quint32 id = bridgeproto::u32At(first);
            if (const auto it = waiting.constFind(id); it != waiting.constEnd()) {
                local = it.value();
                waiting.erase(it);
                open.insert({fd, local});
            } else if (const auto service = services.find(id); service != services.end()) {
                int pair[2];
                if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) == 0) {
                    local = pair[0];
                    open.insert({fd, local});
                    std::thread(service->second, pair[1]).detach();
                }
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
    carry(fd, local, sealKey, openKey);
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

bool Lane::ready() const
{
    return m_offered && m_failures < 3 && !m_state->tampered;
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

quint32 Lane::serve(std::function<void(int)> service)
{
    // Far from carry()'s numbers, which count up from 1.
    static quint32 last = 0xf0000000;
    std::lock_guard guard(m_state->lock);
    m_state->services.emplace(++last, std::move(service));
    // A drop still being copied is seldom this many drags old.
    while (m_state->services.size() > 64) {
        m_state->services.erase(m_state->services.begin());
    }
    return last;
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
    m_offered = false;
    m_back.clear();
    std::lock_guard guard(m_state->lock);
    for (const int fd : std::as_const(m_state->waiting)) {
        close(fd);
    }
    m_state->waiting.clear();
    m_state->services.clear();
    for (const int fd : m_state->open) {
        shutdown(fd, SHUT_RDWR);  // Its threads close it.
    }
}

qint64 Lane::lastTraffic() const
{
    return m_state->traffic;
}

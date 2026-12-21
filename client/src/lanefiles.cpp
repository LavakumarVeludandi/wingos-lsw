#include "lanefiles.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QtEndian>

#include <algorithm>
#include <vector>

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>


namespace
{
constexpr size_t blockSize = 1024 * 1024, stepSize = 256 * 1024;
}

bool readAll(int fd, void *to, size_t size)
{
    for (auto *p = static_cast<char *>(to); size > 0;) {
        const ssize_t n = recv(fd, p, size, 0);
        if (n <= 0) {
            return false;
        }
        p += n;
        size -= size_t(n);
    }
    return true;
}

namespace
{

bool sendAll(int fd, const void *from, size_t size)
{
    for (auto *p = static_cast<const char *>(from); size > 0;) {
        const ssize_t n = send(fd, p, size, MSG_NOSIGNAL);
        if (n <= 0) {
            return false;
        }
        p += n;
        size -= size_t(n);
    }
    return true;
}

bool sendSize(int fd, qint64 size)
{
    const qint64 out = qToLittleEndian(size);
    return sendAll(fd, &out, sizeof(out));
}

// A path from Windows that stays inside the folder it is for.
bool inside(const QString &path)
{
    const QStringList parts = path.split(u'/');
    return std::none_of(parts.cbegin(), parts.cend(), [](const QString &p) { return p.isEmpty() || p == QLatin1String(".") || p == QLatin1String("..") || p.contains(QChar(0)); });
}
}

QString LentFiles::windowsName(QString name)
{
    for (QChar &c : name) {
        if (c.unicode() < 32 || QStringLiteral("<>:\"/\\|?*").contains(c)) {
            c = u'_';
        }
    }
    if (name.endsWith(u'.') || name.endsWith(u' ')) {
        name.back() = u'_';
    }
    return name;
}

void LentFiles::replaced()
{
    m_replaced = QDateTime::currentMSecsSinceEpoch();
}

// As Clipboard::mayRead, for files read the other way.
bool LentFiles::open() const
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    return m_replaced == 0 || (now - m_lastRead < 10000 && now - m_replaced < 15 * 60 * 1000);
}

LentFiles::LentFiles(const Files &files) : m_files(files)
{
    for (auto &[name, path] : m_files) {
        path = QFileInfo(path).canonicalFilePath();
    }
}

QByteArray LentFiles::list(bool anew)
{
    std::lock_guard guard(m_lock);
    if (!anew && !m_list.isEmpty()) {
        return m_list;
    }
    m_list.clear();
    m_paths.clear();
    QByteArray out;
    QStringList taken;
    int seen = 0;
    const auto add = [&](const QFileInfo &f, const QString &real, const QString &as) {
        // Nothing else has contents: a pipe would never end.
        if (!f.isDir() && !f.isFile()) {
            return true;
        }
        m_paths.append(real);
        out += (f.isDir() ? "D\t0\t" : "F\t" + QByteArray::number(f.size()) + '\t') + QByteArray::number(f.lastModified().toSecsSinceEpoch()) + '\t' + as.toUtf8() + '\n';
        return m_paths.size() <= most;
    };
    for (const auto &[called, file] : m_files) {
        const QFileInfo top(file);
        const QString root = top.canonicalFilePath(), plain = windowsName(called);
        QString name = plain;
        for (int n = 2; taken.contains(name, Qt::CaseInsensitive); ++n) {
            name = QStringLiteral("%1 %2").arg(n).arg(plain);
        }
        if (plain.isEmpty() || root.isEmpty() || root != file) {
            continue;
        }
        taken.append(name);
        if (!add(top, root, name)) {
            return {};
        }
        if (!top.isDir()) {
            continue;
        }
        const QDir dir(file);
        QDirIterator it(file, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            if (++seen > most) {
                return {};
            }
            // A linked folder isn't entered: it could be the whole disk, and
            // one from in here is copied where it really is.
            // Where it is gets looked up once: serve() opens that and no other.
            const QFileInfo entry = it.fileInfo();
            const QString real = entry.canonicalFilePath();
            if ((entry.isSymLink() && entry.isDir()) || !real.startsWith(root + u'/')) {
                continue;
            }
            QStringList parts = dir.relativeFilePath(it.filePath()).split(u'/');
            std::transform(parts.begin(), parts.end(), parts.begin(), windowsName);
            if (!add(entry, real, name + u'\\' + parts.join(u'\\'))) {
                return {};
            }
        }
    }
    return m_list = out;
}

QString LentFiles::path(quint32 number)
{
    std::lock_guard guard(m_lock);
    return m_paths.value(number);
}

void LentFiles::serve(int fd)
{
    std::vector<char> block(blockSize);
    char ask[12];
    while (readAll(fd, ask, sizeof(ask))) {
        const quint32 number = qFromLittleEndian<quint32>(ask);
        const qint64 from = qFromLittleEndian<qint64>(ask + 4);
        if (!open() || (number == listNumber && m_replaced != 0)) {
            if (!sendSize(fd, -1)) {
                break;
            }
            continue;
        }
        if (number == listNumber) {
            const QByteArray all = list(from == 1);
            if (!sendSize(fd, all.isEmpty() ? -1 : all.size()) || !sendAll(fd, all.constData(), size_t(all.size()))) {
                break;
            }
            continue;
        }
        const QByteArray name = QFile::encodeName(path(number));
        int file = ::open(name.constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
        // Still the file that was listed, not a link put in its way since.
        if (file >= 0 && QFile::encodeName(QFile::symLinkTarget(QStringLiteral("/proc/self/fd/%1").arg(file))) != name) {
            close(file);
            file = -1;
        }
        struct stat about{};
        if (file < 0 || fstat(file, &about) != 0 || !S_ISREG(about.st_mode) || from < 0 || from > about.st_size || lseek(file, from, SEEK_SET) != from) {
            if (file >= 0) {
                close(file);
            }
            if (!sendSize(fd, -1)) {
                break;
            }
            continue;
        }
        m_lastRead = QDateTime::currentMSecsSinceEpoch();
        posix_fadvise(file, from, 0, POSIX_FADV_SEQUENTIAL);
        qint64 left = about.st_size - from;
        bool ok = sendSize(fd, left);
        while (ok && left > 0) {
            const ssize_t n = read(file, block.data(), size_t(std::min<qint64>(left, qint64(block.size()))));
            ok = n > 0 && sendAll(fd, block.data(), size_t(n));  // Shorter than it was: cut off, so it isn't taken for whole.
            left -= n;
            m_lastRead = QDateTime::currentMSecsSinceEpoch();
        }
        close(file);
        if (!ok) {
            break;
        }
    }
    close(fd);
}

bool CopiedFiles::read(const QString &path, qint64 size, quint64 changed, qint64 from, quint32 count, Done done)
{
    const QByteArray name = path.toUtf8();
    if (name.size() > 0xffff || count > most) {
        return false;
    }
    QByteArray question(2 + name.size() + 28, Qt::Uninitialized);
    char *at = question.data();
    qToLittleEndian(quint16(name.size()), at);
    std::copy(name.cbegin(), name.cend(), at + 2);
    at += 2 + name.size();
    qToLittleEndian(size, at);
    qToLittleEndian(changed, at + 8);
    qToLittleEndian(from, at + 16);
    qToLittleEndian(count, at + 24);
    std::lock_guard guard(m_lock);
    if (m_fd < 0 || m_ended) {
        return false;
    }
    m_asked.push_back({question, count, std::move(done)});
    m_change.notify_all();
    return true;
}

void CopiedFiles::run(int fd)
{
    std::unique_lock guard(m_lock);
    // One connection only, whatever Windows does: end() waits for one.
    if (m_ended || m_running) {
        close(fd);
        return;
    }
    m_fd = fd;
    m_running = true;
    std::deque<Asked> sent;
    bool ok = true;
    while (ok) {
        m_change.wait(guard, [&] { return m_ended || !m_asked.empty() || !sent.empty(); });
        if (m_ended) {
            break;
        }
        // All there is at once: the next answers are on their way while one is read.
        std::deque<Asked> now;
        now.swap(m_asked);
        guard.unlock();
        while (!now.empty()) {
            ok = ok && sendAll(fd, now.front().question.constData(), size_t(now.front().question.size()));
            sent.push_back(std::move(now.front()));
            now.pop_front();
        }
        qint64 got = 0;
        ok = ok && readAll(fd, &got, sizeof(got));
        got = qFromLittleEndian(got);
        ok = ok && got <= qint64(sent.front().count);
        QByteArray data(std::max<qint64>(ok ? got : 0, 0), Qt::Uninitialized);
        if (ok && readAll(fd, data.data(), size_t(data.size()))) {
            const Asked asked = std::move(sent.front());
            sent.pop_front();
            asked.done(got < 0 ? nullptr : &data, false);
        } else {
            ok = false;
        }
        guard.lock();
    }
    m_fd = -1;
    const bool ended = m_ended;
    sent.insert(sent.end(), std::make_move_iterator(m_asked.begin()), std::make_move_iterator(m_asked.end()));
    m_asked.clear();
    guard.unlock();
    for (const Asked &asked : sent) {
        asked.done(nullptr, ended);
    }
    close(fd);
    guard.lock();
    m_ended = m_finished = true;
    m_change.notify_all();
}

void CopiedFiles::end()
{
    std::unique_lock guard(m_lock);
    m_ended = true;
    if (!m_running) {
        return;  // Never connected, or not yet: run() sees it.
    }
    if (m_fd >= 0) {
        shutdown(m_fd, SHUT_RDWR);
    }
    m_change.notify_all();
    m_change.wait(guard, [this] { return m_finished; });
}

void receiveFiles(int fd, const QString &into)
{
    quint32 number = 0;
    char kind = 0;
    bool ok = readAll(fd, &number, sizeof(number));
    const QString folder = into + u'/' + QString::number(qFromLittleEndian(number));
    ok = ok && QDir().mkpath(folder);
    std::vector<char> block(stepSize);
    while (ok && (ok = readAll(fd, &kind, 1)) && kind != 'E') {
        quint16 length = 0;
        qint64 about[2];
        ok = (kind == 'F' || kind == 'D') && readAll(fd, &length, sizeof(length));
        QByteArray name(qFromLittleEndian(length), '\0');
        ok = ok && readAll(fd, name.data(), size_t(name.size())) && readAll(fd, about, sizeof(about));
        const QString path = QString::fromUtf8(name);
        if (!ok || !inside(path)) {
            ok = false;
            break;
        }
        const QByteArray to = QFile::encodeName(folder + u'/' + path);
        if (kind == 'D') {
            ok = QDir().mkpath(folder + u'/' + path);
            continue;
        }
        const int file = open(to.constData(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0666);
        ok = file >= 0;
        for (qint64 left = qFromLittleEndian(about[0]); ok && left > 0;) {
            const size_t n = size_t(std::min<qint64>(left, qint64(block.size())));
            ok = readAll(fd, block.data(), n);
            for (size_t at = 0; ok && at < n;) {
                const ssize_t done = write(file, block.data() + at, n - at);
                ok = done > 0;
                at += ok ? size_t(done) : 0;
            }
            ok = ok && sendAll(fd, "\2", 1);
            left -= qint64(n);
        }
        if (file >= 0) {
            const timespec times[2] = {{0, UTIME_OMIT}, {time_t(qFromLittleEndian(about[1])), 0}};
            futimens(file, times);
            ok = close(file) == 0 && ok;
        }
    }
    const char answer = ok ? 1 : 0;
    sendAll(fd, &answer, 1);
    close(fd);
}

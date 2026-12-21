// Files over the fast lane (lane.h), read and written by lsw's own two ends,
// so nothing waits for an answer to each block. `fd` is one end of a socket
// pair the lane carries; each function runs on a thread of its own and closes it.
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>

// Files dropped on Windows: it may read these and what is in them, nothing
// else: links in a folder to other folders, or out of it, are left out. It asks
// with a u32 number and a u64 offset, and gets an i64 size (-1:
// can't) and that many bytes. Number 0xffffffff is the list: a line each, F
// or D, size, time changed (s), path, with tabs between; line n is number n.
// Asked for with offset 1 it is made anew, and the numbers are those of it.
class LentFiles
{
public:
    static constexpr quint32 listNumber = 0xffffffff;
    static constexpr int most = 20000;

    // Each one's name in Windows, and where it is.
    using Files = QList<std::pair<QString, QString>>;
    explicit LentFiles(const Files &files);
    void serve(int fd);
    // Empty when there are more than `most`.
    QByteArray list(bool anew = false);
    // Something else was copied since, or they were never offered: only a copy
    // Windows is reading may still be finished, from the list it has, and not for ever.
    void replaced();
    // A name Windows takes: its forbidden characters become _.
    static QString windowsName(QString name);

private:
    QString path(quint32 number);
    bool open() const;

    Files m_files;  // Where each really was when it was lent: not what a link leads to later.
    std::atomic<qint64> m_replaced = 0, m_lastRead = 0;
    std::mutex m_lock;
    QByteArray m_list;
    QList<QString> m_paths;
};

// Files copied in Windows, read while they are pasted here. Asked for: a u16-long
// path as Windows lists it (UTF-8, with \), the i64 size and u64 time changed
// (Windows' own) it has there, a u64 offset and a u32 size. Back: an i64 size and
// that many bytes, or -1: not a file copied there, or not that one any more.
class CopiedFiles
{
public:
    // With what was read, or null: not over the lane, or (`ended`) not at all.
    using Done = std::function<void(const QByteArray *data, bool ended)>;
    static constexpr quint32 most = 8 * 1024 * 1024;

    // On a thread of its own, until end() or the connection does.
    void run(int fd);
    // False when there is no connection to ask over.
    bool read(const QString &path, qint64 size, quint64 changed, qint64 from, quint32 count, Done done);
    // All that wasn't answered is told so before this returns.
    void end();

private:
    struct Asked {
        QByteArray question;
        quint32 count;
        Done done;
    };
    std::mutex m_lock;
    std::condition_variable m_change;
    std::deque<Asked> m_asked;
    int m_fd = -1;
    bool m_running = false, m_ended = false, m_finished = false;
};

// Files dragged out of Windows: a u32 drag number, then for each a byte (F, D
// or E, the end), and for F and D a u16-long path (UTF-8, with /), an i64 size,
// an i64 time changed (s) and the bytes. They go into `into`/<number>. Back: a
// byte 2 for each started 256 KB of a file, then 1 when all is written, or 0.
// Windows waits for those 2s: with nothing going back, Podman's network
// (passt) stops for 5 s each time Linux' end is full for a moment.
void receiveFiles(int fd, const QString &into);

// Reads exactly `size` bytes; false at the end or on an error.
bool readAll(int fd, void *to, size_t size);

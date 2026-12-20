// Files over the fast lane (lane.h), read and written by lsw's own two ends,
// so nothing waits for an answer to each block. `fd` is one end of a socket
// pair the lane carries; each function runs on a thread of its own and closes it.
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <mutex>

// Files dropped on Windows: it may read these and what is in them, nothing
// else: links in a folder to other folders, or out of it, are left out. It asks with a u32 number and a u64 offset, and gets an i64 size (-1:
// can't) and that many bytes. Number 0xffffffff is the list: a line each, F
// or D, size, time changed (s), path, with tabs between; line n is number n.
class LentFiles
{
public:
    static constexpr quint32 listNumber = 0xffffffff;
    static constexpr int most = 20000;

    // Each one's name in Windows, and where it is.
    using Files = QList<std::pair<QString, QString>>;
    explicit LentFiles(const Files &files) : m_files(files) {}
    void serve(int fd);
    // Empty when there are more than `most`.
    QByteArray list();
    // A name Windows takes: its forbidden characters become _.
    static QString windowsName(QString name);

private:
    QString path(quint32 number);

    const Files m_files;
    std::mutex m_lock;
    QByteArray m_list;
    QList<QString> m_paths;
};

// Files dragged out of Windows: a u32 drag number, then for each a byte (F, D
// or E, the end), and for F and D a u16-long path (UTF-8, with /), an i64 size,
// an i64 time changed (s) and the bytes. They go into `into`/<number>. Back: a
// byte 2 for each started 256 KB of a file, then 1 when all is written, or 0.
// Windows waits for those 2s: with nothing going back, Podman's network
// (passt) stops for 5 s each time Linux' end is full for a moment.
void receiveFiles(int fd, const QString &into);

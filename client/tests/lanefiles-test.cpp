#include "lanefiles.h"

#include <QDir>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>

#include <thread>

#include <sys/socket.h>
#include <unistd.h>

// Files between Windows and Linux over the fast lane, Linux's end of it.
class LaneFilesTest : public QObject
{
    Q_OBJECT

private:
    static void write(const QString &path, const QByteArray &what)
    {
        QDir().mkpath(QFileInfo(path).path());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(what);
    }
    static QByteArray read(const QString &path)
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("none");
    }
    static QByteArray ask(int fd, quint32 number, qint64 from, qint64 &size)
    {
        char out[12];
        qToLittleEndian(number, out);
        qToLittleEndian(from, out + 4);
        send(fd, out, sizeof(out), 0);
        size = -2;
        recv(fd, &size, sizeof(size), MSG_WAITALL);
        QByteArray in(std::max<qint64>(size, 0), '\0');
        if (size > 0) {
            recv(fd, in.data(), size_t(size), MSG_WAITALL);
        }
        return in;
    }
    static QByteArray entry(char kind, const QByteArray &path, const QByteArray &what = {})
    {
        const quint16 length = qToLittleEndian(quint16(path.size()));
        const qint64 about[2] = {qToLittleEndian(qint64(what.size())), qToLittleEndian(qint64(1700000000))};
        return QByteArray(1, kind) + QByteArray(reinterpret_cast<const char *>(&length), 2) + path + QByteArray(reinterpret_cast<const char *>(about), 16) + what;
    }
    static inline int steps = 0;
    // What lsw answers, for a drag numbered 7.
    static int receive(const QString &into, const QByteArray &entries)
    {
        int pair[2];
        socketpair(AF_UNIX, SOCK_STREAM, 0, pair);
        std::thread there(receiveFiles, pair[1], into);
        const quint32 number = qToLittleEndian(7u);
        send(pair[0], &number, 4, 0);
        send(pair[0], entries.constData(), size_t(entries.size()), MSG_NOSIGNAL);
        shutdown(pair[0], SHUT_WR);
        char answer = 9;
        steps = -1;
        do {
            ++steps;
            recv(pair[0], &answer, 1, MSG_WAITALL);
        } while (answer == 2);
        there.join();
        close(pair[0]);
        return answer;
    }

private Q_SLOTS:
    void windowsReadsWhatWasDropped()
    {
        QTemporaryDir dir;
        write(dir.filePath("a/one.txt"), "first");
        write(dir.filePath("b/one.txt"), "second");
        write(dir.filePath("tree/in: side/x.bin"), QByteArray(3000000, 'x'));
        LentFiles lent({{"one.txt", dir.filePath("a/one.txt")}, {"one.txt", dir.filePath("b/one.txt")}, {"tree", dir.filePath("tree")}});
        int pair[2];
        socketpair(AF_UNIX, SOCK_STREAM, 0, pair);
        std::thread there([&] { lent.serve(pair[1]); });
        qint64 size = 0;
        const QList<QByteArray> lines = ask(pair[0], LentFiles::listNumber, 0, size).split('\n');
        QCOMPARE(lines.size(), 6);  // The last is empty.
        QVERIFY(lines[0].startsWith("F\t5\t") && lines[0].endsWith("\tone.txt"));
        QVERIFY(lines[1].startsWith("F\t6\t") && lines[1].endsWith("\t2 one.txt"));
        QVERIFY(lines[2].startsWith("D\t0\t") && lines[2].endsWith("\ttree"));
        QVERIFY(lines[3].startsWith("D\t0\t") && lines[3].endsWith("\ttree\\in_ side"));
        QVERIFY(lines[4].startsWith("F\t3000000\t") && lines[4].endsWith("\ttree\\in_ side\\x.bin"));
        QCOMPARE(ask(pair[0], 1, 0, size), "second");
        QCOMPARE(ask(pair[0], 0, 3, size), "st");
        QCOMPARE(ask(pair[0], 4, 0, size), QByteArray(3000000, 'x'));
        // Not a file, and no such number.
        ask(pair[0], 2, 0, size);
        QCOMPARE(size, -1);
        ask(pair[0], 5, 0, size);
        QCOMPARE(size, -1);
        ask(pair[0], 0, 99, size);
        QCOMPARE(size, -1);
        close(pair[0]);
        there.join();
    }

    void linksOutOfTheFolderStayHere()
    {
        QTemporaryDir dir;
        write(dir.filePath("secret/key"), "private");
        write(dir.filePath("tree/a"), "open");
        write(dir.filePath("tree-2/b"), "beside");
        QVERIFY(QFile::link(dir.filePath("secret/key"), dir.filePath("tree/key")));
        QVERIFY(QFile::link(dir.filePath("secret"), dir.filePath("tree/folder")));
        QVERIFY(QFile::link(dir.filePath("tree-2/b"), dir.filePath("tree/near")));
        QVERIFY(QFile::link(dir.filePath("tree/a"), dir.filePath("tree/inside")));
        QVERIFY(QFile::link("/", dir.filePath("tree/everything")) && QFile::link(dir.filePath("tree"), dir.filePath("tree/loop")));
        LentFiles lent({{"tree", dir.filePath("tree")}});
        const QByteArray list = lent.list();
        QCOMPARE(list.count('\n'), 3);
        QVERIFY(list.contains("\ttree\n") && list.contains("\ttree\\a\n") && list.contains("\ttree\\inside\n"));
        // A link put in a listed file's place.
        QVERIFY(QFile::remove(dir.filePath("tree/a")) && QFile::link(dir.filePath("secret/key"), dir.filePath("tree/a")));
        int pair[2];
        socketpair(AF_UNIX, SOCK_STREAM, 0, pair);
        std::thread there([&] { lent.serve(pair[1]); });
        for (quint32 number = 1; number < 3; ++number) {
            qint64 size = 0;
            ask(pair[0], number, 0, size);
            QCOMPARE(size, -1);
        }
        close(pair[0]);
        there.join();
    }

    void tooManyIsNoList()
    {
        QTemporaryDir dir;
        QVERIFY(QDir().mkpath(dir.filePath("tree")));
        for (int i = 0; i <= LentFiles::most; ++i) {
            QVERIFY(QFile::link("/nowhere", dir.filePath("tree/%1").arg(i)));
        }
        QVERIFY(LentFiles({{"tree", dir.filePath("tree")}}).list().isEmpty());
    }

    void aListMadeAnewHasNewFiles()
    {
        QTemporaryDir dir;
        write(dir.filePath("tree/a"), "1");
        LentFiles lent({{"tree", dir.filePath("tree")}});
        QCOMPARE(lent.list().count('\n'), 2);
        write(dir.filePath("tree/b"), "2");
        QCOMPARE(lent.list().count('\n'), 2);
        QCOMPARE(lent.list(true).count('\n'), 3);
    }

    void onlyACopyUnderWayMayBeFinished()
    {
        QTemporaryDir dir;
        write(dir.filePath("a"), "first");
        for (const bool reading : {true, false}) {
            LentFiles lent({{"a", dir.filePath("a")}});
            int pair[2];
            socketpair(AF_UNIX, SOCK_STREAM, 0, pair);
            std::thread there([&] { lent.serve(pair[1]); });
            qint64 size = 0;
            ask(pair[0], LentFiles::listNumber, 0, size);
            QVERIFY(size > 0);
            if (reading) {
                ask(pair[0], 0, 0, size);
            }
            lent.replaced();
            const QByteArray got = ask(pair[0], 0, 0, size);
            QCOMPARE(size, reading ? 5 : -1);
            // The list is nobody's any more, old or new.
            qint64 none = 0;
            ask(pair[0], LentFiles::listNumber, 0, none);
            QCOMPARE(none, -1);
            ask(pair[0], LentFiles::listNumber, 1, none);
            QCOMPARE(none, -1);
            QCOMPARE(got, reading ? QByteArray("first") : QByteArray());
            close(pair[0]);
            there.join();
        }
    }

    void aLinkPutInItsPlaceIsNotFollowed()
    {
        QTemporaryDir dir;
        write(dir.filePath("tree/a"), "open");
        write(dir.filePath("secret/key"), "private");
        LentFiles lent({{"tree", dir.filePath("tree")}});
        QCOMPARE(lent.list().count('\n'), 2);
        QVERIFY(QDir(dir.path()).rename("tree", "old") && QFile::link(dir.filePath("secret"), dir.filePath("tree")));
        QVERIFY(lent.list(true).isEmpty());
    }

    void copiedFilesAreAskedForInOrder()
    {
        CopiedFiles copied;
        const auto never = [](const QByteArray *, bool) { QFAIL("answered without a connection"); };
        QVERIFY(!copied.read("a", 5, 7, 0, 5, never));  // Nobody there yet.
        int pair[2];
        socketpair(AF_UNIX, SOCK_STREAM, 0, pair);
        std::thread there([&] { copied.run(pair[1]); });
        std::mutex lock;
        QStringList got;
        const auto note = [&](const QByteArray *data, bool ended) {
            std::lock_guard guard(lock);
            got.append(data ? QString::fromUtf8(*data) : ended ? "ended" : "not here");
        };
        const auto count = [&] { std::lock_guard guard(lock); return got.size(); };
        // Not QTRY_VERIFY, which asks again once it was true.
        while (!copied.read("d\\a", 5, 7, 2, 3, note)) {
            QTest::qWait(1);
        }
        QVERIFY(copied.read("gone", 5, 7, 0, 3, note));
        QVERIFY(!copied.read("a", 5, 7, 0, CopiedFiles::most + 1, note));
        char asked[2 + 3 + 28 + 2 + 4 + 28];
        QCOMPARE(recv(pair[0], asked, sizeof(asked), MSG_WAITALL), ssize_t(sizeof(asked)));
        QCOMPARE(qFromLittleEndian<quint16>(asked), quint16(3));
        QCOMPARE(QByteArray(asked + 2, 3), QByteArray("d\\a"));
        QCOMPARE(qFromLittleEndian<qint64>(asked + 5), 5);
        QCOMPARE(qFromLittleEndian<quint64>(asked + 13), 7u);
        QCOMPARE(qFromLittleEndian<qint64>(asked + 21), 2);
        QCOMPARE(qFromLittleEndian<quint32>(asked + 29), 3u);
        const qint64 three = qToLittleEndian(qint64(3)), none = qToLittleEndian(qint64(-1));
        QCOMPARE(send(pair[0], &three, 8, 0), 8);
        QCOMPARE(send(pair[0], "llo", 3, 0), 3);
        QCOMPARE(send(pair[0], &none, 8, 0), 8);
        QTRY_COMPARE(count(), 2);
        // A second connection is turned away, and end() still waits for the first.
        int second[2];
        socketpair(AF_UNIX, SOCK_STREAM, 0, second);
        copied.run(second[1]);
        char nothing = 0;
        QCOMPARE(recv(second[0], &nothing, 1, 0), 0);
        close(second[0]);
        QVERIFY(copied.read("a", 5, 7, 0, 5, note));
        copied.end();
        there.join();
        QCOMPARE(got, QStringList({"llo", "not here", "ended"}));
        QVERIFY(!copied.read("a", 5, 7, 0, 5, never));
        close(pair[0]);
    }

    void aDragOutArrivesWhole()
    {
        QTemporaryDir dir;
        QCOMPARE(receive(dir.path(), entry('F', "a.txt", "hello") + entry('D', "sub") + entry('F', "sub/ü.bin", QByteArray(2500000, 'y')) + 'E'), 1);
        QCOMPARE(steps, 11);  // 5 bytes, and 2.5 MB.
        QCOMPARE(read(dir.filePath("7/a.txt")), "hello");
        QCOMPARE(read(dir.filePath("7/sub/ü.bin")), QByteArray(2500000, 'y'));
        QCOMPARE(QFileInfo(dir.filePath("7/a.txt")).lastModified().toSecsSinceEpoch(), 1700000000);
        // Cut off.
        QCOMPARE(receive(dir.path(), entry('F', "b.txt", "hello")), 0);
        QCOMPARE(receive(dir.path(), entry('F', "c.txt", "hello").chopped(2)), 0);
    }

    void nothingIsWrittenElsewhere()
    {
        QTemporaryDir dir;
        for (const QByteArray &path : {QByteArray("../x"), QByteArray("/tmp/lsw-x"), QByteArray("a/../../x"), QByteArray(""), QByteArray("a//x"), QByteArray("x\0y", 3)}) {
            QCOMPARE(receive(dir.path(), entry('F', path, "no") + 'E'), 0);
            QCOMPARE(receive(dir.path(), entry('D', path) + 'E'), 0);
        }
        QVERIFY(QFile::link(dir.filePath("outside"), dir.filePath("7/link")));
        QCOMPARE(receive(dir.path(), entry('F', "link", "no") + 'E'), 0);
        QVERIFY(!QFile::exists(dir.filePath("outside")) && !QFile::exists(dir.filePath("x")) && !QFile::exists("/tmp/lsw-x"));
    }

    void namesWindowsTakes()
    {
        QCOMPARE(LentFiles::windowsName("a:b?.txt"), "a_b_.txt");
        QCOMPARE(LentFiles::windowsName("end."), "end_");
        QCOMPARE(LentFiles::windowsName("line\nbreak\t"), "line_break_");
        QCOMPARE(LentFiles::windowsName("Grüße (1).pdf"), "Grüße (1).pdf");
    }
};

QTEST_GUILESS_MAIN(LaneFilesTest)
#include "lanefiles-test.moc"

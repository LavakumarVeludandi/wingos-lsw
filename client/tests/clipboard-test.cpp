// The list of copied files as Windows gets it; needs no display or Windows.
#include "clipboard.h"

#include <QDir>
#include <QTemporaryDir>
#include <QTest>

#include <freerdp/channels/cliprdr.h>
#include <winpr/shell.h>

class ClipboardTest : public QObject
{
    Q_OBJECT

    static void write(const QString &path, const QByteArray &data)
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(data);
    }

    struct Entry
    {
        quint64 size = 0;
        bool folder = false;
    };

    static QMap<QString, Entry> listed(const QByteArray &packed)
    {
        QMap<QString, Entry> out;
        FILEDESCRIPTORW *files = nullptr;
        UINT32 count = 0;
        if (cliprdr_parse_file_list(reinterpret_cast<const BYTE *>(packed.constData()), UINT32(packed.size()), &files, &count) == 0) {
            for (UINT32 i = 0; i < count; ++i) {
                out.insert(QString::fromUtf16(reinterpret_cast<const char16_t *>(files[i].cFileName)),
                           {(quint64(files[i].nFileSizeHigh) << 32) | files[i].nFileSizeLow, (files[i].dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0});
            }
        }
        free(files);
        return out;
    }

private Q_SLOTS:
    void namesSizesAndFolders()
    {
        QTemporaryDir dir;
        const QString plain = dir.filePath(QStringLiteral("a b+c 100% é.txt"));
        write(plain, "12345");
        QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("folder/inner")));
        write(dir.filePath(QStringLiteral("folder/inner/deep.bin")), QByteArray(1000, 'x'));
        const QByteArray uris = Clipboard::localUriList({QUrl::fromLocalFile(plain), QUrl::fromLocalFile(dir.filePath(QStringLiteral("folder")))});
        const auto files = listed(Clipboard::toWindowsFiles(uris, CB_STREAM_FILECLIP_ENABLED | CB_HUGE_FILE_SUPPORT_ENABLED));
        QCOMPARE(files.keys(), (QStringList{QStringLiteral("a b+c 100% é.txt"), QStringLiteral("folder"), QStringLiteral("folder\\inner"),
                                            QStringLiteral("folder\\inner\\deep.bin")}));
        QCOMPARE(files.value(QStringLiteral("a b+c 100% é.txt")).size, 5u);
        QCOMPARE(files.value(QStringLiteral("folder\\inner\\deep.bin")).size, 1000u);
        QVERIFY(files.value(QStringLiteral("folder")).folder);
    }

    void readingEndsWithTheOffer()
    {
        const qint64 now = 1'000'000;
        QVERIFY(Clipboard::mayRead(3, 3, 0, now));
        // Replaced: never read from, in the middle of a copy, long done.
        QVERIFY(!Clipboard::mayRead(3, 4, 0, now));
        QVERIFY(Clipboard::mayRead(3, 4, now - 500, now));
        QVERIFY(!Clipboard::mayRead(3, 4, now - 60'000, now));
    }

    void onlyLocalFiles()
    {
        QVERIFY(Clipboard::localUriList({QUrl(QStringLiteral("https://example.org/x")), QUrl(QStringLiteral("smb://nas/x")),
                                         QUrl(QStringLiteral("file://otherhost/etc/passwd"))}).isEmpty());
        QVERIFY(Clipboard::toWindowsFiles(QByteArray(), 0).isEmpty());
        QVERIFY(Clipboard::toWindowsFiles("file:///no/such/file\r\n", 0).isEmpty());
    }
};

QTEST_GUILESS_MAIN(ClipboardTest)
#include "clipboard-test.moc"

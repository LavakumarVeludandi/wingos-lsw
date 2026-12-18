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
        const qint64 now = 100'000'000;
        QVERIFY(Clipboard::mayRead(3, 3, 0, 0, now));
        // Replaced: never read from, in the middle of a copy, long done.
        QVERIFY(!Clipboard::mayRead(3, 4, 0, now - 500, now));
        QVERIFY(Clipboard::mayRead(3, 4, now - 500, now - 60'000, now));
        QVERIFY(!Clipboard::mayRead(3, 4, now - 60'000, now - 60'000, now));
        // Reading on and on does not keep it open.
        QVERIFY(!Clipboard::mayRead(3, 4, now - 500, now - 16 * 60'000, now));
    }

    void formattedText()
    {
        auto part = [](const QByteArray &d, const char *from, const char *to) {
            auto n = [&](const char *name) { return d.mid(d.indexOf(name) + qstrlen(name), 10).toLongLong(); };
            return d.mid(n(from), n(to) - n(from));
        };
        // A piece of a page; lengths are in bytes, not letters.
        const QByteArray piece = Clipboard::toWindowsHtml(QStringLiteral("<b>é€</b> x"));
        QCOMPARE(part(piece, "StartFragment:", "EndFragment:"), QByteArray("<b>é€</b> x"));
        QVERIFY(part(piece, "StartHTML:", "EndHTML:").startsWith("<html>"));
        QVERIFY(part(piece, "StartHTML:", "EndHTML:").endsWith("</html>"));
        // A whole page keeps its styles.
        const QByteArray page = Clipboard::toWindowsHtml(QStringLiteral("<HTML><head><style>b{color:red}</style></head><BODY class=x><b>é</b></BODY></HTML>"));
        QCOMPARE(part(page, "StartFragment:", "EndFragment:"), QByteArray("<b>é</b>"));
        QVERIFY(part(page, "StartHTML:", "EndHTML:").contains("color:red"));
        QVERIFY(Clipboard::fromWindowsHtml(page).contains(QStringLiteral("color:red")));
        QVERIFY(Clipboard::fromWindowsHtml(piece).contains(QStringLiteral("<b>é€</b> x")));
        QVERIFY(Clipboard::toWindowsHtml(QString()).isEmpty());
        // No page given, only the part.
        const QByteArray noPage("Version:0.9\r\nStartHTML:-1\r\nEndHTML:-1\r\nStartFragment:0000000089\r\nEndFragment:0000000097\r\n<i>a</i>");
        QCOMPARE(noPage.indexOf("<i>"), 89);
        QVERIFY(Clipboard::fromWindowsHtml(noPage).endsWith(QStringLiteral("<i>a</i>")));
        // An 8-bit code page instead of UTF-8 (.NET Framework writes that).
        const QByteArray latin("Version:0.9\r\nStartHTML:-1\r\nEndHTML:-1\r\nStartFragment:0000000089\r\nEndFragment:0000000100\r\n<i>caf\xe9</i>");
        QVERIFY(Clipboard::fromWindowsHtml(latin).endsWith(QStringLiteral("<i>café</i>")));
        // Nonsense numbers and data.
        for (const char *bad : {"", "hello", "<b>x</b>", "StartHTML:5\r\nEndHTML:99999\r\n<b>", "StartHTML:20\r\nEndHTML:3\r\n<b>", "StartHTML:-9\r\nEndHTML:9\r\n<b>",
                                "StartHTML:99999999999999999999\r\nEndHTML:9\r\n<b>", "StartHTML:"}) {
            QVERIFY2(Clipboard::fromWindowsHtml(bad).isEmpty(), bad);
        }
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

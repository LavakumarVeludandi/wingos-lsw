#include "../src/bridgeproto.h"

#include <QTest>

class BridgeTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void framesSplitAndJoined()
    {
        const QByteArray stream = bridgeproto::frame(1, "1") + bridgeproto::frame(7, QByteArray(5000, 'x')) + bridgeproto::frame(2, "");
        // Every way of cutting the stream in two gives the same frames.
        for (qsizetype cut : {qsizetype(0), qsizetype(1), qsizetype(3), qsizetype(5), qsizetype(6), qsizetype(2000), stream.size()}) {
            bridgeproto::Reader r;
            QList<QPair<quint8, QByteArray>> out;
            QVERIFY(r.add(stream.left(cut), out));
            QVERIFY(r.add(stream.mid(cut), out));
            QCOMPARE(out.size(), 3);
            QCOMPARE(out[0], qMakePair(quint8(1), QByteArray("1")));
            QCOMPARE(out[1].second.size(), 5000);
            QCOMPARE(out[2], qMakePair(quint8(2), QByteArray()));
        }
    }

    void textHashStopsAtZero()
    {
        const QByteArray a("h\0i\0\0\0junk", 10);
        const QByteArray b("h\0i\0", 4);
        QCOMPARE(bridgeproto::textHash(a), bridgeproto::textHash(b));
        QVERIFY(bridgeproto::textHash(b) != bridgeproto::textHash(QByteArray("h\0j\0", 4)));
        // FNV-1a's offset for nothing; the Windows side must give the same.
        QCOMPARE(bridgeproto::textHash(QByteArray()), 14695981039346656037ull);
        QCOMPARE(bridgeproto::textHash(QByteArray("a\0", 2)), 0x089be207b544f1e4ull);
        QCOMPARE(bridgeproto::hashOf(bridgeproto::withHash(0x0102030405060708ull, "x")), 0x0102030405060708ull);
    }

    void refusesNonsense()
    {
        bridgeproto::Reader r;
        QList<QPair<quint8, QByteArray>> out;
        QVERIFY(!r.add(QByteArray("\xff\xff\xff\xff\x01", 5), out));
        // Broken stays broken: what follows could start anywhere.
        QVERIFY(!r.add(bridgeproto::frame(1, "1"), out));
        QVERIFY(out.isEmpty());
        bridgeproto::Reader z;
        QVERIFY(!z.add(QByteArray(4, '\0'), out));
    }
};

QTEST_GUILESS_MAIN(BridgeTest)
#include "bridge-test.moc"

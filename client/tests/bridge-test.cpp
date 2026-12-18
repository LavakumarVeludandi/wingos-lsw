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

#include "edges.h"

#include <QTest>

// Where an app's window is resized from, and by which of its sides.
class EdgesTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void theStripsGoAllTheWayRound()
    {
        const QSize window(800, 600);
        QRegion all;
        for (const Qt::Edge side : {Qt::TopEdge, Qt::BottomEdge, Qt::LeftEdge, Qt::RightEdge}) {
            const QRect strip = EdgeStrip::place(side, window);
            QVERIFY(!all.intersects(strip));
            all += strip;
        }
        const int w = EdgeStrip::wide;
        QCOMPARE(all, QRegion(QRect(-w, -w, 800 + 2 * w, 600 + 2 * w)) - QRect(0, 0, 800, 600));
    }

    void cornersMoveTwoSides()
    {
        const QSize window(800, 600);
        QCOMPARE(EdgeStrip::edgesAt(Qt::RightEdge, {803, 300}, window), Qt::Edges(Qt::RightEdge));
        QCOMPARE(EdgeStrip::edgesAt(Qt::TopEdge, {400, -3}, window), Qt::Edges(Qt::TopEdge));
        // The same corner, from either of its strips.
        QCOMPARE(EdgeStrip::edgesAt(Qt::RightEdge, {803, 595}, window), Qt::RightEdge | Qt::BottomEdge);
        QCOMPARE(EdgeStrip::edgesAt(Qt::BottomEdge, {795, 603}, window), Qt::RightEdge | Qt::BottomEdge);
        QCOMPARE(EdgeStrip::edgesAt(Qt::TopEdge, {-5, -5}, window), Qt::LeftEdge | Qt::TopEdge);
    }

    void thePointerShowsTheWay()
    {
        QCOMPARE(EdgeStrip::cursorFor(Qt::LeftEdge), Qt::SizeHorCursor);
        QCOMPARE(EdgeStrip::cursorFor(Qt::BottomEdge), Qt::SizeVerCursor);
        QCOMPARE(EdgeStrip::cursorFor(Qt::TopEdge | Qt::LeftEdge), Qt::SizeFDiagCursor);
        QCOMPARE(EdgeStrip::cursorFor(Qt::TopEdge | Qt::RightEdge), Qt::SizeBDiagCursor);
    }
};

QTEST_GUILESS_MAIN(EdgesTest)
#include "edges-test.moc"

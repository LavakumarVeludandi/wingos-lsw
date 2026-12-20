#include "bridgeproto.h"
#include "pointer.h"

#include <QPixmap>
#include <QTest>

// The pointer over Windows' apps: this desktop's own for a standard one, and
// an app's own picture at the right size.
class PointerTest : public QObject
{
    Q_OBJECT

private:
    static QImage picture(int side, QColor colour = Qt::red)
    {
        QImage i(side, side, QImage::Format_ARGB32);
        i.fill(colour);
        return i;
    }
    static QByteArray says(const QByteArray &asked, int shape) { return asked + char(shape); }

private Q_SLOTS:
    void aPictureHasAWholeScale_data()
    {
        QTest::addColumn<int>("side");
        QTest::addColumn<double>("scale");
        QTest::addColumn<int>("whole");
        QTest::addColumn<int>("logical");
        QTest::newRow("100%") << 32 << 1.0 << 1 << 32;
        QTest::newRow("125%") << 40 << 1.25 << 2 << 32;
        QTest::newRow("150%") << 48 << 1.5 << 2 << 32;
        QTest::newRow("200%") << 64 << 2.0 << 2 << 32;
        QTest::newRow("225%") << 72 << 2.25 << 3 << 32;
        QTest::newRow("below 100%") << 32 << 0.8 << 1 << 40;
    }
    void aPictureHasAWholeScale()
    {
        QFETCH(int, side);
        QFETCH(double, scale);
        QFETCH(int, whole);
        QFETCH(int, logical);
        WindowsPointer p;
        p.setImage(picture(side), QPoint(side / 2, side / 2), scale);
        const QCursor c = p.cursor();
        QCOMPARE(c.shape(), Qt::BitmapCursor);
        QCOMPARE(c.pixmap().devicePixelRatio(), double(whole));
        QCOMPARE(c.pixmap().width(), logical * whole);
        QCOMPARE(c.hotSpot(), QPoint(logical / 2, logical / 2));
    }

    void aStandardOneIsThisDesktops()
    {
        WindowsPointer p;
        const QByteArray asked = p.setImage(picture(32), QPoint(), 1);
        QVERIFY(p.answer(says(asked, 2)));
        QCOMPARE(p.cursor().shape(), Qt::IBeamCursor);
        p.setImage(picture(32, Qt::blue), QPoint(), 1);
        QCOMPARE(p.cursor().shape(), Qt::BitmapCursor);
        // Known from before: right before the answer comes.
        p.setImage(picture(32), QPoint(), 1);
        QCOMPARE(p.cursor().shape(), Qt::IBeamCursor);
        p.hidden = true;
        QCOMPARE(p.cursor().shape(), Qt::BlankCursor);
    }

    void anAnswerAboutAnEarlierOneIsLeft()
    {
        WindowsPointer p;
        const QByteArray first = p.setImage(picture(32), QPoint(), 1);
        p.setImage(picture(32, Qt::blue), QPoint(), 1);
        QVERIFY(!p.answer(says(first, 2)));
        QCOMPARE(p.cursor().shape(), Qt::BitmapCursor);
        QVERIFY(!p.answer("abc"));
        QVERIFY(p.answer(says(bridgeproto::u32(p.asked), 200)));  // A number from a newer helper.
        QCOMPARE(p.cursor().shape(), Qt::BitmapCursor);
    }
};

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    PointerTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "pointer-test.moc"

#include "lanecipher.h"

#include <QTest>

#include <string>

class LaneTest : public QObject
{
    Q_OBJECT
    const std::string key = std::string(32, 'k');

    std::string sealed(LaneCipher &cipher, const std::string &text)
    {
        std::string frame = std::string(4, '\0') + text + std::string(16, '\0');
        return cipher.seal(frame.data(), uint32_t(text.size())) ? frame : std::string();
    }

private Q_SLOTS:
    void opensWhatWasSealed()
    {
        LaneCipher out(key.data(), true), in(key.data(), false);
        for (const std::string &text : {std::string("hello"), std::string(LaneCipher::most, 'x'), std::string()}) {
            std::string frame = sealed(out, text);
            QVERIFY(text.empty() || frame.find(text) == std::string::npos);
            QCOMPARE(LaneCipher::length(frame.data()), uint32_t(text.size()));
            QVERIFY(in.open(frame.data()));
            QCOMPARE(frame.substr(4, text.size()), text);
        }
    }

    void refusesWhatWasChanged()
    {
        for (const size_t at : {size_t(0), size_t(4), size_t(12)}) {  // The length, the data, the tag.
            LaneCipher out(key.data(), true), in(key.data(), false);
            std::string frame = sealed(out, "hello world") + "more than it needs";
            frame[at] = char(frame[at] ^ 1);
            QVERIFY(!in.open(frame.data()));
            std::string next = sealed(out, "next");
            QVERIFY(!in.open(next.data()));  // Nothing after it either.
        }
    }

    void refusesRepeatedLeftOutAndOtherKeys()
    {
        LaneCipher out(key.data(), true), in(key.data(), false), skips(key.data(), false), other(std::string(32, 'o').data(), false);
        const std::string first = sealed(out, "one"), second = sealed(out, "two");
        std::string a = first, b = first, c = second, d = first;
        QVERIFY(in.open(a.data()));
        QVERIFY(!in.open(b.data()));
        QVERIFY(!skips.open(c.data()));
        QVERIFY(!other.open(d.data()));
    }

    void refusesTooMuch()
    {
        LaneCipher in(key.data(), false);
        std::string frame(4 + 16, '\xff');
        QVERIFY(!in.open(frame.data()));
    }
};

QTEST_GUILESS_MAIN(LaneTest)
#include "lane-test.moc"

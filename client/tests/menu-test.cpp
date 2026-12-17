#include "../src/machinemenu.h"

#include <QTest>

class MenuTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void appsByName()
    {
        const QByteArray json = R"({"machines":{"pc":{"apps":[{"id":"z","name":"zip"},{"id":"w","name":"Word"},{"name":"no id"},{"id":"a"}]},"other":{"apps":[{"id":"x","name":"x"}]}}})";
        const auto apps = MachineMenu::apps(json, QStringLiteral("pc"));
        QCOMPARE(apps.size(), 3);
        QCOMPARE(apps[0].name, QStringLiteral("a"));
        QCOMPARE(apps[1].id, QStringLiteral("w"));
        QCOMPARE(apps[2].id, QStringLiteral("z"));
        QVERIFY(MachineMenu::apps("not json", QStringLiteral("pc")).isEmpty());
        QVERIFY(MachineMenu::apps(json, QStringLiteral("gone")).isEmpty());
    }

    void everyEntryHasItsOwnId()
    {
        const auto top = MachineMenu::entries(QStringLiteral("my_pc"), {{QStringLiteral("a"), QStringLiteral("A"), true, 1}, {QStringLiteral("b"), QStringLiteral("B"), false, 0}});
        QSet<int> ids;
        int count = 0;
        for (const MenuNode &n : top) {
            ids << n.id;
            ++count;
            for (const MenuNode &c : n.children) {
                ids << c.id;
                ++count;
            }
        }
        QCOMPARE(ids.size(), count);
        QCOMPARE(top[0].properties.value(QStringLiteral("label")).toString(), QStringLiteral("my__pc"));
        // Pinned first, then all of them.
        QCOMPARE(top[1].id, MachineMenu::firstApp + 2);
        QCOMPARE(top[2].children.size(), 2);
        // No apps, no empty list.
        for (const MenuNode &n : MachineMenu::entries(QStringLiteral("pc"), {})) {
            QVERIFY(n.children.isEmpty() && !n.properties.contains(QStringLiteral("children-display")));
        }
    }
};

QTEST_GUILESS_MAIN(MenuTest)
#include "menu-test.moc"

#include "../src/machinemenu.h"

#include <QTest>

class MenuTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void pinnedThenLastUsed()
    {
        const QByteArray json = R"({"machines":{"pc":{"apps":[{"id":"never","name":"Never"},{"id":"old","name":"Old","last_used":5},{"id":"new","name":"New","last_used":9},
            {"id":"z","name":"zip","pinned":true},{"id":"w","name":"Word","pinned":true,"last_used":1},{"name":"no id","pinned":true}]},"other":{"apps":[{"id":"x","pinned":true}]}}})";
        QStringList ids;
        for (const auto &app : MachineMenu::apps(json, QStringLiteral("pc"))) {
            ids << app.id;
        }
        QCOMPARE(ids, QStringList({"w", "z", "new", "old"}));
        QVERIFY(MachineMenu::apps("not json", QStringLiteral("pc")).isEmpty());
        QVERIFY(MachineMenu::apps(json, QStringLiteral("gone")).isEmpty());
    }

    void staysShort()
    {
        QByteArray list;
        for (int i = 0; i < 100; ++i) {
            list += (i ? "," : "") + QByteArray(R"({"pinned":true,"id":"a)") + QByteArray::number(i) + "\"}";
        }
        const auto apps = MachineMenu::apps("{\"machines\":{\"pc\":{\"apps\":[" + list + "]}}}", QStringLiteral("pc"));
        QCOMPARE(apps.size(), MachineMenu::mostApps);
    }

    void everyEntryHasItsOwnId()
    {
        const auto top = MachineMenu::entries(QStringLiteral("my_pc"), {{QStringLiteral("a"), QStringLiteral("A"), {}, true, 0, 1}, {QStringLiteral("b"), QStringLiteral("B"), {}, false, 3, 0}});
        QSet<int> ids;
        for (const MenuNode &n : top) {
            ids << n.id;
            QVERIFY(n.children.isEmpty());
        }
        QCOMPARE(ids.size(), top.size());
        QCOMPARE(top[0].properties.value(QStringLiteral("label")).toString(), QStringLiteral("my__pc"));
        QCOMPARE(top[2].id, MachineMenu::firstApp + 1);
        // No apps: no second line right under the first.
        QCOMPARE(MachineMenu::entries(QStringLiteral("pc"), {}).size(), top.size() - 3);
    }
};

QTEST_GUILESS_MAIN(MenuTest)
#include "menu-test.moc"

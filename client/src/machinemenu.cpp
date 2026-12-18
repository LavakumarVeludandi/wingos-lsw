#include "machinemenu.h"
#include "client.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>

#include <algorithm>

namespace
{
constexpr int titleId = 1;
constexpr int allAppsId = 2;
constexpr int lswId = 3;
constexpr int disconnectId = 4;
constexpr int desktopId = 5;
constexpr int separatorId = 10;
// The menu travels over D-Bus whole.
constexpr qsizetype maxApps = 1000;

MenuNode item(int id, QString label, bool enabled = true)
{
    // An underscore marks the key that picks an entry.
    label.replace(u'_', QStringLiteral("__"));
    return {id, {{QStringLiteral("label"), label}, {QStringLiteral("enabled"), enabled}, {QStringLiteral("visible"), true}}, {}};
}

MenuNode separator(int n)
{
    return {separatorId + n, {{QStringLiteral("type"), QStringLiteral("separator")}, {QStringLiteral("visible"), true}}, {}};
}
}

MachineMenu::MachineMenu(Client *client, const QString &machine, const QString &command, QObject *parent)
    : QObject(parent)
    , m_client(client)
    , m_machine(machine)
    , m_command(command)
    , m_item(QStringLiteral("lsw"))
{
    m_item.setTip(QStringLiteral("Windows apps: %1").arg(machine));
    m_item.setIconName(QStringLiteral("org.wingos.lsw.App"));
    refresh();
    m_item.menuObject().setEntries(entries(m_machine, m_apps));
    // Apps added while it was closed are there when it opens.
    m_item.menuObject().beforeShown = [this] {
        if (!refresh()) {
            return false;
        }
        m_item.menuObject().setEntries(entries(m_machine, m_apps));
        return true;
    };
    connect(&m_item.menuObject(), &TrayMenu::clicked, this, &MachineMenu::clicked);
    connect(&m_item, &TrayItem::open, this, &MachineMenu::openLsw);
    connect(client, &Client::connected, this, [this] { m_item.show(); });
}

QList<MachineMenu::App> MachineMenu::apps(const QByteArray &json, const QString &machine)
{
    const QJsonArray list = QJsonDocument::fromJson(json).object().value(QStringLiteral("machines")).toObject().value(machine).toObject().value(QStringLiteral("apps")).toArray();
    QList<App> out;
    for (const QJsonValue &value : list) {
        const QJsonObject app = value.toObject();
        const QString id = app.value(QStringLiteral("id")).toString();
        if (!id.isEmpty() && out.size() < maxApps) {
            out.append({id, app.value(QStringLiteral("name")).toString(id), false, int(out.size())});
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const App &a, const App &b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    return out;
}

QList<MenuNode> MachineMenu::entries(const QString &machine, const QList<App> &apps)
{
    QList<MenuNode> top{item(titleId, machine, false)};
    MenuNode all = item(allAppsId, QStringLiteral("All apps"));
    all.properties.insert(QStringLiteral("children-display"), QStringLiteral("submenu"));
    for (const App &app : apps) {
        const int id = firstApp + 2 * app.number;
        if (app.pinned) {
            top.append(item(id, app.name));
        }
        // One entry, one id: an app at the top is in the list under another.
        all.children.append(item(id + 1, app.name));
    }
    if (!apps.isEmpty()) {
        top.append(all);
    }
    top << separator(0) << item(desktopId, QStringLiteral("Whole Windows Desktop")) << item(lswId, QStringLiteral("Machines and apps…"))
        << item(disconnectId, QStringLiteral("Disconnect"));
    return top;
}

bool MachineMenu::refresh()
{
    QFile file(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/lsw/machines.json"));
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    QList<App> now = apps(file.readAll(), m_machine);
    // The ones in the app grid are the ones wanted at hand.
    const QString shortcuts = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/applications/lsw-%1-%2.desktop");
    for (App &app : now) {
        app.pinned = QFileInfo::exists(shortcuts.arg(m_machine, app.id));
        app.number = *m_numbers.tryEmplace(app.id, int(m_numbers.size())).iterator;
    }
    if (now == m_apps) {
        return false;
    }
    m_apps = now;
    return true;
}

void MachineMenu::clicked(int id)
{
    if (id == lswId) {
        openLsw();
    } else if (id == desktopId) {
        QProcess::startDetached(m_command, {QStringLiteral("desktop"), m_machine});
    } else if (id == disconnectId) {
        m_client->stop();
    } else if (id >= firstApp) {
        const QString app = m_numbers.key((id - firstApp) / 2);
        if (!app.isEmpty()) {
            QProcess::startDetached(m_command, {QStringLiteral("run"), QStringLiteral("-m"), m_machine, QStringLiteral("--app"), app});
        }
    }
}

void MachineMenu::openLsw()
{
    QProcess::startDetached(QFileInfo(m_command).path() + QStringLiteral("/lsw-app"), {});
}

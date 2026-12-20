#include "machinemenu.h"
#include "client.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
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
constexpr int settingsId = 3;
constexpr int disconnectId = 4;
constexpr int desktopId = 5;
constexpr int separatorId = 10;
// The menu travels over D-Bus whole, its pictures too.
constexpr qint64 largestIcon = 64 * 1024;

MenuNode item(int id, QString label, bool enabled = true)
{
    // An underscore marks the key that picks an entry.
    label.replace(u'_', QStringLiteral("__"));
    return {id, {{QStringLiteral("label"), label}, {QStringLiteral("enabled"), enabled}, {QStringLiteral("visible"), true}}, {}};
}

// A picture as menus take it: a PNG. Not every Qt reads SVG; GNOME does itself.
QByteArray picture(const QString &path)
{
    QFile file(path);
    if (path.isEmpty() || file.size() > largestIcon || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QByteArray data = file.readAll();
    if (const QImage image = data.startsWith("\x89PNG") ? QImage() : QImage::fromData(data); !image.isNull()) {
        QByteArray png;
        QBuffer buffer(&png);
        image.scaled(48, 48, Qt::KeepAspectRatio, Qt::SmoothTransformation).save(&buffer, "PNG");
        return png;
    }
    return data;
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
    m_item.menuObject().setEntries(entries(m_title, m_apps));
    // Apps added while it was closed are there when it opens.
    m_item.menuObject().beforeShown = [this] {
        if (!refresh()) {
            return false;
        }
        m_item.menuObject().setEntries(entries(m_title, m_apps));
        return true;
    };
    connect(&m_item.menuObject(), &TrayMenu::clicked, this, &MachineMenu::clicked);
    connect(&m_item, &TrayItem::open, this, [this] { openLsw(QStringLiteral("apps")); });
    connect(client, &Client::connected, this, [this] { m_item.show(); });
}

QList<MachineMenu::App> MachineMenu::apps(const QByteArray &json, const QString &machine)
{
    const QJsonArray list = QJsonDocument::fromJson(json).object().value(QStringLiteral("machines")).toObject().value(machine).toObject().value(QStringLiteral("apps")).toArray();
    QList<App> out;
    for (const QJsonValue &value : list) {
        const QJsonObject app = value.toObject();
        const QString id = app.value(QStringLiteral("id")).toString();
        const bool pinned = app.value(QStringLiteral("pinned")).toBool();
        const qint64 used = app.value(QStringLiteral("last_used")).toInteger();
        if (!id.isEmpty() && (pinned || used > 0)) {
            out.append({id, app.value(QStringLiteral("name")).toString(id), app.value(QStringLiteral("icon")).toString(), pinned, used, int(out.size())});
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const App &a, const App &b) {
        if (a.pinned != b.pinned) {
            return a.pinned;
        }
        return a.pinned ? a.name.compare(b.name, Qt::CaseInsensitive) < 0 : a.lastUsed > b.lastUsed;
    });
    return out.first(std::min(out.size(), mostApps));
}

QList<MenuNode> MachineMenu::entries(const QString &title, const QList<App> &apps)
{
    QList<MenuNode> top{item(titleId, title, false), separator(0)};
    for (const App &app : apps) {
        MenuNode node = item(firstApp + app.number, app.name);
        if (const QByteArray icon = picture(app.icon); !icon.isEmpty()) {
            node.properties.insert(QStringLiteral("icon-data"), icon);
        }
        top.append(node);
    }
    if (!apps.isEmpty()) {
        top.append(separator(1));
    }
    top << item(allAppsId, QStringLiteral("All Apps…")) << item(desktopId, QStringLiteral("Whole Windows Desktop"))
        << item(settingsId, QStringLiteral("Settings…")) << separator(2) << item(disconnectId, QStringLiteral("Disconnect"));
    return top;
}

bool MachineMenu::refresh()
{
    QFile file(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/lsw/machines.json"));
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray json = file.readAll();
    QList<App> now = apps(json, m_machine);
    for (App &app : now) {
        app.number = *m_numbers.tryEmplace(app.id, int(m_numbers.size())).iterator;
    }
    const QString label = QJsonDocument::fromJson(json).object().value(QStringLiteral("machines")).toObject().value(m_machine).toObject().value(QStringLiteral("label")).toString();
    const QString title = label.isEmpty() ? m_machine : label;
    if (now == m_apps && title == m_title) {
        return false;
    }
    m_apps = now;
    m_title = title;
    return true;
}

void MachineMenu::clicked(int id)
{
    if (id == allAppsId) {
        openLsw(QStringLiteral("apps"));
    } else if (id == settingsId) {
        openLsw(QStringLiteral("overview"));
    } else if (id == desktopId) {
        QProcess::startDetached(m_command, {QStringLiteral("desktop"), m_machine});
    } else if (id == disconnectId) {
        m_client->stop();
    } else if (id >= firstApp) {
        const QString app = m_numbers.key(id - firstApp);
        if (!app.isEmpty()) {
            QProcess::startDetached(m_command, {QStringLiteral("run"), QStringLiteral("-m"), m_machine, QStringLiteral("--app"), app});
        }
    }
}

void MachineMenu::openLsw(const QString &page)
{
    QProcess::startDetached(QFileInfo(m_command).path() + QStringLiteral("/lsw-app"), {m_machine, page});
}

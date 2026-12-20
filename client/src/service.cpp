#include "service.h"
#include "bridgeproto.h"
#include "client.h"
#include "rail.h"
#include "railwindow.h"

#include <QDBusConnection>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

#include <freerdp/rail.h>

Service::Service(Rail *rail, Client *client, QObject *parent)
    : QObject(parent)
    , m_rail(rail)
    , m_client(client)
{
    connect(rail, &Rail::windowShown, this, [this](quint32 id, const QString &title) { Q_EMIT WindowAdded(id, title); });
    connect(rail, &Rail::windowGone, this, [this](quint32 id) { Q_EMIT WindowRemoved(id); });
    connect(rail, &Rail::loadingVisible, this, [this](quint32 token, qint64 ms) { Q_EMIT LoadingShown(token, uint(ms)); });
    connect(rail, &Rail::closeStalled, this, [this](quint32 id, quint32 pid, const QString &program) { Q_EMIT CloseStalled(id, pid, program); });
    connect(rail, &Rail::loadingDetails, this, [this](quint32 token) { Q_EMIT DetailsRequested(token); });
    connect(rail, &Rail::loadingRetry, this, [this](quint32 token) { Q_EMIT RetryRequested(token); });
    connect(rail, &Rail::loadingFinished, this, [this](quint32 token, const QString &reason, quint32 id) { Q_EMIT LoadingFinished(token, reason, id); });
    connect(client, &Client::launchFailed, this, [this](quint16 result) { Q_EMIT LaunchFailed(result); });
    connect(client, &Client::connected, this, [this] {
        m_connected = true;
        Q_EMIT Connected();
    });
    connect(client, &Client::finished, this, [this](const QString &error, bool authFailed) {
        m_connected = false;
        Q_EMIT Disconnected(error, authFailed);
    });
}

bool Service::registerOnBus(const QString &machine)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        return false;
    }
    if (!bus.registerObject(QStringLiteral("/org/wingos/lsw/Client"), this, QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals)) {
        return false;
    }
    // One client for each machine, each with a name of its own (lsw's bus_name).
    // Without a machine there is one; a second leaves the name to the first.
    return bus.registerService(QStringLiteral("org.wingos.lsw.Client") + (machine.isEmpty() ? QString() : QStringLiteral(".m-") + machine));
}

uint Service::Prepare(const QString &appId, const QString &title, const QString &icon, const QString &program, uint delayMs)
{
    return m_rail->prepare(appId, title, icon, program, int(std::min(delayMs, 5000u)));
}

bool Service::Update(uint token, const QString &stage, const QString &reason, int percent, const QString &progress)
{
    return m_rail->update(token, stage, reason, std::clamp(percent, -1, 100), progress);
}

bool Service::Cancel(uint token)
{
    return m_rail->cancel(token, QStringLiteral("cancelled"));
}

bool Service::ForceQuit(const QString &appId)
{
    return m_rail->forceQuit(appId);
}

void Service::SetWindowApp(qulonglong windowId, const QString &appId)
{
    m_rail->setWindowApp(quint32(windowId), appId);
}

void Service::CloseWindow(qulonglong windowId)
{
    m_client->sysCommand(quint32(windowId), SC_CLOSE);
}

bool Service::Launch(const QString &program, const QString &arguments, const QString &workingDir)
{
    return m_connected && m_client->launch(program, arguments, workingDir);
}

void Service::Disconnect()
{
    m_client->stop();
}

QString Service::Status()
{
    QJsonArray windows;
    for (quint32 id : m_rail->windowIds()) {
        RailWindow *w = m_rail->window(id);
        windows.append(QJsonObject{{QStringLiteral("id"), qint64(id)}, {QStringLiteral("app"), w ? w->appId() : QString()},
                                   {QStringLiteral("visible"), w && w->isVisible()}});
    }
    for (quint32 id : m_rail->parkedIds()) {
        windows.append(QJsonObject{{QStringLiteral("id"), qint64(id)}, {QStringLiteral("visible"), false}, {QStringLiteral("parked"), true}});
    }
    return QString::fromUtf8(
        QJsonDocument(QJsonObject{{QStringLiteral("connected"), m_connected}, {QStringLiteral("windows"), windows}}).toJson(QJsonDocument::Compact));
}

bool Service::Restore(uint id)
{
    return m_rail->restore(id);
}

bool Service::RefreshDetails()
{
    return m_connected && m_client->bridge().send(bridgeproto::Details, "usage");
}

bool Service::FindApps()
{
    return m_connected && m_client->bridge().send(bridgeproto::AppsAgain, QByteArray());
}

QString Service::Placements()
{
    return QString::fromUtf8(QJsonDocument(Rail::placements()).toJson(QJsonDocument::Compact));
}

void Service::SavePlacement(const QString &appId, double x, double y)
{
    Rail::savePlacement(appId, QPoint(qRound(x), qRound(y)));
}

QString Service::TakePlacement(const QString &appId, double width, double height)
{
    return m_rail->takePlace(appId, qRound(width), qRound(height));
}

void Service::Placed(const QString &key, double x, double y)
{
    bool ok = false;
    const quint64 k = key.toULongLong(&ok);
    if (ok && k) {
        m_rail->placed(k, QPoint(qRound(x), qRound(y)));
    }
}

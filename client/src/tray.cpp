#include "tray.h"
#include "client.h"
#include "trayitem.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>

#include <freerdp/rail.h>

namespace
{
// More than anyone has; Windows decides how many it sends.
constexpr int maxItems = 64;
constexpr quint32 leftDown = 0x0201;
constexpr quint32 leftUp = 0x0202;
constexpr quint32 rightDown = 0x0204;
constexpr quint32 rightUp = 0x0205;
constexpr quint32 contextMenu = 0x007B;
const QString notifications = QStringLiteral("org.freedesktop.Notifications");
const QString notificationsPath = QStringLiteral("/org/freedesktop/Notifications");
}

Tray::Tray(Client *client, QObject *parent)
    : QObject(parent)
    , m_client(client)
{
    connect(client, &Client::trayOrder, this, &Tray::order);
    connect(client, &Client::trayRemoved, this, &Tray::removed);
    connect(client, &Client::connectionLost, this, &Tray::clear);
    connect(client, &Client::finished, this, &Tray::clear);
    QDBusConnection::sessionBus().connect(notifications, notificationsPath, notifications, QStringLiteral("ActionInvoked"), this,
                                          SLOT(notificationAction(uint, QString)));
}

Tray::~Tray()
{
    clear();
}

void Tray::order(const TrayOrder &o)
{
    const Key key(o.window, o.id);
    TrayItem *item = m_items.value(key);
    if (!item) {
        if (m_items.size() >= maxItems) {
            return;
        }
        item = new TrayItem(++m_serial, this);
        m_items.insert(key, item);
        connect(item, &TrayItem::open, this, [this, key, item] {
            m_client->trayEvent(key.first, key.second, leftDown);
            m_client->trayEvent(key.first, key.second, leftUp);
            // Newer apps wait for "selected" after the click itself.
            if (item->version >= 3) {
                m_client->trayEvent(key.first, key.second, NIN_SELECT);
            }
        });
        connect(item, &TrayItem::windowsMenu, this, [this, key, item] {
            m_client->trayEvent(key.first, key.second, rightDown);
            m_client->trayEvent(key.first, key.second, rightUp);
            if (item->version >= 3) {
                m_client->trayEvent(key.first, key.second, contextMenu);
            }
        });
    }
    if (o.version >= 0) {
        item->version = o.version;
    }
    if (o.hasTip) {
        item->setTip(o.tip);
    }
    if (!o.icon.isNull()) {
        item->setIcon(o.icon);
        item->show();
    }
    if (o.hasMessage) {
        notify(key, o);
    }
}

void Tray::removed(quint32 window, quint32 id)
{
    // Its message stays: apps often show one and take the icon away.
    delete m_items.take({window, id});
}

void Tray::clear()
{
    qDeleteAll(m_items);
    m_items.clear();
    m_notifications.clear();
}

void Tray::notify(const Key &key, const TrayOrder &o)
{
    const quint32 shown = m_notifications.value(key);
    if (o.messageTitle.isEmpty() && o.messageText.isEmpty()) {
        if (shown) {
            QDBusMessage close = QDBusMessage::createMethodCall(notifications, notificationsPath, notifications, QStringLiteral("CloseNotification"));
            close << shown;
            QDBusConnection::sessionBus().asyncCall(close);
            m_notifications.remove(key);
        }
        return;
    }
    const TrayItem *item = m_items.value(key);
    const QString app = item ? item->title() : QString();
    QDBusMessage call = QDBusMessage::createMethodCall(notifications, notificationsPath, notifications, QStringLiteral("Notify"));
    // A new message takes the place of the icon's last one, so a chatty app
    // cannot fill the screen. The body is markup; Windows' is plain text.
    call << (app.isEmpty() ? QStringLiteral("Windows") : app) << shown << QString() << (o.messageTitle.isEmpty() ? app : o.messageTitle)
         << o.messageText.toHtmlEscaped() << QStringList{QStringLiteral("default"), QStringLiteral("Open")} << QVariantMap() << qint32(-1);
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, key] {
        if (const QDBusPendingReply<quint32> reply = *watcher; reply.isValid()) {
            m_notifications.insert(key, reply.value());
        }
        watcher->deleteLater();
    });
}

void Tray::notificationAction(uint id, const QString &)
{
    for (auto it = m_notifications.cbegin(); it != m_notifications.cend(); ++it) {
        if (it.value() == id) {
            m_client->trayEvent(it.key().first, it.key().second, NIN_BALLOONUSERCLICK);
            return;
        }
    }
}

#include "tray.h"
#include "client.h"
#include "trayitem.h"

#include <QDBusConnection>
#include <QDateTime>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>

#include <freerdp/rail.h>

#include <algorithm>

namespace
{
// More than anyone has; Windows decides how many it sends.
constexpr int maxItems = 64;
// Messages on screen at once, and how many may come within a while.
constexpr int maxMessages = 5;
constexpr int maxMessagesWithin = 10;
constexpr qint64 messagesWithinMs = 30000;
constexpr int openId = 1;
constexpr int menuId = 2;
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
    QDBusConnection::sessionBus().connect(notifications, notificationsPath, notifications, QStringLiteral("NotificationClosed"), this,
                                          SLOT(notificationClosed(uint, uint)));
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
        item = new TrayItem(QStringLiteral("tray%1").arg(++m_serial), this);
        m_items.insert(key, item);
        // The same two entries on every desktop, since clicks are not.
        auto entry = [](int id, const QString &label) {
            return MenuNode{id, {{QStringLiteral("label"), label}, {QStringLiteral("enabled"), true}, {QStringLiteral("visible"), true}}, {}};
        };
        item->menuObject().setEntries({entry(openId, QStringLiteral("Open")), entry(menuId, QStringLiteral("Show Windows menu"))});
        connect(&item->menuObject(), &TrayMenu::clicked, item, [item](int id) {
            if (id == openId) {
                Q_EMIT item->open();
            } else if (id == menuId) {
                Q_EMIT item->windowsMenu();
            }
        });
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
        if (iconsShown) {
            item->show();
        }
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
    m_messages.clear();
}

void Tray::close(quint32 id)
{
    QDBusMessage call = QDBusMessage::createMethodCall(notifications, notificationsPath, notifications, QStringLiteral("CloseNotification"));
    call << id;
    QDBusConnection::sessionBus().asyncCall(call);
}

void Tray::forget(const Key &key)
{
    if (const quint32 id = m_messages.take(key).id) {
        close(id);
    }
}

void Tray::notify(const Key &key, const TrayOrder &o)
{
    if (const auto it = m_messages.find(key); it != m_messages.end() && !it->id) {
        it->next = o;
        return;
    }
    if (o.messageTitle.isEmpty() && o.messageText.isEmpty()) {
        forget(key);
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    while (!m_shownAt.isEmpty() && now - m_shownAt.first() > messagesWithinMs) {
        m_shownAt.removeFirst();
    }
    if (m_shownAt.size() >= maxMessagesWithin) {
        return;
    }
    m_shownAt.append(now);
    const quint32 shown = m_messages.value(key).id;
    if (!shown && m_messages.size() >= maxMessages) {
        // The oldest makes room.
        forget(std::min_element(m_messages.cbegin(), m_messages.cend(), [](const Message &a, const Message &b) { return a.serial < b.serial; }).key());
    }
    const quint32 serial = ++m_serial;
    m_messages.insert(key, {serial, 0, std::nullopt});
    const TrayItem *item = m_items.value(key);
    const QString app = item ? item->title() : QString();
    QDBusMessage call = QDBusMessage::createMethodCall(notifications, notificationsPath, notifications, QStringLiteral("Notify"));
    // A new message takes the place of the icon's last one. The body is
    // markup; Windows' is plain text.
    call << (app.isEmpty() ? QStringLiteral("Windows") : app) << shown << QString() << (o.messageTitle.isEmpty() ? app : o.messageTitle)
         << o.messageText.toHtmlEscaped() << QStringList{QStringLiteral("default"), QStringLiteral("Open")} << QVariantMap() << qint32(-1);
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, key, serial] {
        watcher->deleteLater();
        const QDBusPendingReply<quint32> reply = *watcher;
        const quint32 id = reply.isValid() ? reply.value() : 0;
        const auto it = m_messages.find(key);
        if (it == m_messages.end() || it->serial != serial) {
            // Made room for another one meanwhile.
            if (id) {
                close(id);
            }
            return;
        }
        const std::optional<TrayOrder> next = it->next;
        if (id) {
            it->id = id;
            it->next.reset();
        } else {
            m_messages.erase(it);
        }
        if (next) {
            notify(key, *next);
        }
    });
}

void Tray::notificationAction(uint id, const QString &)
{
    for (auto it = m_messages.cbegin(); id && it != m_messages.cend(); ++it) {
        if (it->id == id) {
            m_client->trayEvent(it.key().first, it.key().second, NIN_BALLOONUSERCLICK);
            return;
        }
    }
}

void Tray::notificationClosed(uint id, uint)
{
    m_messages.removeIf([id](const auto &entry) { return id && entry.value().id == id; });
}

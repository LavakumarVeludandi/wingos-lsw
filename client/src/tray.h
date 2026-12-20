#pragma once

#include <QHash>
#include <QImage>
#include <QObject>
#include <QPair>

#include <optional>

class Client;
class TrayItem;

// What Windows says about one icon of its notification area; only what
// changed is set.
struct TrayOrder
{
    quint32 window = 0;
    quint32 id = 0;
    bool hasTip = false;
    QString tip;
    QImage icon;
    // A message shown from the icon ("balloon"); empty texts take it down.
    bool hasMessage = false;
    QString messageTitle;
    QString messageText;
    // How the app wants to hear of clicks; -1 when not said.
    int version = -1;
};
Q_DECLARE_METATYPE(TrayOrder)

// Windows' tray icons in the desktop's own tray, and their messages as
// notifications. StatusNotifierItem and com.canonical.dbusmenu are what KDE,
// Cinnamon, Xfce, LXQt, Budgie, COSMIC and bars such as waybar show; GNOME
// does with the AppIndicator extension. Where nothing shows them, nothing
// happens.
class Tray : public QObject
{
    Q_OBJECT

public:
    explicit Tray(Client *client, QObject *parent = nullptr);
    ~Tray() override;

    void order(const TrayOrder &o);
    void removed(quint32 window, quint32 id);
    void clear();

    // Off: their messages still come, the icons stay away.
    bool iconsShown = true;

private Q_SLOTS:
    void notificationAction(uint id, const QString &action);
    void notificationClosed(uint id, uint reason);

private:
    using Key = QPair<quint32, quint32>;
    // An icon's message on screen. Windows decides when to send one and icons
    // come and go as it likes, so how many show, and how fast, is kept here.
    struct Message
    {
        quint32 serial = 0;
        // The desktop's number for it; 0 until it has answered.
        quint32 id = 0;
        // What came while it had not, the latest only.
        std::optional<TrayOrder> next;
    };
    void notify(const Key &key, const TrayOrder &o);
    void forget(const Key &key);
    static void close(quint32 id);

    Client *m_client;
    QHash<Key, TrayItem *> m_items;
    QHash<Key, Message> m_messages;
    // When the latest messages were shown, oldest first.
    QList<qint64> m_shownAt;
    quint32 m_serial = 0;
};

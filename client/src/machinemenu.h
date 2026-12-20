#pragma once

#include "trayitem.h"

#include <QHash>
#include <QObject>

class Client;

// lsw's own icon in the tray while a machine is connected: the few apps used
// most, the way to all the others, and disconnecting. Kept short: GNOME opens
// a submenu in place, so a list of every app would be all there is to see.
class MachineMenu : public QObject
{
    Q_OBJECT

public:
    // `machine` as lsw knows it; `command` the lsw command that started this
    // client, which opens the apps.
    MachineMenu(Client *client, const QString &machine, const QString &command, QObject *parent = nullptr);

    struct App
    {
        QString id;
        QString name;
        QString icon;  // The file.
        bool pinned = false;
        qint64 lastUsed = 0;
        // Its number in the menu, the same for as long as the client runs: a
        // menu still open must not open another app once the list changes.
        int number = 0;
        bool operator==(const App &) const = default;
    };
    // A machine's apps for the menu, from lsw's machines.json: the pinned ones
    // by name, then the last used.
    static QList<App> apps(const QByteArray &json, const QString &machine);
    // The menu for them; an app's entry is firstApp plus its number.
    static QList<MenuNode> entries(const QString &title, const QList<App> &apps);
    static constexpr int firstApp = 100;
    static constexpr qsizetype mostApps = 6;

private:
    bool refresh();
    void clicked(int id);
    void openLsw(const QString &page);

    Client *m_client;
    QString m_machine;
    QString m_command;
    QString m_title;
    QList<App> m_apps;
    QHash<QString, int> m_numbers;
    TrayItem m_item;
};

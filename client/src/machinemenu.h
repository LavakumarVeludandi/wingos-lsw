#pragma once

#include "trayitem.h"

#include <QHash>
#include <QObject>

class Client;

// lsw's own icon in the tray while a machine is connected: open any of its
// apps, open the lsw app, or disconnect. Stands in for the Start menu.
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
        bool pinned = false;
        // Its number in the menu, the same for as long as the client runs: a
        // menu still open must not open another app once the list changes.
        int number = 0;
        bool operator==(const App &) const = default;
    };
    // A machine's apps from lsw's machines.json, by name.
    static QList<App> apps(const QByteArray &json, const QString &machine);
    // The menu for them; an app's entries are firstApp plus twice its number,
    // and the one after.
    static QList<MenuNode> entries(const QString &machine, const QList<App> &apps);
    static constexpr int firstApp = 100;

private:
    bool refresh();
    void clicked(int id);
    void openLsw();

    Client *m_client;
    QString m_machine;
    QString m_command;
    QList<App> m_apps;
    QHash<QString, int> m_numbers;
    TrayItem m_item;
};

#pragma once

#include <QObject>
#include <QString>

class Rail;
class Client;

// org.wingos.lsw.Client on the session bus, for the lsw agent:
// it shows a loading window the moment an app is asked for, tells the
// windows which app they belong to, and hears what happened to both.
class Service : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.wingos.lsw.Client")

public:
    Service(Rail *rail, Client *client, QObject *parent = nullptr);
    bool registerOnBus(const QString &machine);

    void setConnected(bool connected) { m_connected = connected; }

public Q_SLOTS:
    // Shows the loading window for an app; returns a token for it. With a
    // delay it only shows if the app has not opened by then (board 9.12:
    // no loader for an app that opens in under half a second).
    // `program` is the app's program as Windows names it (a path or file
    // name), which tells its windows from every other.
    uint Prepare(const QString &appId, const QString &title, const QString &icon, const QString &program, uint delayMs);
    // Stage "almost" once the app's process is up; a reason in plain words
    // for board 9.13, with percent -1 when there is nothing to measure.
    bool Update(uint token, const QString &stage, const QString &reason, int percent, const QString &progress);
    // Closes a loading window that is still waiting; false if it is not.
    bool Cancel(uint token);
    // The app a Windows window belongs to (its taskbar group).
    void SetWindowApp(qulonglong windowId, const QString &appId);
    // Closes a Windows window as its own close button does (Windows asks
    // about unsaved work first, as it always does).
    void CloseWindow(qulonglong windowId);
    // Starts another program in the open session, with its arguments as one
    // Windows command line and an optional working folder. Call Prepare
    // first for its loading window. False when no session is open.
    bool Launch(const QString &program, const QString &arguments, const QString &workingDir);
    // Ends the session.
    void Disconnect();
    // Ends an app's programs in Windows (the dash's Force Quit); false when
    // it has no window open.
    bool ForceQuit(const QString &appId);
    // {"connected": bool, "windows": [{"id": n, "app": s, "visible": b}]};
    // parked windows have "parked": true and no app.
    QString Status();
    // Brings back a window Status lists as parked (minimised in Windows
    // before the session began).
    bool Restore(uint id);
    // Where each app's window was last, for the window-placement extension KWin
    // script: {"lsw-word": {"x": n, "y": n}}.
    QString Placements();
    // Doubles: the KWin script's numbers are JavaScript's, and D-Bus only
    // delivers a call whose argument types match exactly.
    void SavePlacement(const QString &appId, double x, double y);
    // A window as KWin maps it (Rail::offerPlace): its key, and where
    // Windows has it when it has a place.
    QString TakePlacement(const QString &appId, double width, double height);
    // Where the window with that key is now, after KWin placed or moved it.
    // The key is a string: a whole number from the script's JSON goes out
    // as an int, which a double argument would not take.
    void Placed(const QString &key, double x, double y);

    // Asks Windows what it uses now; the answer goes to lsw's details file.
    bool RefreshDetails();
    // Asks the helper for Windows' apps now; they go to lsw sync-apps.
    bool FindApps();

Q_SIGNALS:
    void WindowAdded(qulonglong windowId, const QString &title);
    void WindowRemoved(qulonglong windowId);
    void LoadingShown(uint token, uint milliseconds);
    void LoadingFinished(uint token, const QString &reason, qulonglong windowId);
    // "Show details" on a loading window that is taking longer.
    void DetailsRequested(uint token);
    // Try again on a loading window whose app ended before it opened.
    void RetryRequested(uint token);
    // A window closed here that Windows did not close, with nothing unsaved
    // in it: the agent ends its program (`pid`, image `program`).
    void CloseStalled(qulonglong windowId, uint pid, const QString &program);
    void Connected();
    void Disconnected(const QString &error, bool authFailed);
    // Windows could not start a program asked for with Launch.
    void LaunchFailed(uint result);

private:
    Rail *m_rail;
    Client *m_client;
    bool m_connected = false;
};

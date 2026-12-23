// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJSValue>
#include <QObject>
#include <QTimer>
#include <QVariant>
#include <QtQml/qqmlregistration.h>
#include <functional>

// The lsw command, for the screens: what it knows (`lsw ui ...`, JSON) and
// what it does (`lsw run`, `lsw start`…; Setup and Settings are the GTK app's until they are here too).
// Every answer comes later, from a process of its own; nothing waits for one.
class Lsw : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QVariantList machines READ machines NOTIFY machinesChanged)
    Q_PROPERTY(QVariantList recent READ recent NOTIFY recentChanged)
    Q_PROPERTY(QVariantList apps READ apps NOTIFY appsChanged)
    // The Apps page's Pinned row: app names, in the user's order.
    Q_PROPERTY(QStringList favourites READ favourites NOTIFY favouritesChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY homeChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY homeChanged)
    Q_PROPERTY(QVariantMap live READ live NOTIFY liveChanged)
    // How often `lsw ui live` is asked, in ms; 0: not at all.
    Q_PROPERTY(int liveInterval READ liveInterval WRITE setLiveInterval NOTIFY liveIntervalChanged)

public:
    explicit Lsw(QObject *parent = nullptr);

    QVariantList machines() const { return m_machines; }
    QVariantList recent() const { return m_recent; }
    QVariantList apps() const { return m_apps; }
    QStringList favourites() const { return m_favourites; }
    bool loaded() const { return m_loaded; }
    QString problem() const { return m_problem; }
    QVariantMap live() const { return m_live; }
    int liveInterval() const { return m_poll.isActive() ? m_poll.interval() : 0; }
    void setLiveInterval(int ms);

    // The apps whose name holds `text`, those starting with it first; at most `most`.
    Q_INVOKABLE QVariantList find(const QString &text, int most = 12) const;

    Q_INVOKABLE void reload();
    Q_INVOKABLE void refreshLive();
    // lsw with these arguments; done(code, output, problem) when it ends (code -1: it didn't start).
    // `input` goes to its stdin (a password: never on its command line), then stdin closes.
    Q_INVOKABLE void call(const QStringList &arguments, const QJSValue &done = QJSValue(), const QString &input = QString());
    Q_INVOKABLE void openApp(const QString &machine, const QString &id);

Q_SIGNALS:
    void homeChanged();
    // (each only when it is not what it was: a new list rebuilds every tile shown from it)
    void machinesChanged();
    void recentChanged();
    void appsChanged();
    void favouritesChanged();
    void liveChanged();
    void liveIntervalChanged();
    void failed(const QString &message);

private:
    void run(const QStringList &arguments, const std::function<void(int, const QByteArray &, const QByteArray &)> &done, const QByteArray &input = {});
    static QString command(const char *variable, const QString &fallback);

    QVariantList m_machines, m_recent, m_apps;
    QStringList m_favourites;
    QVariantMap m_live;
    QTimer m_poll;
    bool m_asking = false;
    bool m_loaded = false;
    QString m_problem;
};

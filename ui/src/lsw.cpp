// SPDX-License-Identifier: GPL-3.0-or-later
#include "lsw.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <algorithm>

Lsw::Lsw(QObject *parent)
    : QObject(parent)
{
    connect(&m_poll, &QTimer::timeout, this, &Lsw::refreshLive);
}

void Lsw::setLiveInterval(int ms)
{
    if (ms == liveInterval())
        return;
    if (ms > 0) {
        m_poll.start(ms);
        refreshLive();
    } else {
        m_poll.stop();
    }
    Q_EMIT liveIntervalChanged();
}

// LSW_COMMAND points at a source checkout's cli/lsw.
QString Lsw::command(const char *variable, const QString &fallback)
{
    const QString set = qEnvironmentVariable(variable);
    return set.isEmpty() ? fallback : set;
}

void Lsw::run(const QStringList &arguments, const std::function<void(int, const QByteArray &, const QByteArray &)> &done, const QByteArray &input)
{
    auto *process = new QProcess(this);
    process->setProcessChannelMode(QProcess::SeparateChannels);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LSW_UI"), QStringLiteral("1")); // lsw leaves telling of a failure to us
    process->setProcessEnvironment(env);
    connect(process, &QProcess::finished, this, [process, done](int code, QProcess::ExitStatus status) {
        done(status == QProcess::NormalExit ? code : -1, process->readAllStandardOutput(), process->readAllStandardError());
        process->deleteLater();
    });
    connect(process, &QProcess::errorOccurred, this, [process, done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            done(-1, QByteArray(), QByteArray());
            process->deleteLater();
        }
    });
    process->start(command("LSW_COMMAND", QStringLiteral("lsw")), arguments);
    if (!input.isEmpty())
        process->write(input);
    process->closeWriteChannel(); // (lsw never waits on a terminal that isn't there)
}

void Lsw::reload()
{
    run({QStringLiteral("ui"), QStringLiteral("home")}, [this](int code, const QByteArray &out, const QByteArray &) {
        const QJsonObject home = QJsonDocument::fromJson(out).object();
        m_loaded = true;
        if (code != 0 || home.isEmpty()) {
            m_problem = tr("lsw didn't answer. Is it installed?");
        } else {
            m_problem.clear();
            const auto replace = [](auto &now, const auto &fresh, auto changed) {
                if (now != fresh) {
                    now = fresh;
                    changed();
                }
            };
            replace(m_machines, home.value(QStringLiteral("machines")).toVariant().toList(), [this] { Q_EMIT machinesChanged(); });
            replace(m_recent, home.value(QStringLiteral("recent")).toVariant().toList(), [this] { Q_EMIT recentChanged(); });
            replace(m_apps, home.value(QStringLiteral("apps")).toVariant().toList(), [this] { Q_EMIT appsChanged(); });
            replace(m_favourites, home.value(QStringLiteral("favourites")).toVariant().toStringList(), [this] { Q_EMIT favouritesChanged(); });
        }
        Q_EMIT homeChanged();
    });
}

// One answer at a time: a slow docker is not asked again before it has answered.
void Lsw::refreshLive()
{
    if (m_asking)
        return;
    m_asking = true;
    run({QStringLiteral("ui"), QStringLiteral("live")}, [this](int code, const QByteArray &out, const QByteArray &) {
        m_asking = false;
        const QJsonObject live = QJsonDocument::fromJson(out).object();
        if (code == 0 && !live.isEmpty()) {
            m_live = live.toVariantMap();
            Q_EMIT liveChanged();
        }
    });
}

void Lsw::call(const QStringList &arguments, const QJSValue &done, const QString &input)
{
    run(arguments, [this, done](int code, const QByteArray &out, const QByteArray &problem) {
        if (code != 0) {
            const QString said = QString::fromUtf8(problem).trimmed().section(QLatin1Char('\n'), -1).remove(QRegularExpression(QStringLiteral("^lsw: ")));
            Q_EMIT failed(said.isEmpty() ? tr("lsw didn't answer. Is it installed?") : said);
        }
        if (done.isCallable())
            QJSValue(done).call({QJSValue(code), QJSValue(QString::fromUtf8(out)), QJSValue(QString::fromUtf8(problem).trimmed())});
    }, input.toUtf8());
}

QVariantList Lsw::find(const QString &text, int most) const
{
    const QString wanted = text.trimmed().toLower();
    if (wanted.isEmpty()) {
        return {};
    }
    QVariantList found;
    for (const QVariant &app : m_apps) {
        if (app.toMap().value(QStringLiteral("name")).toString().toLower().contains(wanted)) {
            found.append(app);
        }
    }
    std::stable_sort(found.begin(), found.end(), [&wanted](const QVariant &a, const QVariant &b) {
        const QString x = a.toMap().value(QStringLiteral("name")).toString().toLower();
        const QString y = b.toMap().value(QStringLiteral("name")).toString().toLower();
        const bool xs = x.startsWith(wanted), ys = y.startsWith(wanted);
        return xs != ys ? xs : x < y;
    });
    return found.mid(0, most);
}

void Lsw::openApp(const QString &machine, const QString &id)
{
    run({QStringLiteral("run"), QStringLiteral("-m"), machine, QStringLiteral("--app"), id}, [this](int code, const QByteArray &, const QByteArray &) {
        if (code != 0) {
            Q_EMIT failed(tr("The app didn't open. `lsw logs` says why."));
        }
        reload();  // Recently used.
    });
}


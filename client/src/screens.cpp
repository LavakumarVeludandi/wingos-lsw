#include "screens.h"

#include <QGuiApplication>
#include <QScreen>


Screens::Screens(QObject *parent)
    : QObject(parent)
{
    m_settle.setSingleShot(true);
    m_settle.setInterval(500);
    connect(&m_settle, &QTimer::timeout, this, &Screens::changed);
    for (QScreen *s : QGuiApplication::screens()) {
        watch(s);
    }
    connect(qGuiApp, &QGuiApplication::screenAdded, this, [this](QScreen *s) {
        watch(s);
        m_settle.start();
    });
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this] { m_settle.start(); });
    connect(qGuiApp, &QGuiApplication::primaryScreenChanged, this, [this] { m_settle.start(); });
}

void Screens::watch(QScreen *screen)
{
    connect(screen, &QScreen::geometryChanged, this, [this] { m_settle.start(); });
    connect(screen, &QScreen::physicalDotsPerInchChanged, this, [this] { m_settle.start(); });
}

QList<Monitor> Screens::layout(double fallback) const
{
    QList<QScreen *> screens = QGuiApplication::screens();
    if (QScreen *primary = QGuiApplication::primaryScreen(); primary && screens.removeOne(primary)) {
        screens.prepend(primary);
    }
    QList<Monitor> out;
    for (const QScreen *s : std::as_const(screens)) {
        Monitor m;
        m.name = s->name();
        m.logical = s->geometry();
        m.millimetres = s->physicalSize().toSize();
        m.scale = fallback > 0 ? fallback : 1.0;
        out.append(m);
    }
    return monitors::arrange(out);
}

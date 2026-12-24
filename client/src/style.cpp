#include "style.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVariant>

namespace
{
// lsw-ui's accent (Strata's sky blue, deepened to carry white text at 4.5:1): the loading window is
// part of the same app, so it has the app's colours, not the desktop's accent.
const QColor appAccent(0x00, 0x77, 0xa8);

// One setting from org.freedesktop.portal.Settings, or an invalid QVariant.
// A short timeout: the loading window must never wait on the portal.
QVariant readSetting(const QString &ns, const QString &key)
{
    QDBusMessage m = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.portal.Desktop"), QStringLiteral("/org/freedesktop/portal/desktop"),
                                                    QStringLiteral("org.freedesktop.portal.Settings"), QStringLiteral("ReadOne"));
    m.setArguments({ns, key});
    const QDBusMessage reply = QDBusConnection::sessionBus().call(m, QDBus::Block, 300);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        return {};
    }
    QVariant v = reply.arguments().first();
    // A variant may arrive wrapped once or twice, depending on the portal.
    while (v.canConvert<QDBusVariant>()) {
        v = v.value<QDBusVariant>().variant();
    }
    return v;
}

}

Style Style::read()
{
    Style s;
    // color-scheme: 1 prefers dark, 2 prefers light, 0 no preference (light).
    s.dark = readSetting(QStringLiteral("org.freedesktop.appearance"), QStringLiteral("color-scheme")).toUInt() == 1;
    s.contrast = readSetting(QStringLiteral("org.freedesktop.appearance"), QStringLiteral("contrast")).toUInt() == 1;
    const QVariant animations = readSetting(QStringLiteral("org.gnome.desktop.interface"), QStringLiteral("enable-animations"));
    s.reducedMotion = animations.isValid() && !animations.toBool();
    s.accent = appAccent;
    if (s.contrast) {
        s.glass = s.dark ? Qt::black : Qt::white;
        s.ink = s.dark ? Qt::white : Qt::black;
        s.border = s.ink;
    } else if (s.dark) { // lsw-ui's (Strata's) dark surface and text
        s.glass = QColor(0x1c, 0x1c, 0x1e);
        s.border = QColor::fromRgbF(1, 1, 1, 0.10f);
        s.ink = Qt::white;
    } else { // and its light ones
        s.glass = QColor(0xf2, 0xf2, 0xf2);
        s.border = QColor::fromRgbF(0, 0, 0, 0.10f);
        s.ink = QColor(0x11, 0x11, 0x11);
    }
    return s;
}

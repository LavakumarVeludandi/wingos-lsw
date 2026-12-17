#include "style.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVariant>

namespace
{
// GNOME's default accent (blue), used when the desktop names none.
const QColor defaultAccent(0x35, 0x84, 0xe4);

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

// accent-color is a (ddd) struct of sRGB values from 0 to 1; anything out of
// that range means the desktop has no accent set.
QColor readAccent()
{
    const QVariant v = readSetting(QStringLiteral("org.freedesktop.appearance"), QStringLiteral("accent-color"));
    if (!v.canConvert<QDBusArgument>()) {
        return {};
    }
    const QDBusArgument arg = v.value<QDBusArgument>();
    double r = -1, g = -1, b = -1;
    arg.beginStructure();
    arg >> r >> g >> b;
    arg.endStructure();
    auto ok = [](double c) { return c >= 0 && c <= 1; };
    return ok(r) && ok(g) && ok(b) ? QColor::fromRgbF(float(r), float(g), float(b)) : QColor();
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
    s.accent = readAccent();
    if (!s.accent.isValid()) {
        s.accent = defaultAccent;
    }
    if (s.contrast) {
        s.glass = s.dark ? Qt::black : Qt::white;
        s.ink = s.dark ? Qt::white : Qt::black;
        s.border = s.ink;
    } else if (s.dark) {
        s.glass = QColor(0x24, 0x24, 0x2a);
        s.border = QColor::fromRgbF(1, 1, 1, 0.10f);
        s.ink = Qt::white;
    } else {
        s.glass = QColor(0xfa, 0xfa, 0xfb);
        s.border = QColor::fromRgbF(0, 0, 0, 0.10f);
        s.ink = QColor::fromRgbF(0, 0, 0, 0.85f);
    }
    return s;
}

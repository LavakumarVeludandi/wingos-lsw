#include "trayitem.h"

#include <QCoreApplication>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCall>
#include <QDBusServiceWatcher>
#include <QtEndian>

namespace
{
const QString watcherName = QStringLiteral("org.kde.StatusNotifierWatcher");
constexpr int openId = 1;
constexpr int menuId = 2;

QVariantMap entry(int id)
{
    if (id == 0) {
        return {{QStringLiteral("children-display"), QStringLiteral("submenu")}};
    }
    if (id == openId || id == menuId) {
        return {{QStringLiteral("label"), id == openId ? QStringLiteral("Open") : QStringLiteral("Show Windows menu")},
                {QStringLiteral("enabled"), true},
                {QStringLiteral("visible"), true}};
    }
    return {};
}

}

// Found through their types, so not in the unnamed namespace.
QDBusArgument &operator<<(QDBusArgument &a, const SniPixmap &p)
{
    a.beginStructure();
    a << p.width << p.height << p.pixels;
    a.endStructure();
    return a;
}
const QDBusArgument &operator>>(const QDBusArgument &a, SniPixmap &p)
{
    a.beginStructure();
    a >> p.width >> p.height >> p.pixels;
    a.endStructure();
    return a;
}
QDBusArgument &operator<<(QDBusArgument &a, const SniToolTip &t)
{
    a.beginStructure();
    a << t.icon << t.pixmaps << t.title << t.text;
    a.endStructure();
    return a;
}
const QDBusArgument &operator>>(const QDBusArgument &a, SniToolTip &t)
{
    a.beginStructure();
    a >> t.icon >> t.pixmaps >> t.title >> t.text;
    a.endStructure();
    return a;
}
QDBusArgument &operator<<(QDBusArgument &a, const MenuNode &n)
{
    a.beginStructure();
    a << n.id << n.properties;
    a.beginArray(QMetaType::fromType<QDBusVariant>());
    for (const MenuNode &child : n.children) {
        a << QDBusVariant(QVariant::fromValue(child));
    }
    a.endArray();
    a.endStructure();
    return a;
}
const QDBusArgument &operator>>(const QDBusArgument &a, MenuNode &n)
{
    a.beginStructure();
    a >> n.id >> n.properties;
    a.beginArray();
    while (!a.atEnd()) {
        QDBusVariant child;
        a >> child;
        n.children.append(qdbus_cast<MenuNode>(child.variant()));
    }
    a.endArray();
    a.endStructure();
    return a;
}
QDBusArgument &operator<<(QDBusArgument &a, const MenuProperties &p)
{
    a.beginStructure();
    a << p.id << p.properties;
    a.endStructure();
    return a;
}
const QDBusArgument &operator>>(const QDBusArgument &a, MenuProperties &p)
{
    a.beginStructure();
    a >> p.id >> p.properties;
    a.endStructure();
    return a;
}
QDBusArgument &operator<<(QDBusArgument &a, const MenuEvent &e)
{
    a.beginStructure();
    a << e.id << e.type << e.data << e.time;
    a.endStructure();
    return a;
}
const QDBusArgument &operator>>(const QDBusArgument &a, MenuEvent &e)
{
    a.beginStructure();
    a >> e.id >> e.type >> e.data >> e.time;
    a.endStructure();
    return a;
}

namespace
{
void registerTypes()
{
    static const bool once = [] {
        qDBusRegisterMetaType<SniPixmap>();
        qDBusRegisterMetaType<SniPixmaps>();
        qDBusRegisterMetaType<SniToolTip>();
        qDBusRegisterMetaType<MenuNode>();
        qDBusRegisterMetaType<MenuProperties>();
        qDBusRegisterMetaType<MenuPropertiesList>();
        qDBusRegisterMetaType<MenuEvent>();
        qDBusRegisterMetaType<MenuEvents>();
        qDBusRegisterMetaType<QList<int>>();
        return true;
    }();
    Q_UNUSED(once);
}
}

uint TrayMenu::GetLayout(int parentId, int depth, const QStringList &, MenuNode &layout)
{
    layout = {parentId, entry(parentId), {}};
    if (parentId == 0 && depth != 0) {
        layout.children = {{openId, entry(openId), {}}, {menuId, entry(menuId), {}}};
    }
    return 1;
}

MenuPropertiesList TrayMenu::GetGroupProperties(const QList<int> &ids, const QStringList &)
{
    MenuPropertiesList out;
    for (const int id : ids.isEmpty() ? QList<int>{0, openId, menuId} : ids) {
        if (const QVariantMap properties = entry(id); !properties.isEmpty()) {
            out.append({id, properties});
        }
    }
    return out;
}

QDBusVariant TrayMenu::GetProperty(int id, const QString &name)
{
    return QDBusVariant(entry(id).value(name, QString()));
}

void TrayMenu::Event(int id, const QString &type, const QDBusVariant &, uint)
{
    if (type != QLatin1String("clicked")) {
        return;
    }
    if (id == openId) {
        Q_EMIT open();
    } else if (id == menuId) {
        Q_EMIT windowsMenu();
    }
}

QList<int> TrayMenu::EventGroup(const MenuEvents &events)
{
    for (const MenuEvent &e : events) {
        Event(e.id, e.type, e.data, e.time);
    }
    return {};
}

bool TrayMenu::AboutToShow(int)
{
    return false;
}

QList<int> TrayMenu::AboutToShowGroup(const QList<int> &, QList<int> &errors)
{
    errors.clear();
    return {};
}

TrayItem::TrayItem(quint32 serial, QObject *parent)
    : QObject(parent)
    , m_id(QStringLiteral("lsw-tray-%1").arg(serial))
    , m_service(QStringLiteral("org.kde.StatusNotifierItem-%1-%2").arg(QCoreApplication::applicationPid()).arg(serial))
    // Trays tell icons apart by connection, so each has its own.
    , m_bus(QDBusConnection::connectToBus(QDBusConnection::SessionBus, m_service))
{
    registerTypes();
    connect(&m_menu, &TrayMenu::open, this, &TrayItem::open);
    connect(&m_menu, &TrayMenu::windowsMenu, this, &TrayItem::windowsMenu);
}

TrayItem::~TrayItem()
{
    m_bus.unregisterObject(QStringLiteral("/StatusNotifierItem"));
    m_bus.unregisterObject(QStringLiteral("/MenuBar"));
    m_bus.unregisterService(m_service);
    QDBusConnection::disconnectFromBus(m_service);
}

bool TrayItem::show()
{
    if (m_shown) {
        return true;
    }
    if (!m_bus.registerObject(QStringLiteral("/StatusNotifierItem"), this,
                              QDBusConnection::ExportScriptableContents | QDBusConnection::ExportAllProperties)
        || !m_bus.registerObject(QStringLiteral("/MenuBar"), &m_menu, QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllProperties | QDBusConnection::ExportScriptableSignals)
        || !m_bus.registerService(m_service)) {
        return false;
    }
    m_shown = true;
    // A tray started later, or again, has to be told once more.
    auto *watcher = new QDBusServiceWatcher(watcherName, m_bus, QDBusServiceWatcher::WatchForRegistration, this);
    connect(watcher, &QDBusServiceWatcher::serviceRegistered, this, &TrayItem::enrol);
    enrol();
    return true;
}

void TrayItem::enrol()
{
    QDBusMessage call = QDBusMessage::createMethodCall(watcherName, QStringLiteral("/StatusNotifierWatcher"), watcherName, QStringLiteral("RegisterStatusNotifierItem"));
    call.setAutoStartService(false);
    call << m_service;
    m_bus.asyncCall(call);
}

void TrayItem::setTip(const QString &tip)
{
    if (tip != m_tip) {
        m_tip = tip;
        Q_EMIT NewTitle();
        Q_EMIT NewToolTip();
    }
}

void TrayItem::setIcon(const QImage &icon)
{
    m_icon = toPixmaps(icon);
    Q_EMIT NewIcon();
}

SniPixmaps TrayItem::toPixmaps(const QImage &icon)
{
    if (icon.isNull()) {
        return {};
    }
    // Alpha, red, green, blue, whatever this computer's byte order.
    const QImage image = icon.convertToFormat(QImage::Format_ARGB32);
    SniPixmap p{image.width(), image.height(), QByteArray(qsizetype(image.width()) * image.height() * 4, '\0')};
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const quint32 *>(image.constScanLine(y));
        qToBigEndian<quint32>(line, image.width(), p.pixels.data() + qsizetype(y) * image.width() * 4);
    }
    return {p};
}

void TrayItem::Activate(int, int)
{
    Q_EMIT open();
}

void TrayItem::SecondaryActivate(int, int)
{
    Q_EMIT windowsMenu();
}

void TrayItem::ContextMenu(int, int)
{
    Q_EMIT windowsMenu();
}

void TrayItem::Scroll(int, const QString &)
{
}

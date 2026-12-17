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

void TrayMenu::setEntries(const QList<MenuNode> &entries)
{
    m_root.children = entries;
    Q_EMIT LayoutUpdated(++m_revision, 0);
}

const MenuNode *TrayMenu::find(int id) const
{
    QList<const MenuNode *> left{&m_root};
    while (!left.isEmpty()) {
        const MenuNode *node = left.takeLast();
        if (node->id == id) {
            return node;
        }
        for (const MenuNode &child : node->children) {
            left.append(&child);
        }
    }
    return nullptr;
}

uint TrayMenu::GetLayout(int parentId, int depth, const QStringList &, MenuNode &layout)
{
    // Whole, whatever depth is asked for: the entries below say so
    // themselves, and no menu here is deeper than two.
    const MenuNode *node = find(parentId);
    layout = node ? *node : MenuNode{parentId, {}, {}};
    if (depth == 0) {
        layout.children.clear();
    }
    return m_revision;
}

MenuPropertiesList TrayMenu::GetGroupProperties(const QList<int> &ids, const QStringList &)
{
    MenuPropertiesList out;
    for (const int id : ids) {
        if (const MenuNode *node = find(id)) {
            out.append({id, node->properties});
        }
    }
    return out;
}

QDBusVariant TrayMenu::GetProperty(int id, const QString &name)
{
    const MenuNode *node = find(id);
    return QDBusVariant(node ? node->properties.value(name, QString()) : QVariant(QString()));
}

void TrayMenu::Event(int id, const QString &type, const QDBusVariant &, uint)
{
    if (type == QLatin1String("clicked")) {
        Q_EMIT clicked(id);
    }
}

QList<int> TrayMenu::EventGroup(const MenuEvents &events)
{
    for (const MenuEvent &e : events) {
        Event(e.id, e.type, e.data, e.time);
    }
    return {};
}

bool TrayMenu::AboutToShow(int id)
{
    return id == 0 && beforeShown && beforeShown();
}

QList<int> TrayMenu::AboutToShowGroup(const QList<int> &ids, QList<int> &errors)
{
    errors.clear();
    return ids.contains(0) && AboutToShow(0) ? QList<int>{0} : QList<int>{};
}

TrayItem::TrayItem(const QString &name, QObject *parent)
    : QObject(parent)
    , m_id(name)
    , m_service(QStringLiteral("org.kde.StatusNotifierItem-%1-%2").arg(QCoreApplication::applicationPid()).arg(name))
    // Trays tell icons apart by connection, so each has its own.
    , m_bus(QDBusConnection::connectToBus(QDBusConnection::SessionBus, m_service))
{
    registerTypes();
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

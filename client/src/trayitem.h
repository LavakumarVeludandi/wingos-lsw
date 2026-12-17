#pragma once

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusObjectPath>
#include <QDBusVariant>
#include <QImage>
#include <QObject>
#include <QVariantMap>

#include <functional>

// The D-Bus side of one tray icon.

struct SniPixmap
{
    int width = 0;
    int height = 0;
    QByteArray pixels;
};
using SniPixmaps = QList<SniPixmap>;
struct SniToolTip
{
    QString icon;
    SniPixmaps pixmaps;
    QString title;
    QString text;
};
struct MenuNode
{
    int id = 0;
    QVariantMap properties;
    QList<MenuNode> children;
};
struct MenuProperties
{
    int id = 0;
    QVariantMap properties;
};
using MenuPropertiesList = QList<MenuProperties>;
struct MenuEvent
{
    int id = 0;
    QString type;
    QDBusVariant data;
    uint time = 0;
};
using MenuEvents = QList<MenuEvent>;
Q_DECLARE_METATYPE(SniPixmap)
Q_DECLARE_METATYPE(SniPixmaps)
Q_DECLARE_METATYPE(SniToolTip)
Q_DECLARE_METATYPE(MenuNode)
Q_DECLARE_METATYPE(MenuProperties)
Q_DECLARE_METATYPE(MenuPropertiesList)
Q_DECLARE_METATYPE(MenuEvent)
Q_DECLARE_METATYPE(MenuEvents)

// An icon's menu. GNOME shows no icon without one, and only some desktops
// pass on a right click.
class TrayMenu : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "com.canonical.dbusmenu")
    Q_PROPERTY(uint Version READ version CONSTANT)
    Q_PROPERTY(QString TextDirection READ textDirection CONSTANT)
    Q_PROPERTY(QString Status READ status CONSTANT)
    Q_PROPERTY(QStringList IconThemePath READ iconThemePath CONSTANT)

public:
    using QObject::QObject;
    uint version() const { return 3; }
    QString textDirection() const { return QStringLiteral("ltr"); }
    QString status() const { return QStringLiteral("normal"); }
    QStringList iconThemePath() const { return {}; }
    void setEntries(const QList<MenuNode> &entries);
    // Asked when the menu is about to open; true when it changed the entries.
    std::function<bool()> beforeShown;

public Q_SLOTS:
    uint GetLayout(int parentId, int depth, const QStringList &names, MenuNode &layout);
    MenuPropertiesList GetGroupProperties(const QList<int> &ids, const QStringList &names);
    QDBusVariant GetProperty(int id, const QString &name);
    void Event(int id, const QString &type, const QDBusVariant &data, uint time);
    QList<int> EventGroup(const MenuEvents &events);
    bool AboutToShow(int id);
    QList<int> AboutToShowGroup(const QList<int> &ids, QList<int> &errors);

Q_SIGNALS:
    Q_SCRIPTABLE void LayoutUpdated(uint revision, int parent);
    Q_SCRIPTABLE void ItemActivationRequested(int id, uint time);
    void clicked(int id);

private:
    const MenuNode *find(int id) const;

    MenuNode m_root{0, {{QStringLiteral("children-display"), QStringLiteral("submenu")}}, {}};
    uint m_revision = 1;
};

class TrayItem : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.StatusNotifierItem")
    Q_PROPERTY(QString Category READ category CONSTANT)
    Q_PROPERTY(QString Id READ itemId CONSTANT)
    Q_PROPERTY(QString Title READ title)
    Q_PROPERTY(QString Status READ status CONSTANT)
    Q_PROPERTY(int WindowId READ windowId CONSTANT)
    Q_PROPERTY(QString IconName READ iconName)
    Q_PROPERTY(SniPixmaps IconPixmap READ iconPixmap)
    Q_PROPERTY(QString OverlayIconName READ noName CONSTANT)
    Q_PROPERTY(SniPixmaps OverlayIconPixmap READ noPixmap CONSTANT)
    Q_PROPERTY(QString AttentionIconName READ noName CONSTANT)
    Q_PROPERTY(SniPixmaps AttentionIconPixmap READ noPixmap CONSTANT)
    Q_PROPERTY(QString AttentionMovieName READ noName CONSTANT)
    Q_PROPERTY(SniToolTip ToolTip READ toolTip)
    Q_PROPERTY(bool ItemIsMenu READ itemIsMenu CONSTANT)
    Q_PROPERTY(QDBusObjectPath Menu READ menu CONSTANT)

public:
    // `name` is its own among this client's.
    TrayItem(const QString &name, QObject *parent = nullptr);
    ~TrayItem() override;
    // On the bus and in the tray; done once the icon has a picture, as some
    // trays never look again.
    bool show();
    bool shown() const { return m_shown; }
    void setTip(const QString &tip);
    void setIcon(const QImage &icon);
    // An icon from the desktop's theme instead.
    void setIconName(const QString &name) { m_iconName = name; }
    TrayMenu &menuObject() { return m_menu; }

    static SniPixmaps toPixmaps(const QImage &icon);

    QString category() const { return QStringLiteral("ApplicationStatus"); }
    QString itemId() const { return m_id; }
    QString title() const { return m_tip.section(u'\n', 0, 0).trimmed(); }
    QString status() const { return QStringLiteral("Active"); }
    int windowId() const { return 0; }
    QString iconName() const { return m_iconName; }
    QString noName() const { return {}; }
    SniPixmaps noPixmap() const { return {}; }
    SniPixmaps iconPixmap() const { return m_icon; }
    SniToolTip toolTip() const { return {QString(), {}, title(), m_tip.section(u'\n', 1).toHtmlEscaped()}; }
    bool itemIsMenu() const { return false; }
    QDBusObjectPath menu() const { return QDBusObjectPath(QStringLiteral("/MenuBar")); }

    int version = 0;

public Q_SLOTS:
    Q_SCRIPTABLE void Activate(int x, int y);
    Q_SCRIPTABLE void SecondaryActivate(int x, int y);
    Q_SCRIPTABLE void ContextMenu(int x, int y);
    Q_SCRIPTABLE void Scroll(int delta, const QString &orientation);

Q_SIGNALS:
    Q_SCRIPTABLE void NewTitle();
    Q_SCRIPTABLE void NewIcon();
    Q_SCRIPTABLE void NewToolTip();
    Q_SCRIPTABLE void NewStatus(const QString &status);
    void open();
    void windowsMenu();

private:
    void enrol();

    QString m_id;
    QString m_service;
    QDBusConnection m_bus;
    TrayMenu m_menu;
    QString m_tip;
    SniPixmaps m_icon;
    QString m_iconName;
    bool m_shown = false;
};

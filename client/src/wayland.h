#pragma once

#include <QHash>
#include <QImage>
#include <QSize>
#include <QString>

#include <functional>
#include <map>

#include <QRect>
class QWindow;
struct wl_buffer;
struct wl_compositor;
struct wl_output;
struct wl_registry;
struct wl_shm;
struct xdg_toplevel_icon_manager_v1;

// What Qt 6.8 does not do for a Wayland window and Windows apps need:
// changing a window's app id while it is on screen (it moves to its app's
// taskbar group without being shown again), and giving it its own icon
// (xdg-toplevel-icon), so a Windows app the desktop has no entry for shows
// the icon Windows sends rather than a generic one. And each screen's size in
// its own pixels, which gives its exact scale before any window is on it.
class WaylandExtras
{
public:
    static WaylandExtras &instance();

    // Both work only while the window is shown; false when the compositor
    // or the window cannot take them.
    bool setAppId(QWindow *window, const QString &appId);
    bool setIcon(QWindow *window, const QImage &icon);

    // Empty when the compositor doesn't say.
    QSize screenPixels(const QString &name) const;
    // The part of the window nothing shows through (empty: none), so the
    // compositor needn't blend it over what is behind. Sent with the
    // window's next picture.
    bool setOpaque(QWindow *window, const QRect &area);
    // A screen came, went or changed.
    std::function<void()> screensChanged;

private:
    struct Output {
        WaylandExtras *owner = nullptr;
        wl_output *output = nullptr;
        QString name;
        QSize mode;
        bool turned = false;  // On its side.
    };
    WaylandExtras();
    void *toplevel(QWindow *window) const;

    static void global(void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t version);

    wl_registry *m_registry = nullptr;
    wl_shm *m_shm = nullptr;
    wl_compositor *m_compositor = nullptr;
    std::map<uint32_t, Output> m_outputs;  // By the registry's number; a map, as Wayland holds pointers to them.
    xdg_toplevel_icon_manager_v1 *m_icons = nullptr;
    // The buffer behind each window's icon, kept until it is replaced.
    QHash<QWindow *, wl_buffer *> m_buffers;
};

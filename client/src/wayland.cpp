#include "wayland.h"

#include <QGuiApplication>
#include <QPainter>
#include <QWindow>
#include <qpa/qplatformnativeinterface.h>

#include <wayland-client.h>

#include "xdg-shell-client-protocol.h"
#include "xdg-toplevel-icon-v1-client-protocol.h"

#include <cstring>
#include <sys/mman.h>
#include <unistd.h>

WaylandExtras &WaylandExtras::instance()
{
    static WaylandExtras extras;
    return extras;
}

WaylandExtras::WaylandExtras()
{
    auto *app = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    if (!app || !app->display()) {
        return;
    }
    static const wl_registry_listener listener = {global, [](void *data, wl_registry *, uint32_t name) {
                                                       auto *self = static_cast<WaylandExtras *>(data);
                                                       const auto it = self->m_outputs.find(name);
                                                       if (it == self->m_outputs.end()) {
                                                           return;
                                                       }
                                                       wl_output_destroy(it->second.output);
                                                       self->m_outputs.erase(it);
                                                       if (self->screensChanged) {
                                                           self->screensChanged();
                                                       }
                                                   }};
    // On a queue of its own: a roundtrip on the main queue would also deliver
    // other windows' events, and an expose among them comes straight back
    // to instance() while this is still being built: the thread then waits
    // on itself for good.
    wl_display *display = app->display();
    wl_event_queue *queue = wl_display_create_queue(display);
    auto *wrapped = static_cast<wl_display *>(wl_proxy_create_wrapper(display));
    wl_proxy_set_queue(reinterpret_cast<wl_proxy *>(wrapped), queue);
    m_registry = wl_display_get_registry(wrapped);
    wl_proxy_wrapper_destroy(wrapped);
    wl_registry_add_listener(m_registry, &listener, this);
    wl_display_roundtrip_queue(display, queue);
    wl_display_roundtrip_queue(display, queue);  // What the screens say of themselves.
    for (auto &[number, output] : m_outputs) {
        wl_proxy_set_queue(reinterpret_cast<wl_proxy *>(output.output), nullptr);
    }
    for (void *proxy : {static_cast<void *>(m_registry), static_cast<void *>(m_icons), static_cast<void *>(m_shm), static_cast<void *>(m_compositor)}) {
        if (proxy) {
            wl_proxy_set_queue(static_cast<wl_proxy *>(proxy), nullptr);
        }
    }
    wl_event_queue_destroy(queue);
}

void WaylandExtras::global(void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t version)
{
    auto *self = static_cast<WaylandExtras *>(data);
    if (std::strcmp(interface, xdg_toplevel_icon_manager_v1_interface.name) == 0) {
        self->m_icons = static_cast<xdg_toplevel_icon_manager_v1 *>(wl_registry_bind(registry, name, &xdg_toplevel_icon_manager_v1_interface, 1));
    } else if (std::strcmp(interface, wl_compositor_interface.name) == 0) {
        self->m_compositor = static_cast<wl_compositor *>(wl_registry_bind(registry, name, &wl_compositor_interface, 1));
    } else if (std::strcmp(interface, wl_shm_interface.name) == 0) {
        self->m_shm = static_cast<wl_shm *>(wl_registry_bind(registry, name, &wl_shm_interface, 1));
    } else if (std::strcmp(interface, wl_output_interface.name) == 0 && version >= 4) {  // Older ones have no name.
        static const wl_output_listener listener = {
            [](void *data, wl_output *, int32_t, int32_t, int32_t, int32_t, int32_t, const char *, const char *, int32_t transform) {
                static_cast<Output *>(data)->turned = transform & 1;  // 90 or 270 degrees, mirrored or not.
            },
            [](void *data, wl_output *, uint32_t flags, int32_t width, int32_t height, int32_t) {
                if (flags & WL_OUTPUT_MODE_CURRENT) {
                    static_cast<Output *>(data)->mode = QSize(width, height);
                }
            },
            [](void *data, wl_output *) {
                if (const auto &changed = static_cast<Output *>(data)->owner->screensChanged) {
                    changed();
                }
            },
            [](void *, wl_output *, int32_t) {},
            [](void *data, wl_output *, const char *text) { static_cast<Output *>(data)->name = QString::fromUtf8(text); },
            [](void *, wl_output *, const char *) {},
        };
        Output &o = self->m_outputs[name];
        o.owner = self;
        o.output = static_cast<wl_output *>(wl_registry_bind(registry, name, &wl_output_interface, 4));
        wl_output_add_listener(o.output, &listener, &o);
    }
}

QSize WaylandExtras::screenPixels(const QString &name) const
{
    for (const auto &[number, output] : m_outputs) {
        if (!name.isEmpty() && output.name == name) {
            return output.turned ? output.mode.transposed() : output.mode;
        }
    }
    return {};
}

void *WaylandExtras::toplevel(QWindow *window) const
{
    QPlatformNativeInterface *native = QGuiApplication::platformNativeInterface();
    if (!native || !window || !window->handle()) {
        return nullptr;
    }
    return native->nativeResourceForWindow(QByteArrayLiteral("xdg_toplevel"), window);
}

bool WaylandExtras::setAppId(QWindow *window, const QString &appId)
{
    auto *top = static_cast<xdg_toplevel *>(toplevel(window));
    if (!top) {
        return false;
    }
    xdg_toplevel_set_app_id(top, appId.toUtf8().constData());
    return true;
}

bool WaylandExtras::setIcon(QWindow *window, const QImage &icon)
{
    auto *top = static_cast<xdg_toplevel *>(toplevel(window));
    if (!top || !m_icons || !m_shm || icon.isNull()) {
        return false;
    }
    // The protocol takes square pictures only: the icon is centred in one.
    const int side = std::max(icon.width(), icon.height());
    QImage square(side, side, QImage::Format_ARGB32_Premultiplied);
    square.fill(Qt::transparent);
    {
        QPainter p(&square);
        p.drawImage(QPoint((side - icon.width()) / 2, (side - icon.height()) / 2), icon);
    }
    const int stride = int(square.bytesPerLine());
    const size_t bytes = size_t(stride) * side;
    const int fd = memfd_create("lsw-client-icon", MFD_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    if (ftruncate(fd, off_t(bytes)) != 0) {
        close(fd);
        return false;
    }
    void *map = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) {
        close(fd);
        return false;
    }
    std::memcpy(map, square.constBits(), bytes);
    munmap(map, bytes);
    wl_shm_pool *pool = wl_shm_create_pool(m_shm, fd, int32_t(bytes));
    wl_buffer *buffer = wl_shm_pool_create_buffer(pool, 0, side, side, stride, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);

    xdg_toplevel_icon_v1 *handle = xdg_toplevel_icon_manager_v1_create_icon(m_icons);
    xdg_toplevel_icon_v1_add_buffer(handle, buffer, 1);
    xdg_toplevel_icon_manager_v1_set_icon(m_icons, top, handle);
    xdg_toplevel_icon_v1_destroy(handle);

    if (wl_buffer *old = m_buffers.take(window)) {
        wl_buffer_destroy(old);
    } else {
        QObject::connect(window, &QObject::destroyed, window, [this, window] {
            if (wl_buffer *b = m_buffers.take(window)) {
                wl_buffer_destroy(b);
            }
        });
    }
    m_buffers.insert(window, buffer);
    return true;
}

bool WaylandExtras::setOpaque(QWindow *window, const QRect &area)
{
    QPlatformNativeInterface *native = QGuiApplication::platformNativeInterface();
    auto *surface = native && window && window->handle() ? static_cast<wl_surface *>(native->nativeResourceForWindow(QByteArrayLiteral("surface"), window)) : nullptr;
    if (!surface || !m_compositor) {
        return false;
    }
    if (area.isEmpty()) {
        wl_surface_set_opaque_region(surface, nullptr);
        return true;
    }
    wl_region *region = wl_compositor_create_region(m_compositor);
    wl_region_add(region, area.x(), area.y(), area.width(), area.height());
    wl_surface_set_opaque_region(surface, region);
    wl_region_destroy(region);
    return true;
}

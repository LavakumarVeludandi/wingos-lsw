#include "railwindow.h"
#include "edges.h"
#include "style.h"
#include "wayland.h"
#include "client.h"
#include "clipboard.h"
#include "input.h"
#include "rail.h"
#include "selftest.h"


#include <chrono>

#include <QDropEvent>
#include <QGuiApplication>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QScreen>
#include <QTimer>

#include <freerdp/input.h>
#include <freerdp/rail.h>
#include <freerdp/window.h>

#include <cmath>
#include <cstring>

namespace
{
// After this long without a picture over the fast lane, Remote Desktop's is shown again.
constexpr qint64 laneFreshMs = 500;
constexpr quint32 stateMinimized = 0x02;
constexpr quint32 stateMaximized = 0x03;
// The largest size a window can have, Qt's own limit for "none".
constexpr int sizeLimit = (1 << 24) - 1;
constexpr quint32 stateHidden = 0x00;
// Once the app has drawn, how long it may take to come to the loading
// window's size before it is shown at the size Windows gave it.
constexpr int handoffResizeMs = 400;
// An app window that has drawn nothing by then is shown anyway: Windows
// says it is open, so the loading window has nothing left to wait for.
constexpr int handoffBlankMs = 4000;
// One that has only an empty window to show is waited for this long.
constexpr int handoffEmptyMs = 1500;
// An edge drag paused this long is taken as done: the compositor never says
// when it lets go, and the pointer often ends off the window.
constexpr int sizeSettleMs = 200;
// How long Windows has to leave a window's size alone before the window
// here is made to match it.
constexpr int frameSettleMs = 800;
// A change of scale: how long the app's new picture has to hold still before
// it is shown, at its expected size and at another; the longest it is waited
// for, from its first piece and in all; and the fade into it.
constexpr int crossingQuietMs = 40;
constexpr int crossingOddQuietMs = 250;
constexpr int crossingPiecesMs = 500;
constexpr int crossingMs = 1000;
// While a window is resized: the longest one size is waited for, and the
// longest a picture with a part the app has not painted yet is passed over.
constexpr int resizeWaitMs = 300;
constexpr int unpaintedMs = 250;
constexpr int sentToScreenMs = 1000;
constexpr int arriveMs = 100;
constexpr int crossingFadeMs = 100;
// How long the loading window takes to fade into the app (board 9.11's
// closing sequence, wlcomplete to wlapp).
constexpr int finishMs = 1760;

QRect deviceRect(const QRect &logical, qreal dpr, const QSize &bounds)
{
    const int x0 = int(std::floor(logical.left() * dpr));
    const int y0 = int(std::floor(logical.top() * dpr));
    const int x1 = int(std::ceil((logical.left() + logical.width()) * dpr));
    const int y1 = int(std::ceil((logical.top() + logical.height()) * dpr));
    return QRect(x0, y0, x1 - x0, y1 - y0).intersected(QRect(QPoint(0, 0), bounds));
}

QRect logicalRect(const QRect &device, qreal dpr)
{
    const int x0 = int(std::floor(device.left() / dpr));
    const int y0 = int(std::floor(device.top() / dpr));
    const int x1 = int(std::ceil((device.left() + device.width()) / dpr));
    const int y1 = int(std::ceil((device.top() + device.height()) / dpr));
    return QRect(x0, y0, x1 - x0, y1 - y0);
}

Qt::Edges edgesFor(quint16 type)
{
    switch (type) {
    case RAIL_WMSZ_LEFT: return Qt::LeftEdge;
    case RAIL_WMSZ_RIGHT: return Qt::RightEdge;
    case RAIL_WMSZ_TOP: return Qt::TopEdge;
    case RAIL_WMSZ_TOPLEFT: return Qt::TopEdge | Qt::LeftEdge;
    case RAIL_WMSZ_TOPRIGHT: return Qt::TopEdge | Qt::RightEdge;
    case RAIL_WMSZ_BOTTOM: return Qt::BottomEdge;
    case RAIL_WMSZ_BOTTOMLEFT: return Qt::BottomEdge | Qt::LeftEdge;
    case RAIL_WMSZ_BOTTOMRIGHT: return Qt::BottomEdge | Qt::RightEdge;
    default: return {};
    }
}
}

RailWindow::RailWindow(Rail *rail, Client *client, const QString &appId)
    : m_rail(rail)
    , m_client(client)
    , m_appId(appId)
{
    static quint64 nextPlaceKey = 1;
    m_placeKey = nextPlaceKey++;
    setSurfaceType(QSurface::RasterSurface);
    QSurfaceFormat format;
    format.setAlphaBufferSize(8);
    setFormat(format);
    setFlags(Qt::Window | Qt::FramelessWindowHint);
    m_store = std::make_unique<QBackingStore>(this);
    setCursor(rail->cursor());
    m_handoffTimer.setSingleShot(true);
    connect(&m_handoffTimer, &QTimer::timeout, this, [this] {
        if (m_handoffResizing && !m_hasSurface && !m_primary) {
            // Nothing drawn yet: whatever comes first is shown, at any size.
            m_handoffResizing = false;
            m_handoffTimer.start(handoffBlankMs);
            return;
        }
        appReady();
    });
    m_followSettle.setSingleShot(true);
    connect(&m_followSettle, &QTimer::timeout, this, &RailWindow::followSettled);
    // A window dragged across screens can change screen more than once on
    // the way; Windows hears where it ended up.
    m_screenSettle.setSingleShot(true);
    m_screenSettle.setInterval(300);
    connect(&m_screenSettle, &QTimer::timeout, this, &RailWindow::followScreen);
    connect(this, &QWindow::screenChanged, this, [this] { m_screenSettle.start(); });
    m_maximiseTimer.setSingleShot(true);
    connect(&m_maximiseTimer, &QTimer::timeout, this, &RailWindow::maximiseTimeout);
    m_sizeSettle.setSingleShot(true);
    m_sizeSettle.setInterval(sizeSettleMs);
    connect(&m_sizeSettle, &QTimer::timeout, this, &RailWindow::sizeSettled);
    m_crossingReady.setSingleShot(true);
    m_crossingReady.setTimerType(Qt::PreciseTimer);
    connect(&m_crossingReady, &QTimer::timeout, this, [this] {
        m_crossing.fade.start();
        requestUpdate();
    });
    m_resizeWait.setSingleShot(true);
    connect(&m_resizeWait, &QTimer::timeout, this, [this] {
        m_resizeAsked = QSize();
        if (m_resizing) {
            resizeStep();
        }
    });
    m_rdpSettle.setSingleShot(true);
    m_rdpSettle.setInterval(100);
    connect(&m_rdpSettle, &QTimer::timeout, this, [this] {
        m_laneAt.invalidate();  // The lane's next picture starts from Remote Desktop's again.
        m_damage += QRect(QPoint(0, 0), m_surfaceSize);
        takePicture();
    });
    m_unpaintedWait.setSingleShot(true);
    connect(&m_unpaintedWait, &QTimer::timeout, this, [this] {
        // Long enough: taken as the app's own black.
        m_blackRight = m_blackBottom = true;
        takePicture();
    });
    m_frameSettle.setSingleShot(true);
    m_frameSettle.setInterval(frameSettleMs);
    connect(&m_frameSettle, &QTimer::timeout, this, &RailWindow::frameSettled);
}

RailWindow::~RailWindow()
{
    releaseKeys();
}

double RailWindow::scale() const
{
    if (m_id && m_frame.isValid()) {
        return m_rail->scaleFor(m_frame);
    }
    return m_rail->scaleForScreen(screen());
}

int RailWindow::monitorHere() const
{
    const QList<Monitor> &layout = m_rail->layout();
    const int on = m_rail->monitorFor(screen());
    if (m_fullScreen) {
        return on;  // Never half on another.
    }
    const double given = devicePixelRatio();
    // A screen that has just changed itself is not in the layout yet, and
    // its new scale may be another screen's.
    if (on < 0 || std::abs(layout[on].scale - given) < 0.01 || layout[on].logical != screen()->geometry()) {
        return on;
    }
    int found = -1;
    for (int i = 0; i < layout.size(); ++i) {
        if (std::abs(layout[i].scale - given) < 0.01) {
            if (found >= 0) {
                return on;  // Either of two: known once the window has left this one.
            }
            found = i;
        }
    }
    return found >= 0 ? found : on;
}

void RailWindow::followScreen()
{
    const QList<Monitor> &layout = m_rail->layout();
    if (!m_id || m_loading || m_popup || !isVisible() || (windowStates() & Qt::WindowMinimized) || !m_frame.isValid() || layout.size() < 2) {
        return;
    }
    // Rail::relayout calls this again once Windows has the new layout.
    if (!m_rail->layoutCurrent()) {
        return;
    }
    if (m_resizing) {
        // Being resized across the edge of its screen: after that.
        m_screenSettle.start();
        return;
    }
    if (m_sentToScreen.isValid() && m_sentToScreen.elapsed() < sentToScreenMs) {
        m_screenSettle.start();
        return;
    }
    const int to = monitorHere();
    const int from = monitors::at(layout, m_frame);
    if (to < 0 || to == from || m_follow.monitor == to) {
        return;
    }
    moveToMonitor(to, size());
}

QRect RailWindow::placeOn(int from, int to, const QSize &size) const
{
    const QList<Monitor> &layout = m_rail->layout();
    const QRect b = layout[to].rect;
    QPoint at = b.topLeft() + QPoint((b.width() - size.width()) / 2, (b.height() - size.height()) / 2);
    if (from >= 0) {
        // The same place in proportion to the monitor.
        const QRect a = layout[from].rect;
        const QPoint rel = m_frame.topLeft() - a.topLeft();
        at = QPoint(b.left() + int(std::lround(double(rel.x()) * b.width() / a.width())), b.top() + int(std::lround(double(rel.y()) * b.height() / a.height())));
    }
    at.setX(qBound(b.left(), at.x(), std::max(b.left(), b.left() + b.width() - size.width())));
    at.setY(qBound(b.top(), at.y(), std::max(b.top(), b.top() + b.height() - size.height())));
    return QRect(at, size);
}

void RailWindow::moveToMonitor(int to, const QSize &logical)
{
    const QList<Monitor> &layout = m_rail->layout();
    const Monitor &target = layout[to];
    const int from = monitors::at(layout, m_frame);
    const double ratio = from >= 0 ? target.scale / layout[from].scale : 1.0;
    const bool maximized = (windowStates() & Qt::WindowMaximized) || m_showState == stateMaximized;
    const QSize wanted(int(std::lround(logical.width() * target.scale)), int(std::lround(logical.height() * target.scale)));
    QRect rect;
    if (m_fullScreen) {
        rect = target.rect;
    } else if (maximized) {
        // Maximised on the screen here: it fills the same space there.
        rect = QRect(target.rect.topLeft(), wanted).intersected(target.rect);
    } else if (m_loading && (m_style & WS_THICKFRAME)) {
        // The app is still being handed its loading window: it is asked for
        // the loading window's size as well.
        rect = placeOn(from, to, wanted);
    } else {
        // Moved at its own size, which Windows rescales for the monitor's
        // scale as it arrives, as it does when a window is dragged across.
        const QSize expected(int(std::lround(m_frame.width() * ratio)), int(std::lround(m_frame.height() * ratio)));
        rect = QRect(placeOn(from, to, expected).topLeft(), m_frame.size());
    }
    m_follow = Follow();
    m_follow.monitor = to;
    m_follow.logical = logical;
    m_follow.since.start();
    qInfo("lsw-client: window %08x goes to Windows' monitor %s (scale %.2f) at %d,%d %dx%d", m_id, qPrintable(target.name), target.scale,
          rect.x(), rect.y(), rect.width(), rect.height());
    beginCrossing(wanted);
    m_client->moveWindow(m_id, rect);
    // Windows may be slow to move a busy app; the first frame from it
    // shortens this.
    m_followSettle.start(1500);
}

void RailWindow::askFrame(const QRect &frame)
{
    m_client->moveWindow(m_id, monitors::inside(m_rail->layout(), monitors::at(m_rail->layout(), m_frame), frame));
}

void RailWindow::beginCrossing(const QSize &expected)
{
    if (m_loading || !m_hasContent || !m_hasSurface || (m_surfaceSize - expected).isNull()) {
        return;
    }
    if (m_crossing.before.isNull() || m_crossing.fade.isValid()) {
        m_crossing = Crossing();
        m_client->withSurface(m_surfaceId, [this](const uchar *data, int stride, QSize size) {
            m_crossing.before = QImage(data, size.width(), size.height(), stride, !m_layered && !m_alpha ? QImage::Format_RGB32 : QImage::Format_ARGB32_Premultiplied).copy();
        });
    }
    m_crossing.expected = expected;
    m_crossing.arrived.invalidate();
    m_crossing.shown = false;
    m_crossingReady.start(crossingMs);
    m_damage = QRect(QPoint(0, 0), m_surfaceSize);
    requestUpdate();
}

bool RailWindow::followFrame()
{
    if (m_follow.monitor < 0) {
        return false;
    }
    // A maximised one has its size from here, not from the app.
    m_followSettle.start((windowStates() & Qt::WindowMaximized) ? 150 : 400);
    return true;
}

void RailWindow::followSettled()
{
    if (m_follow.monitor < 0) {
        return;
    }
    const QList<Monitor> &layout = m_rail->layout();
    const bool there = monitors::at(layout, m_frame) == m_follow.monitor;
    const QSize got = logicalSize(m_frame.size());
    const bool off = std::abs(got.width() - m_follow.logical.width()) > 2 || std::abs(got.height() - m_follow.logical.height()) > 2;
    const bool maximized = windowStates() & Qt::WindowMaximized;
    if (there && off && ((m_style & WS_THICKFRAME) || maximized) && !m_follow.corrected && m_follow.since.elapsed() < 4000) {
        // It arrived at another size than it has here: rescaled twice, or
        // not at all. Asked once more for its size; an app that insists on
        // its own keeps it.
        m_follow.corrected = true;
        const QSize wanted(int(std::lround(m_follow.logical.width() * scale())), int(std::lround(m_follow.logical.height() * scale())));
        qInfo("lsw-client: window %08x arrived at %dx%d; asked for %dx%d", m_id, m_frame.width(), m_frame.height(), wanted.width(), wanted.height());
        askFrame(QRect(m_frame.topLeft(), wanted));
        m_followSettle.start(600);
        return;
    }
    m_follow.monitor = -1;
    // Drawn to fill the window until now.
    m_damage = QRect(QPoint(0, 0), m_hasSurface ? m_surfaceSize : m_frame.size());
    requestUpdate();
    if (!there) {
        qInfo("lsw-client: window %08x stayed on its monitor in Windows", m_id);
    }
    if (off && !m_loading && !maximized && !m_fullScreen) {
        resize(got);
    }
}

QSize RailWindow::logicalSize(const QSize &remote) const
{
    return QSize(std::max(1, int(std::lround(remote.width() / scale()))), std::max(1, int(std::lround(remote.height() / scale()))));
}

bool RailWindow::remoteVisible() const
{
    return m_id != 0 && m_showState != stateHidden && m_frame.width() > 0 && m_frame.height() > 0;
}

void RailWindow::startLoading(const QString &title, const QIcon &icon, const QSize &size)
{
    m_loading = true;
    setTitle(title);
    resize(size);
    m_view.start(title, icon, Style::read());
}

void RailWindow::stopLoading()
{
    if (!m_loading) {
        return;
    }
    m_loading = false;
    m_handoffTimer.stop();
    const QString title = property("remoteTitle").toString();
    if (!title.isEmpty()) {
        setTitle(title);
    }
    if (m_frame.isValid() && logicalSize(m_frame.size()) != intendedSize()) {
        resizeAroundCentre(logicalSize(m_frame.size()));
    }
    m_damage = QRect(QPoint(0, 0), m_hasSurface ? m_surfaceSize : m_frame.size());
    m_fullRepaint = true;
    requestUpdate();
    // The app is where its loading window was: Windows hears so, and the
    // app saves that place as its own.
    m_rail->syncPosition(this);
    m_frameSettle.start();
}

QSize RailWindow::intendedSize() const
{
    return m_targetSize.isValid() ? m_targetSize : size();
}

void RailWindow::resizeAroundCentre(const QSize &to)
{
    if (to == intendedSize()) {
        return;
    }
    // Wayland gives a client no way to keep its centre in place while it
    // resizes, so the window grows from its top left corner.
    m_targetSize = to;
    resize(to);
}

void RailWindow::setLoadingStage(LoadingView::Stage stage)
{
    m_view.setStage(stage);
}

void RailWindow::setLoadingEnded()
{
    m_view.setEnded();
    m_fullRepaint = true;
    requestUpdate();
}

void RailWindow::setLoadingReason(const QString &reason, int percent, const QString &progress)
{
    m_view.setReason(reason, percent, progress);
    m_fullRepaint = true;
}

void RailWindow::beginHandoff()
{
    m_view.setStage(LoadingView::Stage::AlmostReady);
    m_view.arrive();
    // Nothing moves or resizes once the app shows. A resizable app is asked
    // to take this window's size; one Windows will not resize (a fixed
    // dialog such as Character Map) gives this window its own size now,
    // before its picture comes. The app is shown as soon as it has drawn,
    // whether or not it took the size: the handoff never waits on the app
    // agreeing to it.
    const QSize wanted(int(std::lround(width() * scale())), int(std::lround(height() * scale())));
    m_handoffSize = m_frame.size();
    m_handoffResizing = false;
    const QList<Monitor> &layout = m_rail->layout();
    const int to = layout.size() > 1 ? monitorHere() : -1;
    const int from = monitors::at(layout, m_frame);
    if (to >= 0 && from >= 0 && to != from && m_frame.isValid() && !(m_style & WS_MAXIMIZE)) {
        // The app opened on another of Windows' monitors than the screen its
        // loading window is on: it moves to this screen's, and is drawn at
        // its scale.
        const double target = layout[to].scale;
        const QSize logical = (m_style & WS_THICKFRAME) ? size() : logicalSize(m_frame.size());
        m_handoffSize = QSize(int(std::lround(logical.width() * target)), int(std::lround(logical.height() * target)));
        m_handoffResizing = true;
        if (logical != intendedSize()) {
            resizeAroundCentre(logical);
            m_fullRepaint = true;
            requestUpdate();
        }
        moveToMonitor(to, logical);
    } else if ((m_style & WS_THICKFRAME) && m_frame.isValid() && m_frame.size() != wanted && !(m_style & WS_MAXIMIZE)) {
        m_handoffSize = wanted;
        m_handoffResizing = true;
        askFrame(QRect(m_frame.topLeft(), wanted));
    } else if (m_frame.isValid() && !(m_style & WS_MAXIMIZE) && logicalSize(m_frame.size()) != intendedSize()) {
        resizeAroundCentre(logicalSize(m_frame.size()));
        m_fullRepaint = true;
        requestUpdate();
    }
    // A move to another monitor takes Windows longer: the app rescales too.
    m_handoffTimer.start(m_handoffResizing ? handoffResizeMs * (m_follow.monitor >= 0 ? 6 : 3) : handoffBlankMs);
    if (m_hasSurface || m_primary) {
        handoffContent(m_hasSurface ? m_surfaceSize : m_frame.size());
    }
}

void RailWindow::handoffContent(const QSize &drawn)
{
    if (!m_loading || !m_id || m_view.finishing() || !m_handoffSize.isValid()) {
        return;
    }
    if (blank()) {
        if (!m_waitsBlank) {
            m_waitsBlank = true;
            m_handoffTimer.start(handoffEmptyMs);
        }
        return;
    }
    if (m_waitsBlank) {
        m_waitsBlank = false;
        m_handoffTimer.start(handoffResizeMs);
    }
    // A pixel or two either way is rounding in Windows' rescaling.
    if (!m_handoffResizing || (std::abs(drawn.width() - m_handoffSize.width()) <= 2 && std::abs(drawn.height() - m_handoffSize.height()) <= 2)) {
        appReady();
        return;
    }
    // Drawn, but not at the size asked for yet: it is given a moment.
    if (m_follow.monitor < 0 && (!m_handoffTimer.isActive() || m_handoffTimer.remainingTime() > handoffResizeMs)) {
        m_handoffTimer.start(handoffResizeMs);
    }
}

void RailWindow::appReady()
{
    if (!m_loading || m_view.finishing()) {
        return;
    }
    m_handoffTimer.stop();
    if (m_frame.isValid() && logicalSize(m_frame.size()) != intendedSize()) {
        // Windows kept its own size (the app did not take this window's):
        // the window takes Windows', once, as the app comes in.
        resizeAroundCentre(logicalSize(m_frame.size()));
    }
    m_view.finish();
    m_fullRepaint = true;
    requestUpdate();
    // The fade is paced by the compositor's frames; if one never comes (a
    // frame lost around a resize), the window would be left half faded
    // into the loading window. It is finished by the clock as well.
    for (int at : {finishMs + 100, finishMs + 1000}) {
        QTimer::singleShot(at, this, [this] {
            if (m_loading && m_view.done()) {
                render();
            }
        });
    }
}

void RailWindow::adopt(quint32 id)
{
    m_id = id;
    // Windows sends a new window's picture straight away; if it has not
    // come (a window Windows had drawn before this connection), it is asked
    // for again.
    for (int delay : {800, 2500}) {
        QTimer::singleShot(delay, this, [this] {
            if (m_loading && !m_hasSurface && !m_primary && m_frame.isValid()) {
                m_client->refresh(m_frame);
            }
        });
    }
}

void RailWindow::unadopt()
{
    m_id = 0;
    m_hasSurface = false;
    m_primary = false;
    m_hasContent = false;
    m_surfaceId = 0;
    m_surfaceSize = QSize();
    m_frame = QRect();
    m_damage = QRegion();
    m_crossing = Crossing();
    m_crossingReady.stop();
    m_handoffTimer.stop();
    m_handoffSize = QSize();
    m_handoffResizing = false;
    m_waitsBlank = false;
    m_view.unarrive();
    m_fullRepaint = true;
    requestUpdate();
}

void RailWindow::setRemoteState(quint32 id, quint32 style, quint32 exStyle, bool popup)
{
    m_id = id;
    const bool resizable = (style ^ m_style) & WS_THICKFRAME;
    m_style = style;
    m_exStyle = exStyle;
    m_layered = (exStyle & WS_EX_LAYERED) && popup;
    // A see-through window Windows passes clicks through (an app's overlay,
    // a dimmed backdrop) does the same here. Taking the clicks, one that
    // covered the screen left nothing under it usable, the desktop's own apps
    // included (issue 92).
    const bool clickThrough = (exStyle & WS_EX_TRANSPARENT) && (exStyle & WS_EX_LAYERED);
    if (clickThrough != flags().testFlag(Qt::WindowTransparentForInput)) {
        setFlag(Qt::WindowTransparentForInput, clickThrough);
    }
    if (popup != m_popup && !handle()) {
        m_popup = popup;
        // Menus and tooltips are popups of the window they belong to; they
        // never take the keyboard from it, which Windows keeps routing.
        setFlags(popup ? (Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus) : (Qt::Window | Qt::FramelessWindowHint));
    }
    if (resizable) {
        updateEdges();
    }
}

bool RailWindow::setRemoteFullScreen(bool full, QScreen *screen)
{
    if (full == m_fullScreen) {
        return false;
    }
    m_fullScreen = full;
    if (full && m_popup) {
        // Shown as a popup until now (a borderless window that then grew to
        // cover its monitor). A popup stays above every other window on the
        // desktop and can never be full screen, so it is made again as a
        // window of its own.
        const bool shown = isVisible();
        destroy();
        m_popup = false;
        setTransientParent(nullptr);
        setFlags(Qt::Window | Qt::FramelessWindowHint);
        m_store = std::make_unique<QBackingStore>(this);
        m_store->resize(size());
        m_iconSent = false;
        if (screen) {
            setScreen(screen);
        }
        return shown;
    }
    if (screen) {
        setScreen(screen);
    }
    if (!isVisible() || (windowStates() & Qt::WindowMinimized)) {
        return false;
    }
    if (full) {
        showFullScreen();
    } else {
        m_leftFullScreen.start();
        showNormal();
        if (m_frame.isValid()) {
            resize(logicalSize(m_frame.size()));
        }
    }
    return false;
}

void RailWindow::whenInPlace(std::function<void()> then, int tries)
{
    const bool there = m_follow.monitor < 0 && !m_sizeSettle.isActive() && !m_resizing && !m_moveSize && monitors::at(m_rail->layout(), m_frame) == monitorHere();
    if (there || tries == 0) {
        then();
        return;
    }
    QTimer::singleShot(50, this, [this, then = std::move(then), tries] { whenInPlace(then, tries - 1); });
}

bool RailWindow::openWhereWindowsHasIt()
{
    const int to = monitors::at(m_rail->layout(), m_frame);
    QScreen *screen = m_rail->screenOf(to);
    if (!screen || m_rail->layout().size() < 2 || !m_id || m_loading || m_popup) {
        return false;
    }
    m_rail->log(m_id, QStringLiteral("opens on the screen Windows has it on, %1").arg(screen->name()));
    // By its place as well: without one, Qt opens it on the pointer's screen.
    setScreen(screen);
    setPosition(screen->geometry().topLeft());
    m_sentToScreen.start();
    if (m_fullScreen) {
        showFullScreen();
        return true;
    }
    // Full screen is the one way Wayland has to name a screen, and only as a
    // window opens; maximised there a moment later (exposeEvent()).
    m_opening = Opening::FullScreen;
    showFullScreen();
    return true;
}

void RailWindow::setFrame(const QRect &frame)
{
    const bool resized = frame.size() != m_frame.size();
    const int before = m_frame.isValid() ? monitors::at(m_rail->layout(), m_frame) : -1;
    m_frame = frame;
    // Moved by the app itself (PowerPoint's presenter view and slide show
    // swapped), not from here.
    if (const int now = monitors::at(m_rail->layout(), m_frame); before >= 0 && now != before && now != monitorHere() && m_follow.monitor < 0 && !m_moveSize
        && !m_resizing && isVisible() && !(windowStates() & Qt::WindowMinimized) && m_rail->layoutSettled() && (m_fullScreen || m_showState == stateMaximized)) {
        // Opened again there: the compositor won't move one it already shows.
        hide();
        m_rail->show(this, m_showState);
    }
    if ((m_minTrack.isValid() || m_maxTrack.isValid())
        && (std::abs(scale() - m_trackScale) > 0.001 || monitors::at(m_rail->layout(), m_frame) != m_trackMonitor)) {
        applyMinMax();
    }
    if (resized) {
        m_frameSettle.start();
    }
    if (followFrame()) {
        // On its way to another monitor: the size here holds until the app
        // has rescaled for it.
        return;
    }
    if (m_restoreSize.isValid() && !(windowStates() & Qt::WindowMaximized)) {
        return;  // setShowState() sets this one right.
    }
    if (m_resizing) {
        // Growing, the next size waits for the app to have painted this one;
        // asked sooner, it would hardly ever be seen painted.
        const bool grows = frame.width() > m_shown.width() || frame.height() > m_shown.height();
        if (!grows || !m_hasSurface || m_surfaceSize == frame.size()) {
            resizeAnswered();
        }
        return;
    }
    if (m_moveSize || m_sizeSettle.isActive()) {
        // An answer to a size already left behind; sizeSettled() catches up.
        return;
    }
    if (resized && !m_loading && !m_fullScreen && !(windowStates() & (Qt::WindowMaximized | Qt::WindowFullScreen))) {
        m_sizeWaits = m_hasSurface && m_hasContent && isVisible() && m_surfaceSize != frame.size();
        if (!m_sizeWaits) {
            resize(logicalSize(frame.size()));
        }
    }
}

void RailWindow::setShowState(quint32 state)
{
    const bool restored = m_showState == stateMaximized && state != stateMaximized;
    m_showState = state;
    if (!restored || !m_restoreSize.isValid()) {
        return;
    }
    // Restored in Windows to the size and monitor it had there before.
    const QSize wanted = m_restoreSize;
    m_restoreSize = QSize();
    if (wanted != size() || (windowStates() & (Qt::WindowMaximized | Qt::WindowMinimized)) || m_follow.monitor >= 0 || m_moveSize || m_resizing) {
        return;
    }
    if (const int to = monitorHere(); to >= 0 && to != monitors::at(m_rail->layout(), m_frame)) {
        moveToMonitor(to, wanted);
        return;
    }
    const QSize got = logicalSize(m_frame.size());
    if (std::abs(got.width() - wanted.width()) > 2 || std::abs(got.height() - wanted.height()) > 2) {
        m_sizeSettle.start();
        askFrame(QRect(m_frame.topLeft(), QSize(int(std::lround(wanted.width() * scale())), int(std::lround(wanted.height() * scale())))));
    }
}

void RailWindow::setRemoteTitle(const QString &title)
{
    if (!m_loading) {
        setTitle(title);
    } else {
        // Kept for when the app takes over.
        setProperty("remoteTitle", title);
    }
}

void RailWindow::setIcon(const QImage &image, bool big)
{
    if (image.isNull()) {
        return;
    }
    if (!big && !m_remoteIcon.isNull()) {
        return;
    }
    m_remoteIcon = image;
    QWindow::setIcon(QIcon(QPixmap::fromImage(image)));
    if (isVisible()) {
        sendIcon();
    }
}

void RailWindow::sendIcon()
{
    // Qt 6.8 does not pass a window's icon on to the compositor; the icon
    // Windows sent (or the app's, while loading) goes over the protocol
    // for it, so the taskbar shows it even for an app with no entry.
    if (m_popup) {
        return;
    }
    QImage image = m_remoteIcon;
    if (image.isNull()) {
        // Windows sent none (a WPF window often has none of its own): the
        // app's Start entry icon, before this program's own, which is all
        // QWindow::icon() falls back to.
        const QIcon entry = QIcon::fromTheme(m_appId);
        const QIcon fallback = entry.isNull() ? icon() : entry;
        if (!fallback.isNull()) {
            image = fallback.pixmap(QSize(64, 64)).toImage();
        }
    }
    if (!image.isNull()) {
        m_iconSent = WaylandExtras::instance().setIcon(this, image);
    }
}

void RailWindow::setAppId(const QString &appId)
{
    if (appId == m_appId) {
        return;
    }
    m_appId = appId;
    if (!isVisible() || m_popup) {
        return;
    }
    if (WaylandExtras::instance().setAppId(this, appId)) {
        // The icon may have been the stand-in for an app with no entry.
        if (m_remoteIcon.isNull()) {
            sendIcon();
        }
        return;
    }
    // Without the window's own protocol object the app id is only read
    // when the window is shown, so it is shown again to carry the new one.
    {
        const QString saved = QGuiApplication::desktopFileName();
        QGuiApplication::setDesktopFileName(appId);
        hide();
        show();
        QGuiApplication::setDesktopFileName(saved);
    }
}

void RailWindow::setMinMax(const QSize &minTrack, const QSize &maxTrack)
{
    if (minTrack.isValid() && minTrack.width() > 0) {
        m_minTrack = minTrack;
    }
    if (maxTrack.isValid() && maxTrack.width() > 0 && maxTrack.width() < 30000) {
        m_maxTrack = maxTrack;
    }
    applyMinMax();
}

void RailWindow::applyMinMax()
{
    m_trackScale = scale();
    m_trackMonitor = m_frame.isValid() ? monitors::at(m_rail->layout(), m_frame) : -1;
    if (m_minTrack.isValid()) {
        setMinimumSize(logicalSize(m_minTrack));
    }
    if (!m_maxTrack.isValid()) {
        return;
    }
    // Windows' own largest size for a window that has none of its own is
    // its monitor and the borders round it. That is no limit here: the
    // window may be on a screen at another scale by now, where the same
    // pixels are a smaller part of it, and maximising would stop short
    // (#188).
    const QList<Monitor> &layout = m_rail->layout();
    const int monitor = m_trackMonitor;
    if (monitor >= 0 && m_maxTrack.width() >= layout[monitor].rect.width() && m_maxTrack.height() >= layout[monitor].rect.height()) {
        setMaximumSize(QSize(sizeLimit, sizeLimit));
        return;
    }
    setMaximumSize(logicalSize(m_maxTrack));
}

void RailWindow::surfaceDamaged(quint16 surfaceId, const QRegion &damage, const QSize &size)
{
    if (!m_hasSurface || surfaceId != m_surfaceId || size != m_surfaceSize) {
        m_surfaceId = surfaceId;
        m_surfaceSize = size;
        m_hasSurface = true;
        m_primary = false;
        m_damage = QRect(QPoint(0, 0), size);
    } else {
        m_damage += damage;
    }
    if (!m_crossing.before.isNull() && !m_crossing.fade.isValid() && (m_crossing.arrived.isValid() || size != m_crossing.before.size())) {
        if (!m_crossing.arrived.isValid()) {
            m_crossing.arrived.start();
        }
        const QSize off = size - m_crossing.expected;
        const int quiet = std::abs(off.width()) <= 8 && std::abs(off.height()) <= 8 ? crossingQuietMs : crossingOddQuietMs;
        m_crossingReady.start(int(std::clamp<qint64>(crossingPiecesMs - m_crossing.arrived.elapsed(), 0, quiet)));
    }
    handoffContent(size);
    if (!m_resizing && m_crossing.before.isNull() && m_lane.size() == size && m_laneAt.isValid() && m_laneAt.elapsed() <= laneFreshMs) {
        // The lane's pictures are drawn meanwhile: Remote Desktop's own, a
        // little later and of the same moment, would only show those again,
        // between the lane's, and the window would move unevenly. Once it
        // stops changing, it is drawn all the same (m_rdpSettle).
        m_damage -= damage;
        m_rdpSettle.start();
        return;
    }
    if (m_resizing) {
        QImage now;
        m_client->withSurface(surfaceId, [&now](const uchar *data, int stride, QSize size) { now = QImage(data, size.width(), size.height(), stride, QImage::Format_ARGB32_Premultiplied).copy(); });
        if (now.isNull()) {
            return;  // Gone already: the next size's is on its way.
        }
        m_taken = now;
        m_surfaceSize = now.size();
    }
    if (m_hasContent && !m_loading && (m_resizing || size != m_shown) && m_crossing.before.isNull() && unpainted()) {
        if (!m_unpaintedWait.isActive()) {
            m_unpaintedWait.start(unpaintedMs);
        }
        return;
    }
    takePicture();
}

void RailWindow::lanePicture(QSize window, QRect rect, const QByteArray &rows, qint64 arrivedNs)
{
    // Windows' capture is at times a pixel wider or taller than Remote
    // Desktop's surface (its rounding): that edge row or column is left out.
    // Remote Desktop's surface can also be taller or wider than the window
    // itself (rounded up to whole 16-pixel blocks, as for a maximised one):
    // the window is its top left, as the lane's picture is.
    const auto within = [](QSize a, QSize b) { return std::abs(a.width() - b.width()) <= 1 && std::abs(a.height() - b.height()) <= 1; };
    const bool near = within(window, m_surfaceSize)
        || (within(window, m_frame.size()) && window.width() <= m_surfaceSize.width() && window.height() <= m_surfaceSize.height());
    const QRect shown = rect & QRect(QPoint(0, 0), m_surfaceSize);
    if (!m_hasSurface || !near || m_resizing || !QRect(QPoint(0, 0), window).contains(rect)
        || rows.size() != qsizetype(rect.width()) * rect.height() * 4) {
        static bool told = false;
        if (!told && qEnvironmentVariableIsSet("LSW_DEBUG") && m_hasSurface && !near) {
            told = true;
            qInfo("lane: a window of %dx%d, its surface %dx%d", window.width(), window.height(), m_surfaceSize.width(), m_surfaceSize.height());
        }
        return;
    }
    if (shown.isEmpty()) {
        return;
    }
    if (m_lane.size() != m_surfaceSize || !m_laneAt.isValid() || m_laneAt.elapsed() > laneFreshMs) {
        // Starts from what Remote Desktop has: only changes come over the lane.
        m_client->withSurface(m_surfaceId, [this](const uchar *data, int stride, QSize size) {
            m_lane = QImage(data, size.width(), size.height(), stride, QImage::Format_ARGB32_Premultiplied).copy();
        });
        if (m_lane.size() != m_surfaceSize) {
            return;
        }
    }
    for (int y = shown.top(); y <= shown.bottom(); ++y) {
        std::memcpy(m_lane.scanLine(y) + qsizetype(shown.left()) * 4, rows.constData() + (qsizetype(y - rect.top()) * rect.width() + (shown.left() - rect.left())) * 4,
                    size_t(shown.width()) * 4);
    }
    m_laneAt.start();
    if (!m_laneArrived) {
        m_laneArrived = arrivedNs;
    }
    m_damage += shown;
    // Drawn now rather than at the compositor's next frame callback, which is
    // 8 ms off on average: the compositor shows what came last when it draws.
    if (isExposed() && handle() && !m_updateQueued && !m_loading && qEnvironmentVariableIntValue("LSW_LANE_PACED") == 0) {
        renderRemote();
    } else {
        scheduleRender();
    }
}

bool RailWindow::blank() const
{
    bool same = false;
    if (m_hasSurface) {
        m_client->withSurface(m_surfaceId, [&same](const uchar *data, int stride, QSize size) {
            // Inside its border and rounded corners.
            constexpr int rim = 12;
            constexpr int step = 3;
            if (size.width() <= 2 * rim || size.height() <= 2 * rim) {
                return;
            }
            auto row = [&](int y) { return reinterpret_cast<const quint32 *>(data + qsizetype(y) * stride); };
            const quint32 first = row(rim)[rim] & 0xffffff;
            same = true;
            for (int y = rim; y < size.height() - rim && same; y += step) {
                for (int x = rim; x < size.width() - rim && same; x += step) {
                    same = (row(y)[x] & 0xffffff) == first;
                }
            }
        });
    }
    return same;
}

bool RailWindow::unpainted()
{
    bool right = false;
    bool bottom = false;
    auto look = [&](const uchar *data, int stride, QSize size) {
        const int w = size.width();
        const int h = size.height();
        if (w < 8 || h < 8) {
            return;
        }
        auto black = [&](int x, int y) { return (reinterpret_cast<const quint32 *>(data + qsizetype(y) * stride)[x] & 0xffffff) == 0; };
        right = bottom = true;
        for (int y = h / 4; y < h * 3 / 4 && right; ++y) {
            right = black(w - 3, y);
        }
        for (int x = w / 4; x < w * 3 / 4 && bottom; ++x) {
            bottom = black(x, h - 3);
        }
    };
    if (m_resizing) {
        look(m_taken.constBits(), int(m_taken.bytesPerLine()), m_taken.size());
    } else {
        m_client->withSurface(m_surfaceId, look);
    }
    // An app that is black there anyway has painted it.
    const bool waits = (right && !m_blackRight) || (bottom && !m_blackBottom);
    if (!waits) {
        m_blackRight = right;
        m_blackBottom = bottom;
    }
    return waits;
}

void RailWindow::takePicture()
{
    m_unpaintedWait.stop();
    m_shown = m_surfaceSize;
    const QSize fits = logicalSize(m_surfaceSize);
    if (m_resizing) {
        if (fits != size()) {
            m_fitted = fits;
            resize(fits);
        }
        if (m_surfaceSize == m_frame.size()) {
            resizeAnswered();
        }
    } else if (m_sizeWaits && m_surfaceSize == m_frame.size()) {
        m_sizeWaits = false;
        if (!m_moveSize && !m_fullScreen && m_follow.monitor < 0 && !(windowStates() & (Qt::WindowMaximized | Qt::WindowFullScreen))) {
            resize(fits);
        }
    }
    scheduleRender();
}

void RailWindow::primaryDamaged(const QRegion &desktopDamage)
{
    if (m_hasSurface) {
        return;
    }
    const QRect frame = m_frame.translated(-m_client->desktopOrigin());
    const QRegion mine = desktopDamage.intersected(frame).translated(-frame.topLeft());
    if (mine.isEmpty()) {
        return;
    }
    m_primary = true;
    m_damage += mine;
    handoffContent(m_frame.size());
    scheduleRender();
}

void RailWindow::scheduleRender()
{
    // A window Windows drew before showing it gets its picture here before
    // it is shown, when it has no platform window yet: Qt drops the update
    // request then, and a flag left set would stop every later one, so the
    // window would only redraw when the compositor exposed it again (on a
    // focus change). The damage waits in m_damage for the first expose.
    if (m_updateQueued || !handle()) {
        return;
    }
    m_updateQueued = true;
    requestUpdate();
}

bool RailWindow::event(QEvent *event)
{
    switch (event->type()) {
    case QEvent::DragEnter:
    case QEvent::DragMove: {
        // Files from the desktop; they are copied, never moved.
        auto *drag = static_cast<QDragMoveEvent *>(event);
        if (m_id && !m_loading && !m_popup && !Clipboard::localUriList(drag->mimeData()->urls()).isEmpty()) {
            drag->setDropAction(Qt::CopyAction);
            drag->accept();
        } else {
            drag->ignore();
        }
        return true;
    }
    case QEvent::Drop: {
        auto *drop = static_cast<QDropEvent *>(event);
        const QList<QUrl> urls = drop->mimeData()->urls();
        if (!m_id || m_loading || m_popup || Clipboard::localUriList(urls).isEmpty()) {
            drop->ignore();
            return true;
        }
        drop->setDropAction(Qt::CopyAction);
        drop->accept();
        whenInPlace([this, urls, at = drop->position()] { m_rail->dropFiles(this, urls, false, toRemote(at)); });
        return true;
    }
    case QEvent::NativeGesture:
        if (m_id && !m_loading) {
            const auto gesture = static_cast<QNativeGestureEvent *>(event);
            rdpinput::pinch(m_client, gesture->gestureType(), gesture->value(), toRemote(gesture->position()), m_pinch);
        }
        return true;
    case QEvent::DevicePixelRatioChange:
        // On its way to a screen at another scale, perhaps in the middle of
        // a drag: Windows draws it at that one from now on, as apps here do.
        m_crossing.shown = false;
        m_damage = QRect(QPoint(0, 0), m_hasSurface ? m_surfaceSize : m_frame.size());
        if (m_moveSize && monitorHere() != monitors::at(m_rail->layout(), m_frame)) {
            // Out of Windows' own move loop first; endLocalMoveSize() goes on.
            finishMoveSize();
            m_screenSettle.start();
        } else {
            followScreen();
        }
        break;
    case QEvent::Hide:
        // A window shown again is a new toplevel to the compositor.
        m_iconSent = false;
        m_opening = Opening::No;
        qDeleteAll(m_edges);
        m_edges.clear();
        break;
    case QEvent::UpdateRequest:
        m_updateQueued = false;
        render();
        return true;
    case QEvent::Close:
        event->ignore();
        if (m_id) {
            // The app's window, or the loading window that has taken it and
            // is handing over: either way the app is what is being closed.
            if (!m_loading && (m_keysDown.contains(0x38) || m_keysDown.contains(0x38 | 0x100))) {
                // Alt+F4 is the compositor's: Windows saw Alt go down and will
                // see it come up with nothing between, which opens the app's
                // menu or its key tips. A Ctrl tap in between stops that.
                m_client->sendKey(true, false, 0x1D);
                m_client->sendKey(false, false, 0x1D);
            }
            m_rail->closeRequested(this);
        } else if (m_loading) {
            m_rail->cancel(property("token").toUInt(), QStringLiteral("cancelled"));
        }
        return true;
    case QEvent::Enter:
        if (m_id && !m_loading) {
            m_rail->pointerOver(scale());
        }
        if (m_moveSize) {
            finishMoveSize();
        }
        endResize();
        break;
    case QEvent::WindowStateChange:
        if ((windowStates() & Qt::WindowFullScreen) && !m_fullScreen && m_leftFullScreen.isValid() && m_leftFullScreen.elapsed() < sentToScreenMs) {
            // Windows took it back before the desktop had made it full screen,
            // and Qt only undoes what the desktop has confirmed.
            m_leftFullScreen.invalidate();
            QMetaObject::invokeMethod(this, [this] {
                if (!m_fullScreen && m_frame.isValid()) {
                    showNormal();
                    resize(logicalSize(m_frame.size()));
                }
            }, Qt::QueuedConnection);
            break;
        }
        if (m_opening != Opening::No) {
            if (m_opening != Opening::Maximized || windowStates() != Qt::WindowMaximized) {
                break;  // Only on its way to maximised, which it is in Windows.
            }
            m_opening = Opening::No;
            QMetaObject::invokeMethod(this, &RailWindow::sizedHere, Qt::QueuedConnection);
        }
        if (m_id && !m_loading && !m_popup) {
            const bool maximized = windowStates() & Qt::WindowMaximized;
            if (maximized && m_showState != stateMaximized) {
                if (m_moveSize) {
                    // Dragged to the top of the screen from the app's own
                    // title bar: Windows is still in its move loop, waiting
                    // for the button, and a maximise sent into the loop can
                    // be lost or undone as it ends, which leaves the app at
                    // its old size in a maximised window here (issue 92).
                    // The loop is ended first; Windows says when it is over.
                    finishMoveSize();
                    m_maximiseAfterMove = true;
                    m_maximiseTimer.start(1000);
                } else if (!m_maximiseAfterMove) {
                    sendMaximise();
                }
            } else if (!maximized) {
                m_maximiseAfterMove = false;
                m_maximiseSent = false;
                m_maximiseTimer.stop();
            }
            if (!maximized && m_showState == stateMaximized) {
                m_client->sysCommand(m_id, SC_RESTORE);
            }
            updateEdges();
        }
        break;
    default:
        break;
    }
    return QWindow::event(event);
}

void RailWindow::exposeEvent(QExposeEvent *)
{
    if (!isExposed()) {
        return;
    }
    if (m_fittingEdges) {
        // Only its strips moved: drawn once for all of them.
        scheduleRender();
        return;
    }
    if (m_resizing && m_drawnWhole) {
        m_store->flush(QRect(0, 0, 1, 1));
        return;
    }
    m_loadingPainted = false;
    if (!m_iconSent) {
        sendIcon();
    }
    if (m_loading) {
        m_rail->loadingShown(property("token").toUInt());
    }
    m_damage = QRect(QPoint(0, 0), m_hasSurface ? m_surfaceSize : m_frame.size());
    render();
    updateEdges();
    if (m_opening == Opening::FullScreen) {
        m_opening = Opening::Normal;
        // One step at a time: GNOME gives a window taken from full screen
        // straight to maximised no size at all.
        QTimer::singleShot(arriveMs, this, [this] {
            if (m_opening == Opening::Normal) {
                showNormal();
            }
        });
        QTimer::singleShot(2 * arriveMs, this, [this] {
            if (m_opening == Opening::Normal) {
                m_opening = Opening::Maximized;
                showMaximized();
            }
        });
        QTimer::singleShot(sentToScreenMs, this, [this] {
            if (m_opening != Opening::No) {
                m_opening = Opening::No;
                sizedHere();
            }
        });
    }
    // Shown: now it is on a screen, and Windows may have it on another
    // monitor (an app that opens where it was last time).
    m_screenSettle.start();
}

void RailWindow::resizeEvent(QResizeEvent *event)
{
    if (m_resizing && event->size() != m_fitted) {
        // The desktop's next size: Windows is asked for it, and the window
        // goes on at the size of the picture it has.
        m_resizeWanted = event->size();
        QMetaObject::invokeMethod(this, &RailWindow::sizedHere, Qt::QueuedConnection);
        if (const QSize has = logicalSize(m_shown); m_hasSurface && m_shown.isValid() && has != event->size()) {
            m_fitted = has;
            resize(has);
            return;
        }
    }
    m_fitted = QSize();
    m_drawnWhole = false;
    m_store->resize(event->size());
    m_crossing.shown = false;
    m_loadingPainted = false;
    if (event->size() == m_targetSize) {
        m_targetSize = QSize();
    }
    if (m_hasSurface) {
        m_damage = QRect(QPoint(0, 0), m_surfaceSize);
    }
    // What is drawn counts, not what Windows has announced.
    const QSize has = logicalSize(m_hasSurface ? m_surfaceSize : m_frame.size());
    if (m_id && !m_popup && !m_moveSize && !m_resizing && !m_fullScreen && m_follow.monitor < 0 && m_frame.isValid()
        && (std::abs(has.width() - event->size().width()) > 2 || std::abs(has.height() - event->size().height()) > 2)) {
        // Maximised, restored or snapped: Windows needs a moment to draw it.
        beginCrossing(QSize(int(std::lround(event->size().width() * scale())), int(std::lround(event->size().height() * scale()))));
    }
    // After that: moving the strips draws this window.
    updateEdges();
    // The compositor gives a size just before it says whether the window is
    // maximised with it: looked at once both are here.
    QMetaObject::invokeMethod(this, &RailWindow::sizedHere, Qt::QueuedConnection);
}

void RailWindow::sizedHere()
{
    if (m_loading || !m_id || m_popup || m_moveSize || m_fullScreen || m_opening != Opening::No) {
        return;
    }
    // The compositor sized the window itself (snapped to half the screen,
    // maximised): Windows follows, unless the window is on its way to
    // another monitor, which sets its size there.
    if (windowStates() & Qt::WindowMaximized) {
        m_resizing = {};
        sendWorkArea(size());
    } else if (m_resizing) {
        resizeStep();
    } else if (logicalSize(m_frame.size()) != size() && m_frame.isValid() && m_follow.monitor < 0) {
        if (m_showState == stateMaximized) {
            // On its way back from maximised: setShowState() goes on.
            m_restoreSize = size();
            m_frameSettle.start();
            return;
        }
        m_sizeSettle.start();
        askFrame(QRect(m_frame.topLeft(), QSize(int(std::lround(width() * scale())), int(std::lround(height() * scale())))));
    }
}

void RailWindow::render()
{
    if (!isExposed()) {
        return;
    }
    if (m_loading) {
        if (m_view.done()) {
            stopLoading();
        } else {
            renderLoading();
            return;
        }
    }
    if (m_unpaintedWait.isActive()) {
        // The picture it has stays; the desktop still gets its answer.
        m_store->flush(QRect(0, 0, 1, 1));
        return;
    }
    renderRemote();
}

void RailWindow::renderLoading()
{
    const QRect all(QPoint(0, 0), size());
    // While the light runs its laps only the mark and the line under it
    // change; everything else is painted when it does.
    const bool slow = m_view.slow();
    QRegion region = all;
    bool steady = false;
    if (!m_fullRepaint && slow == m_wasSlow && !m_view.finishing() && m_loadingPainted && m_view.settled()) {
        region = m_view.steadyArea(QSizeF(size())).toAlignedRect();
        steady = true;
    }
    m_fullRepaint = false;
    m_wasSlow = slow;
    m_store->beginPaint(region);
    {
        QPainter p(m_store->paintDevice());
        p.setClipRegion(region);
        const qreal dpr = devicePixelRatio();
        if (steady && m_loadingBackground.size() == (QSizeF(size()) * dpr).toSize()) {
            // The frame and title bar do not change between frames: kept from
            // the last full paint, only the W and its words are drawn.
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.drawImage(QPointF(0, 0), m_loadingBackground);
            p.setCompositionMode(QPainter::CompositionMode_SourceOver);
            m_view.paint(p, QSizeF(size()), false, true);
        } else {
            paintLoading(p);
            if (!m_view.finishing() && m_view.settled()) {
                m_loadingBackground = QImage((QSizeF(size()) * dpr).toSize(), QImage::Format_ARGB32_Premultiplied);
                m_loadingBackground.setDevicePixelRatio(dpr);
                m_loadingBackground.fill(Qt::transparent);
                QPainter bg(&m_loadingBackground);
                m_view.paint(bg, QSizeF(size()), true, false);
            }
        }
        if (m_view.finishing() && (m_hasSurface || m_primary)) {
            // wlapp: the app fades in where it will stay.
            const QImage app = snapshot();
            p.setOpacity(m_view.appOpacity());
            p.drawImage(QRectF(QPointF(0, 0), QSizeF(app.size()) / scale()), app);
        }
    }
    m_store->endPaint();
    m_store->flush(region);
    testFrame(m_store->paintDevice(), m_id, "loading");
    m_loadingPainted = true;
    if (m_view.animating()) {
        // Paced by the compositor's frames, and stopped while hidden.
        requestUpdate();
    }
}

// The bottom pixel line of a window all black, its sides black below the title
// bar and its top line not: the empty border of a Windows 11 window, not
// something drawn.
bool RailWindow::blackEdges(const uchar *data, int stride, QSize size)
{
    if (size.width() < 16 || size.height() < 16) {
        return false;
    }
    auto at = [&](int x, int y) { return reinterpret_cast<const quint32 *>(data + qsizetype(y) * stride)[x] & 0xffffffu; };
    const int right = size.width() - 1;
    const int bottom = size.height() - 1;
    for (const int y : {size.height() / 2, bottom - 1}) {
        if (at(0, y) || at(right, y)) {
            return false;
        }
    }
    for (int x = 0; x <= right; ++x) {
        if (at(x, bottom)) {
            return false;
        }
    }
    for (int x = 0; x <= right; ++x) {
        if (at(x, 0)) {
            return true;
        }
    }
    return false;
}

void RailWindow::renderRemote()
{
    if (m_damage.isEmpty() && !m_crossing.fade.isValid()) {
        return;
    }
    const bool crossing = !m_crossing.before.isNull();
    const bool waiting = crossing && !m_crossing.fade.isValid();
    const double before = !crossing ? 0 : !waiting ? std::max(0.0, 1 - m_crossing.fade.elapsed() / double(crossingFadeMs)) : 1;
    if (crossing) {
        if (waiting && m_crossing.shown) {
            return;  // Nothing new to see yet; m_damage waits.
        }
        m_damage = QRect(QPoint(0, 0), m_hasSurface ? m_surfaceSize : m_frame.size());
    }
    const qreal dpr = devicePixelRatio();
    const QSize logical = size();
    // On its way to a screen at another scale, the last picture is still the
    // size for the one before: it fills the window until Windows has drawn it anew.
    const QSize drawn = m_hasSurface ? m_surfaceSize : m_frame.size();
    const bool fill = m_follow.monitor >= 0 && (std::abs(drawn.width() / scale() - logical.width()) > 2 || std::abs(drawn.height() / scale() - logical.height()) > 2);
    const bool edges = m_blackEdges && m_hasSurface && !m_popup && !m_fullScreen;
    if (edges && !m_damage.isEmpty()) {
        // What is next to an edge changed: so does the edge that copies it.
        const QRect all(QPoint(0, 0), m_surfaceSize);
        for (const QRect &r : QRegion(m_damage)) {
            if (r.left() <= 1) {
                m_damage += QRect(0, r.top(), 1, r.height());
            }
            if (r.right() >= all.right() - 1) {
                m_damage += QRect(all.right(), r.top(), 1, r.height());
            }
            if (r.bottom() >= all.bottom() - 1) {
                m_damage += QRect(r.left(), all.bottom(), r.width(), 1);
            }
        }
    }
    QRegion logicalDamage;
    if (fill || crossing) {
        logicalDamage = QRect(QPoint(0, 0), logical);
    } else {
        for (const QRect &r : m_damage) {
            logicalDamage += logicalRect(r, scale()).intersected(QRect(QPoint(0, 0), logical));
        }
    }
    m_damage = QRegion();
    if (logicalDamage.isEmpty()) {
        return;
    }
    m_store->beginPaint(logicalDamage);
    auto *image = dynamic_cast<QImage *>(m_store->paintDevice());
    const bool exact = image && !fill && std::abs(dpr - scale()) < 0.01;
    bool opaque = !m_layered && !m_alpha;
    auto copy = [&](const uchar *data, int stride, QSize size) {
        const bool black = opaque && !m_popup && !m_fullScreen && blackEdges(data, stride, size);
        if (black != m_blackEdges) {
            m_blackEdges = black;
            m_damage = QRect(QPoint(0, 0), size);  // Edges drawn the other way next time.
            scheduleRender();
        }
        if (exact) {
            const QSize bounds = image->size().boundedTo(size);
            for (const QRect &l : logicalDamage) {
                const QRect d = deviceRect(l, dpr, bounds);
                for (int y = d.top(); y <= d.bottom(); ++y) {
                    auto *dst = reinterpret_cast<quint32 *>(image->scanLine(y)) + d.left();
                    const auto *src = reinterpret_cast<const quint32 *>(data + qsizetype(y) * stride) + d.left();
                    if (opaque) {
                        for (int x = 0; x < d.width(); ++x) {
                            dst[x] = src[x] | 0xff000000u;
                        }
                    } else {
                        std::memcpy(dst, src, size_t(d.width()) * 4);
                    }
                }
            }
            if (black && bounds == size && size.width() > 2 && size.height() > 2) {
                const int right = size.width() - 1;
                const int bottom = size.height() - 1;
                for (int y = 0; y <= bottom; ++y) {
                    auto *row = reinterpret_cast<quint32 *>(image->scanLine(y));
                    if (!(row[0] & 0xffffffu)) {
                        row[0] = row[1];
                    }
                    if (!(row[right] & 0xffffffu)) {
                        row[right] = row[right - 1];
                    }
                }
                std::memcpy(image->scanLine(bottom), image->scanLine(bottom - 1), size_t(size.width()) * 4);
            }
        } else {
            // This screen's scale is not the one Windows draws at (the window
            // is on another screen): scaled, which costs some sharpness.
            const QImage source(data, size.width(), size.height(), stride, opaque ? QImage::Format_RGB32 : QImage::Format_ARGB32_Premultiplied);
            QPainter p(m_store->paintDevice());
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.setClipRegion(logicalDamage);
            p.setCompositionMode(QPainter::CompositionMode_Source);
            const QRectF to = fill ? QRectF(QPointF(0, 0), logical) : QRectF(0, 0, size.width() / scale(), size.height() / scale());
            // Black edges: the picture without them, a pixel wider and taller.
            p.drawImage(to, source, black ? QRectF(1, 0, size.width() - 2, size.height() - 1) : QRectF(QPointF(0, 0), QSizeF(size)));
        }
    };
    bool ok = false;
    if (m_hasSurface && m_popup && !m_alphaChecked) {
        // A popup Windows draws with real transparency (rounded menus, key
        // tips) is drawn with it here; one drawn by GDI leaves the alpha
        // byte empty everywhere and is opaque.
        // A menu's first picture comes before it has drawn anything (all of
        // it clear and black): that says neither, so the next one is looked at.
        m_client->withSurface(m_surfaceId, [this](const uchar *data, int stride, QSize size) {
            bool full = false;
            bool partial = false;
            bool drawn = false;
            for (int y = 0; y < size.height() && !(full && partial); ++y) {
                const auto *row = reinterpret_cast<const quint32 *>(data + qsizetype(y) * stride);
                for (int x = 0; x < size.width(); ++x) {
                    const quint32 a = row[x] >> 24;
                    full |= a == 0xff;
                    partial |= a != 0xff;
                    drawn |= row[x] != 0;
                }
            }
            m_alpha = full && partial;
            m_alphaChecked = drawn;
        });
        opaque = !m_layered && !m_alpha;
    }
    if (m_hasSurface && m_resizing && !m_taken.isNull()) {
        copy(m_taken.constBits(), int(m_taken.bytesPerLine()), m_taken.size());
        ok = true;
    } else if (m_hasSurface && m_lane.size() == m_surfaceSize && m_laneAt.isValid() && m_laneAt.elapsed() <= laneFreshMs) {
        copy(m_lane.constBits(), int(m_lane.bytesPerLine()), m_lane.size());
        ok = true;
    } else if (m_hasSurface) {
        ok = m_client->withSurface(m_surfaceId, [&](const uchar *data, int stride, QSize size) { copy(data, stride, size); });
    } else if (m_primary) {
        ok = m_client->withPrimary([&](const uchar *data, int stride, QSize desktop) {
            const QRect area = m_frame.translated(-m_client->desktopOrigin()).intersected(QRect(QPoint(0, 0), desktop));
            if (area.isEmpty()) {
                return;
            }
            const uchar *origin = data + qsizetype(area.top()) * stride + qsizetype(area.left()) * 4;
            copy(origin, stride, area.size());
        });
    }
    if (before > 0) {
        // Made this screen's size once, not for every step of the fade.
        const QSize pixels = (QSizeF(logical) * dpr).toSize();
        if (m_crossing.before.size() != pixels && !waiting) {
            m_crossing.before = m_crossing.before.scaled(pixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }
        QPainter p(m_store->paintDevice());
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.setCompositionMode(waiting ? QPainter::CompositionMode_Source : QPainter::CompositionMode_SourceOver);
        p.setOpacity(before);
        p.drawImage(QRectF(QPointF(0, 0), logical), m_crossing.before);
    }
    m_store->endPaint();
    if (crossing) {
        m_crossing.shown = true;
        if (before == 0) {
            m_crossing = Crossing();
        }
    }
    if (ok || waiting) {
        m_store->flush(logicalDamage);
        if (qEnvironmentVariableIsSet("LSW_DEBUG")) {
            if (m_shownAt.isValid()) {
                m_shownGaps.append(int(m_shownAt.nsecsElapsed() / 100000));  // Tenths of a ms.
            }
            m_shownAt.start();
            static QElapsedTimer second;
            if (!second.isValid()) {
                second.start();
            } else if (second.elapsed() >= 1000) {
                second.start();
                if (m_shownGaps.size() >= 10) {
                    std::sort(m_shownGaps.begin(), m_shownGaps.end());
                    const auto at = [&](double q) { return m_shownGaps[std::min(qsizetype(m_shownGaps.size() * q), m_shownGaps.size() - 1)] / 10.0; };
                    qInfo("shown: %lld pictures, gaps ms: median %.1f, 90%% %.1f, longest %.1f", qint64(m_shownGaps.size()), at(0.5), at(0.9), m_shownGaps.last() / 10.0);
                }
                m_shownGaps.clear();
            }
        }
        if (m_laneArrived && qEnvironmentVariableIsSet("LSW_DEBUG")) {
            // How long pictures that came over the lane wait here before they are drawn.
            static qint64 sum = 0, most = 0, count = 0;
            static QElapsedTimer second;
            const qint64 waited = std::chrono::steady_clock::now().time_since_epoch().count() - m_laneArrived;
            sum += waited, most = std::max(most, waited), ++count;
            if (!second.isValid() || second.elapsed() >= 1000) {
                qInfo("lane: drawn %lld ms after arriving on average, at most %lld (%lld)", sum / count / 1000000, most / 1000000, count);
                sum = most = count = 0;
                second.start();
            }
        }
        m_laneArrived = 0;
        m_drawnWhole |= logicalDamage == QRegion(QRect(QPoint(0, 0), logical));
        testFrame(m_store->paintDevice(), m_id, waiting ? "waiting" : crossing ? "fading" : fill ? "filled" : exact ? "exact" : "scaled");
        if (!m_hasContent) {
            m_hasContent = true;
            m_rail->windowDrawn(this);
            updateEdges();
        }
    }
    if (before > 0 && !waiting) {
        scheduleRender();  // The fade's next step.
    }
}

QPoint RailWindow::toRemote(const QPointF &local) const
{
    return QPoint(m_frame.x() + int(std::lround(local.x() * scale())), m_frame.y() + int(std::lround(local.y() * scale())));
}

void RailWindow::sendButton(QMouseEvent *event, bool down)
{
    rdpinput::button(m_client, event->button(), down, toRemote(event->position()));
}

void RailWindow::mousePressEvent(QMouseEvent *event)
{
    if (m_loading) {
        loadingPress(event);
        return;
    }
    if (!m_id) {
        return;
    }
    if (!m_popup) {
        m_rail->windowActivated(this, true);
    }
    if (event->button() == Qt::LeftButton) {
        m_pressRemote = toRemote(event->position());
        m_dragProbed = false;
    }
    sendButton(event, true);
}

void RailWindow::mouseReleaseEvent(QMouseEvent *event)
{
    if (!m_id || m_loading) {
        return;
    }
    sendButton(event, false);
}

void RailWindow::mouseMoveEvent(QMouseEvent *event)
{
    if (m_loading) {
        const LoadingView::Hit hit = m_view.hitTest(event->position(), QSizeF(size()));
        const LoadingView::Hit hover = hit == LoadingView::Hit::Drag ? LoadingView::Hit::None : hit;
        if (hover != m_view.hover()) {
            m_view.setHover(hover);
            m_fullRepaint = true;
            requestUpdate();
        }
        return;
    }
    if (!m_id) {
        return;
    }
    if (m_moveSize) {
        if (event->buttons() != Qt::NoButton) {
            return;
        }
        finishMoveSize();
    }
    if (event->buttons() == Qt::NoButton) {
        endResize();
    }
    m_rail->pointerOver(scale());
    const QPoint remote = toRemote(event->position());
    rdpinput::move(m_client, remote);
    // Dragged off every Windows window: perhaps files on their way to Linux.
    if ((event->buttons() & Qt::LeftButton) && !m_dragProbed && !m_popup && !QRectF(QPointF(), size()).contains(event->position())
        && !m_rail->windowAtRemote(remote) && m_rail->dragOutHandler) {
        m_dragProbed = true;
        m_rail->dragOutHandler(this, remote);
    }
}

void RailWindow::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (m_loading) {
        if (m_view.hitTest(event->position(), QSizeF(size())) == LoadingView::Hit::Drag) {
            windowStates() & Qt::WindowMaximized ? showNormal() : showMaximized();
        }
        return;
    }
    // Qt sends the second press of a double click as well; Windows works out
    // double clicks from those itself.
}

void RailWindow::loadingPress(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        return;
    }
    const quint32 token = property("token").toUInt();
    switch (m_view.hitTest(event->position(), QSizeF(size()))) {
    case LoadingView::Hit::Drag: startSystemMove(); break;
    case LoadingView::Hit::Minimise: showMinimized(); break;
    case LoadingView::Hit::Maximise: windowStates() & Qt::WindowMaximized ? showNormal() : showMaximized(); break;
    case LoadingView::Hit::Close:
    case LoadingView::Hit::Cancel: m_rail->cancel(token, QStringLiteral("cancelled")); break;
    case LoadingView::Hit::Details: m_rail->detailsRequested(token); break;
    case LoadingView::Hit::Retry: m_rail->retryRequested(token); break;
    case LoadingView::Hit::None: break;
    }
}

void RailWindow::wheelEvent(QWheelEvent *event)
{
    if (!m_id || m_loading) {
        return;
    }
    rdpinput::wheel(m_client, event->angleDelta(), toRemote(event->position()), m_wheelX, m_wheelY);
}

void RailWindow::keyPressEvent(QKeyEvent *event)
{
    if (!m_id || m_loading) {
        return;
    }
    rdpinput::key(m_client, event, true, m_keysDown);
}

void RailWindow::keyReleaseEvent(QKeyEvent *event)
{
    if (!m_id || m_loading) {
        return;
    }
    rdpinput::key(m_client, event, false, m_keysDown);
}

void RailWindow::releaseKeys()
{
    // Keys held when the window lost the keyboard would otherwise stay down
    // in Windows: Alt from Alt+Tab is the usual one.
    rdpinput::releaseAll(m_client, m_keysDown);
}

void RailWindow::focusInEvent(QFocusEvent *)
{
    if (m_id && !m_loading && !m_popup) {
        m_rail->windowActivated(this, true);
    }
}

void RailWindow::focusOutEvent(QFocusEvent *)
{
    releaseKeys();
    if (m_id && !m_loading && !m_popup) {
        m_rail->windowActivated(this, false);
    }
}

void RailWindow::beginLocalMoveSize(quint16 type)
{
    if (type == RAIL_WMSZ_MOVE) {
        m_moveSize = startSystemMove();
    } else if (const Qt::Edges edges = edgesFor(type)) {
        // Windows' own resize loop has the button; it is ended where it
        // began, as the window is resized here and Windows told the sizes.
        m_client->sendMouse(PTR_FLAGS_BUTTON1, m_pressRemote.x(), m_pressRemote.y());
        beginResize(edges);
    }
}

void RailWindow::endLocalMoveSize()
{
    // Windows ended its loop before the drag here was seen to end: it still
    // needs the size the window was given.
    finishMoveSize(false);
    followScreen();
    if (m_maximiseAfterMove) {
        m_maximiseAfterMove = false;
        m_maximiseTimer.stop();
        if ((windowStates() & Qt::WindowMaximized) && m_showState != stateMaximized) {
            sendMaximise();
        }
    }
}

void RailWindow::sendMaximise()
{
    // Maximised to the monitor it is on in Windows, which has to be this
    // screen's, and to the space this window has: the size event that
    // sends it may have come while the move was still under way.
    followScreen();
    sendWorkArea(size());
    m_client->sysCommand(m_id, SC_MAXIMIZE);
    m_maximiseSent = true;
    m_maximiseTimer.start(2000);
}

void RailWindow::maximiseTimeout()
{
    if (m_maximiseAfterMove) {
        // Windows never said its move loop was over.
        m_maximiseAfterMove = false;
        if ((windowStates() & Qt::WindowMaximized) && m_showState != stateMaximized) {
            sendMaximise();
        }
        return;
    }
    if (!m_maximiseSent) {
        return;
    }
    m_maximiseSent = false;
    if ((windowStates() & Qt::WindowMaximized) && m_showState != stateMaximized && m_frame.isValid()) {
        // Windows would not maximise the app (one with no maximise, or a
        // largest size of its own): this window goes back to the app's
        // size rather than show it in a corner of a bigger one.
        qInfo("lsw-client: window %08x was not maximised by Windows; shown at its own size", m_id);
        showNormal();
        resize(logicalSize(m_frame.size()));
    }
}

void RailWindow::sendWorkArea(const QSize &logical)
{
    const int monitor = monitorHere();
    // The compositor's work area for the screen, when known (none on GNOME), the same one every monitor is
    // given from the start; it also knows a taskbar at the top or left.
    if (const QRect known = m_rail->workAreaFor(monitor); known.isValid()) {
        m_client->setWorkArea(known);
        return;
    }
    const double s = monitor >= 0 ? m_rail->layout()[monitor].scale : m_rail->scale();
    const QPoint corner = monitor >= 0 ? m_rail->layout()[monitor].rect.topLeft() : QPoint(0, 0);
    m_client->setWorkArea(QRect(corner, QSize(int(std::lround(logical.width() * s)), int(std::lround(logical.height() * s)))));
}

void RailWindow::finishMoveSize(bool release)
{
    if (!m_moveSize) {
        return;
    }
    m_moveSize = false;
    // The compositor kept the button's release, so Windows is still in its
    // move loop: it gets the release where the press was, which leaves its
    // window where it is, and then the size the window was given here.
    if (release) {
        m_client->sendMouse(PTR_FLAGS_BUTTON1, m_pressRemote.x(), m_pressRemote.y());
    }
}

void RailWindow::beginResize(Qt::Edges edges)
{
    if (!startSystemResize(edges)) {
        return;
    }
    m_resizing = edges;
    m_resizeStart = m_frame;
    m_resizeAsked = QSize();
    m_resizeWanted = size();
    m_resizeSent = QSize();
    m_fitted = QSize();
    m_taken = QImage();
    m_shown = m_hasSurface ? m_surfaceSize : QSize();
}

void RailWindow::resizeStep()
{
    // One size at a time: the next goes once Windows has answered, so a slow
    // app skips sizes rather than falling behind.
    const QSize wanted(int(std::lround(m_resizeWanted.width() * scale())), int(std::lround(m_resizeWanted.height() * scale())));
    if (m_resizeAsked.isValid() || wanted == m_frame.size() || wanted == m_resizeSent) {
        return;
    }
    m_resizeAsked = m_resizeSent = wanted;
    m_resizeWait.start(resizeWaitMs);
    QRect next(m_resizeStart.topLeft(), wanted);
    if (m_resizing & Qt::LeftEdge) {
        next.moveLeft(m_resizeStart.left() + m_resizeStart.width() - wanted.width());
    }
    if (m_resizing & Qt::TopEdge) {
        next.moveTop(m_resizeStart.top() + m_resizeStart.height() - wanted.height());
    }
    askFrame(next);
}

void RailWindow::resizeAnswered()
{
    if (m_resizeAsked.isValid()) {
        m_resizeWait.start(0);
    }
}

void RailWindow::endResize()
{
    if (!m_resizing) {
        return;
    }
    m_resizeAsked = QSize();
    resizeStep();
    m_resizing = {};
    m_taken = QImage();
    m_resizeWait.stop();
    m_sizeWaits = m_hasSurface && m_surfaceSize != m_frame.size();
    m_damage = QRect(QPoint(0, 0), m_hasSurface ? m_surfaceSize : m_frame.size());
    scheduleRender();
}

void RailWindow::updateEdges()
{
    const bool wanted = m_id && !m_loading && !m_popup && !m_fullScreen && m_hasContent && (m_style & WS_THICKFRAME) && isVisible()
        && !(windowStates() & (Qt::WindowMaximized | Qt::WindowFullScreen | Qt::WindowMinimized));
    if (!wanted) {
        qDeleteAll(m_edges);
        m_edges.clear();
        return;
    }
    if (m_edges.isEmpty()) {
        for (const Qt::Edge side : {Qt::TopEdge, Qt::BottomEdge, Qt::LeftEdge, Qt::RightEdge}) {
            auto *strip = new EdgeStrip(this, side);
            strip->pressed = [this](Qt::Edges edges) {
                m_rail->windowActivated(this, true);
                beginResize(edges);
            };
            strip->free = [this] { endResize(); };
            m_edges.append(strip);
        }
        // Only now: showing one exposes this window, which comes back here.
        for (EdgeStrip *strip : QList(m_edges)) {
            strip->show();
        }
        return;
    }
    m_fittingEdges = true;
    for (EdgeStrip *strip : std::as_const(m_edges)) {
        strip->fit();
    }
    m_fittingEdges = false;
}

void RailWindow::sizeSettled()
{
    if (m_moveSize || m_resizing) {
        return;
    }
    // Windows' last frame came while the window was still being sized:
    // if Windows kept the app at another size (one it has a limit for),
    // the window takes that size.
    if (!m_loading && m_id && !m_popup && !m_fullScreen && m_frame.isValid() && m_follow.monitor < 0
        && !(windowStates() & (Qt::WindowMaximized | Qt::WindowFullScreen | Qt::WindowMinimized))
        && logicalSize(m_frame.size()) != size()) {
        resize(logicalSize(m_frame.size()));
    }
}

void RailWindow::frameSettled()
{
    m_restoreSize = QSize();
    if (!m_id || m_popup || m_fullScreen || !m_frame.isValid() || m_follow.monitor >= 0
        || (windowStates() & (Qt::WindowMaximized | Qt::WindowFullScreen | Qt::WindowMinimized))) {
        return;
    }
    if (m_loading || m_moveSize || m_resizing || m_sizeSettle.isActive()) {
        // Still being handed over or sized here: looked at again after.
        m_frameSettle.start();
        return;
    }
    if (m_hasSurface && m_surfaceSize != m_frame.size()) {
        // The last picture is from another size: Windows draws it again.
        m_client->refresh(m_frame);
    }
    const int on = monitors::at(m_rail->layout(), m_frame);
    if (on >= 0 && !remoteMinimized() && m_rail->layout()[on].rect.intersects(m_frame) && monitors::inside(m_rail->layout(), on, m_frame) != m_frame) {
        askFrame(m_frame);
    }
    m_sizeWaits = false;
    const QSize wanted = logicalSize(m_frame.size());
    if (wanted == size()) {
        return;
    }
    m_rail->log(m_id, QStringLiteral("size here %1x%2 caught up with Windows' %3x%4").arg(size().width()).arg(size().height())
        .arg(m_frame.width()).arg(m_frame.height()));
    if (wanted == intendedSize()) {
        resize(wanted);
    } else {
        resizeAroundCentre(wanted);
    }
    m_damage = QRect(QPoint(0, 0), m_hasSurface ? m_surfaceSize : m_frame.size());
    m_fullRepaint = true;
    requestUpdate();
}

QImage RailWindow::snapshot() const
{
    QImage out;
    auto copy = [&out](const uchar *data, int stride, QSize size) {
        out = QImage(data, size.width(), size.height(), stride, QImage::Format_RGB32).copy();
    };
    if (m_hasSurface) {
        m_client->withSurface(m_surfaceId, copy);
    } else if (m_primary) {
        m_client->withPrimary([&](const uchar *data, int stride, QSize desktop) {
            const QRect area = m_frame.translated(-m_client->desktopOrigin()).intersected(QRect(QPoint(0, 0), desktop));
            if (!area.isEmpty()) {
                copy(data + qsizetype(area.top()) * stride + qsizetype(area.left()) * 4, stride, area.size());
            }
        });
    }
    return out;
}

void RailWindow::paintLoading(QPainter &p) const
{
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(QRect(QPoint(0, 0), size()), Qt::transparent);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    m_view.paint(p, QSizeF(size()));
}

QImage RailWindow::loadingSnapshot(qreal dpr) const
{
    QImage image((QSizeF(size()) * dpr).toSize(), QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(dpr);
    image.fill(Qt::transparent);
    QPainter p(&image);
    paintLoading(p);
    return image;
}

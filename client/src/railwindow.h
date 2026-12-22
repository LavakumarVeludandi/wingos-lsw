#pragma once

#include "loading.h"

#include <functional>

#include <QBackingStore>
#include <QElapsedTimer>
#include <QImage>
#include <QMargins>
#include <QTimer>
#include <QRegion>
#include <QWindow>

#include <memory>

class Client;
class QPainter;
class EdgeStrip;
class Rail;

// One window on the desktop. It starts either as a Windows app's window
// (RemoteApp) or as the loading window shown the moment an app is asked
// for, which becomes that app's window when Windows shows it.
class RailWindow : public QWindow
{
    Q_OBJECT

public:
    RailWindow(Rail *rail, Client *client, const QString &appId);
    ~RailWindow() override;

    // The Windows window this shows; 0 while it is still loading.
    quint32 remoteId() const { return m_id; }
    QString appId() const { return m_appId; }
    bool loading() const { return m_loading; }
    bool isPopup() const { return m_popup; }
    // Covers a whole monitor in Windows with no frame: full screen here too.
    bool remoteFullScreen() const { return m_fullScreen; }
    // Returns true when the window had to be made again (a popup until now)
    // and is to be shown afresh.
    bool setRemoteFullScreen(bool full, QScreen *screen);
    // Shows it on the screen of the monitor Windows has it on; full screen and
    // maximised windows only, the others can't be placed.
    bool openWhereWindowsHasIt();
    // Where Windows has the window, in its desktop's pixels.
    QRect frame() const { return m_frame; }
    Rail *rail() const { return m_rail; }
    // Ties the window to the one the window-placement extension sees:
    // a Wayland client can't learn where its own window is.
    quint64 placeKey() const { return m_placeKey; }
    // Where it is on this desktop, in logical units, as KWin last said.
    bool hasLocalPosition() const { return m_hasLocalPosition; }
    QPoint localPosition() const { return m_localPosition; }
    void setLocalPosition(const QPoint &at)
    {
        m_localPosition = at;
        m_hasLocalPosition = true;
    }
    // In Windows' move or size loop from the app's own title bar or edge.
    // Calls once Windows has the window where it is here, or after a while:
    // a point in it means nothing to Windows before.
    void whenInPlace(std::function<void()> then, int tries = 80);
    bool movingHere() const { return m_moveSize || m_resizing; }
    quint32 owner() const { return m_owner; }
    quint32 style() const { return m_style; }
    quint32 exStyle() const { return m_exStyle; }
    bool remoteVisible() const;
    bool remoteMinimized() const { return m_showState == 0x02; }

    // A loading window (boards 9.11 to 9.13).
    void startLoading(const QString &title, const QIcon &icon, const QSize &size);
    void stopLoading();
    void setLoadingStage(LoadingView::Stage stage);
    void setLoadingEnded();
    void setLoadingReason(const QString &reason, int percent, const QString &progress);
    // Hands the window over to Windows window `id`. It keeps showing the
    // loading mark until the first picture of the app arrives.
    void adopt(quint32 id);
    // The window it took turned out not to be the app's: back to waiting.
    void unadopt();
    // Once adopted and placed: asks Windows for the app at this window's
    // size, and starts the closing sequence when it arrives.
    void beginHandoff();

    void setRemoteState(quint32 id, quint32 style, quint32 exStyle, bool popup);
    void setOwner(quint32 owner) { m_owner = owner; }
    void setFrame(const QRect &frame);
    void setShowState(quint32 state);
    void setRemoteTitle(const QString &title);
    void setIcon(const QImage &image, bool big);
    void setAppId(const QString &appId);
    void setMinMax(const QSize &minTrack, const QSize &maxTrack);

    void surfaceDamaged(quint16 surfaceId, const QRegion &damage, const QSize &size);
    // A piece of the window's picture that came over the fast lane (LSW_LANE_PICTURES):
    // drawn instead of Remote Desktop's while they keep coming and the sizes agree.
    void lanePicture(QSize window, QRect rect, const QByteArray &rows, qint64 arrivedNs);
    void primaryDamaged(const QRegion &desktopDamage);
    // Windows started moving or sizing the window from its own title bar or
    // edge; the compositor takes over until the button is let go.
    void beginLocalMoveSize(quint16 type);
    void endLocalMoveSize();
    // Maximised here and Windows not yet told, or told and not yet
    // answered: Windows' own show state is not this window's meanwhile.
    bool localMaximisePending() const { return m_maximiseAfterMove || m_maximiseSent; }

    // The window's size in device pixels for a size in Windows' pixels.
    QSize logicalSize(const QSize &remote) const;
    // Windows' pixels per logical unit for this window: the scale of the
    // monitor it is on in Windows.
    double scale() const;
    // The monitor of the screen this window is on here. Between two screens
    // it is the one whose scale the desktop has given the window already.
    int monitorHere() const;
    // Moves the window in Windows to the monitor of the screen it is on
    // here, where Windows draws it at that screen's scale. Windows cannot
    // see where the compositor puts a window, so this is how it learns.
    void followScreen();
    // The window's pixels as Windows last sent them.
    QImage snapshot() const;
    // The loading window as it looks now.
    QImage loadingSnapshot(qreal dpr) const;

    // A point of this window in Windows' screen.
    QPoint toRemote(const QPointF &local) const;

protected:
    bool event(QEvent *event) override;
    void exposeEvent(QExposeEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    void applyMinMax();
    void render();
    void renderLoading();
    void paintLoading(QPainter &p) const;
    void loadingPress(QMouseEvent *event);
    void appReady();
    // The app's window has drawn (at this size, in Windows' pixels).
    void handoffContent(const QSize &drawn);
    // The loading window's size changes about its centre, through KWin.
    void resizeAroundCentre(const QSize &to);
    // The size the window is on its way to, or has.
    QSize intendedSize() const;
    void renderRemote();
    static bool blackEdges(const uchar *data, int stride, QSize size);
    void sendButton(QMouseEvent *event, bool down);
    void releaseKeys();
    void sendIcon();
    // release: Windows is still in its move loop and gets the button.
    void finishMoveSize(bool release = true);
    void sizeSettled();
    void frameSettled();
    // The compositor maximised the window: Windows maximises the app.
    void sendMaximise();
    void maximiseTimeout();
    // Windows' work area for the monitor of this screen: KWin's, or until
    // KWin has said, as big as a window maximised here at this logical size.
    void sendWorkArea(const QSize &logical);
    // Where a window this size (in the target's pixels) goes on monitor
    // `to`, at about the same place it had on `from`.
    QRect placeOn(int from, int to, const QSize &size) const;
    // Asks Windows to move the window to monitor `to`, at this logical size.
    void moveToMonitor(int to, const QSize &logical);
    // A frame from Windows while a move to another monitor is under way;
    // true when the window here keeps its size meanwhile.
    bool followFrame();
    // Asks Windows for this frame, kept on the monitor the window is on.
    void askFrame(const QRect &frame);
    // Asks for a render on the compositor's next frame, once per frame.
    void scheduleRender();

    Rail *m_rail;
    Client *m_client;
    QString m_appId;
    std::unique_ptr<QBackingStore> m_store;

    quint32 m_id = 0;
    quint32 m_style = 0;
    quint32 m_exStyle = 0;
    quint32 m_owner = 0;
    quint32 m_showState = 0x05;
    bool m_popup = false;
    // This press has already asked lsw-bridge whether a drag left Windows.
    bool m_dragProbed = false;
    bool m_fullScreen = false;
    bool m_layered = false;
    // A popup's own transparency, looked at once in its first picture.
    bool m_alpha = false;
    bool m_alphaChecked = false;
    // Windows 11 leaves the left, right and bottom pixel of a window black once
    // the helper has taken its border away: they show the pixels next to them.
    bool m_blackEdges = false;
    QRect m_frame;
    // The smallest and largest sizes Windows last gave, in its pixels, and
    // the scale they were turned into sizes here at: a window that goes to
    // a screen at another scale has them worked out again.
    QSize m_minTrack;
    QSize m_maxTrack;
    double m_trackScale = 0;
    int m_trackMonitor = -1;

    // Pixels: the window's surface in the graphics pipeline, or its part
    // of the whole desktop picture when the server draws without one.
    quint16 m_surfaceId = 0;
    bool m_hasSurface = false;
    QSize m_surfaceSize;
    QRegion m_damage;
    bool m_primary = false;
    bool m_hasContent = false;
    bool m_updateQueued = false;

    // Loading.
    bool m_loading = false;
    quint64 m_placeKey;
    QPoint m_localPosition;
    bool m_hasLocalPosition = false;
    bool m_loadingPainted = false;
    bool m_fullRepaint = true;
    bool m_wasSlow = false;
    LoadingView m_view;
    QTimer m_handoffTimer;
    QSize m_handoffSize;
    // Windows was asked to resize the app to this window.
    bool m_handoffResizing = false;
    QSize m_targetSize;
    QImage m_loadingBackground;
    QImage m_remoteIcon;
    bool m_iconSent = false;

    // Input.
    QList<quint32> m_keysDown;
    int m_wheelX = 0;
    int m_wheelY = 0;
    int m_pinch = 0;
    bool m_moveSize = false;
    // Being resized here, by these sides.
    Qt::Edges m_resizing;
    QSize m_resizeAsked;
    // The size the desktop wants it, and the one last sent to Windows. The
    // window itself keeps the size of the picture it has until the next.
    QSize m_resizeWanted;
    QSize m_resizeSent;
    QSize m_fitted;
    QTimer m_resizeWait;
    QList<EdgeStrip *> m_edges;
    void beginResize(Qt::Edges edges);
    void resizeStep();
    void resizeAnswered();
    // Windows resizes a window before its app has painted the new part, which
    // is black until then: such a picture is passed over for a moment.
    bool unpainted();
    // All one colour: a window its app has not drawn anything in yet.
    bool blank() const;
    bool m_waitsBlank = false;
    QElapsedTimer m_leftFullScreen;
    void takePicture();
    QSize m_shown;  // The size of the last picture taken, in Windows' pixels.
    // While resizing, the picture is copied, looked at and drawn from the
    // copy: Windows may have put the next size in its place by then.
    QImage m_taken;
    QImage m_lane;  // lanePicture()'s, the size of the surface.
    QElapsedTimer m_laneAt;
    // Remote Desktop's picture is the true one: once it stops changing, it is
    // drawn over what the lane showed, which may have missed something.
    QTimer m_rdpSettle;
    qint64 m_laneArrived = 0;
    // LSW_DEBUG: the gaps between pictures shown, reported each second.
    QElapsedTimer m_shownAt;
    QList<int> m_shownGaps;  // When the oldest picture not yet drawn came (LSW_DEBUG).
    bool m_blackRight = false;
    bool m_blackBottom = false;
    QTimer m_unpaintedWait;
    bool m_fittingEdges = false;
    // Drawn whole since it last changed size: nothing new to see when the
    // desktop only wants an answer.
    bool m_drawnWhole = false;
    void endResize();
    void updateEdges();
    QPoint m_pressRemote;
    QRect m_resizeStart;
    // Since it was sent to another screen here; the compositor takes a moment.
    QElapsedTimer m_sentToScreen;
    // A maximised window opening on the screen Windows has it on goes through these.
    enum class Opening { No, FullScreen, Normal, Maximized } m_opening = Opening::No;
    // The compositor is sizing the window (an edge drag, a snap): restarted
    // by each new size, and Windows' own frames wait until it runs out so
    // they don't pull the window back to a size it has already left.
    QTimer m_sizeSettle;
    // Restarted by every size Windows gives the window. Once Windows has
    // been quiet for a moment, a window left at another size (a size that
    // came while the app was loading in, or while Windows was starting up
    // and the app sized itself more than once) takes Windows' size.
    QTimer m_frameSettle;
    // Maximised by the compositor at the end of a move Windows started:
    // Windows is asked to maximise once its move loop is over.
    bool m_maximiseAfterMove = false;
    bool m_maximiseSent = false;
    QTimer m_maximiseTimer;

    // A move to another of Windows' monitors: which one, the size the window
    // keeps here, and whether Windows has been asked once more for that
    // size after the move (an app that rescaled itself twice, or not at
    // all, when its scale changed).
    struct Follow {
        int monitor = -1;
        QSize logical;
        bool corrected = false;
        QElapsedTimer since;
    };
    Follow m_follow;
    // The change to a screen at another scale, or to maximised, restored or
    // half the screen: the app's last picture stays
    // up until Windows has drawn it all anew, then fades into that.
    struct Crossing {
        QImage before;  // None: no change under way.
        QSize expected;
        QElapsedTimer arrived;  // Since the first new picture.
        QElapsedTimer fade;
        bool shown = false;
    };
    Crossing m_crossing;
    QTimer m_crossingReady;
    void beginCrossing(const QSize &expected);
    // The size this window went back to from maximised, until Windows has it too.
    QSize m_restoreSize;
    // Windows gave it another size and has not drawn it yet: the window here
    // takes that size together with the picture.
    bool m_sizeWaits = false;
    // Quiet for a moment after the last frame: the app has rescaled.
    QTimer m_followSettle;
    QTimer m_screenSettle;
    void followSettled();
    void sizedHere();
};

#pragma once

#include "style.h"

#include <QElapsedTimer>
#include <QIcon>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>

#include <utility>

class QPainter;

// The window a Windows app opens in while its machine gets it ready: a title
// bar with the app's icon, name and the machine's name, and in the middle
// the lsw mark inside a spinning ring, "Opening <app>" and what is under way.
// When the app is ready the ring closes, the loader fades out and the app
// fades in where it will stay. After 20 seconds it says why it is taking
// longer and offers a way out; if the app ends before it opens, it says so
// and offers Try again.
//
// Colours, light or dark, the accent and reduced motion come from the
// desktop (style.h).
class LoadingView
{
public:
    enum class Stage { Starting, AlmostReady };
    enum class Hit { None, Drag, Minimise, Maximise, Close, Cancel, Details, Retry };

    // The machine the apps come from, shown in the title bar ("Windows" by
    // default); set once at start-up.
    static void setMachineName(const QString &name);

    void start(const QString &appName, const QIcon &icon, const Style &style);
    void setStage(Stage stage);
    // Why it is taking longer, in plain words, and how far along it is
    // (0 to 100) when there is anything to measure; -1 for no bar.
    void setReason(const QString &reason, int percent, const QString &progress);
    // The app is ready: the closing sequence starts now.
    void finish();
    // The app's window is here and only has to draw: from now on opening is
    // not slow, whatever the clock says (unless it already showed as slow).
    void arrive() { m_arrived = !slow(); }
    // The program ended without showing a window: Try again and Close.
    void setEnded();
    bool ended() const { return m_ended; }
    // The window it took was not the app's after all.
    void unarrive() { m_arrived = false; }

    bool finishing() const { return m_finishAt >= 0; }
    // The closing sequence has run: only the app is left.
    bool done() const;
    // Whether anything moves, so the window keeps asking for frames.
    bool animating() const;
    bool slow() const;
    // The window has finished fading in, so its frame stays as it is.
    bool settled() const { return m_still || seconds() > introSeconds; }
    // How much of the app shows through, 0 to 1.
    double appOpacity() const;

    // The frame and title bar (background) and the mark, words and buttons
    // (foreground), so a caller can keep the first and redraw the second.
    void paint(QPainter &p, const QSizeF &size, bool background = true, bool foreground = true) const;
    // What changes from frame to frame while it waits: the ring, and the
    // status line under the title until opening turns slow.
    QRectF steadyArea(const QSizeF &size) const;
    Hit hitTest(const QPointF &at, const QSizeF &size) const;
    void setHover(Hit hit) { m_hover = hit; }
    Hit hover() const { return m_hover; }

private:
    static constexpr double introSeconds = 0.2;

    // Where everything goes for a window of this size, shared by paint(),
    // hitTest() and steadyArea() so the three always agree.
    struct Layout {
        QRectF ring;
        QRectF title;
        QRectF status;
        QRectF reason;
        QRectF bar;
        QRectF first;
        QRectF second;
    };
    Layout layout(const QSizeF &size) const;
    double seconds() const;
    double finishProgress() const;
    void paintTitleBar(QPainter &p, const QSizeF &size) const;
    void paintMark(QPainter &p, const QRectF &ring) const;
    QRectF buttonRect(Hit which, const QSizeF &size) const;
    // The two buttons of the slow and ended states, with what each does.
    std::pair<std::pair<QString, Hit>, std::pair<QString, Hit>> buttons() const;

    QElapsedTimer m_clock;
    QString m_app;
    QIcon m_icon;
    Style m_style;
    bool m_still = false;
    Stage m_stage = Stage::Starting;
    double m_stageAt = 0;
    double m_finishAt = -1;
    bool m_arrived = false;
    bool m_ended = false;
    QString m_reason;
    int m_percent = -1;
    QString m_progress;
    Hit m_hover = Hit::None;
};

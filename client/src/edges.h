#pragma once

#include <QExposeEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QRasterWindow>

#include <functional>

// A see-through strip along one side of an app's window, just outside it,
// where the window is resized from. Windows 11 keeps its own resize border
// out there too, in a part of the window that is never sent here.
class EdgeStrip : public QRasterWindow
{
public:
    static constexpr int wide = 10;
    static constexpr int corner = 20;

    EdgeStrip(QWindow *window, Qt::Edge side)
        : QRasterWindow(window)
        , m_side(side)
    {
        QSurfaceFormat f = format();
        f.setAlphaBufferSize(8);
        setFormat(f);
        setFlag(Qt::WindowDoesNotAcceptFocus);
        fit();
    }

    void fit()
    {
        if (const QRect to = place(m_side, parent()->size()); to != geometry()) {
            setGeometry(to);
        }
    }

    static QRect place(Qt::Edge side, const QSize &window)
    {
        switch (side) {
        case Qt::TopEdge: return QRect(-wide, -wide, window.width() + 2 * wide, wide);
        case Qt::BottomEdge: return QRect(-wide, window.height(), window.width() + 2 * wide, wide);
        case Qt::LeftEdge: return QRect(-wide, 0, wide, window.height());
        case Qt::RightEdge: return QRect(window.width(), 0, wide, window.height());
        }
        return {};
    }

    // The sides that move for a press there, in the window's coordinates:
    // two near a corner.
    static Qt::Edges edgesAt(Qt::Edge side, const QPointF &at, const QSize &window)
    {
        Qt::Edges edges = side;
        if (side == Qt::TopEdge || side == Qt::BottomEdge) {
            edges |= at.x() < corner ? Qt::LeftEdge : at.x() >= window.width() - corner ? Qt::RightEdge : Qt::Edges();
        } else {
            edges |= at.y() < corner ? Qt::TopEdge : at.y() >= window.height() - corner ? Qt::BottomEdge : Qt::Edges();
        }
        return edges;
    }

    static Qt::CursorShape cursorFor(Qt::Edges edges)
    {
        if (edges == (Qt::TopEdge | Qt::LeftEdge) || edges == (Qt::BottomEdge | Qt::RightEdge)) {
            return Qt::SizeFDiagCursor;
        }
        if (edges == (Qt::TopEdge | Qt::RightEdge) || edges == (Qt::BottomEdge | Qt::LeftEdge)) {
            return Qt::SizeBDiagCursor;
        }
        return edges & (Qt::LeftEdge | Qt::RightEdge) ? Qt::SizeHorCursor : Qt::SizeVerCursor;
    }

    std::function<void(Qt::Edges)> pressed;
    // The pointer is here and no resize has it any more.
    std::function<void()> free;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setCompositionMode(QPainter::CompositionMode_Clear);
        p.fillRect(QRect(QPoint(0, 0), size()), Qt::transparent);
    }
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::Enter) {
            setCursor(cursorFor(edges(static_cast<QEnterEvent *>(event)->position())));
            free();
        }
        return QRasterWindow::event(event);
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (event->buttons() == Qt::NoButton) {
            setCursor(cursorFor(edges(event->position())));
            free();
        }
    }
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            pressed(edges(event->position()));
        }
    }

private:
    Qt::Edges edges(const QPointF &at) const { return edgesAt(m_side, at + position(), parent()->size()); }

    Qt::Edge m_side;
};

#include "loading.h"

#include <QFont>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>
#include <QTextLayout>

#include <algorithm>
#include <cmath>
#include <tuple>
#include <vector>

namespace
{
constexpr double slowAfter = 20;
constexpr double titleBar = 64; // as lsw-ui's title bar: 40 px buttons with 12 px around them
constexpr double windowButton = 40;
constexpr double barMargin = 12;
constexpr double buttonGap = 8;
constexpr double ringSize = 112;
// The closing sequence: the ring closes, then the loader fades out as the
// app fades in.
constexpr double closeSeconds = 0.2;
constexpr double fadeSeconds = 0.3;
constexpr double stageFade = 0.25;
constexpr double paragraphWidth = 440;
constexpr double lineHeight = 14 * 1.5;
constexpr double buttonHeight = 34;

QString machineName = QStringLiteral("Windows");

QFont font(double px, int weight = QFont::Normal)
{
    QFont f = QGuiApplication::font();
    f.setPixelSize(int(std::lround(px)));
    f.setWeight(QFont::Weight(weight));
    return f;
}

QColor withAlpha(QColor c, double a)
{
    c.setAlphaF(float(c.alphaF() * a));
    return c;
}

double smooth(double u)
{
    u = std::clamp(u, 0.0, 1.0);
    return u * u * (3 - 2 * u);
}

// Text in centred lines of a set height; returns the height it takes.
double paragraph(QPainter *p, const QString &text, const QFont &f, double width, const QPointF &topCentre)
{
    QTextLayout layout(text, f);
    layout.beginLayout();
    double y = 0;
    std::vector<std::pair<QTextLine, double>> lines;
    for (;;) {
        QTextLine line = layout.createLine();
        if (!line.isValid()) {
            break;
        }
        line.setLineWidth(width);
        lines.emplace_back(line, y);
        y += lineHeight;
    }
    layout.endLayout();
    if (p) {
        for (auto &[line, top] : lines) {
            const double x = topCentre.x() - line.naturalTextWidth() / 2 - line.x();
            line.draw(p, QPointF(x, topCentre.y() + top + (lineHeight - line.height()) / 2));
        }
    }
    return y;
}
}

void LoadingView::setMachineName(const QString &name)
{
    if (!name.trimmed().isEmpty()) {
        machineName = name.trimmed();
    }
}

void LoadingView::start(const QString &appName, const QIcon &icon, const Style &style)
{
    m_app = appName;
    m_icon = icon;
    m_style = style;
    m_still = style.reducedMotion;
    m_stage = Stage::Starting;
    m_finishAt = -1;
    m_clock.start();
}

double LoadingView::seconds() const
{
    return m_clock.isValid() ? m_clock.elapsed() / 1000.0 : 0;
}

void LoadingView::setStage(Stage stage)
{
    if (stage != m_stage) {
        m_stage = stage;
        m_stageAt = seconds();
    }
}

void LoadingView::setReason(const QString &reason, int percent, const QString &progress)
{
    m_reason = reason;
    m_percent = percent;
    m_progress = progress;
}

void LoadingView::finish()
{
    if (m_finishAt < 0) {
        m_finishAt = seconds();
    }
}

bool LoadingView::slow() const
{
    return m_ended || (m_finishAt < 0 && !m_arrived && seconds() >= slowAfter);
}

void LoadingView::setEnded()
{
    m_ended = true;
    m_reason = QStringLiteral("It may have run into a problem. You can try opening it again.");
    m_percent = -1;
}

double LoadingView::finishProgress() const
{
    if (m_finishAt < 0) {
        return 0;
    }
    if (m_still) {
        return 1;
    }
    return std::clamp((seconds() - m_finishAt) / (closeSeconds + fadeSeconds), 0.0, 1.0);
}

bool LoadingView::done() const
{
    return m_finishAt >= 0 && finishProgress() >= 1;
}

bool LoadingView::animating() const
{
    // The ring keeps turning however long opening takes: a still picture
    // reads as something that has stopped. Once the app has ended nothing
    // is under way, and nothing moves.
    return !m_still && !m_ended;
}

double LoadingView::appOpacity() const
{
    if (m_finishAt < 0) {
        return 0;
    }
    if (m_still) {
        return 1;
    }
    return smooth((seconds() - m_finishAt - closeSeconds) / fadeSeconds);
}

QRectF LoadingView::buttonRect(Hit which, const QSizeF &size) const
{
    switch (which) {
    case Hit::Close: return QRectF(size.width() - barMargin - windowButton, barMargin, windowButton, windowButton);
    case Hit::Maximise: return QRectF(size.width() - barMargin - 2 * windowButton - buttonGap, barMargin, windowButton, windowButton);
    case Hit::Minimise: return QRectF(size.width() - barMargin - 3 * windowButton - 2 * buttonGap, barMargin, windowButton, windowButton);
    default: return {};
    }
}

std::pair<std::pair<QString, LoadingView::Hit>, std::pair<QString, LoadingView::Hit>> LoadingView::buttons() const
{
    if (m_ended) {
        return {{QStringLiteral("Try again"), Hit::Retry}, {QStringLiteral("Close"), Hit::Cancel}};
    }
    return {{QStringLiteral("Cancel"), Hit::Cancel}, {QStringLiteral("Show details"), Hit::Details}};
}

LoadingView::Layout LoadingView::layout(const QSizeF &size) const
{
    Layout l;
    const bool isSlow = slow();
    const double titleHeight = 28;
    double reasonHeight = 0;
    const bool bar = isSlow && m_percent >= 0;
    double total = ringSize + 24 + titleHeight + 6;
    if (isSlow) {
        reasonHeight = paragraph(nullptr, m_reason, font(14), paragraphWidth, QPointF());
        total += reasonHeight + 20 + (bar ? 4 + 8 + 16 + 20 : 0) + buttonHeight;
    } else {
        total += 20;
    }
    const double bodyHeight = size.height() - titleBar;
    double y = std::max(titleBar + 16, titleBar + (bodyHeight - total) / 2);
    const double cx = size.width() / 2;

    l.ring = QRectF(cx - ringSize / 2, y, ringSize, ringSize);
    y += ringSize + 24;
    l.title = QRectF(24, y, size.width() - 48, titleHeight);
    y += titleHeight + 6;
    if (!isSlow) {
        l.status = QRectF(24, y, size.width() - 48, 20);
        return l;
    }
    l.reason = QRectF(cx - paragraphWidth / 2, y, paragraphWidth, reasonHeight);
    y += reasonHeight + 20;
    if (bar) {
        l.bar = QRectF(cx - 160, y, 320, 4);
        y += 4 + 8 + 16 + 20;
    }
    const QFontMetricsF fm(font(13, QFont::DemiBold));
    const auto [first, second] = buttons();
    const double w1 = fm.horizontalAdvance(first.first) + 36;
    const double w2 = fm.horizontalAdvance(second.first) + 36;
    const double x = cx - (w1 + 8 + w2) / 2;
    l.first = QRectF(x, y, w1, buttonHeight);
    l.second = QRectF(x + w1 + 8, y, w2, buttonHeight);
    return l;
}

void LoadingView::paintTitleBar(QPainter &p, const QSizeF &size) const
{
    // As lsw-ui's title bar: no band or line, the app's icon and name, the machine, round buttons.
    const QColor ink = m_style.ink;
    double x = barMargin + 4;
    if (!m_icon.isNull()) {
        m_icon.paint(&p, QRect(int(x), int((titleBar - 24) / 2), 24, 24));
        x += 24 + 12;
    }
    const QFont name = font(17, QFont::DemiBold);
    p.setFont(name);
    p.setPen(ink);
    const double room = buttonRect(Hit::Minimise, size).left() - x - 120;
    const QString shown = QFontMetricsF(name).elidedText(m_app, Qt::ElideRight, std::max(40.0, room));
    const double nameWidth = QFontMetricsF(name).horizontalAdvance(shown);
    p.drawText(QRectF(x, 0, nameWidth + 2, titleBar), Qt::AlignVCenter | Qt::AlignLeft, shown);
    x += nameWidth + 10;

    // Which machine the app comes from.
    // Which machine the app comes from: in the secondary colour, as a subtitle.
    const QFont machineFont = font(14);
    p.setFont(machineFont);
    p.setPen(withAlpha(ink, 0.6));
    p.drawText(QRectF(x, 0, std::max(0.0, buttonRect(Hit::Minimise, size).left() - x - 8), titleBar), Qt::AlignVCenter | Qt::AlignLeft,
               QFontMetricsF(machineFont).elidedText(machineName, Qt::ElideRight, std::max(0.0, buttonRect(Hit::Minimise, size).left() - x - 8)));

    for (Hit b : {Hit::Minimise, Hit::Maximise, Hit::Close}) {
        // Round, as lsw-ui's: a faint circle under the pointer, red for close; Lucide's strokes.
        const QRectF r = buttonRect(b, size);
        if (m_hover == b) {
            p.setPen(Qt::NoPen);
            p.setBrush(b == Hit::Close ? QColor(0xc6, 0x28, 0x28) : withAlpha(ink, 0.08));
            p.drawEllipse(r);
        }
        const QColor glyph = m_hover == Hit::Close && b == Hit::Close ? QColor(Qt::white) : ink;
        p.save();
        p.translate(r.center().x() - 8, r.center().y() - 8); // a 16 px glyph (Lucide's 24 at 2/3)
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(glyph, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (b == Hit::Minimise) {
            p.drawLine(QPointF(2.7, 8), QPointF(13.3, 8));
        } else if (b == Hit::Maximise) {
            p.drawRoundedRect(QRectF(2, 2, 12, 12), 1.5, 1.5);
        } else {
            p.drawLine(QPointF(3.3, 3.3), QPointF(12.7, 12.7));
            p.drawLine(QPointF(12.7, 3.3), QPointF(3.3, 12.7));
        }
        p.restore();
    }
}

// The lsw mark: a Linux window, outlined, with a Windows app's window in the
// accent colour stepping out in front of it.
void LoadingView::paintMark(QPainter &p, const QRectF &ring) const
{
    const QColor ink = m_style.ink;
    p.save();
    p.translate(ring.center() - QPointF(32, 30));
    QPainterPath back;
    back.addRoundedRect(QRectF(0, 4, 44, 36), 7, 7);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(withAlpha(ink, m_ended ? 0.35 : 0.55), 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(back);
    p.drawLine(QPointF(1.2, 13), QPointF(42.8, 13));

    QPainterPath front;
    front.addRoundedRect(QRectF(18, 20, 46, 38), 7, 7);
    p.setPen(QPen(m_style.glass, 3));
    // Solid even when greyed out, so the window behind does not show through.
    const QColor grey = QColor::fromRgbF(0.65 * m_style.glass.redF() + 0.35 * ink.redF(), 0.65 * m_style.glass.greenF() + 0.35 * ink.greenF(),
                                         0.65 * m_style.glass.blueF() + 0.35 * ink.blueF());
    p.setBrush(m_ended ? grey : m_style.accent);
    p.drawPath(front);
    p.setPen(Qt::NoPen);
    p.setBrush(withAlpha(QColor(Qt::white), 0.28));
    p.drawRoundedRect(QRectF(23, 25, 36, 5), 2.5, 2.5);
    p.restore();
}

void LoadingView::paint(QPainter &p, const QSizeF &size, bool background, bool foreground) const
{
    const double t = seconds();
    const double intro = m_still ? 1 : smooth(t / introSeconds);
    const double opacity = intro * (1 - appOpacity());
    const QColor ink = m_style.ink;

    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.setOpacity(opacity);

    QPainterPath frame;
    frame.addRoundedRect(QRectF(QPointF(0, 0), size).adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);
    if (background) {
        p.fillPath(frame, m_style.glass);
        p.save();
        p.setClipPath(frame);
        paintTitleBar(p, size);
        p.restore();
    }

    if (foreground) {
        const Layout l = layout(size);
        const bool isSlow = slow();

        // The ring: a faint track, and an arc in the accent colour that turns
        // while it waits and closes into a full circle when the app is ready.
        const QRectF circle = l.ring.adjusted(4, 4, -4, -4);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(withAlpha(ink, 0.08), 4));
        p.drawEllipse(circle);
        if (!m_ended) {
            double start = 90;
            double span = 270;
            if (!m_still) {
                start = 90 - t * 300;
                span = 70 + 180 * (0.5 + 0.5 * std::sin(t * 2.4));
            }
            if (m_finishAt >= 0) {
                const double close = m_still ? 1 : smooth((t - m_finishAt) / closeSeconds);
                span += (360 - span) * close;
            }
            p.setPen(QPen(m_style.accent, 4, Qt::SolidLine, Qt::RoundCap));
            p.drawArc(circle, int(std::lround(start * 16)), int(std::lround(-span * 16)));
        }
        paintMark(p, l.ring);

        const QFont titleFont = font(20, QFont::DemiBold);
        p.setFont(titleFont);
        p.setPen(ink);
        const QString heading = (m_ended  ? QStringLiteral("%1 closed before it opened")
                                 : isSlow ? QStringLiteral("Still opening %1")
                                          : QStringLiteral("Opening %1"))
                                    .arg(m_app);
        p.drawText(l.title, Qt::AlignCenter, QFontMetricsF(titleFont).elidedText(heading, Qt::ElideRight, l.title.width()));

        const QColor secondary = withAlpha(ink, 0.65);
        const QFont bodyFont = font(14);
        p.setFont(bodyFont);
        p.setPen(secondary);
        if (!isSlow) {
            const double almost = m_stage == Stage::AlmostReady ? (m_still ? 1 : smooth((t - m_stageAt) / stageFade)) : 0;
            p.setOpacity(opacity * (1 - almost));
            p.drawText(l.status, Qt::AlignCenter, QStringLiteral("Connecting to %1").arg(machineName));
            p.setOpacity(opacity * almost);
            p.drawText(l.status, Qt::AlignCenter, QStringLiteral("Almost ready"));
            p.setOpacity(opacity);
        } else {
            paragraph(&p, m_reason, bodyFont, paragraphWidth, QPointF(l.reason.center().x(), l.reason.top()));
            if (l.bar.isValid()) {
                p.setPen(Qt::NoPen);
                p.setBrush(withAlpha(ink, 0.10));
                p.drawRoundedRect(l.bar, 2, 2);
                p.setBrush(m_style.accent);
                p.drawRoundedRect(QRectF(l.bar.topLeft(), QSizeF(l.bar.width() * std::clamp(m_percent, 0, 100) / 100.0, l.bar.height())), 2, 2);
                p.setFont(font(12));
                p.setPen(secondary);
                p.drawText(QRectF(0, l.bar.bottom() + 8, size.width(), 16), Qt::AlignCenter,
                           m_progress.isEmpty() ? QStringLiteral("%1% done").arg(m_percent) : m_progress);
            }
            const auto [first, second] = buttons();
            p.setFont(font(13, QFont::DemiBold));
            for (const auto &[label, r, hit, primary] :
                 {std::tuple{first.first, l.first, first.second, m_ended}, std::tuple{second.first, l.second, second.second, false}}) {
                const bool hovered = m_hover == hit;
                if (primary) {
                    p.setPen(Qt::NoPen);
                    p.setBrush(hovered ? m_style.accent.lighter(110) : m_style.accent);
                } else {
                    p.setPen(QPen(withAlpha(ink, 0.12), 1));
                    p.setBrush(withAlpha(ink, hovered ? 0.12 : 0.06));
                }
                p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
                p.setPen(primary ? QColor(Qt::white) : ink);
                p.drawText(r, Qt::AlignCenter, label);
            }
        }
    }

    if (background) {
        p.setPen(QPen(m_style.border, 1));
        p.setBrush(Qt::NoBrush);
        p.drawPath(frame);
    }
    p.restore();
}

LoadingView::Hit LoadingView::hitTest(const QPointF &at, const QSizeF &size) const
{
    for (Hit b : {Hit::Minimise, Hit::Maximise, Hit::Close}) {
        if (buttonRect(b, size).contains(at)) {
            return b;
        }
    }
    if (at.y() < titleBar) {
        return Hit::Drag;
    }
    if (!slow()) {
        return Hit::None;
    }
    const Layout l = layout(size);
    const auto [first, second] = buttons();
    if (l.first.contains(at)) {
        return first.second;
    }
    if (l.second.contains(at)) {
        return second.second;
    }
    return Hit::None;
}

QRectF LoadingView::steadyArea(const QSizeF &size) const
{
    const Layout l = layout(size);
    const QRectF ring = l.ring.adjusted(-4, -4, 4, 4);
    // Slow: only the ring moves; the words and buttons stay as painted.
    return slow() ? ring : ring.united(l.status.adjusted(0, -2, 0, 2));
}

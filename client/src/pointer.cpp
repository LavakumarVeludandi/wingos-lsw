#include "pointer.h"
#include "bridgeproto.h"

#include <QPixmap>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

QCursor WindowsPointer::cursor() const
{
    // In the order of lsw-bridge's list.
    static constexpr Qt::CursorShape shapes[] = {Qt::ArrowCursor, Qt::IBeamCursor, Qt::WaitCursor, Qt::CrossCursor, Qt::UpArrowCursor,
                                                 Qt::SizeFDiagCursor, Qt::SizeBDiagCursor, Qt::SizeHorCursor, Qt::SizeVerCursor, Qt::SizeAllCursor,
                                                 Qt::ForbiddenCursor, Qt::PointingHandCursor, Qt::BusyCursor, Qt::WhatsThisCursor};
    if (hidden) {
        return QCursor(Qt::BlankCursor);
    }
    if (shape > 0 && shape <= int(std::size(shapes))) {
        return QCursor(shapes[shape - 1]);
    }
    if (image.isNull()) {
        return QCursor(Qt::ArrowCursor);
    }
    // Wayland takes only whole buffer scales, and Qt cuts 1.5 down to 1,
    // which shows the picture half as large again. So it is drawn anew for
    // the next whole scale.
    const double from = scale > 0 ? scale : 1.0;
    const int whole = std::max(1, int(std::ceil(from - 0.01)));
    const QSize logical(std::max(1, int(std::lround(image.width() / from))), std::max(1, int(std::lround(image.height() / from))));
    QPixmap pixmap = QPixmap::fromImage(logical * whole == image.size() ? image : image.scaled(logical * whole, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    pixmap.setDevicePixelRatio(whole);
    return QCursor(pixmap, std::min(logical.width() - 1, int(std::lround(hotspot.x() / from))), std::min(logical.height() - 1, int(std::lround(hotspot.y() / from))));
}

QByteArray WindowsPointer::setImage(const QImage &picture, const QPoint &spot, double forScale)
{
    image = picture;
    hotspot = spot;
    scale = forScale;
    hidden = false;
    key = qHashMulti(qHashBits(image.constBits(), size_t(image.sizeInBytes())), image.width(), spot.x(), spot.y());
    shape = known.value(key);
    return bridgeproto::u32(++asked);
}

bool WindowsPointer::answer(const QByteArray &payload)
{
    if (payload.size() != 5 || bridgeproto::u32At(payload) != asked || image.isNull()) {
        return false;  // About one that has gone since.
    }
    const int is = quint8(payload[4]);
    known.insert(key, is);
    return std::exchange(shape, is) != is;
}

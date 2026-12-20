#pragma once

#include <QByteArray>
#include <QCursor>
#include <QHash>
#include <QImage>
#include <QPoint>

// Windows' pointer as this desktop shows it.
struct WindowsPointer {
    // The picture Windows sent, in its pixels, and the scale it is for.
    QImage image;
    QPoint hotspot;
    double scale = 1.0;
    bool hidden = false;
    // Which standard one it is, as lsw-bridge says; 0 for an app's own.
    int shape = 0;

    // This desktop's own pointer where Windows shows a standard one, at the
    // size and in the style of every other app's; else the picture.
    QCursor cursor() const;

    // A new picture from Windows. Returns what to ask lsw-bridge about it.
    QByteArray setImage(const QImage &picture, const QPoint &spot, double forScale);
    // Its answer; false when there is nothing new to show.
    bool answer(const QByteArray &payload);

    // What each picture turned out to be, so it is right at once next time.
    QHash<size_t, int> known;
    size_t key = 0;
    quint32 asked = 0;
};

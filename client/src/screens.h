#pragma once

#include "monitors.h"

#include <QObject>
#include <QTimer>

class QScreen;

// This desktop's screens as monitors for Windows, kept up to date as they
// are plugged in, taken away, moved about or rescaled.
class Screens : public QObject
{
    Q_OBJECT

public:
    explicit Screens(QObject *parent = nullptr);

    // Windows' desktop for the screens now, the primary first, each at its
    // own scale; at `fallback` where the compositor doesn't say enough.
    QList<Monitor> layout(double fallback) const;

Q_SIGNALS:
    // A moment after the screens last changed; a monitor being plugged in
    // changes several things one after another.
    void changed();

private:
    void watch(QScreen *screen);

    QTimer m_settle;
};

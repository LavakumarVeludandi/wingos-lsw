#pragma once

#include <QColor>

// The desktop's look, read once from the XDG desktop portal's Settings
// (works on GNOME, KDE and any desktop with a portal): light or dark, the
// accent colour, high contrast and reduced motion. Without a portal it falls
// back to a light look with the default accent.
struct Style {
    bool dark = false;
    bool contrast = false;
    bool reducedMotion = false;
    // The window's background, its outline, and text on it.
    QColor glass;
    QColor border;
    QColor ink;
    QColor accent;

    static Style read();
};

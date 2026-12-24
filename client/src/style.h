#pragma once

#include <QColor>

// The look of the loading window: lsw-ui's own colours (Strata's palette and
// accent), light or dark, high contrast and reduced motion as the desktop's
// portal Settings say (GNOME, KDE, any desktop with a portal). Without a
// portal it is light.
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

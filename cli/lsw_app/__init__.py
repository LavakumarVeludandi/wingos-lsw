# SPDX-License-Identifier: GPL-3.0-or-later
"""Windows Apps: the machines lsw knows, and their apps.

GTK 4 / libadwaita over the lsw command's own functions, so the app and the
terminal always do the same thing.
"""

import gi

gi.require_version("Gtk", "4.0")
gi.require_version("Adw", "1")

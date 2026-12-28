// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

class QWindow;

// The window frame: who draws the title bar, and in which colours.
namespace bdx::chrome {

// Call before QGuiApplication. GNOME gives Wayland apps no title bar of their own (no server-side decorations), and the
// one Qt draws in its place has come up without window buttons. On a GNOME Wayland session the app therefore runs on
// X11 (XWayland), where GNOME draws its real title bar: the user's button layout, snapping, double-click, window menu.
// The installed package ships only the X11 backend, so this is also what users get. QT_QPA_PLATFORM or
// BELDEX_GUI_WAYLAND=1 keeps native Wayland.
void choosePlatform();

// The title bar in the app's colours where the system lets an app ask for it: GNOME on X11 (_GTK_THEME_VARIANT) and
// Windows 10 2004+ / 11 (DWM dark mode). Elsewhere it does nothing.
void setDarkTitleBar(QWindow *window, bool dark);

}  // namespace bdx::chrome

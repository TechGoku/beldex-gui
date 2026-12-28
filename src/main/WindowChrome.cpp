// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#include "WindowChrome.h"

#include <QGuiApplication>
#include <QWindow>

#if defined(Q_OS_LINUX)
#include <QtGui/qguiapplication_platform.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#elif defined(Q_OS_WIN)
#include <dwmapi.h>
#include <windows.h>
#endif

namespace bdx::chrome {

void choosePlatform()
{
#if defined(Q_OS_LINUX)
    if (qEnvironmentVariableIsSet("QT_QPA_PLATFORM") || qEnvironmentVariableIntValue("BELDEX_GUI_WAYLAND") != 0)
        return;
    if (qgetenv("XDG_SESSION_TYPE") != "wayland" || qgetenv("DISPLAY").isEmpty())
        return;
    if (!qgetenv("XDG_CURRENT_DESKTOP").toUpper().contains("GNOME"))
        return;   // KDE and others draw Wayland title bars themselves
    qputenv("QT_QPA_PLATFORM", "xcb;wayland");   // Wayland only if X11 can't be used
#endif
}

#if defined(Q_OS_LINUX)
namespace {
// libxcb, loaded on first use: the app needs no xcb headers or link dependency for one window property.
struct InternCookie { unsigned int sequence; };
struct VoidCookie { unsigned int sequence; };
struct InternReply {
    std::uint8_t response_type, pad0;
    std::uint16_t sequence;
    std::uint32_t length, atom;
};
struct Xcb {
    InternCookie (*internAtom)(xcb_connection_t *, std::uint8_t, std::uint16_t, const char *) = nullptr;
    InternReply *(*internAtomReply)(xcb_connection_t *, InternCookie, void **) = nullptr;
    VoidCookie (*changeProperty)(xcb_connection_t *, std::uint8_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint8_t,
                                 std::uint32_t, const void *) = nullptr;
    int (*flush)(xcb_connection_t *) = nullptr;
    bool ok = false;
};
const Xcb &xcb()
{
    static const Xcb x = [] {
        Xcb r;
        void *lib = dlopen("libxcb.so.1", RTLD_LAZY | RTLD_LOCAL);
        if (!lib)
            return r;
        r.internAtom = reinterpret_cast<decltype(r.internAtom)>(dlsym(lib, "xcb_intern_atom"));
        r.internAtomReply = reinterpret_cast<decltype(r.internAtomReply)>(dlsym(lib, "xcb_intern_atom_reply"));
        r.changeProperty = reinterpret_cast<decltype(r.changeProperty)>(dlsym(lib, "xcb_change_property"));
        r.flush = reinterpret_cast<decltype(r.flush)>(dlsym(lib, "xcb_flush"));
        r.ok = r.internAtom && r.internAtomReply && r.changeProperty && r.flush;
        return r;
    }();
    return x;
}
std::uint32_t atom(xcb_connection_t *c, const char *name)
{
    const Xcb &x = xcb();
    InternReply *reply = x.internAtomReply(c, x.internAtom(c, 0, std::uint16_t(std::strlen(name)), name), nullptr);
    if (!reply)
        return 0;
    const std::uint32_t a = reply->atom;
    std::free(reply);
    return a;
}
}  // namespace
#endif

void setDarkTitleBar(QWindow *window, bool dark)
{
    if (!window)
        return;
#if defined(Q_OS_LINUX)
    if (QGuiApplication::platformName() != QLatin1String("xcb") || !xcb().ok)
        return;
    auto *x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
    xcb_connection_t *c = x11 ? x11->connection() : nullptr;
    if (!c)
        return;
    const std::uint32_t variant = atom(c, "_GTK_THEME_VARIANT"), utf8 = atom(c, "UTF8_STRING");
    if (!variant || !utf8)
        return;
    const char *value = dark ? "dark" : "light";
    xcb().changeProperty(c, 0 /* replace */, std::uint32_t(window->winId()), variant, utf8, 8, std::uint32_t(std::strlen(value)), value);
    xcb().flush(c);
#elif defined(Q_OS_WIN)
    const HWND hwnd = reinterpret_cast<HWND>(window->winId());
    const BOOL value = dark ? TRUE : FALSE;
    // DWMWA_USE_IMMERSIVE_DARK_MODE is 20 from Windows 10 20H1 on, 19 before that.
    if (FAILED(DwmSetWindowAttribute(hwnd, 20, &value, sizeof value)))
        DwmSetWindowAttribute(hwnd, 19, &value, sizeof value);
#else
    Q_UNUSED(dark);
#endif
}

}  // namespace bdx::chrome

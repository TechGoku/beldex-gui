// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#include "daemon/DaemonManager.h"

#include <QElapsedTimer>
#include <chrono>
#include <thread>
#include "libwalletqt/WalletManager.h"
#include "qt/QRCodeImageProvider.h"
#include "security/Hardening.h"
#include "security/Security.h"
#include "ScreenshotTour.h"
#include "Language.h"
#include "WindowChrome.h"

#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QSettings>

#if defined(Q_OS_UNIX)
#include <QSocketNotifier>

#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <unistd.h>

// Logging out, shutting down, `kill` and Ctrl+C ask the app to end with a signal, whose default is to die at once, without
// saving the open wallet. Turn it into a normal quit. A handler may do next to nothing, so it only writes to a pipe.
static int s_quitPipe[2] = {-1, -1};
static void onQuitSignal(int)
{
    const int saved = errno;   // the thread this interrupts may be about to read it
    const char c = 1;
    [[maybe_unused]] const auto n = ::write(s_quitPipe[1], &c, 1);
    errno = saved;
}
static void quitOnSignals(QObject *parent)
{
    if (::pipe(s_quitPipe) != 0)
        return;
    for (int fd : s_quitPipe) {
        ::fcntl(fd, F_SETFD, FD_CLOEXEC);
        ::fcntl(fd, F_SETFL, O_NONBLOCK);
    }
    auto *n = new QSocketNotifier(s_quitPipe[0], QSocketNotifier::Read, parent);
    QObject::connect(n, &QSocketNotifier::activated, parent, [] {
        char buf[16];
        while (::read(s_quitPipe[0], buf, sizeof buf) > 0) {
        }
        QCoreApplication::quit();   // like closing the window: Main.qml saves the wallet first
    });
    for (int sig : {SIGTERM, SIGINT, SIGHUP})
        if (std::signal(sig, onQuitSignal) == SIG_IGN)
            std::signal(sig, SIG_IGN);   // started with nohup: stay
}
#endif

int main(int argc, char *argv[])
{
    // Before anything is written or loaded: private files, no core dumps, no debugger attach, safe DLL search.
    bdx::hardening::hardenProcess();
    // GNOME on Wayland: run on X11 so GNOME draws the title bar (Wayland apps get none there).
    bdx::chrome::choosePlatform();
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QGuiApplication app(argc, argv);
    QGuiApplication::setOrganizationName(QStringLiteral("Beldex"));
    QGuiApplication::setOrganizationDomain(QStringLiteral("beldex.io"));
    QGuiApplication::setApplicationName(QStringLiteral("beldex-gui"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Beldex Wallet"));
    QGuiApplication::setDesktopFileName(QStringLiteral("io.beldex.WalletGui"));  // Wayland/X11 icon + dock grouping
    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/qt/qml/BeldexGui/images/logo-icon.png")));

    for (const char *f : {":/qt/qml/BeldexGui/fonts/Michroma-Regular.ttf", ":/qt/qml/BeldexGui/fonts/SpaceMono-Regular.ttf",
                          ":/qt/qml/BeldexGui/fonts/SpaceMono-Bold.ttf", ":/qt/qml/BeldexGui/fonts/DejaVuSansMono.ttf",
                          ":/qt/qml/BeldexGui/fonts/DejaVuSansMono-Bold.ttf"})
        if (QFontDatabase::addApplicationFont(QString::fromLatin1(f)) < 0)
            qWarning("Failed to load font %s", f);
    // Neither Michroma nor Space Mono has Cyrillic letters.
    QFontDatabase::addApplicationFallbackFontFamily(QChar::Script_Cyrillic, QStringLiteral("DejaVu Sans Mono"));
    Language::instance();   // before anything makes a text

    // Basic is the most customisable built-in style; every control is restyled in qml/components.
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    // Create the singleton before QML so it outlives the engine's object tree.
    WalletManager manager(nullptr);
    DaemonManager daemonManager(nullptr);
    Security security(nullptr);

    // Files earlier versions (or core, before the umask above) left readable by other users of the machine.
    for (const QString &f : {manager.logPath(), QSettings().fileName()}) {
        if (f.isEmpty())
            continue;
        bdx::hardening::restrictToOwner(f);
        bdx::hardening::restrictToOwner(QFileInfo(f).absolutePath());
    }

    QQmlApplicationEngine engine;
    Language::instance()->setEngine(&engine);
    engine.addImageProvider(QStringLiteral("qrcode"), new QRCodeImageProvider);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); },
                     Qt::QueuedConnection);
    engine.loadFromModule("BeldexGui", "Main");
#if defined(Q_OS_UNIX)
    quitOnSignals(&app);
#endif

    std::unique_ptr<ScreenshotTour> tour;
    if (const QString dir = qEnvironmentVariable("BELDEX_GUI_SHOTS"); !dir.isEmpty()) {
        tour = std::make_unique<ScreenshotTour>(engine, manager, dir);
        tour->start();
    }
    const int rc = app.exec();
    QElapsedTimer exitClock;
    exitClock.start();
    // Debug aid: with BELDEX_GUI_TOUR_ABORT_ON_STALL, abort if closing takes over a minute (run under gdb).
    if (qEnvironmentVariableIsSet("BELDEX_GUI_TOUR_ABORT_ON_STALL"))
        std::thread([] { std::this_thread::sleep_for(std::chrono::seconds(60)); qWarning("exit: close stuck for 60 s"); std::abort(); }).detach();
    manager.closeWallet();          // normally already done by Main.qml's shutdown screen
    manager.waitForClose();
    qInfo("exit: wallet closed after %lld ms", exitClock.elapsed());
    daemonManager.shutdown(30000);  // stop a local node we started (it saves its chain on SIGTERM)
    qInfo("exit: local node handled after %lld ms", exitClock.elapsed());
    return rc;
}

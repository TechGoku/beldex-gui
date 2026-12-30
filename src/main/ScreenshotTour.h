// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
//
// BELDEX_GUI_SHOTS=<dir> renders every screen to PNG and exits. Demo builds use a simulated wallet;
// real builds create a fresh mainnet wallet and connect to the configured node:
//   QT_QPA_PLATFORM=offscreen BELDEX_GUI_SHOTS=shots ./beldex-wallet-gui
// Used for docs, design review and as a smoke test (any QML error fails the tour).
#pragma once

#include "daemon/DaemonManager.h"
#include "libwalletqt/PendingTransaction.h"
#include "libwalletqt/TokenRegistry.h"
#include "libwalletqt/WalletManager.h"
#include "security/Security.h"

#ifdef Q_OS_UNIX
#include <signal.h>
#endif
#include <QDateTime>
#include <QFile>
#include <QDir>
#include <QJsonDocument>
#include <QSet>
#include <QRegularExpression>
#include <QHash>
#include <QStandardPaths>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickItem>
#include <QWheelEvent>
#include <QThread>
#include <cmath>
#include <QQuickWindow>
#include "Language.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QEventLoop>
#include <QFutureWatcher>
#include <QPointer>
#include <QTimer>

#include <chrono>
#include <thread>

#include <functional>
#include <memory>
#include <vector>

class ScreenshotTour : public QObject {
public:
    ScreenshotTour(QQmlApplicationEngine &engine, WalletManager &mgr, QString outDir)
        : m_engine(engine), m_mgr(mgr), m_out(std::move(outDir))
    {
        QDir().mkpath(m_out);
        connect(&m_mgr, &WalletManager::walletError, this, [](const QString &e) { qWarning("tour: walletError: %s", qPrintable(e)); });
        connect(&m_mgr, &WalletManager::walletOpened, this, [] { qInfo("tour: wallet opened"); });
    }

    // Logs every time the UI thread was blocked for more than 300 ms (what a user sees as a frozen window).
    void startStallDetector()
    {
        auto *t = new QTimer(this);
        t->setInterval(50);
        m_stallClock.start();
        connect(t, &QTimer::timeout, this, [this] {
            const qint64 gap = m_stallClock.restart();
            if (gap > 300) {
                ++m_stalls;
                m_maxStall = std::max(m_maxStall, gap);
                qInfo("tour: UI STALL %lld ms (at +%lld s)", gap, m_runClock.elapsed() / 1000);
            }
        });
        m_runClock.start();
        t->start();
    }

    void start()
    {
        startStallDetector();
        if (!m_mgr.isDemo()) {
            startReal();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("tokens")) {
            startDemoTokens();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("languages")) {
            startLanguages();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("ui")) {
            startUi();
            return;
        }
        const QString walletDir = tourWalletDir();
        const QString seed = QStringLiteral(
            "orbit cedar lantern meadow quartz falcon ember tundra violet anchor pixel harbor nectar "
            "summit willow cobalt radar saffron timber zephyr bamboo glacier onyx velvet orbit");

        step(1500, [this] { shot("01-wizard"); });
        step(100, [this] { setWizardStep("restoreSeed"); });
        step(600, [this] { shot("01b-restore-seed"); });
        step(100, [this] { setWizardStep("restoreKeys"); });
        step(600, [this] { shot("01c-restore-keys"); });
        step(100, [this] { setWizardStep("home"); });
        step(200, [this, walletDir, seed] {
            setProp("page", "overview");
            m_mgr.restoreFromSeed(walletDir, QStringLiteral("demo"), QStringLiteral("demo"), seed, 0,
                                  m_mgr.estimateHeightForDate(0, QDate::currentDate().addDays(-90).toString(Qt::ISODate)), {});
        });
        step(3500, [this] { shot("02-overview-syncing"); });
        step(12000, [this] { shot("03-overview"); });
        const char *pages[] = {"send", "receive", "history", "staking", "bns", "contacts", "settings"};
        int n = 4;
        for (const char *p : pages) {
            const QString page = QString::fromLatin1(p);
            const QString name = QStringLiteral("%1-%2").arg(n++, 2, 10, QLatin1Char('0')).arg(page);
            step(300, [this, page] { setProp("page", page); });
            step(900, [this, name] { shot(name); });
        }
        step(100, [this] {
            if (auto *w = m_mgr.wallet())
                w->createTransaction({QVariantMap{{"address", w->subaddresses().value(0).toMap().value("address")},
                                                  {"amount", QStringLiteral("125.5")}}},
                                     false);
            setProp("page", "send");
        });
        step(1500, [this] { shot("11-confirm-send"); });
        step(100, [this] { m_mgr.closeWallet(); });
        step(800, [this] { shot("12-closed"); });
        step(100, [this, walletDir] {
            setProp("wizardHold", true);
            m_mgr.createWallet(walletDir, QStringLiteral("fresh"), QStringLiteral("demo"), 0);
        });
        step(1500, [this] { shot("13-new-wallet-seed"); });
        step(200, [] { QGuiApplication::quit(); });
        next();
    }

    // BELDEX_GUI_TOUR=ui (demo build) [BELDEX_GUI_TOUR_SIZE=WxH]: every screen and dialog, each page scrolled top to
    // bottom, for layout review. Run once per size and with --theme=light / dark. Prefix: <W>x<H>-<theme>-.
    void startUi()
    {
        const QString walletDir = tourWalletDir();
        m_uiWalletDir = walletDir;
        const QStringList sz = qEnvironmentVariable("BELDEX_GUI_TOUR_SIZE", QStringLiteral("1320x880")).split(QLatin1Char('x'));
        const int W = sz.value(0).toInt(), H = sz.value(1).toInt();
        auto *theme = m_engine.singletonInstance<QObject *>("BeldexGui", "Theme");
        const QString pfx = QStringLiteral("%1x%2-%3-").arg(W).arg(H).arg(theme && theme->property("light").toBool() ? "light" : "dark");
        const QString seed = QStringLiteral(
            "orbit cedar lantern meadow quartz falcon ember tundra violet anchor pixel harbor nectar "
            "summit willow cobalt radar saffron timber zephyr bamboo glacier onyx velvet orbit");
        auto S = [this, pfx](const QString &n) { shot(pfx + n); };
        step(300, [this, W, H, walletDir] {
            if (auto *win = qobject_cast<QQuickWindow *>(m_engine.rootObjects().first()))
                win->resize(W, H);
            js(QStringLiteral("App.settings.walletDir = '%1'").arg(walletDir));
        });
        step(900, [S] { S("w01-home"); });
        for (const char *st : {"create", "restoreSeed", "restoreKeys"}) {
            step(100, [this, st] { setWizardStep(st); });
            step(500, [S, st] { S(QStringLiteral("w02-%1").arg(QLatin1String(st))); });
        }
        // New wallet: seed and verify screens.
        step(100, [this, walletDir] { setWizardStep("home"); setProp("wizardHold", true); m_mgr.createWallet(walletDir, QStringLiteral("fresh"), QStringLiteral("demo-pass-123"), 1); });
        step(1800, [S] { S("w03-seed"); });
        step(100, [this] { jsWizard(QStringLiteral("pickVerifyWords(); step = 'verify'")); });
        step(500, [S] { S("w04-verify"); });
        step(100, [this] { jsWizard(QStringLiteral("finish()")); m_mgr.closeWallet(); });
        step(1200, [this] { jsWizard(QStringLiteral("refreshWallets()")); });
        step(400, [S] { S("w05-home-with-wallet"); });
        step(100, [this, walletDir] { jsWizard(QStringLiteral("openPath = '%1'").arg(m_mgr.walletPath(walletDir, QStringLiteral("fresh")))); openNamed("openDialog"); });
        step(500, [S] { S("w06-open-dialog"); });
        step(100, [this, walletDir] { closeNamed("openDialog"); callNamed("recoverDialog", "openFor", m_mgr.walletPath(walletDir, QStringLiteral("fresh"))); });
        step(500, [S] { S("w07-forgot"); });
        step(100, [this, walletDir] { closeNamed("recoverDialog"); callNamed("deleteDialog", "openFor", m_mgr.walletPath(walletDir, QStringLiteral("fresh"))); });
        step(500, [S] { S("w08-delete"); });
        step(100, [this] { closeNamed("deleteDialog"); js(QStringLiteral("App.toast('Moved fresh to the trash', 'ok'); App.toast('Wrong password', 'error')")); });
        step(400, [S] { S("w09-toasts"); });

        // The wallet: every page, scrolled through.
        step(3000, [this, walletDir, seed] {
            m_mgr.restoreFromSeed(walletDir, QStringLiteral("demo"), QStringLiteral("demo-pass-123"), seed, 1,
                                  0, {});
        });
        step(1500, [S] { S("p00-syncing"); });
        step(9000, [] {});
        for (const char *p : {"overview", "send", "receive", "history", "staking", "bns", "tokens", "contacts", "tools", "settings"}) {
            const QString page = QString::fromLatin1(p);
            step(100, [this, page] { setProp("page", page); });
            step(900, [this, pfx, page] { shootScrolled(pfx + QStringLiteral("p-") + page); });
        }
        // The Tools page's sections, and a registration command being read back.
        step(100, [this] { setProp("page", "tools"); });
        for (const char *sec : {"offline", "coins", "files", "more"}) {
            const QString section = QString::fromLatin1(sec);
            step(300, [this, section] { if (auto *p = pageWith("section")) p->setProperty("section", section); });
            step(1200, [this, pfx, section] { shootScrolled(pfx + QStringLiteral("t-") + section); });
        }
        step(100, [this] { setProp("page", "staking"); });
        step(500, [this] {
            if (auto *f = named("regCommand"))
                f->setProperty("text", QStringLiteral("Run this command in the operator wallet:\n\nregister_master_node 1844674407370955161 %1 18446744073709551612 %2 %3 %4\n\nThis registration expires in 2 weeks.")
                                           .arg(m_mgr.wallet()->primaryAddress()).arg(QDateTime::currentSecsSinceEpoch() + 1209600)
                                           .arg(QString(64, QLatin1Char('a')), QString(128, QLatin1Char('b'))));
        });
        step(500, [this, pfx] { shootScrolled(pfx + QStringLiteral("t-register")); });
        step(100, [this] { m_mgr.wallet()->setDescription(QStringLiteral("Savings for the workshop")); setProp("page", "send"); });
        step(500, [this] { if (auto *s = named("lockSwitch")) QMetaObject::invokeMethod(s, "click"); });
        step(200, [this] { if (auto *b = named("lockBlocks")) b->setProperty("text", QStringLiteral("20160")); });
        step(600, [this, pfx] { shootScrolled(pfx + QStringLiteral("t-lock")); });
        step(100, [this] {
            check(named("lockSwitch") && named("lockSwitch")->property("checked").toBool(), "the time lock can be switched on");
            js(QStringLiteral("App.go('send', { address: '%1' })").arg(m_mgr.wallet()->primaryAddress()));
        });
        step(500, [this] {
            check(named("lockSwitch") && !named("lockSwitch")->property("checked").toBool(), "a payment to a contact starts without the last one's lock");
            setProp("page", "settings");
        });
        step(600, [this, pfx] { shootScrolled(pfx + QStringLiteral("t-description")); });
        // Smooth wheel scrolling: one notch on the settings page glides (part-way after 60 ms, about 110 px at the end).
        step(100, [this] { setProp("page", "settings"); });
        step(700, [this] {
            QQuickItem *page = visibleFlickable();
            if (!page) { check(false, "settings page flickable"); return; }
            page->setProperty("contentY", 0);
            auto *win = qobject_cast<QQuickWindow *>(m_engine.rootObjects().first());
            const QPointF at(win->width() / 2.0, win->height() / 2.0);
            QWheelEvent ev(at, win->mapToGlobal(at), QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(win, &ev);
            QTimer::singleShot(60, this, [this, page] { m_glideEarly = page->property("contentY").toReal(); });
        });
        step(600, [this] {
            QQuickItem *page = visibleFlickable();
            const qreal end = page ? page->property("contentY").toReal() : 0;
            qInfo("tour: wheel glide: %.0f px after 60 ms, %.0f px at the end", m_glideEarly, end);
            check(m_glideEarly > 1 && m_glideEarly < end - 1 && std::abs(end - 110) < 2, "mouse wheel glides one notch smoothly");
            if (page) page->setProperty("contentY", 0);
        });
        // Dialogs.
        auto dlg = [this, S](const QString &name, const QString &code, const char *close = nullptr) {
            step(100, [this, code] { js(code); });
            step(600, [S, name] { S(name); });
            step(100, [this, close, code] { js(close ? QString::fromLatin1(close) : QString()); });
        };
        step(100, [this] { setProp("page", "send"); });
        step(200, [this] {
            if (auto *w = m_mgr.wallet())
                w->createTransaction({QVariantMap{{"address", w->subaddresses().value(0).toMap().value("address")}, {"amount", QStringLiteral("125.5")}}}, false);
        });
        step(1500, [S] { S("d01-confirm-send"); });
        step(100, [this] { js(QStringLiteral("confirmDialog.close()")); });
        dlg(QStringLiteral("d02-password"), QStringLiteral("App.askPassword('Your seed gives full control of your funds. Make sure nobody can see your screen.', function(){})"), "passwordDialog.close()");
        dlg(QStringLiteral("d03-txdetails"), QStringLiteral("App.showTx(WalletManager.wallet.recentTransactions[0])"), "txDetails.close()");
        dlg(QStringLiteral("d04-network"), QStringLiteral("App.switchNetwork()"), "networkDialog.close()");
        dlg(QStringLiteral("d05-setpassword"), QStringLiteral("setPasswordDialog.open()"), "setPasswordDialog.close()");
        step(100, [this] { setProp("page", "settings"); });
        step(300, [this] { openNamed("rescanDialog"); });
        step(600, [S] { S("d06-rescan"); });
        step(100, [this] { closeNamed("rescanDialog"); openNamed("pwDialog"); });
        step(600, [S] { S("d07-change-password"); });
        step(100, [this] { closeNamed("pwDialog"); setProp("page", "settings"); });
        step(300, [this] { if (auto *t = named("moreTab")) { if (t->property("visible").toBool()) QMetaObject::invokeMethod(t, "clicked"); } });
        step(500, [S] { S("d07b-more-menu"); });
        step(100, [this] { if (auto *t = named("moreTab")) { if (t->property("visible").toBool()) QMetaObject::invokeMethod(t, "clicked"); } setProp("page", "tokens"); });
        step(600, [this] { js(QStringLiteral("App.toast('Received 12.5 BDX', 'ok'); App.toast('A long notification that wraps onto a second line because it explains what happened in some detail', 'info')")); });
        step(400, [S] { S("d08-toasts-on-page"); });
        step(100, [this] { js(QStringLiteral("App.askPassword('Check toast stacking above a dialog', function(){}); App.toast('Wrong password', 'error')")); });
        step(500, [S] { S("d09-toast-over-dialog"); });
        // Switching wallets: the menu, the dialog, a wrong password (the current wallet stays open), then the switch.
        step(100, [this] { js(QStringLiteral("passwordDialog.close()")); setProp("page", "overview"); });
        step(400, [this] { if (auto *sh = named("walletShell")) QMetaObject::invokeMethod(sh, "openWalletMenu"); });
        step(600, [S] { S("s01-wallet-menu"); });
        step(100, [this, walletDir] {
            closeNamed("walletMenu");
            const QVariantMap t{{"name", QStringLiteral("fresh")}, {"path", m_mgr.walletPath(walletDir, QStringLiteral("fresh"))},
                                {"net", 1}, {"folder", walletDir}};
            callNamed("switchDialog", "openFor", t);
        });
        step(600, [S] { S("s02-switch-dialog"); });
        step(100, [this, walletDir] {
            m_switchFailed = false;
            connect(&m_mgr, &WalletManager::switchFailed, this, [this] { m_switchFailed = true; }, Qt::SingleShotConnection);
            m_mgr.switchWallet(m_mgr.walletPath(walletDir, QStringLiteral("fresh")), QStringLiteral("wrong-password"), 1);
        });
        step(1500, [this, S] {
            check(m_switchFailed && m_mgr.wallet() && m_mgr.wallet()->name() == QLatin1String("demo"),
                  "wrong password: switch refused, current wallet still open");
            closeNamed("switchDialog");
            S("s03-after-wrong-password");
            m_mgr.switchWallet(m_mgr.walletPath(m_uiWalletDir, QStringLiteral("fresh")), QStringLiteral("demo-pass-123"), 1);
        });
        step(150, [S] { S("s04-switching"); });
        waitStep(20, "switched to the other wallet", [this] { return m_mgr.wallet() && m_mgr.wallet()->name() == QLatin1String("fresh"); });
        step(1500, [this, S] {
            check(m_mgr.switchingTo().isEmpty(), "switch finished");
            S("s05-switched");
        });
        step(100, [this] { Security::instance()->lock(); });
        step(900, [S] { S("d10-lock"); });
        step(300, [] { QGuiApplication::quit(); });
        next();
    }
    // Evaluates JavaScript in Main.qml's context (its ids and imports): window, toasts, confirmDialog, App, …
    // jsWizard: with the wizard as the scope object, so its properties and functions resolve unqualified.
    QVariant jsWizard(const QString &code) { return js(code, named("wizard")); }
    QVariant js(const QString &code, QObject *scope = nullptr)
    {
        if (code.isEmpty() || m_engine.rootObjects().isEmpty())
            return {};
        QObject *root = m_engine.rootObjects().first();
        QQmlExpression e(qmlContext(root), scope ? scope : root, code);
        const QVariant v = e.evaluate();
        if (e.hasError())
            qWarning("tour: js error: %s (%s)", qPrintable(e.error().toString()), qPrintable(code));
        return v;
    }
    QObject *named(const char *n) const
    {
        return m_engine.rootObjects().isEmpty() ? nullptr : m_engine.rootObjects().first()->findChild<QObject *>(QString::fromLatin1(n));
    }
    QQuickItem *pageWith(const char *property)
    {
        QQuickItem *hit = nullptr;
        std::function<void(QQuickItem *)> find = [&](QQuickItem *it) {
            if (it->metaObject()->indexOfProperty(property) >= 0)
                hit = it;
            for (QQuickItem *c : it->childItems())
                find(c);
        };
        find(qobject_cast<QQuickWindow *>(m_engine.rootObjects().first())->contentItem());
        return hit;
    }
    void openNamed(const char *n)
    {
        if (auto *o = named(n)) {
            QMetaObject::invokeMethod(o, "open");
            return;
        }
        QStringList names;
        for (QObject *c : m_engine.rootObjects().first()->findChildren<QObject *>())
            if (!c->objectName().isEmpty())
                names << c->objectName();
        qWarning("tour: no %s (named: %s)", n, qPrintable(names.join(QLatin1Char(' '))));
    }
    void closeNamed(const char *n) { if (auto *o = named(n)) QMetaObject::invokeMethod(o, "close"); }
    void callNamed(const char *n, const char *method, const QVariant &a)
    {
        if (auto *o = named(n))
            QMetaObject::invokeMethod(o, method, Q_ARG(QVariant, a));
        else
            qWarning("tour: no %s", n);
    }
    // The largest visible Flickable: the page on screen.
    QQuickItem *visibleFlickable() const
    {
        QQuickItem *best = nullptr;
        for (QQuickItem *it : m_engine.rootObjects().first()->findChildren<QQuickItem *>()) {
            if (!it->inherits("QQuickFlickable") || !it->isVisible() || it->height() < 200)
                continue;
            if (!best || it->width() * it->height() > best->width() * best->height())
                best = it;
        }
        return best;
    }
    // Screenshots of the visible page, scrolled from top to bottom one screen at a time (at most 5).
    void shootScrolled(const QString &base)
    {
        QQuickItem *best = visibleFlickable();
        if (!best) {
            shot(base);
            return;
        }
        const qreal total = best->property("contentHeight").toReal(), view = best->height();
        const int n = std::min(5, std::max(1, int(std::ceil((total - 1) / view))));
        for (int i = 0; i < n; ++i) {
            best->setProperty("contentY", std::min(i * view * 0.9, std::max(0.0, total - view)));
            QCoreApplication::processEvents();
            QThread::msleep(60);
            QCoreApplication::processEvents();
            shot(n == 1 ? base : base + QStringLiteral("-%1").arg(i + 1));
        }
        best->setProperty("contentY", 0);
    }

    // Real Beldex core: create a brand-new mainnet wallet through WalletManager (in a folder that does not
    // exist yet), let it connect to the configured node, and capture the screens. Exits 1 if a check fails.
    // BELDEX_GUI_TOUR=restore: create a wallet, then restore it from its seed at height 0 and log what
    // the GUI reports while it syncs. Diagnoses "shows Synced but balance is wrong" reports.
    void startRestoreSync()
    {
        const QString walletDir = tourWalletDir();
        step(500, [this, walletDir] { setProp("wizardHold", true); m_mgr.createWallet(walletDir, QStringLiteral("orig"), QStringLiteral("x"), 0); });
        step(4000, [this, walletDir] {
            m_seed = m_mgr.newWalletSeed();
            m_mgr.closeWallet();
            setProp("wizardHold", false);
            m_mgr.restoreFromSeed(walletDir, QStringLiteral("restored"), QStringLiteral("x"), m_seed, 0,
                                  qEnvironmentVariableIntValue("BELDEX_GUI_TOUR_RESTORE_HEIGHT"), {});
        });
        // Poll every 3 s until the GUI reports synced (or BELDEX_GUI_TOUR_MINUTES, default 2, runs out).
        const int maxTicks = qEnvironmentVariableIntValue("BELDEX_GUI_TOUR_MINUTES") > 0
                                 ? qEnvironmentVariableIntValue("BELDEX_GUI_TOUR_MINUTES") * 20 : 40;
        step(3000, [this, maxTicks] { pollRestore(0, maxTicks); });
        next();
    }

    void pollRestore(int i, int maxTicks)
    {
        auto *w = m_mgr.wallet();
        if (w)
            qInfo("tour: t=%4ds conn=%d synced=%d progress=%.3f wallet=%.0f daemon=%.0f left=%.0fs pending-jobs=%lld", (i + 1) * 3,
                  w->connectionStatus(), w->synchronized(), w->syncProgress(), w->blockHeight(), w->daemonHeight(), w->syncSecondsLeft(),
                  qlonglong(w->findChildren<QFutureWatcherBase *>(Qt::FindDirectChildrenOnly).size()));
        if (i == 6)
            shot("restore-sync-20s");
        if ((w && w->synchronized()) || i + 1 >= maxTicks) {
            check(w && w->synchronized(), "restored wallet reaches Synced");
            check(w && w->blockHeight() + 2 >= w->daemonHeight(), "wallet height matches node height");
            shot("restore-synced");
            std::thread([] { std::this_thread::sleep_for(std::chrono::seconds(120)); qWarning("tour: close still running after 120 s"); std::abort(); }).detach();
            QElapsedTimer t;
            t.start();
            m_mgr.closeWallet();
            qInfo("tour: closeWallet took %lld ms", t.elapsed());
            // Second watchdog: app shutdown after the close must finish quickly too.
            std::thread([] { std::this_thread::sleep_for(std::chrono::seconds(30)); qWarning("tour: shutdown still running after 30 s"); std::abort(); }).detach();
            QCoreApplication::exit(m_failures ? 1 : 0);
            return;
        }
        QTimer::singleShot(3000, this, [this, i, maxTicks] { pollRestore(i + 1, maxTicks); });
    }

    // BELDEX_GUI_TOUR=reopen BELDEX_GUI_TOUR_WALLET=<path> BELDEX_GUI_TOUR_PASSWORD=<pw>: open an existing
    // wallet, let it refresh, then time closing it. A watchdog aborts if close takes > 20 s (for gdb).
    void startReopen()
    {
        const QString path = qEnvironmentVariable("BELDEX_GUI_TOUR_WALLET");
        const QString pw = qEnvironmentVariable("BELDEX_GUI_TOUR_PASSWORD");
        step(500, [this, path, pw] { m_mgr.openWallet(path, pw, 0); });
        // BELDEX_GUI_TOUR_MINUTES=n: first wait (up to n minutes) for the wallet to finish syncing.
        if (const int minutes = qEnvironmentVariableIntValue("BELDEX_GUI_TOUR_MINUTES"); minutes > 0)
            step(5000, [this, minutes] {
                waitSynced(0, minutes * 20, [this] {
                    auto *w = m_mgr.wallet();
                    check(w && w->synchronized() && w->blockHeight() + 2 >= w->daemonHeight(), "wallet syncs to the node's height");
                    shot("reopen-synced");
                });
            });
        step(30000, [this] {
            auto *w = m_mgr.wallet();
            qInfo("tour: before close synced=%d wallet=%.0f daemon=%.0f", w && w->synchronized(), w ? w->blockHeight() : 0.0,
                  w ? w->daemonHeight() : 0.0);
            std::thread([] { std::this_thread::sleep_for(std::chrono::seconds(20)); qWarning("tour: close still running after 20 s"); std::abort(); }).detach();
            QElapsedTimer t;
            t.start();
            m_mgr.closeWallet();
            qInfo("tour: closeWallet took %lld ms", t.elapsed());
            QCoreApplication::exit(0);
        });
        next();
    }

    // BELDEX_GUI_TOUR=resume: the "restored wallet closed before its first scan" bug.
    // Restore at height H with the node unreachable (no scan), close, reopen with the node back:
    // the wallet must resume from H, not fast-forward to the tip. Then test rescan-from-height.
    void startResume()
    {
        const QString walletDir = tourWalletDir();
        const QString node = appSetting("mainnetNode").toString();
        step(500, [this, walletDir] { setProp("wizardHold", true); m_mgr.createWallet(walletDir, QStringLiteral("orig"), QStringLiteral("x"), 0); });
        step(5000, [this, walletDir] {
            m_seed = m_mgr.newWalletSeed();
            m_tip = m_mgr.wallet() ? quint64(m_mgr.wallet()->daemonHeight()) : 0;
            m_mgr.closeWallet();
            setProp("wizardHold", false);
            setAppSetting("mainnetNodeMode", QStringLiteral("remote"));   // Auto would fall back to a public node
            setAppSetting("mainnetNode", QStringLiteral("127.0.0.1:1"));   // node down: restore cannot scan
            m_h = m_tip - 40000;
            qInfo("tour: tip %llu, restoring at %llu with node down", (unsigned long long)m_tip, (unsigned long long)m_h);
            m_mgr.restoreFromSeed(walletDir, QStringLiteral("restored"), QStringLiteral("x"), m_seed, 0, double(m_h), {});
        });
        step(6000, [this, walletDir, node] {
            check(m_mgr.wallet() && m_mgr.wallet()->blockHeight() <= 1, "restored wallet has not scanned (node down)");
            m_mgr.closeWallet();                                              // like the crash: closed before any scan
            setAppSetting("mainnetNode", node);
            setAppSetting("mainnetNodeMode", QStringLiteral("auto"));
            m_mgr.openWallet(QDir(walletDir).filePath(QStringLiteral("restored/restored")), QStringLiteral("x"), 0);
        });
        step(8000, [this] {
            auto *w = m_mgr.wallet();
            qInfo("tour: after reopen restore=%.0f wallet=%.0f daemon=%.0f synced=%d", w ? w->restoreHeight() : -1.0,
                  w ? w->blockHeight() : -1.0, w ? w->daemonHeight() : -1.0, w && w->synchronized());
            check(w && quint64(w->restoreHeight()) == m_h, "reopened wallet keeps its restore height");
            check(w && (!w->synchronized() || w->blockHeight() < m_tip), "reopened wallet scans instead of jumping to the tip");
        });
        step(3000, [this] { waitSynced(0, 200, [this] {
            check(m_mgr.wallet() && m_mgr.wallet()->synchronized(), "resumed restore reaches Synced");
            m_h2 = m_tip - 20000;
            m_mgr.wallet()->rescanBlockchainFrom(double(m_h2));
        }); });
        step(4000, [this] {
            auto *w = m_mgr.wallet();
            qInfo("tour: after rescan restore=%.0f wallet=%.0f synced=%d", w->restoreHeight(), w->blockHeight(), w->synchronized());
            check(quint64(w->restoreHeight()) == m_h2, "rescan uses the new start height");
            check(!w->synchronized(), "rescan is in progress");
        });
        step(3000, [this] { waitSynced(0, 200, [this] {
            check(m_mgr.wallet() && m_mgr.wallet()->synchronized(), "rescan reaches Synced");
            shot("resume-rescanned");
            m_mgr.closeWallet();
            qInfo("tour: UI stalls >300ms: %d, longest %lld ms", m_stalls, m_maxStall);
            qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            QCoreApplication::exit(m_failures ? 1 : 0);
        }); });
        next();
    }

    // Calls `then` once the wallet reports synced (polls every 3 s, up to maxTicks), then continues the tour.
    void waitSynced(int i, int maxTicks, std::function<void()> then)
    {
        m_hold = true;
        auto *w = m_mgr.wallet();
        if ((w && w->synchronized()) || i >= maxTicks) {
            m_hold = false;
            then();
            next();
            return;
        }
        if (w && i % 5 == 0)
            qInfo("tour:   syncing %.1f%% wallet=%.0f daemon=%.0f", w->syncProgress() * 100, w->blockHeight(), w->daemonHeight());
        QTimer::singleShot(3000, this, [this, i, maxTicks, then] { waitSynced(i + 1, maxTicks, then); });
    }

    QVariant appSetting(const char *name)
    {
        auto *app = m_engine.singletonInstance<QObject *>("BeldexGui", "App");
        auto *settings = app ? app->property("settings").value<QObject *>() : nullptr;
        return settings ? settings->property(name) : QVariant();
    }
    void setAppSetting(const char *name, const QVariant &v)
    {
        auto *app = m_engine.singletonInstance<QObject *>("BeldexGui", "App");
        if (auto *settings = app ? app->property("settings").value<QObject *>() : nullptr)
            settings->setProperty(name, v);
    }

    // BELDEX_GUI_TOUR=values: reads everything on screen ten times a second from the first frame on, through a new wallet, a
    // restore (BELDEX_GUI_TOUR_RESTORE_HEIGHT), a wallet switch and closing. Logs every card and status line when it changes
    // and fails on anything that isn't a proper value (NaN, undefined, wrapped numbers, 1970, …) or contradicts another one.
    void startValues()
    {
        const QString dir = tourWalletDir();
        const QString pw = QStringLiteral("violet-orbit-lantern-42");
        auto clock = std::make_shared<QElapsedTimer>();
        clock->start();
        auto last = std::make_shared<QHash<QString, QString>>();
        auto bad = std::make_shared<QSet<QString>>();
        auto *t = new QTimer(this);
        connect(t, &QTimer::timeout, this, [this, clock, last, bad] {
            if (m_engine.rootObjects().isEmpty())
                return;
            auto *win = qobject_cast<QQuickWindow *>(m_engine.rootObjects().first());
            if (!win)
                return;
            static const QRegularExpression garbage(QStringLiteral(
                "\\bNaN\\b|undefined|\\bnull\\b|Infinity|\\[object|QVariant|1970-01|1969-12|Invalid Date|18,?446,?744|4,?294,?967,?29\\d"
                "|(^|[\\s(])-\\d+( min|%| h|$)|\\(none\\)|std::|\\bqrc:|%1|%n"));
            QMap<QString, QString> now;
            std::function<void(QQuickItem *)> walk = [&](QQuickItem *it) {
                if (!it || !it->isVisible() || it->opacity() <= 0.01)
                    return;
                const auto *mo = it->metaObject();
                if (mo->indexOfProperty("label") >= 0 && mo->indexOfProperty("value") >= 0 && mo->indexOfProperty("sub") >= 0)
                    now.insert(QStringLiteral("card ") + it->property("label").toString(),
                               ((it->property("loading").toBool() ? QStringLiteral("—") : it->property("value").toString()) + QLatin1Char(' ') + it->property("unit").toString()
                                + QStringLiteral(" | ") + it->property("sub").toString()).simplified());
                if (it->inherits("QQuickText")) {
                    const QString s = it->property("text").toString();
                    if (garbage.match(s).hasMatch() && !bad->contains(s)) {
                        bad->insert(s);
                        check(false, qPrintable(QStringLiteral("proper value on screen: \"%1\"").arg(s.left(120))));
                    }
                    if (it->objectName() == QLatin1String("statusText"))
                        now.insert(QStringLiteral("status"), s);
                    else if (s.size() > 3)
                        now.insert(QStringLiteral("text ") + s, QString());
                }
                for (QQuickItem *c : it->childItems())
                    walk(c);
            };
            walk(win->contentItem());
            const QString page = m_mgr.wallet() ? m_mgr.wallet()->name() : QStringLiteral("-");
            for (auto it = now.cbegin(); it != now.cend(); ++it) {
                if (last->contains(it.key()) && last->value(it.key()) == it.value())
                    continue;
                qInfo("value: %6.1f [%s] %s%s%s", clock->elapsed() / 1000.0, qPrintable(page), qPrintable(it.key().left(150)),
                      it.value().isEmpty() ? "" : " = ", qPrintable(it.value()));
                last->insert(it.key(), it.value());
            }
            // Values that contradict each other.
            auto num = [&](const char *k) { return now.value(QLatin1String(k)).section(QLatin1Char(' '), 0, 0).remove(QLatin1Char(',')).toDouble(); };
            const double wh = num("card Wallet height"), nh = num("card Network height"), sync = num("card Sync");
            const char *wrong = wh > 0 && nh > 0 && wh > nh ? "wallet height is never above the network height"
                              : sync > 100 ? "sync is never above 100%"
                              : sync >= 100 && nh > 0 && wh + 2 < nh ? "100% only when the wallet has reached the network height" : nullptr;
            // Claims made before (or without) an answer from the node.
            const QString status = now.value(QStringLiteral("status"));
            auto *w = m_mgr.wallet();
            const bool synced = w && w->synchronized();
            if (wrong) {
            } else if (status.contains(QLatin1String("Syncing 100")) || status.contains(QLatin1String("Syncing —")) || status.endsWith(QLatin1String("/ 0"))) {
                wrong = "the status line never says syncing 100%, or of 0 blocks";
            } else if (w && now.value(QStringLiteral("card Sync")).startsWith(QLatin1String("offline"))
                       && (status.startsWith(QLatin1String("Finding")) || status.startsWith(QLatin1String("Connecting")))) {
                wrong = "not \"offline\" while still connecting";
            } else if (w && !w->stakesLoaded() && (now.value(QStringLiteral("card Staked")).startsWith(QLatin1Char('0')) || now.contains(QStringLiteral("text You are not staking to any master node.")))) {
                wrong = "no \"0 staked\" before the stakes were read";
            } else if (w && !w->balanceKnown() && now.value(QStringLiteral("card Balance")).startsWith(QLatin1Char('0'))) {
                wrong = "no \"0.00\" balance before anything was scanned";
            } else if (w && !synced && (now.contains(QStringLiteral("text No transactions yet")) || now.contains(QStringLiteral("text 0 records")) || now.contains(QStringLiteral("text 0 total")))) {
                wrong = "no \"none\" before the wallet has synced";
            } else if (wh == 1) {
                wrong = "block 1 (nothing scanned) is not shown as a height";
            }
            if (wrong && !bad->contains(QLatin1String(wrong))) {
                bad->insert(QLatin1String(wrong));
                qInfo("tour:   wallet %.0f network %.0f sync %.1f", wh, nh, sync);
                check(false, wrong);
            }
        });
        t->start(100);
        const QStringList pages{QStringLiteral("overview"), QStringLiteral("send"), QStringLiteral("receive"), QStringLiteral("history"),
                                QStringLiteral("staking"), QStringLiteral("bns"), QStringLiteral("tokens"), QStringLiteral("contacts"), QStringLiteral("tools"),
                                QStringLiteral("settings"), QStringLiteral("overview")};
        auto tourPages = [this, pages](int ms) {
            for (const QString &p : pages)
                step(ms, [this, p] { setProp("page", p); });
        };
        const int net = qEnvironmentVariableIntValue("BELDEX_GUI_TOUR_NET");
        step(1500, [this, dir, pw, net] { m_mgr.createWallet(dir, QStringLiteral("a"), pw, net); });
        step(3000, [this] {
            auto *w = m_mgr.wallet();
            if (!w)
                return;
            connect(w, &Wallet::secretsReady, this, [this](const QVariantMap &m) { m_seed = m.value("seed").toString(); }, Qt::SingleShotConnection);
            w->requestSecrets(QStringLiteral("violet-orbit-lantern-42"));
        });
        tourPages(900);
        step(2000, [this, dir, pw, net] {
            qInfo("value: ---- restore");
            m_mgr.restoreFromSeed(dir, QStringLiteral("b"), pw, m_seed, net, qEnvironmentVariableIntValue("BELDEX_GUI_TOUR_RESTORE_HEIGHT"), {});
        });
        step(9000, [] {});
        tourPages(900);
        step(6000, [this, dir, pw, net] {
            qInfo("value: ---- switch");
            m_mgr.switchWallet(m_mgr.walletPath(dir, QStringLiteral("a")), pw, net);
        });
        // A rescan starts over on screen at once, never shows the old height or "synced" again until it is true, and
        // another account's figures are its own even while the scan runs.
        if (qEnvironmentVariableIsSet("BELDEX_GUI_TOUR_RESCAN")) {
            auto early = std::make_shared<int>(0);
            auto before = std::make_shared<double>(0);
            step(7000, [this] { m_mgr.wallet()->addAccount(QStringLiteral("Second")); });
            step(4000, [this, early, before] {
                auto *w = m_mgr.wallet();
                check(w->synchronized() && w->accounts().size() == 2, "synced, with two accounts, before the rescan");
                *before = w->blockHeight();
                qInfo("value: ---- rescan");
                w->rescanBlockchainFrom(5400000);
                check(!w->synchronized() && w->syncProgress() <= 0, "a rescan starts from the beginning");
                connect(w, &Wallet::syncChanged, this, [w, early, before] {
                    if (w->blockHeight() < *before - 100 && w->synchronized())
                        ++*early;
                });
            });
            step(2500, [this, before] {
                auto *w = m_mgr.wallet();
                qInfo("tour:   rescan at %.0f of %.0f", w->blockHeight(), w->daemonHeight());
                check(w->blockHeight() < *before - 100, "the rescan's own height is shown, not the old one");
                w->setAccountIndex(1);
                const QVariantMap a = w->accounts().at(1).toMap();
                check(w->subaddresses().size() == 1 && w->subaddresses().first().toMap().value("address") == a.value("address")
                          && w->address() == a.value("address").toString() && w->balance() == a.value("balance").toString(),
                      "the new account's address and balance show at once");
            });
            step(100, [this] { setProp("page", QStringLiteral("receive")); m_mgr.wallet()->setAccountIndex(0); });
            step(3000, [this] { m_mgr.wallet()->addSubaddress(QStringLiteral("payer")); });
            step(5000, [this] {
                auto *w = m_mgr.wallet();
                QObject *receive = nullptr;
                std::function<void(QQuickItem *)> find = [&](QQuickItem *it) {
                    if (it->metaObject()->indexOfProperty("wanted") >= 0 && it->metaObject()->indexOfProperty("selected") >= 0)
                        receive = it;
                    for (QQuickItem *c : it->childItems())
                        find(c);
                };
                find(qobject_cast<QQuickWindow *>(m_engine.rootObjects().first())->contentItem());
                check(receive && w->subaddresses().size() >= 2, "a subaddress was added during the scan");
                if (!receive)
                    return;
                receive->setProperty("selected", 1);
                emit w->accountIndexChanged();   // what a new balance does
                check(receive->property("selected").toInt() == 1, "the shown address stays when a balance changes");
                w->setAccountIndex(1);
                check(receive->property("selected").toInt() == 0, "another account starts at its main address");
            });
            step(28000, [this, early] {
                auto *w = m_mgr.wallet();
                qInfo("tour:   rescan at %.0f of %.0f", w->blockHeight(), w->daemonHeight());
                check(*early == 0, "never \"synced\" while the rescan was running");
                check(w->blockHeight() > 5400000, "the rescan moves on");
                disconnect(w, &Wallet::syncChanged, this, nullptr);
                w->rescanBlockchainFrom(5400000);
            });
            step(400, [this] { m_mgr.closeWallet(); });
            step(6000, [this, dir, pw, net] { m_mgr.openWallet(m_mgr.walletPath(dir, QStringLiteral("a")), pw, net); });
            step(6000, [this, before] {
                auto *w = m_mgr.wallet();
                qInfo("tour:   reopened: height %.0f restore %.0f", w ? w->blockHeight() : -1, w ? w->restoreHeight() : -1);
                check(w && !w->synchronized() && !w->balanceKnown() && w->restoreHeight() == 5400000 && w->blockHeight() < *before - 100,
                      "a rescan cut short by closing goes on after reopening");
            });
        }
        // BELDEX_GUI_TOUR_BEHIND: a file; while it exists the test node says it is still syncing. A rescan asked for then must
        // wait, survive closing the app, and run once the node has caught up.
        if (const QString flag = qEnvironmentVariable("BELDEX_GUI_TOUR_BEHIND"); !flag.isEmpty()) {
            auto tip = std::make_shared<double>(0);
            auto setBehind = [flag](bool on) { QFile f(flag); on ? void(f.open(QIODevice::WriteOnly)) : void(f.remove()); };
            step(50000, [this, tip] {
                auto *w = m_mgr.wallet();
                *tip = w->blockHeight();
                check(w->synchronized(), "synced before the rescan");
                w->rescanBlockchainFrom(*tip + 5000000);
                check(w->synchronized() && w->restoreHeight() < *tip, "a rescan from a block beyond the chain is refused");
            });
            step(100, [setBehind] { setBehind(true); });
            step(33000, [this, tip] {   // core keeps the node's last height for 30 s
                auto *w = m_mgr.wallet();
                check(!w->synchronized() && w->connected(), "a node that is behind is not \"synced\"");
                w->rescanBlockchainFrom(*tip - 20000);
            });
            step(14000, [this] {
                check(!m_mgr.wallet()->synchronized(), "the rescan waits for the node");
                m_mgr.closeWallet();
            });
            step(3000, [setBehind] { setBehind(false); });
            step(500, [this, dir, pw, net] { m_mgr.openWallet(m_mgr.walletPath(dir, QStringLiteral("a")), pw, net); });
            step(200, [this, tip] {
                auto lowest = std::make_shared<double>(1e18);
                auto early = std::make_shared<bool>(false);
                auto hook = [this, lowest, early, tip](Wallet *w) {
                    connect(w, &Wallet::syncChanged, this, [w, lowest, early, tip] {
                        if (w->connected() && w->blockHeight() > 1)
                            *lowest = std::min(*lowest, w->blockHeight());
                        if (w->synchronized() && *lowest > *tip - 100)
                            *early = true;
                    });
                };
                if (m_mgr.wallet())
                    hook(m_mgr.wallet());
                else
                    connect(&m_mgr, &WalletManager::walletOpened, this, [this, hook] { hook(m_mgr.wallet()); }, Qt::SingleShotConnection);
                m_rescanLow = lowest;
                m_rescanEarly = early;
            });
            step(60000, [this, tip] {
                auto *w = m_mgr.wallet();
                qInfo("tour:   lowest %.0f, now %.0f, tip %.0f, restore %.0f", *m_rescanLow, w->blockHeight(), *tip, w->restoreHeight());
                check(*m_rescanLow < *tip - 100, "the rescan ran after reopening");
                check(!*m_rescanEarly, "not \"synced\" before the rescan ran");
                check(w->synchronized() && w->restoreHeight() == *tip - 20000, "it finished, and its starting block is kept");
                m_mgr.closeWallet();
            });
            step(3000, [this, dir, pw, net] { m_mgr.openWallet(m_mgr.walletPath(dir, QStringLiteral("a")), pw, net); });
            step(6000, [this, tip] {
                check(m_mgr.wallet() && m_mgr.wallet()->restoreHeight() == *tip - 20000, "the starting block outlives a finished rescan");
            });
        }
        // BELDEX_GUI_TOUR_NODE_PID: the node (or a relay to it) this wallet uses; it goes away while the wallet is synced.
        if (const int pid = qEnvironmentVariableIntValue("BELDEX_GUI_TOUR_NODE_PID"); pid > 1) {
            step(7000, [this, pid] {
                check(m_mgr.wallet() && m_mgr.wallet()->synchronized(), "synced before the node goes away");
                qInfo("value: ---- node gone");
#ifdef Q_OS_UNIX
                ::kill(pid, SIGKILL);
#endif
            });
            step(50000, [this] {
                auto *w = m_mgr.wallet();
                check(w && !w->connected() && !w->synchronized(), "a lost node is shown as disconnected");
                check(w && w->stakesLoaded() && w->bnsLoaded() && w->balanceKnown(), "what was known before stays");
            });
        }
        step(7000, [this] { qInfo("value: ---- close"); m_mgr.closeWallet(); });
        step(2500, [this] {
            qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            QCoreApplication::exit(m_failures ? 1 : 0);
        });
        next();
    }

    // BELDEX_GUI_TOUR=nodes (testnet; settings: testnetNode = a reachable testnet node, testnetNodeMode = hybrid):
    // Local + remote connects through the remote node at once and runs beldexd; Remote stops that beldexd;
    // Local + remote starts it again. BELDEX_GUI_TOUR_HOLD=1 leaves the app running at the end (to be killed).
    void startNodes()
    {
        const QString walletDir = tourWalletDir();
        auto *dm = DaemonManager::instance();
        auto app = [this](const char *fn, const QVariant &a = {}, const QVariant &b = {}) {
            QObject *o = m_engine.singletonInstance<QObject *>("BeldexGui", "App");
            if (!a.isValid())
                QMetaObject::invokeMethod(o, fn);
            else if (!b.isValid())
                QMetaObject::invokeMethod(o, fn, Q_ARG(QVariant, a));
            else
                QMetaObject::invokeMethod(o, fn, Q_ARG(QVariant, a), Q_ARG(QVariant, b));
        };
        step(500, [this, walletDir] { m_mgr.createWallet(walletDir, QStringLiteral("n"), QStringLiteral("pw"), 1); });
        step(1000, [] {});
        waitStep(90, "hybrid: wallet connected through the remote node", [this] {
            auto *w = m_mgr.wallet();
            return w && w->connectionStatus() == 1;
        });
        waitStep(30, "hybrid: the app runs beldexd", [dm] { return dm->ownsProcess(); });
        step(500, [this, dm] {
            qInfo("tour: daemon pid file %s", qPrintable(QFileInfo::exists(QStandardPaths::writableLocation(
                QStandardPaths::AppDataLocation) + QStringLiteral("/beldexd-testnet.pid")) ? "written" : "MISSING"));
            shot("nodes-hybrid");
        });
        step(500, [app] { app("setNodeModeFor", 1, QStringLiteral("remote")); app("connectWallet"); });
        waitStep(60, "remote: the app's beldexd is stopped", [dm] { return !dm->ownsProcess(); });
        waitStep(30, "remote: wallet still connected", [this] {
            auto *w = m_mgr.wallet();
            if (w)
                qInfo("tour:   conn=%d busy=%d '%s' daemon=%s", w->connectionStatus(), int(w->busy()), qPrintable(w->busyText()),
                      qPrintable(w->daemonAddress()));
            return w && w->connectionStatus() == 1;
        });
        step(500, [app] { app("setNodeModeFor", 1, QStringLiteral("hybrid")); app("connectWallet"); });
        waitStep(30, "hybrid again: beldexd started again", [dm] { return dm->ownsProcess(); });
        waitStep(40, "it answers", [dm] { return dm->running(); });
        // Off and straight on again, while the old process is still exiting: a new one must follow it.
        auto pid = std::make_shared<QByteArray>();
        auto readPid = [] {
            QFile f(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/beldexd-testnet.pid"));
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        step(500, [app, pid, readPid] {
            *pid = readPid();
            app("setNodeModeFor", 1, QStringLiteral("remote")); app("connectWallet");
            app("setNodeModeFor", 1, QStringLiteral("hybrid")); app("connectWallet");
        });
        waitStep(60, "off and on again: a new beldexd runs", [dm, pid, readPid] {
            const QByteArray now = readPid();
            return dm->running() && !now.isEmpty() && now != *pid;
        });
        step(1000, [this] {
            if (qEnvironmentVariableIsSet("BELDEX_GUI_TOUR_HOLD")) {
                qInfo("tour: holding (kill me)");
                m_hold = true;
                return;
            }
            qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            QCoreApplication::exit(m_failures ? 1 : 0);
        });
        next();
    }
    // A step that waits (polling every second, up to maxSec) for `done`, then records the check.
    void waitStep(int maxSec, const char *what, std::function<bool()> done)
    {
        step(0, [this, maxSec, what, done] {
            m_hold = true;
            auto *t = new QTimer(this);
            auto *n = new int(0);
            connect(t, &QTimer::timeout, this, [this, t, n, maxSec, what, done] {
                const bool ok = done();
                if (!ok && ++*n < maxSec)
                    return;
                t->deleteLater();
                delete n;
                if (!ok && qEnvironmentVariableIsSet("BELDEX_GUI_TOUR_ABORT_ON_STALL")) {
                    qWarning("tour: '%s' timed out; aborting for a backtrace", what);
                    std::abort();
                }
                check(ok, what);
                m_hold = false;
                next();
            });
            t->start(1000);
        });
    }

    // BELDEX_GUI_TOUR=ram BELDEX_GUI_TOUR_WALLET=<path> BELDEX_GUI_TOUR_PASSWORD=<pw> [BELDEX_GUI_TOUR_NET=n]: resident memory
    // with only the overview built, then after every page has been opened once (pages are built on first visit).
    void startRam()
    {
        const QString path = qEnvironmentVariable("BELDEX_GUI_TOUR_WALLET");
        const QString pw = qEnvironmentVariable("BELDEX_GUI_TOUR_PASSWORD");
        const int net = qEnvironmentVariableIntValue("BELDEX_GUI_TOUR_NET");
        auto rss = [] {
            QFile f(QStringLiteral("/proc/self/status"));
            if (!f.open(QIODevice::ReadOnly))
                return -1.0;
            for (const QByteArray &line : f.readAll().split('\n'))
                if (line.startsWith("VmRSS:"))
                    return line.mid(6).trimmed().split(' ').first().toDouble() / 1024.0;
            return -1.0;
        };
        step(300, [this, rss] { qInfo("tour: RSS before opening a wallet: %.1f MB", rss()); });
        step(300, [this, path, pw, net] { m_mgr.openWallet(path, pw, net); });
        step(12000, [this, rss] { qInfo("tour: RSS, wallet open, overview only: %.1f MB", rss()); });
        for (const char *p : {"send", "receive", "history", "staking", "bns", "tokens", "contacts", "settings", "overview"})
            step(1500, [this, p] { setProp("page", QString::fromLatin1(p)); });
        step(3000, [this, rss] { qInfo("tour: RSS after opening every page once: %.1f MB", rss()); m_mgr.closeWallet(); });
        step(3000, [this] { QCoreApplication::exit(0); });
        next();
    }

    // BELDEX_GUI_TOUR=recover (testnet, offline is fine): "forgot password" recovery over the old wallet from its
    // seed (old copy trashed), a failed restore (old wallet put back), a restore with another wallet's seed (old
    // files kept), then deleting a wallet. Set XDG_DATA_HOME to keep the trashed test files out of your own trash.
    void startRecover()
    {
        const QString dir = tourWalletDir();
        const QString pw1 = QStringLiteral("violet-orbit-lantern-42"), pw2 = QStringLiteral("amber-quiet-harbor-77");
        struct State { QString path, addr, seed, viewKey, otherSeed, notice, tone; QByteArray addrFile; int errors = 0; };
        auto st = std::make_shared<State>();
        connect(&m_mgr, &WalletManager::walletNotice, this, [st](const QString &m, const QString &t) { st->notice = m; st->tone = t; });
        connect(&m_mgr, &WalletManager::walletError, this, [st](const QString &) { ++st->errors; });
        auto closed = [this] { return !m_mgr.wallet() && !m_mgr.closing() && !m_mgr.busy(); };
        auto forgotten = [st] {
            const QFileInfo fi(st->path);
            return fi.absoluteDir().entryList({fi.fileName() + QStringLiteral("*.forgotten-*")}, QDir::Files).size();
        };
        // Another wallet, for its seed.
        step(300, [this, dir, pw1] { m_mgr.createWallet(dir, QStringLiteral("other"), pw1, 1); });
        waitStep(30, "other wallet created", [this] { return m_mgr.wallet() != nullptr; });
        // The seed is read the way the app reads it (requestSecrets, off the GUI thread). Core reads keys under its
        // refresh lock, so on a new wallet this waits for the first scan, which (with patch 0009) waits for the
        // decoy-distribution download: up to a minute or two without the disk cache. secrets() would freeze the GUI.
        step(300, [this, st, pw1] {
            auto *w = m_mgr.wallet();
            connect(w, &Wallet::secretsReady, this, [st](const QVariantMap &m) { st->otherSeed = m.value("seed").toString(); },
                    Qt::SingleShotConnection);
            w->requestSecrets(pw1);
        });
        waitStep(180, "other wallet's seed read", [st] { return st->otherSeed.split(' ').size() == 25; });
        step(100, [this] { setProp("wizardHold", false); m_mgr.closeWallet(); });
        waitStep(20, "other wallet closed", closed);
        step(300, [this, dir, pw1] { m_mgr.createWallet(dir, QStringLiteral("rtest"), pw1, 1); });
        waitStep(30, "wallet created", [this] { return m_mgr.wallet() != nullptr; });
        // Switching with the real engine: a wrong password leaves this wallet open; the right one switches, and back.
        step(300, [this, dir] {
            m_switchFailed = false;
            connect(&m_mgr, &WalletManager::switchFailed, this, [this] { m_switchFailed = true; }, Qt::SingleShotConnection);
            m_mgr.switchWallet(m_mgr.walletPath(dir, QStringLiteral("other")), QStringLiteral("not-the-password"), 1);
        });
        waitStep(20, "switch with a wrong password is refused", [this] { return m_switchFailed; });
        step(300, [this, dir, pw1] {
            check(m_mgr.wallet() && m_mgr.wallet()->name() == QLatin1String("rtest"), "the current wallet stayed open");
            m_mgr.switchWallet(m_mgr.walletPath(dir, QStringLiteral("other")), pw1, 1);
        });
        waitStep(60, "switched to the other wallet", [this] { return m_mgr.wallet() && m_mgr.wallet()->name() == QLatin1String("other"); });
        step(300, [this, dir, pw1] { m_mgr.switchWallet(m_mgr.walletPath(dir, QStringLiteral("rtest")), pw1, 1); });
        waitStep(60, "switched back", [this] { return m_mgr.wallet() && m_mgr.wallet()->name() == QLatin1String("rtest") && m_mgr.switchingTo().isEmpty(); });
        step(300, [this, st, pw1] {
            auto *w = m_mgr.wallet();
            st->path = w->path();
            st->addr = w->primaryAddress();
            connect(w, &Wallet::secretsReady, this, [st](const QVariantMap &m) {
                        st->seed = m.value("seed").toString();
                        st->viewKey = m.value("secretViewKey").toString();
                    },
                    Qt::SingleShotConnection);
            w->requestSecrets(pw1);
        });
        waitStep(180, "seed read", [st] { return st->seed.split(' ').size() == 25; });
        step(100, [this] { setProp("wizardHold", false); m_mgr.closeWallet(); });
        waitStep(20, "wallet closed", closed);
        // Screens: the list with Delete, the "Forgot password" dialog, restore in recovery mode, the delete dialog.
        auto wizCall = [this](const char *obj, const char *method, const QVariant &a, const QVariant &b = {}) {
            if (m_engine.rootObjects().isEmpty())
                return;
            QObject *o = m_engine.rootObjects().first()->findChild<QObject *>(QString::fromLatin1(obj));
            if (!o)
                return;
            if (b.isValid())
                QMetaObject::invokeMethod(o, method, Q_ARG(QVariant, a), Q_ARG(QVariant, b));
            else
                QMetaObject::invokeMethod(o, method, Q_ARG(QVariant, a));
        };
        step(300, [this] {
            if (auto *wiz = m_engine.rootObjects().first()->findChild<QObject *>(QStringLiteral("wizard")))
                QMetaObject::invokeMethod(wiz, "refreshWallets");
        });
        step(800, [this] { shot("recover-01-list"); });
        step(100, [wizCall, st] { wizCall("recoverDialog", "openFor", st->path); });
        step(800, [this] { shot("recover-02-forgot-dialog"); });
        step(100, [this, wizCall, st] {
            if (auto *d = m_engine.rootObjects().first()->findChild<QObject *>(QStringLiteral("recoverDialog")))
                QMetaObject::invokeMethod(d, "close");
            wizCall("wizard", "startRecovery", st->path, QStringLiteral("restoreSeed"));
        });
        step(800, [this] { shot("recover-03-restore-seed"); });
        step(100, [wizCall, st] { wizCall("wizard", "startRecovery", st->path, QStringLiteral("restoreKeys")); });
        step(800, [this] { shot("recover-04-restore-keys"); setWizardStep("home"); });
        step(100, [wizCall, st] { wizCall("deleteDialog", "openFor", st->path); });
        step(800, [this] { shot("recover-05-delete"); });
        step(100, [this] {
            if (auto *d = m_engine.rootObjects().first()->findChild<QObject *>(QStringLiteral("deleteDialog")))
                QMetaObject::invokeMethod(d, "close");
        });
        step(300, [this, st] {
            const QVariantMap t = m_mgr.recoveryTarget(st->path);
            check(t.value("inPlace").toBool() && t.value("name") == QStringLiteral("rtest") && t.value("address") == st->addr,
                  "recovery target: in place, same name, address from .address.txt");
        });

        // 1. Forgot the password: restore from the seed over the old wallet.
        step(300, [this, st, dir, pw2] {
            const QString e = m_mgr.setAsideWallet(st->path);
            check(e.isEmpty() && !QFileInfo::exists(st->path + QStringLiteral(".keys")), "old wallet moved aside");
            m_mgr.restoreFromSeed(dir, QStringLiteral("rtest"), pw2, st->seed, 1, 0, {});
        });
        waitStep(40, "recovered wallet opens", [this] { return m_mgr.wallet() != nullptr; });
        step(500, [this, st, forgotten] {
            check(m_mgr.wallet()->path() == st->path && m_mgr.wallet()->primaryAddress() == st->addr, "same path, same address");
            check(st->tone == QStringLiteral("ok"), qPrintable(QStringLiteral("notice: ") + st->notice));
            check(forgotten() == 0, "old copy moved to the trash");
            m_mgr.closeWallet();
        });
        waitStep(20, "recovered wallet closed", closed);
        step(300, [this, st, pw1, pw2] {
            check(m_mgr.verifyWalletPassword(st->path, pw2), "new password opens it");
            check(!m_mgr.verifyWalletPassword(st->path, pw1), "forgotten password no longer does");
        });

        // 2. A restore that fails puts the old wallet back.
        step(300, [this, st, dir, pw1] {
            check(m_mgr.setAsideWallet(st->path).isEmpty(), "set aside again");
            m_mgr.restoreFromSeed(dir, QStringLiteral("rtest"), pw1,
                                  QStringLiteral("these are not twenty five valid seed words at all so it fails ok ok ok ok ok ok ok ok ok"), 1, 0, {});
        });
        waitStep(40, "bad seed is refused", [st, this] { return st->errors > 0 && !m_mgr.busy(); });
        step(300, [this, st, pw2, forgotten] {
            check(!m_mgr.wallet(), "no wallet opened");
            check(m_mgr.verifyWalletPassword(st->path, pw2) && forgotten() == 0, "old wallet put back intact");
        });

        // 2b. Only the view key: the address matches, but the new wallet can't spend, so the old files must stay. Deleting
        // the view-only wallet then leaves just the set-aside files, and listing the wallets gives them their name back
        // (the same thing rescues a recovery cut off by a crash).
        auto backAgain = [this, st, dir, pw2, forgotten](const char *what) {
            check(m_mgr.deleteWallet(st->path, false).isEmpty(), "the stand-in wallet is deleted");
            m_mgr.knownWallets(dir, {});
            check(m_mgr.verifyWalletPassword(st->path, pw2) && forgotten() == 0, what);
        };
        step(300, [this, st, dir, pw1] {
            st->tone.clear();
            check(m_mgr.setAsideWallet(st->path).isEmpty(), "set aside for a view-only restore");
            m_mgr.restoreFromKeys(dir, QStringLiteral("rtest"), pw1, 1, 0, st->addr, st->viewKey, QString());
        });
        waitStep(40, "view-only wallet opens", [this] { return m_mgr.wallet() != nullptr; });
        step(500, [this, st, forgotten] {
            check(m_mgr.wallet()->watchOnly() && m_mgr.wallet()->primaryAddress() == st->addr, "it is view-only, same address");
            check(st->tone == QStringLiteral("info") && forgotten() >= 2, "the full wallet's files are kept, and the user is told");
            m_mgr.closeWallet();
        });
        waitStep(20, "view-only wallet closed", closed);
        step(300, [backAgain] { backAgain("the full wallet is back under its name"); });
        // 2c. No .address.txt: nothing to compare with, so a wrong seed must not send the old wallet to the trash.
        step(300, [this, st, dir, pw1] {
            QFile a(st->path + QStringLiteral(".address.txt"));
            if (a.open(QIODevice::ReadOnly))
                st->addrFile = a.readAll();
            a.close();
            a.remove();
            st->tone.clear();
            check(m_mgr.setAsideWallet(st->path).isEmpty(), "set aside without an address file");
            m_mgr.restoreFromSeed(dir, QStringLiteral("rtest"), pw1, st->otherSeed, 1, 0, {});
        });
        waitStep(40, "another wallet opens", [this] { return m_mgr.wallet() != nullptr; });
        step(500, [this, st, forgotten] {
            check(st->tone == QStringLiteral("info") && forgotten() >= 1, "unknown address: old files kept, user told");
            m_mgr.closeWallet();
        });
        waitStep(20, "other wallet closed again", closed);
        step(300, [backAgain, st] {
            backAgain("the old wallet is back");
            QFile a(st->path + QStringLiteral(".address.txt"));
            if (a.open(QIODevice::WriteOnly))
                a.write(st->addrFile);
        });

        // 3. Another wallet's seed: it opens, but the old files are kept.
        step(300, [this, st, dir, pw1] {
            st->tone.clear();
            check(m_mgr.setAsideWallet(st->path).isEmpty(), "set aside for the wrong seed");
            m_mgr.restoreFromSeed(dir, QStringLiteral("rtest"), pw1, st->otherSeed, 1, 0, {});
        });
        waitStep(40, "wrong-seed wallet opens", [this] { return m_mgr.wallet() != nullptr; });
        step(500, [this, st, forgotten] {
            check(st->tone == QStringLiteral("error"), qPrintable(QStringLiteral("warned: ") + st->notice));
            check(forgotten() >= 2, "old wallet's files kept");
        });

        // 4. Delete.
        step(300, [this, st] {
            check(!m_mgr.deleteWallet(st->path, false).isEmpty(), "open wallet cannot be deleted");
            m_mgr.closeWallet();
            check(!m_mgr.deleteWallet(st->path, false).isEmpty(), "closing wallet cannot be deleted yet");
        });
        waitStep(20, "closed before delete", closed);
        step(300, [this, st, dir, forgotten] {
            const QString e = m_mgr.deleteWallet(st->path, false);
            check(e.isEmpty(), qPrintable(QStringLiteral("deleted to trash ") + e));
            check(!QFileInfo::exists(st->path + QStringLiteral(".keys")) && !QFileInfo::exists(st->path), "wallet files gone");
            check(forgotten() >= 2, "set-aside files of the other wallet left alone");
            const QString other = m_mgr.walletPath(dir, QStringLiteral("other"));
            const QString e2 = m_mgr.deleteWallet(other, true);
            check(e2.isEmpty() && !QFileInfo::exists(QFileInfo(other).absolutePath()), "permanent delete removes the empty folder");
            check(!m_mgr.deleteWallet(other, false).isEmpty(), "deleting a missing wallet reports it");
        });
        step(300, [this] { QCoreApplication::exit(m_failures ? 1 : 0); });
        next();
    }

    // BELDEX_GUI_TOUR=security: password policy, the "set a password" requirement for a wallet without one, private
    // wallet files, the lock screen (wrong and right password), quick unlock's keyring round trip, and screenshots.
    void startSecurity()
    {
        auto *sec = Security::instance();
        const QString walletDir = tourWalletDir();
        const QString good = QStringLiteral("violet-orbit-lantern-42");
        // Policy: what is refused and what is accepted.
        step(300, [this, sec] {
            auto ok = [sec](const char *p) { return sec->passwordStrength(QString::fromUtf8(p)).value("acceptable").toBool(); };
            check(!ok(""), "policy: empty password refused");
            check(!ok("abc12"), "policy: 5 characters refused");
            check(!ok("password123"), "policy: common password refused");
            check(!ok("12345678"), "policy: digits run refused");
            check(!ok("aaaaaaaaaaaaaaaa"), "policy: repeated character refused");
            check(!ok("qwertyuiop"), "policy: keyboard row refused");
            check(ok("violet-orbit-lantern-42"), "policy: four-word passphrase accepted");
            check(ok("Tr0ub4dor&3x!"), "policy: mixed 13 characters accepted");
        });
        // A wallet without a password, as older versions allowed: it must be asked for one.
        auto missing = std::make_shared<bool>(false);
        connect(sec, &Security::passwordMissing, this, [missing] { *missing = true; });
        step(300, [this, walletDir] { m_mgr.createWallet(walletDir, QStringLiteral("nopw"), QString(), 1); });
        step(3000, [this, missing, walletDir] {
            check(m_mgr.wallet() != nullptr, "wallet without password opened");
            check(*missing, "missing password detected after opening");
            setProp("wizardHold", false);
            Q_UNUSED(walletDir);
            const QString path = m_mgr.wallet() ? m_mgr.wallet()->path() : QString();
            const auto groupOther = QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup
                                    | QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther;
            const QFileInfo keys(path + QStringLiteral(".keys")), cache(path), folder(QFileInfo(path).absolutePath());
            check(keys.isFile() && !(keys.permissions() & groupOther), "keys file is private to this user (0600)");
            check(cache.isFile() && !(cache.permissions() & groupOther), "wallet file is private to this user (0600)");
            check(folder.isDir() && !(folder.permissions() & groupOther), "wallet folder is private to this user (0700)");
        });
        step(800, [this] { shot("security-set-password-required"); });
        step(300, [this, good] {
            auto *w = m_mgr.wallet();
            auto conn = std::make_shared<QMetaObject::Connection>();
            *conn = connect(w, &Wallet::passwordChangeDone, this, [this, conn](bool ok) {
                disconnect(*conn);
                check(ok, "password set on the wallet that had none");
            });
            w->requestChangePassword(QString(), good);
        });
        step(2500, [this, good] {
            const QString path = m_mgr.wallet()->path();
            check(!m_mgr.verifyWalletPassword(path, QString()), "empty password no longer opens it");
            check(m_mgr.verifyWalletPassword(path, good), "new password opens it");
        });
        // Lock screen.
        auto failed = std::make_shared<int>(0);
        connect(sec, &Security::unlockFailed, this, [failed](const QString &) { ++*failed; });
        step(300, [this, sec] { setProp("page", "overview"); sec->lock(); });
        step(800, [this, sec] { check(sec->locked(), "Lock now locks"); shot("security-locked"); sec->unlockWithPassword(QStringLiteral("wrong-password")); });
        step(2500, [this, sec, failed, good] {
            check(*failed == 1 && sec->locked(), "wrong password keeps it locked");
            sec->unlockWithPassword(good);
        });
        step(2500, [this, sec] { check(!sec->locked(), "right password unlocks"); setProp("page", "settings"); });
        step(1200, [this] { shot("security-settings"); });
        // Quick unlock: the password goes into the system keyring and comes out again (the fingerprint itself needs a
        // finger, so it is not part of the tour).
        step(300, [this, sec, good] {
            if (!sec->biometricAvailable()) {
                qInfo("tour: quick unlock not available here (no reader with an enrolled finger, or no keyring); skipped");
                return;
            }
            const QString path = m_mgr.wallet()->path();
            auto conn = std::make_shared<QMetaObject::Connection>();
            *conn = connect(sec, &Security::quickUnlockChanged, this, [this, conn, sec, path](const QString &p, bool on, const QString &msg) {
                disconnect(*conn);
                check(p == path && on && msg.isEmpty(), "quick unlock turned on (password stored in the keyring)");
                check(sec->quickUnlockEnabled(path), "quick unlock reported on");
                auto c2 = std::make_shared<QMetaObject::Connection>();
                *c2 = connect(sec, &Security::quickUnlockChanged, this, [this, c2, sec, path](const QString &, bool on2, const QString &) {
                    disconnect(*c2);
                    check(!on2 && !sec->quickUnlockEnabled(path), "quick unlock turned off (removed from the keyring)");
                });
                sec->disableQuickUnlock(path);
            });
            sec->enableQuickUnlock(path, good);
        });
        step(4000, [this] { m_mgr.closeWallet(); });
        step(2500, [this] { setWizardStep("create"); });
        step(800, [this] { shot("security-create-wallet"); });
        step(500, [this] {
            qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            QCoreApplication::exit(m_failures ? 1 : 0);
        });
        next();
    }

    // BELDEX_GUI_TOUR=finger (needs a reader with an enrolled finger, real or stand-in, and a keyring): opening with the
    // password sets the fingerprint up by default; after that it opens and unlocks the wallet; saying no is remembered.
    void startFinger()
    {
        const QString dir = tourWalletDir();
        const QString pw = QStringLiteral("violet-orbit-lantern-42");
        const QString path = m_mgr.walletPath(dir, QStringLiteral("f"));
        auto *sec = Security::instance();
        auto openDialog = [this, path] { jsWizard(QStringLiteral("openPath = '%1'").arg(path)); openNamed("openDialog"); };
        step(1500, [this, dir, pw] { m_mgr.createWallet(dir, QStringLiteral("f"), pw, 0); });
        step(2500, [this] { m_mgr.closeWallet(); });
        step(2500, [this, sec, path, openDialog] {
            check(sec->biometricAvailable(), "a reader and a keyring are there");
            check(!sec->quickUnlockEnabled(path) && !sec->quickUnlockDeclined(path), "nothing set up yet");
            openDialog();
        });
        step(900, [this, pw] { shot("finger-1-offer"); callNamed("openDialog", "openWith", pw); });
        step(4000, [this, sec, path] {
            check(m_mgr.walletOpen() && sec->quickUnlockEnabled(path), "opening with the password set the fingerprint up");
            shot("finger-2-told");
            m_mgr.closeWallet();
        });
        step(2500, [openDialog] { openDialog(); });
        step(900, [this] { shot("finger-3-waiting"); });
        step(4000, [this, sec] {
            check(m_mgr.walletOpen(), "the fingerprint alone opened the wallet");
            sec->lock();
        });
        step(4000, [this, sec] {
            check(!sec->locked(), "and unlocked the lock screen");
            sec->lock();
        });
        // Cut short, asked for again at once, cut short: the reader must be free afterwards.
        step(350, [sec, pw] { sec->cancelBiometric(); sec->unlockWithBiometric(); });
        step(700, [this, sec] {
            check(sec->locked(), "a touch that ends a cancelled check does not confirm the next one");
            sec->cancelBiometric();
            sec->unlockWithBiometric();
            sec->cancelBiometric();
        });
        step(100, [sec] { sec->unlockWithBiometric(); });
        step(5000, [this, sec] { check(!sec->locked(), "the reader still works after checks were cut short"); });
        step(100, [sec, path] { sec->disableQuickUnlock(path); });
        step(1500, [this, sec, path] {
            check(!sec->quickUnlockEnabled(path) && sec->quickUnlockDeclined(path), "turning it off is remembered");
            m_mgr.closeWallet();
        });
        step(2500, [openDialog] { openDialog(); });
        step(900, [this, pw] { shot("finger-4-declined"); callNamed("openDialog", "openWith", pw); });
        step(4000, [this, sec, path] {
            check(m_mgr.walletOpen() && !sec->quickUnlockEnabled(path), "and it is not set up again behind the user's back");
            m_mgr.closeWallet();
        });
        step(1500, [this] {
            qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            QCoreApplication::exit(m_failures ? 1 : 0);
        });
        next();
    }

    // One Tools operation, and what it answered.
    void tool(int ms, const char *op, std::function<QVariantMap()> args, std::function<void(const QVariantMap &)> then)
    {
        step(200, [this, op, args, then] {
            auto got = std::make_shared<bool>(false);
            m_toolGot = got;
            const QString name = QString::fromLatin1(op);
            auto conn = std::make_shared<QMetaObject::Connection>();
            *conn = connect(m_mgr.wallet(), &Wallet::toolDone, this, [conn, got, name, then](const QString &o, const QVariantMap &r) {
                if (o != name)
                    return;
                disconnect(*conn);
                *got = true;
                qInfo("tour:   %s -> %s", qPrintable(o), qPrintable(r.value("error").toString().left(150)));
                then(r);
            });
            m_mgr.wallet()->runTool(name, args());
        });
        auto took = std::make_shared<QElapsedTimer>();
        step(0, [took] { took->start(); });
        waitFor(100, qMax(30, ms / 1000), [this] { return *m_toolGot; });
        step(0, [this, op, took] {
            if (took->elapsed() > 1000)
                qInfo("tour:   %s took %lld ms", op, static_cast<long long>(took->elapsed()));
            check(*m_toolGot, op);
        });
    }

    // BELDEX_GUI_TOUR=cli (real build, testnet; BELDEX_GUI_TOUR_NODE, BELDEX_GUI_TOUR_SEED_A: a funded wallet on a private chain that
    // is being mined, BELDEX_GUI_TOUR_REG: a file with its node's registration command for that wallet). The Tools page's work
    // and registering a master node, with real transactions, and a view-only wallet with offline signing.
    void startCli()
    {
        const QString dir = tourWalletDir(), pw = QStringLiteral("violet-orbit-lantern-42");
        setAppSetting("testnetNodeMode", QStringLiteral("remote"));
        setAppSetting("testnetNode", qEnvironmentVariable("BELDEX_GUI_TOUR_NODE"));
        setAppSetting("nodeTrusted", true);
        // Change is locked for 10 blocks: wait (up to 3 minutes) until most of the coins can be spent again.
        auto unlocked = [this] {
            for (int i = 0; i < 60; ++i)
                step(3000, [this] {
                    if (m_mgr.wallet() && m_mgr.wallet()->unlockedBalance().size() > 8)
                        while (m_i < m_steps.size() && m_steps[m_i].first == 3000)
                            ++m_i;
                });
        };
        auto st = std::make_shared<QVariantMap>();
        auto w = [this] { return m_mgr.wallet(); };
        auto pay = [this, w](std::function<void()> start, std::function<void(PendingTransaction *)> look) {
            step(300, [this, w, start, look] {
                m_tx = nullptr;
                disconnect(m_payConn);   // one that was refused never came
                disconnect(m_errConn);
                m_payConn = connect(w(), &Wallet::transactionCreated, this, [this, look](PendingTransaction *tx) { m_tx = tx; look(tx); }, Qt::SingleShotConnection);
                m_errConn = connect(w(), &Wallet::error, this, [](const QString &e) { qInfo("tour:   wallet: %s", qPrintable(e.left(200))); });
                start();
            });
        };
        auto send = [this, w, st] {
            step(6000, [this, w, st] {
                connect(w(), &Wallet::transactionCommitted, this, [this, st](bool ok, const QString &m, const QStringList &ids) {
                    check(ok, qPrintable(QStringLiteral("sent: ") + m.left(90)));
                    (*st)["txid"] = ids.value(0);
                }, Qt::SingleShotConnection);
                Security::instance()->approveWithPassword(QStringLiteral("violet-orbit-lantern-42"));
            });
            step(2500, [this, w] { if (m_tx) w()->commitTransaction(m_tx); });
        };
        step(1500, [this, dir, pw] { m_mgr.restoreFromSeed(dir, QStringLiteral("full"), pw, qEnvironmentVariable("BELDEX_GUI_TOUR_SEED_A"), 1, 0, {}); });
        step(12000, [this, w] {
            check(w() && w()->synchronized() && w()->unlockedBalance() != QLatin1String("0.00"), "synced, with coins");
            qInfo("tour:   unlocked %s", qPrintable(w()->unlockedBalance()));
        });
        // --- a master node of our own
        step(100, [this, w, st] {
            QFile f(qEnvironmentVariable("BELDEX_GUI_TOUR_REG"));
            check(f.open(QIODevice::ReadOnly), "registration command file");
            const QString cmd = QString::fromUtf8(f.readAll());
            const QVariantMap r = w()->parseRegistration(QStringLiteral("Run this command in the operator wallet:\n\n") + cmd + QStringLiteral("\n\nThis registration expires soon."));
            qInfo("tour:   %s", qPrintable(QString::fromUtf8(QJsonDocument::fromVariant(r).toJson(QJsonDocument::Compact)).left(500)));
            // (A private chain is shorter than 56,500 blocks: a full stake is then shown as 100,000 BDX, core's rule.)
            check(!r.contains("error") && r.value("stake").toString().endsWith(QLatin1String("0,000.00")) && r.value("open").toString().isEmpty(), "the node's own output is understood");
            check(w()->parseRegistration(cmd.left(cmd.size() - 40)).contains("error"), "a cut-off command is refused");
            QString forged = cmd.simplified();
            forged[forged.size() - 1] = forged.back() == QLatin1Char('0') ? QLatin1Char('1') : QLatin1Char('0');
            (*st)["cmd"] = cmd;
            (*st)["forged"] = forged;
        });
        pay([w, st] { w()->registerMasterNode(st->value("forged").toString()); }, [this](PendingTransaction *) { check(false, "a forged signature is refused"); });
        step(5000, [this] { check(!m_tx, "a changed signature prepares nothing"); });
        pay([w, st] { w()->registerMasterNode(st->value("cmd").toString()); }, [this](PendingTransaction *tx) {
            qInfo("tour:   %s %s fee %s", qPrintable(tx->kind()), qPrintable(tx->amount()), qPrintable(tx->fee()));
            check(tx->kind() == QLatin1String("register") && tx->amount() == QLatin1String("10,000.00"), "registration prepared: 10,000 BDX");
        });
        send();
        step(80000, [this, w] {
            const QVariantMap s = w()->stakes().value(0).toMap();
            check(w()->stakes().size() == 1 && s.value("amount") == QLatin1String("10,000.00") && s.value("state") == QLatin1String("active"), "the node is registered and shows as our stake");
        });
        unlocked();
        // --- pay a new subaddress, slow fee, and prove it
        step(100, [w] { w()->addSubaddress(QStringLiteral("proofs")); });
        step(2500, [st, w] { (*st)["to"] = w()->subaddresses().value(1).toMap().value("address"); });
        pay([w, st] { w()->createTransaction({QVariantMap{{"address", st->value("to")}, {"amount", "12.5"}}}, true); }, [st](PendingTransaction *tx) { (*st)["flash"] = tx->fee(); });
        step(5000, [this, w] { closeNamed("confirmDialog"); });
        pay([w, st] { w()->createTransaction({QVariantMap{{"address", st->value("to")}, {"amount", "12.5"}}}, false); }, [this, st](PendingTransaction *tx) {
            const double slow = tx->fee().toDouble(), flash = st->value("flash").toString().toDouble();
            qInfo("tour:   fee %f, flash %f", slow, flash);
            check(slow > 0 && flash > 2.5 * slow && flash < 3.5 * slow, "a normal payment costs a third of a flash one");
        });
        send();
        step(5000, [] {});
        unlocked();
        step(4000, [] {});
        tool(9000, "txProof", [st] { return QVariantMap{{"txid", st->value("txid")}, {"address", st->value("to")}, {"message", "for the shop"}}; }, [this, st](const QVariantMap &r) { check(r.value("proof").toString().size() > 80, "payment proof made"); (*st)["p1"] = r.value("proof"); });
        tool(9000, "checkTxProof", [st] { return QVariantMap{{"txid", st->value("txid")}, {"address", st->value("to")}, {"message", "for the shop"}, {"proof", st->value("p1")}}; }, [this](const QVariantMap &r) { qInfo("tour:   received %s", qPrintable(r.value("received").toString())); check(r.value("good").toBool() && r.value("received").toString() == QLatin1String("12.50"), "payment proof holds: 12.50 BDX"); });
        tool(9000, "checkTxProof", [st] { return QVariantMap{{"txid", st->value("txid")}, {"address", st->value("to")}, {"message", "for another shop"}, {"proof", st->value("p1")}}; }, [this](const QVariantMap &r) { check(!r.value("good").toBool(), "and not with another message"); });
        tool(9000, "spendProof", [st] { return QVariantMap{{"txid", st->value("txid")}, {"message", "m"}, {"password", "wrong-password"}}; }, [this](const QVariantMap &r) { check(r.contains("error"), "a sender proof needs the right password"); });
        tool(9000, "spendProof", [st, pw] { return QVariantMap{{"txid", st->value("txid")}, {"message", "m"}, {"password", pw}}; }, [this, st](const QVariantMap &r) { check(!r.contains("error"), "sender proof made"); (*st)["p2"] = r.value("proof"); });
        tool(9000, "checkSpendProof", [st] { return QVariantMap{{"txid", st->value("txid")}, {"message", "m"}, {"proof", st->value("p2")}}; }, [this](const QVariantMap &r) { check(r.value("good").toBool(), "sender proof holds"); });
        tool(9000, "reserveProof", [pw] { return QVariantMap{{"amount", "100"}, {"account", 0}, {"message", "r"}, {"password", pw}}; }, [this, st](const QVariantMap &r) { check(!r.contains("error"), "balance proof made"); (*st)["p3"] = r.value("proof"); });
        tool(9000, "checkReserveProof", [st, w] { return QVariantMap{{"address", w()->primaryAddress()}, {"message", "r"}, {"proof", st->value("p3")}}; }, [this](const QVariantMap &r) { qInfo("tour:   total %s spent %s", qPrintable(r.value("total").toString()), qPrintable(r.value("spent").toString())); check(r.value("good").toBool(), "balance proof holds"); });
        // --- coins
        tool(9000, "coins", [] { return QVariantMap{}; }, [this, st](const QVariantMap &r) {
            const QVariantList l = r.value("coins").toList();
            for (const QVariant &v : l) {
                const QVariantMap c = v.toMap();
                qInfo("tour:   coin %s #%d/%d %s", qPrintable(c.value("amount").toString()), c.value("account").toInt(), c.value("index").toInt(), c.value("unlocked").toBool() ? "ready" : "locked");
                if (c.value("amount") == QLatin1String("12.50"))
                    (*st)["coin"] = c;
            }
            check(st->contains("coin"), "the 12.50 BDX coin is listed");
        });
        auto ki = [st] { return st->value("coin").toMap().value("keyImage"); };
        tool(9000, "freeze", [ki] { return QVariantMap{{"keyImage", ki()}, {"on", true}}; }, [this](const QVariantMap &r) { check(!r.contains("error"), "frozen"); });
        pay([w, ki] { w()->toolTransaction(QStringLiteral("sweepCoin"), {{"keyImage", ki()}}, false); }, [this](PendingTransaction *) { check(false, "a frozen coin can't be sent"); });
        step(4000, [this] { check(!m_tx, "a frozen coin is not spent"); });
        tool(9000, "freeze", [ki] { return QVariantMap{{"keyImage", ki()}, {"on", false}}; }, [this](const QVariantMap &r) { check(!r.contains("error"), "unfrozen"); });
        pay([w, ki] { w()->toolTransaction(QStringLiteral("sweepCoin"), {{"keyImage", ki()}}, false); }, [this](PendingTransaction *tx) { check(tx->amount().startsWith(QLatin1String("12.4")), "that coin alone is sent"); });
        step(5000, [this, w] { check(m_tx, "single coin prepared"); closeNamed("confirmDialog"); });
        pay([w] { w()->toolTransaction(QStringLiteral("sweepBelow"), {{"amount", "13"}}, false); }, [](PendingTransaction *tx) { qInfo("tour:   below 13: %s", qPrintable(tx->amount())); });
        step(6000, [this, w] { check(m_tx, "small coins prepared"); closeNamed("confirmDialog"); });
        // --- addresses, signing, seed
        tool(9000, "integrated", [] { return QVariantMap{{"paymentId", "0123456789abcdef"}}; }, [this](const QVariantMap &r) { check(m_mgr.addressValid(r.value("address").toString(), 1), "integrated address"); });
        tool(9000, "signAs", [pw] { return QVariantMap{{"message", "hello"}, {"account", 0}, {"index", 1}, {"password", pw}}; }, [this, st, w](const QVariantMap &r) {
            check(w()->verifyMessage(QStringLiteral("hello"), st->value("to").toString(), r.value("signature").toString()), "signed as subaddress 1");
        });
        tool(9000, "encryptedSeed", [pw] { return QVariantMap{{"passphrase", "extra"}, {"password", pw}}; }, [this, st](const QVariantMap &r) { check(r.value("seed").toString().split(QLatin1Char(' ')).size() == 25, "encrypted seed"); (*st)["eseed"] = r.value("seed"); });
        tool(9000, "bnsLookup", [] { return QVariantMap{{"name", "nobody-has-this.bdx"}}; }, [this](const QVariantMap &r) { check(r.contains("found") && !r.value("found").toBool(), "an unregistered name"); });
        tool(9000, "ring", [st] { return QVariantMap{{"txid", st->value("txid")}}; }, [](const QVariantMap &r) { qInfo("tour:   rings %d", int(r.value("rings").toList().size())); });
        // --- a view-only copy, key images, and signing offline
        auto file = [dir](const char *n) { return dir + QLatin1Char('/') + QLatin1String(n); };
        tool(9000, "createViewOnly", [file, pw] { return QVariantMap{{"file", file("watch")}, {"newPassword", pw}, {"password", pw}}; }, [this](const QVariantMap &r) { check(!r.contains("error"), "view-only copy made"); });
        tool(9000, "exportKeyImages", [file, pw] { return QVariantMap{{"file", file("ki")}, {"password", pw}}; }, [this](const QVariantMap &r) { check(!r.contains("error"), "key images exported"); });
        step(100, [st, w] { (*st)["balance"] = w()->balance(); });
        step(300, [this] { m_mgr.closeWallet(); });
        step(3001, [this, file, pw] { m_mgr.openWallet(file("watch"), pw, 1); });
        step(15000, [this, w] { check(w() && w()->watchOnly() && w()->synchronized(), "the copy opens, view-only, and syncs"); Security::instance()->lock(); });
        step(500, [pw] { Security::instance()->unlockWithPassword(pw); });
        step(4000, [this] { check(!Security::instance()->locked(), "a view-only wallet unlocks with its password"); });
        tool(9000, "importKeyImages", [file] { return QVariantMap{{"file", file("ki")}}; }, [this, st](const QVariantMap &r) { qInfo("tour:   spent %s unspent %s", qPrintable(r.value("spent").toString()), qPrintable(r.value("unspent").toString())); check(!r.contains("error") && r.value("unspent").toString().size() > 8, "key images imported"); (*st)["unspent"] = r.value("unspent"); });
        step(4000, [this, st, w] { qInfo("tour:   copy %s, full %s", qPrintable(w()->balance()), qPrintable(st->value("balance").toString())); 
            // A few blocks are mined meanwhile (6.25 BDX each), so compare to within 200 BDX of 1.4 billion.
            auto n = [](QString v) { return v.remove(QLatin1Char(',')).toDouble(); };
            check(qAbs(n(w()->balance()) - n(st->value("balance").toString())) < 200 && qAbs(n(w()->balance()) - n(st->value("unspent").toString())) < 200, "its balance now is the full wallet's"); });
        tool(9000, "exportOutputs", [file] { return QVariantMap{{"file", file("outs")}}; }, [this](const QVariantMap &r) { check(!r.contains("error"), "outputs exported"); });
        pay([w, st] { w()->createTransaction({QVariantMap{{"address", qEnvironmentVariable("BELDEX_GUI_TOUR_OTHER")}, {"amount", "3.25"}}, QVariantMap{{"address", st->value("to")}, {"amount", "1"}}}, false); }, [](PendingTransaction *) {});
        step(7000, [this, w, file] {
            check(m_tx, "the view-only wallet prepares a payment");
            if (m_tx) w()->saveUnsignedTransaction(m_tx, QUrl::fromLocalFile(file("unsigned")));
        });
        step(3001, [this, file] { check(QFile::exists(file("unsigned")), "saved unsigned"); m_mgr.closeWallet(); });
        step(3001, [this, dir, pw] { m_mgr.openWallet(m_mgr.walletPath(dir, QStringLiteral("full")), pw, 1); });
        step(9000, [] {});
        tool(9000, "importOutputs", [file] { return QVariantMap{{"file", file("outs")}}; }, [this](const QVariantMap &r) { check(!r.contains("error"), "outputs imported"); });
        tool(9000, "loadUnsigned", [file] { return QVariantMap{{"file", file("unsigned")}}; }, [this, st](const QVariantMap &r) { qInfo("tour:   unsigned %s to %s", qPrintable(r.value("amount").toString()), qPrintable(r.value("to").toList().value(0).toMap().value("address").toString().left(20))); check(r.value("amount").toString() == QLatin1String("3.25") && r.value("to").toList().size() == 1 && r.value("to").toList().first().toMap().value("address").toString() == qEnvironmentVariable("BELDEX_GUI_TOUR_OTHER"), "it pays 3.25 BDX to the other wallet, and only that leaves"); (*st)["hash"] = r.value("hash"); });
        tool(9000, "signUnsigned", [file, pw] { return QVariantMap{{"file", file("unsigned")}, {"out", file("signed")}, {"hash", "00"}, {"password", pw}}; }, [this](const QVariantMap &r) { check(r.contains("error"), "a file changed since it was shown is not signed"); });
        tool(9000, "signUnsigned", [file, pw, st] { return QVariantMap{{"file", file("unsigned")}, {"out", file("signed")}, {"hash", st->value("hash")}, {"password", pw}}; }, [this](const QVariantMap &r) { check(!r.contains("error"), "signed"); });
        step(300, [this] { m_mgr.closeWallet(); });
        step(3001, [this, file, pw] { m_mgr.openWallet(file("watch"), pw, 1); });
        step(9000, [] {});
        tool(9000, "submitSigned", [file, pw] { return QVariantMap{{"file", file("signed")}, {"password", pw}}; }, [this](const QVariantMap &r) { check(!r.contains("error"), "submitted"); });
        step(300, [this] { m_mgr.closeWallet(); });
        step(3001, [this, dir, pw, st] { m_mgr.restoreFromSeed(dir, QStringLiteral("again"), pw, st->value("eseed").toString(), 1, 0, QStringLiteral("extra")); });
        // A restored wallet only learns of the payment from the block it is in: wait for that block, not for some seconds.
        waitFor(1000, 240, [this, w] { return w() && w()->synchronized() && payments325(true) > 0; });
        step(500, [this, w, st] {
            check(payments325(true) == 1, "the payment signed offline is on the chain");
            check(w()->subaddresses().value(0).toMap().value("address").toString() == w()->primaryAddress() && st->value("to").toString().size() > 90, "the encrypted seed and its passphrase restore the wallet");
        });
        step(500, [this] {
            qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            QCoreApplication::exit(m_failures ? 1 : 0);
        });
        next();
    }

    // BELDEX_GUI_TOUR=restored: does a wallet restored from its seed find every payment? (private chain, see startCli)
    // _ROUNDS restores of a chain at rest, each compared with the wallet that made the payments (_FULL, a copy of it);
    // then _RACES times: pay, restore while the payment waits, and time how long after its block it shows.
    void startRestored()
    {
        const QString dir = tourWalletDir(), pw = QStringLiteral("violet-orbit-lantern-42"), seed = qEnvironmentVariable("BELDEX_GUI_TOUR_SEED_A");
        setAppSetting("testnetNodeMode", QStringLiteral("remote"));
        setAppSetting("testnetNode", qEnvironmentVariable("BELDEX_GUI_TOUR_NODE"));
        setAppSetting("nodeTrusted", true);
        const double past = qEnvironmentVariable("BELDEX_GUI_TOUR_PAST").toDouble();
        auto w = [this] { return m_mgr.wallet(); };
        auto synced = [w, past] { return w() && w()->synchronized() && w()->blockHeight() > past && w()->blockHeight() >= w()->daemonHeight(); };
        auto full = std::make_shared<QString>(), before = std::make_shared<QString>();
        auto summary = [this, w] {
            QStringList out;
            for (const auto &t : w()->history()->all())
                if (!t.incoming)
                    out << QStringLiteral("%1:%2+%3@%4").arg(t.hash.left(8)).arg(t.amount).arg(t.fee).arg(t.blockHeight);
            out.sort();
            return QStringLiteral("%1 | %2 records | %3").arg(w()->balance()).arg(w()->history()->all().size()).arg(out.join(' '));
        };
        auto open = [this, pw](const QString &path) { step(500, [this, path, pw] { m_mgr.openWallet(path, pw, 1); }); };
        auto close = [this] { step(300, [this] { m_mgr.closeWallet(); }); step(1500, [] {}); };
        open(qEnvironmentVariable("BELDEX_GUI_TOUR_FULL"));
        waitFor(300, 60, synced);
        step(3000, [this, w, summary, full] {
            *full = summary();
            qInfo("tour:   original h=%.0f %s", w()->blockHeight(), qPrintable(*full));
            check(payments325(true) == 1, "the original wallet has the payment");
        });
        close();
        for (int i = 0; i < qEnvironmentVariableIntValue("BELDEX_GUI_TOUR_ROUNDS"); ++i) {
            step(300, [this, dir, pw, seed, i] { m_mgr.restoreFromSeed(dir, QStringLiteral("r%1").arg(i), pw, seed, 1, 0, {}); });
            waitFor(100, 60, synced);
            step(0, [this, i] { qInfo("tour:   round %d: payment shown the moment it says synced: %s", i, payments325(true) ? "yes" : "NO"); });
            step(1500, [this, w, summary, i] {
                const QString s = summary();
                qInfo("tour:   round %d h=%.0f %s", i, w()->blockHeight(), qPrintable(s));
                check(payments325(true) == 1, "restored: has the payment");
                (*m_seen) << s;
            });
            close();
        }
        step(100, [this, full] {
            bool same = !m_seen->isEmpty();
            for (const auto &s : *m_seen)
                same = same && s.section('|', 0, 0) == full->section('|', 0, 0) && s == m_seen->first();
            check(same, "every restore has the original's balance, and all are alike");
        });
        auto clock = std::make_shared<QElapsedTimer>();
        for (int i = 0; i < qEnvironmentVariableIntValue("BELDEX_GUI_TOUR_RACES"); ++i) {
            open(qEnvironmentVariable("BELDEX_GUI_TOUR_FULL"));
            waitFor(300, 60, synced);
            step(2000, [this, w] {
                m_tx = nullptr;
                connect(w(), &Wallet::transactionCreated, this, [this](PendingTransaction *tx) { m_tx = tx; }, Qt::SingleShotConnection);
                w()->createTransaction({QVariantMap{{"address", qEnvironmentVariable("BELDEX_GUI_TOUR_OTHER")}, {"amount", "3.25"}}}, false);
            });
            waitFor(300, 30, [this] { return m_tx != nullptr; });
            step(300, [this, w] {
                connect(w(), &Wallet::transactionCommitted, this, [this](bool ok, const QString &, const QStringList &) { check(ok, "race: payment sent"); }, Qt::SingleShotConnection);
                Security::instance()->approveWithPassword(QStringLiteral("violet-orbit-lantern-42"));
            });
            step(2500, [this, w] { if (m_tx) w()->commitTransaction(m_tx); });
            step(4000, [] {});
            close();
            step(300, [this, dir, pw, seed, i] { m_mgr.restoreFromSeed(dir, QStringLiteral("race%1").arg(i), pw, seed, 1, 0, {}); });
            waitFor(200, 60, synced);
            step(8000, [this, w, i, before, clock] {
                qInfo("tour:   race %d h=%.0f, block not mined: synced, %d confirmed and %d waiting payments, balance %s", i, w()->blockHeight(),
                      payments325(true), payments325(false) - payments325(true), qPrintable(w()->balance()));
                qInfo("tour: MINE");   // the script around this test mines from here
                clock->start();
            });
            waitFor(200, 120, [this, i] { return payments325(true) == i + 2; });
            step(0, [this, w, i, clock] {
                qInfo("tour:   race %d h=%.0f: shown %lld ms after mining began, balance %s", i, w()->blockHeight(), static_cast<long long>(clock->elapsed()), qPrintable(w()->balance()));
                check(payments325(true) == i + 2, "race: the payment shows once its block is there");
                qInfo("tour: STOP");
            });
            close();
        }
        step(500, [this] {
            qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            QCoreApplication::exit(m_failures ? 1 : 0);
        });
        next();
    }

    // BELDEX_GUI_TOUR=locks: time-locked payments, burning and the wallet's description, on a private chain (see startCli).
    void startLocks()
    {
        const QString dir = tourWalletDir(), pw = QStringLiteral("violet-orbit-lantern-42"), seed = qEnvironmentVariable("BELDEX_GUI_TOUR_SEED_A");
        setAppSetting("testnetNodeMode", QStringLiteral("remote"));
        setAppSetting("testnetNode", qEnvironmentVariable("BELDEX_GUI_TOUR_NODE"));
        setAppSetting("nodeTrusted", true);
        const QString other = qEnvironmentVariable("BELDEX_GUI_TOUR_OTHER");
        auto w = [this] { return m_mgr.wallet(); };
        auto synced = [w] { return w() && w()->synchronized() && w()->blockHeight() >= w()->daemonHeight(); };
        auto st = std::make_shared<QVariantMap>();
        auto num = [](QString v) { return v.remove(QLatin1Char(',')).toDouble(); };
        auto prepare = [this, w](std::function<void()> start) {
            step(300, [this, w, start] {
                m_tx = nullptr;
                m_lastError.clear();
                disconnect(m_payConn);
                disconnect(m_errConn);
                m_payConn = connect(w(), &Wallet::transactionCreated, this, [this](PendingTransaction *tx) { m_tx = tx; }, Qt::SingleShotConnection);
                m_errConn = connect(w(), &Wallet::error, this, [this](const QString &e) { m_lastError = e; qInfo("tour:   wallet: %s", qPrintable(e.left(200))); });
                start();
            });
            waitFor(200, 60, [this] { return m_tx != nullptr || !m_lastError.isEmpty(); });
        };
        auto commit = [this, w, st](const char *key) {
            step(1200, [this, w, st, key] {   // the confirm dialog is open and shows what is asked
                connect(w(), &Wallet::transactionCommitted, this, [this, st, key](bool ok, const QString &m, const QStringList &ids) {
                    check(ok, qPrintable(QStringLiteral("sent (%1): ").arg(QLatin1String(key)) + m.left(90)));
                    (*st)[QLatin1String(key)] = ids.value(0);
                }, Qt::SingleShotConnection);
                shot(QLatin1String("k-") + QLatin1String(key));
                Security::instance()->approveWithPassword(QStringLiteral("violet-orbit-lantern-42"));
            });
            waitFor(300, 30, [st, key] { return st->contains(QLatin1String(key)); });
            step(1500, [] {});
        };
        auto drop = [this] { step(300, [this] { closeNamed("confirmDialog"); }); };
        auto refused = [this, w, prepare](std::function<void()> start, const char *what) {
            prepare(start);
            step(100, [this, what] { check(!m_tx && !m_lastError.isEmpty(), what); if (m_tx) closeNamed("confirmDialog"); });
        };
        auto record = [this, w](const QString &id) -> bdx::TxRecord {
            for (const auto &t : w()->history()->all())
                if (t.hash == id && !t.incoming)
                    return t;
            return {};
        };
        step(1500, [this, dir, pw, seed] { m_mgr.restoreFromSeed(dir, QStringLiteral("l"), pw, seed, 1, 0, {}); });
        waitFor(300, 60, synced);
        step(1500, [this, w] {
            check(w() && w()->description().isEmpty(), "a new wallet has no description");
            w()->setDescription(QStringLiteral("  Ersparnisse – savings №1 "));
        });
        step(2500, [this] { m_mgr.closeWallet(); });
        step(2500, [this, dir, pw] { m_mgr.openWallet(m_mgr.walletPath(dir, QStringLiteral("l")), pw, 1); });
        waitFor(300, 60, synced);
        step(2000, [this, w, st] {
            check(w()->description() == QStringLiteral("Ersparnisse – savings №1"), "the description is kept in the wallet file");
            (*st)["unlocked"] = w()->unlockedBalance();
            (*st)["balance"] = w()->balance();
            (*st)["h0"] = w()->daemonHeight();
            qInfo("tour:   balance %s unlocked %s", qPrintable(w()->balance()), qPrintable(w()->unlockedBalance()));
        });
        // --- coins that can be spent, on two addresses
        auto mine = [this, w, st, synced](int blocks) {
            step(100, [w, st, blocks] { (*st)["until"] = w()->daemonHeight() + blocks; qInfo("tour: MINE"); });
            waitFor(200, 240, [w, st, synced] { return synced() && w()->daemonHeight() >= st->value("until").toDouble(); });
            step(100, [] { qInfo("tour: STOP"); });
            step(12000, [] {});   // the last blocks, and the balance they change
            waitFor(300, 60, synced);
            step(2500, [] {});
        };
        step(300, [w] { w()->addSubaddress(QStringLiteral("second")); });
        waitFor(300, 20, [w] { return w()->subaddresses().size() > 1; });
        prepare([w] { w()->createTransaction({QVariantMap{{"address", w()->subaddresses().value(1).toMap().value("address")}, {"amount", "7"}}}, false); });
        commit("second");
        mine(75);
        step(100, [w, st] { (*st)["unlocked"] = w()->unlockedBalance(); qInfo("tour:   unlocked %s", qPrintable(w()->unlockedBalance())); });
        // --- everything at once
        prepare([w] { w()->sweep(QStringLiteral("bdx"), {}, false); });
        step(100, [this, w, num] {
            const double sum = m_tx ? num(m_tx->total()) : 0;
            qInfo("tour:   send all: %s", m_tx ? qPrintable(m_tx->total()) : "none");
            check(qAbs(sum - num(w()->unlockedBalance())) < 0.001, "send all takes the whole unlocked balance");
        });
        drop();
        prepare([w] { w()->createLocked({QVariantMap{{"address", ""}, {"amount", ""}}}, 500, true); });
        step(100, [this, st, num, w] {
            qInfo("tour:   lock all: %s until %.0f", m_tx ? qPrintable(m_tx->total()) : "none", m_tx ? m_tx->unlockHeight() : 0);
            check(m_tx && qAbs(num(m_tx->total()) - num(w()->unlockedBalance())) < 0.001, "locking everything takes the whole unlocked balance");
            check(m_tx && m_tx->destinations() == QStringList{w()->address()}, "to this account when no address is given");
        });
        drop();
        // --- refusals
        const QVariantList pay325{QVariantMap{{"address", other}, {"amount", "3.25"}}};
        refused([w, pay325] { w()->createLocked(pay325, 0, false); }, "a lock of 0 blocks is refused");
        refused([w, pay325] { w()->createLocked(pay325, 1000001, false); }, "a lock beyond the limit is refused");
        refused([w, other] { w()->createLocked({QVariantMap{{"address", other}, {"amount", "9000000000"}}}, 50, false); }, "more than there is can't be locked");
        refused([w] { w()->burnCoins(QStringLiteral("9000000000"), {}); }, "more than there is can't be burned");
        refused([w] { w()->burnCoins(QStringLiteral("0"), {}); }, "burning nothing is refused");
        refused([w] { w()->burnCoins({}, QString(64, QLatin1Char('a'))); }, "burning an unknown transaction is refused");
        // --- a locked payment to somebody else, one to ourselves, and a burn
        prepare([w, pay325] { w()->createLocked(pay325, 80, false); });
        step(100, [this, w, st] {
            check(m_tx && qAbs(m_tx->unlockHeight() - w()->daemonHeight() - 80) <= 1 && m_tx->amount() == QLatin1String("3.25") && !m_tx->flash(), "a payment locked for 80 blocks is prepared");
            (*st)["unlock"] = m_tx ? m_tx->unlockHeight() : 0;
        });
        commit("lock");
        prepare([w] { w()->createLocked({QVariantMap{{"address", w()->address()}, {"amount", "2"}}}, 400, false); });
        commit("own");
        prepare([w] { w()->burnCoins(QStringLiteral("5"), {}); });
        step(100, [this, st] {
            qInfo("tour:   burn %s fee %s total %s", m_tx ? qPrintable(m_tx->amount()) : "-", m_tx ? qPrintable(m_tx->fee()) : "-", m_tx ? qPrintable(m_tx->total()) : "-");
            check(m_tx && m_tx->amount() == QLatin1String("5.00") && m_tx->fee().startsWith(QLatin1String("0.0")) && m_tx->kind() == QLatin1String("burn"), "burning 5 BDX shows 5 BDX and a small fee");
        });
        commit("burn");
        tool(9000, "coins", [] { return QVariantMap{}; }, [st](const QVariantMap &r) {
            for (const auto &v : r.value("coins").toList()) {
                const auto c = v.toMap();
                if (c.value("amount").toString() == QLatin1String("6.25") && c.value("unlocked").toBool())
                    (*st)["coinTx"] = c.value("txid");
            }
        });
        prepare([w, st] { w()->burnCoins({}, st->value("coinTx").toString()); });
        step(100, [this, num] { check(m_tx && qAbs(num(m_tx->total()) - 6.25) < 1e-9 && num(m_tx->amount()) > 6.1, "burning a transaction's coin takes all 6.25 BDX, fee included"); });
        commit("burnTx");
        mine(16);
        auto look = [this, w, st, record](const QString &who) {
            step(2500, [this, w, st, record, who] {
                const auto b = record(st->value("burn").toString()), c = record(st->value("burnTx").toString()), l = record(st->value("lock").toString()), o = record(st->value("own").toString());
                qInfo("tour:   %s: h=%.0f balance %s; burn %llu+%llu, coin %llu+%llu, lock %llu until %llu, own %llu until %llu", qPrintable(who), w()->blockHeight(), qPrintable(w()->balance()),
                      (unsigned long long)b.amount, (unsigned long long)b.fee, (unsigned long long)c.amount, (unsigned long long)c.fee, (unsigned long long)l.amount, (unsigned long long)l.unlockTime,
                      (unsigned long long)o.amount, (unsigned long long)o.unlockTime);
                check(b.kind == bdx::TxRecord::Kind::Burn && b.amount == 5000000000ULL && b.fee < 100000000ULL && b.blockHeight > 0, "history: 5 BDX burned");
                check(b.destinations.isEmpty() && c.destinations.isEmpty(), "history: a burn names no recipient");
                check(c.kind == bdx::TxRecord::Kind::Burn && c.amount + c.fee == 6250000000ULL, "history: the coin burned");
                check(l.amount == 3250000000ULL && double(l.unlockTime) == st->value("unlock").toDouble(), "history: the payment and its lock");
            });
        };
        look(QStringLiteral("sender"));
        tool(9000, "coins", [] { return QVariantMap{}; }, [this, st](const QVariantMap &r) {
            bool change = false, own = false;
            for (const auto &v : r.value("coins").toList()) {
                const auto c = v.toMap();
                if (c.value("txid") == st->value("lock") && c.value("unlocked").toBool())
                    change = true;
                if (c.value("txid") == st->value("own"))
                    qInfo("tour:   own lock: %s %s", qPrintable(c.value("amount").toString()), c.value("unlocked").toBool() ? "ready" : "locked");
                if (c.value("txid") == st->value("own") && c.value("amount").toString() == QLatin1String("2.00"))
                    own = !c.value("unlocked").toBool();
            }
            check(change, "the change of a locked payment can be spent again after 10 blocks");
            check(own, "coins locked to ourselves stay locked");
            shot("k-coins");
        });
        step(200, [this, w, st] { (*st)["end"] = w()->balance(); m_mgr.closeWallet(); });
        step(2500, [this, dir, pw, seed] { m_mgr.restoreFromSeed(dir, QStringLiteral("l2"), pw, seed, 1, 0, {}); });
        waitFor(300, 60, synced);
        look(QStringLiteral("restored"));
        step(100, [this, w, st] { check(w()->balance() == st->value("end").toString(), "restored: the same balance"); });
        step(500, [this] {
            qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            QCoreApplication::exit(m_failures ? 1 : 0);
        });
        next();
    }

    // BELDEX_GUI_TOUR=files: signing whole files and checking them, without a node. _CLI: a folder with a file, an address
    // and signatures made by the command line wallet for this same seed (scripts outside this app make them).
    void startFiles()
    {
        const QString dir = tourWalletDir(), pw = QStringLiteral("violet-orbit-lantern-42"), work = m_out + QStringLiteral("/files/");
        QDir().mkpath(work);
        auto write = [work](const QString &name, const QByteArray &data) {
            QFile f(work + name);
            f.open(QIODevice::WriteOnly);
            f.write(data);
            return QUrl::fromLocalFile(work + name).toString();
        };
        QByteArray bytes;
        for (int i = 0; i < 300000; ++i)
            bytes.append(char(i * 7 + i / 251));   // every byte value, zeros and line ends included
        QByteArray changed = bytes;
        changed[150000] = char(changed[150000] ^ 1);
        const QString file = write(QStringLiteral("Übersicht #1 100% ünï code.bin "), bytes), bad = write(QStringLiteral("changed.bin"), changed), cut = write(QStringLiteral("cut.bin"), bytes.left(299999)),
                      copy = write(QStringLiteral("copy.bin"), bytes), empty = write(QStringLiteral("empty"), {});
        {
            QFile big(work + QStringLiteral("big"));   // sparse: takes no space
            big.open(QIODevice::WriteOnly);
            big.resize(1025LL * 1024 * 1024);
        }
        auto w = [this] { return m_mgr.wallet(); };
        auto st = std::make_shared<QVariantMap>();
        const int net = 1;
        step(1500, [this, dir, pw, net] { m_mgr.restoreFromSeed(dir, QStringLiteral("f"), pw, qEnvironmentVariable("BELDEX_GUI_TOUR_SEED_A"), net, 0, {}); });
        waitFor(300, 30, [w] { return w() != nullptr; });
        step(2000, [w] { w()->addSubaddress(QStringLiteral("signing")); });
        waitFor(300, 20, [w] { return w()->subaddresses().size() > 1; });
        auto sign = [this, pw](std::function<QVariantMap()> args, std::function<void(const QVariantMap &)> then) {
            tool(4000, "signFile", [args, pw] { auto a = args(); if (!a.contains("password")) a["password"] = pw; return a; }, then);
        };
        auto verify = [this](std::function<QVariantMap()> args, bool want, const char *what) {
            tool(1000, "verifyFile", args, [this, want, what](const QVariantMap &r) { check(r.contains("good") && r.value("good").toBool() == want, what); });
        };
        sign([file] { return QVariantMap{{"file", file}, {"account", 0}, {"index", 0}}; }, [this, w, st](const QVariantMap &r) {
            (*st)["sig"] = r.value("signature"); (*st)["main"] = r.value("address");
            check(r.value("signature").toString().startsWith(QLatin1String("SigV1")) && r.value("address").toString() == w()->primaryAddress() && r.value("size").toDouble() == 300000, "a file is signed by the main address");
        });
        sign([file] { return QVariantMap{{"file", file}, {"account", 0}, {"index", 1}}; }, [this, w, st](const QVariantMap &r) {
            (*st)["sig1"] = r.value("signature"); (*st)["sub"] = r.value("address");
            check(r.value("address").toString() == w()->subaddresses().value(1).toMap().value("address").toString() && r.contains("signature"), "and by a subaddress");
        });
        sign([empty] { return QVariantMap{{"file", empty}, {"account", 0}, {"index", 0}}; }, [this, st](const QVariantMap &r) { (*st)["sigE"] = r.value("signature"); check(r.contains("signature"), "an empty file is signed too, like the command line wallet does"); });
        auto args = [st](const QString &f, const char *a, const char *s) { return [st, f, a, s] { return QVariantMap{{"file", f}, {"address", st->value(QLatin1String(a))}, {"signature", st->value(QLatin1String(s))}}; }; };
        verify(args(file, "main", "sig"), true, "check: the signed file is valid");
        verify(args(copy, "main", "sig"), true, "check: so is a copy under another name");
        verify(args(file, "sub", "sig1"), true, "check: the subaddress's signature is valid");
        verify(args(empty, "main", "sigE"), true, "check: the empty file is valid");
        verify(args(bad, "main", "sig"), false, "check: one changed bit makes it invalid");
        verify(args(cut, "main", "sig"), false, "check: a missing last byte makes it invalid");
        verify(args(file, "sub", "sig"), false, "check: another address makes it invalid");
        verify(args(file, "main", "sig1"), false, "check: another signature makes it invalid");
        verify([st, file] { return QVariantMap{{"file", file}, {"address", st->value("main")}, {"signature", QStringLiteral(" ") + st->value("sig").toString() + QStringLiteral("\n")}}; }, true, "check: spaces around a pasted signature don't matter");
        for (const QString &junk : {QString(), QStringLiteral("SigV1"), QStringLiteral("SigV1zzzz"), QStringLiteral("hello"), QString(QStringLiteral("SigV1") + QString(88, QLatin1Char('1')))})
            verify([st, file, junk] { return QVariantMap{{"file", file}, {"address", st->value("main")}, {"signature", junk}}; }, false, "check: a made-up signature is invalid");
        verify([st, file] { return QVariantMap{{"file", file}, {"address", "nonsense"}, {"signature", st->value("sig")}}; }, false, "check: a made-up address is invalid");
        auto error = [this](const char *what) { return [this, what](const QVariantMap &r) { qInfo("tour:   %s", qPrintable(r.value("error").toString())); check(r.contains("error") && !r.contains("signature"), what); }; };
        sign([file] { return QVariantMap{{"file", file}, {"account", 0}, {"index", 0}, {"password", "wrong"}}; }, error("a wrong password signs nothing"));
        sign([file] { return QVariantMap{{"file", file}, {"account", 0}, {"index", 999}}; }, error("an address that doesn't exist signs nothing"));
        sign([work] { return QVariantMap{{"file", QUrl::fromLocalFile(work + "missing").toString()}, {"account", 0}, {"index", 0}}; }, error("a missing file is reported"));
        sign([work] { return QVariantMap{{"file", QUrl::fromLocalFile(work).toString()}, {"account", 0}, {"index", 0}}; }, error("a folder is refused"));
        sign([work] { return QVariantMap{{"file", QUrl::fromLocalFile(work + "big").toString()}, {"account", 0}, {"index", 0}}; }, error("a file over 1 GB is refused"));
        // --- against the command line wallet
        const QString cli = qEnvironmentVariable("BELDEX_GUI_TOUR_CLI");
        if (!cli.isEmpty()) {
            auto read = [cli](const char *n) { QFile f(cli + QLatin1Char('/') + QLatin1String(n)); f.open(QIODevice::ReadOnly); return QString::fromUtf8(f.readAll()).trimmed(); };
            const QString cf = QUrl::fromLocalFile(cli + QStringLiteral("/data.bin")).toString();
            verify([cf, read] { return QVariantMap{{"file", cf}, {"address", read("addr")}, {"signature", read("sig")}}; }, true, "command line wallet's signature is valid here");
            verify([cf, read] { return QVariantMap{{"file", cf}, {"address", read("addr1")}, {"signature", read("sig1")}}; }, true, "and the one by its subaddress");
            verify([cf, read] { return QVariantMap{{"file", cf}, {"address", read("addr1")}, {"signature", read("sig")}}; }, false, "but not with the other address");
            sign([cf] { return QVariantMap{{"file", cf}, {"account", 0}, {"index", 0}}; }, [cli](const QVariantMap &r) { QFile f(cli + "/gui.sig"); f.open(QIODevice::WriteOnly); f.write(r.value("signature").toString().toUtf8()); });
            sign([cf] { return QVariantMap{{"file", cf}, {"account", 0}, {"index", 1}}; }, [cli](const QVariantMap &r) { QFile f(cli + "/gui.sig1"); f.open(QIODevice::WriteOnly); f.write(r.value("signature").toString().toUtf8()); });
        }
        // --- the page itself
        step(300, [this] { setProp("page", "tools"); });
        step(900, [this] { if (auto *p = pageWith("section")) p->setProperty("section", QStringLiteral("files")); });
        auto verdict = [this] { auto *v = named("checkFileVerdict"); return v && v->property("visible").toBool() ? v->property("text").toString() : QString(); };
        auto fill = [this, st, verdict, w](const QString &f) {
            step(600, [this, st, f] {
                if (auto *p = pageWith("section")) { p->setProperty("signPath", f); p->setProperty("checkPath", f); }
                if (auto *a = named("checkFileAddress")) a->setProperty("text", st->value("main"));
                if (auto *s = named("checkFileSignature")) s->setProperty("text", st->value("sig"));
            });
            step(500, [this] { if (auto *b = named("checkFileGo")) { check(b->property("enabled").toBool(), "page: Check can be pressed"); QMetaObject::invokeMethod(b, "clicked"); } });
            auto took = std::make_shared<QElapsedTimer>();
            step(0, [took] { took->start(); });
            waitFor(50, 30, [verdict] { return !verdict().isEmpty(); });
            step(0, [took, w] { qInfo("tour:   page: answered after %lld ms, node: %s", static_cast<long long>(took->elapsed()), w()->connectionStatus() ? "connected" : "none"); });
        };
        fill(file);
        step(100, [this, verdict] { check(verdict().startsWith(QStringLiteral("✓")), "page: says valid"); shot("f-valid"); });
        waitFor(100, 30, [w] { return !w()->busy(); });
        step(200, [this, file] { if (auto *p = pageWith("section")) { const QVariant f = file; QMetaObject::invokeMethod(p, "chooseCheck", Q_ARG(QVariant, f)); } });
        step(300, [this, verdict] { check(verdict().isEmpty(), "page: choosing the same file again clears the verdict"); });
        fill(file);
        step(100, [this, verdict, bad, st] {
            check(verdict().startsWith(QStringLiteral("✓")), "page: valid again once checked");
            // The answer about another file than the one on the page.
            emit m_mgr.wallet()->toolDone(QStringLiteral("verifyFile"), QVariantMap{{"good", true}, {"ok", true}, {"file", "file:///elsewhere"}});
        });
        step(100, [this, bad] {
            if (auto *p = pageWith("section")) { p->setProperty("checkPath", bad); }
            emit m_mgr.wallet()->toolDone(QStringLiteral("verifyFile"), QVariantMap{{"good", true}, {"ok", true}, {"file", "file:///elsewhere"}});
        });
        step(300, [this, verdict] { check(verdict().isEmpty(), "page: another file clears it too, and a late answer about the first is not shown"); });
        fill(bad);
        step(100, [this, verdict] { check(verdict().startsWith(QStringLiteral("✗")), "page: says NOT valid for a changed file"); });
        step(300, [this, file, pw] {
            if (auto *p = pageWith("section")) { p->setProperty("signPath", file);
                const QVariant op = QStringLiteral("signFile"), args = QVariantMap{{"file", file}, {"account", 0}, {"index", 0}, {"password", pw}};
                QMetaObject::invokeMethod(p, "run", Q_ARG(QVariant, op), Q_ARG(QVariant, args)); }
        });
        step(1500, [this] { shot("f-signed"); });
        step(1500, [this] {
            qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            QCoreApplication::exit(m_failures ? 1 : 0);
        });
        next();
    }

    // BELDEX_GUI_TOUR=names: the node is asked whose names they are only once the BNS page is opened. The question holds
    // all addresses of the first account, which a public node could otherwise tie together after every sync.
    void startNames()
    {
        step(1000, [this] { m_mgr.createWallet(tourWalletDir(), QStringLiteral("n"), QStringLiteral("violet-orbit-lantern-42"), 0); });
        waitFor(500, 220, [this] { return m_mgr.wallet() && m_mgr.wallet()->synchronized(); });
        step(300, [this] { m_mgr.wallet()->addSubaddress(QStringLiteral("shop")); });
        step(9000, [this] {
            check(m_mgr.wallet()->synchronized(), "synced");
            check(!m_mgr.wallet()->bnsLoaded(), "names not asked for after a sync");
            m_mgr.wallet()->refreshAll();   // as after every payment
        });
        step(6000, [this] {
            check(!m_mgr.wallet()->bnsLoaded(), "nor after a refresh");
            qInfo("tour: OPENING THE NAMES PAGE");
            setProp("page", "bns");
        });
        waitFor(300, 40, [this] { return m_mgr.wallet()->bnsLoaded(); });
        step(300, [this] { check(m_mgr.wallet()->bnsLoaded(), "read when the page is opened"); shot("names"); setProp("page", "overview"); });
        step(3000, [this] {
            qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            QCoreApplication::exit(m_failures ? 1 : 0);
        });
        next();
    }

    // BELDEX_GUI_TOUR=queue: during a long first scan, does what the user asks for get done soon, every time? A background
    // read that began just as the scan did used to hold everything behind it until the scan had ended.
    void startQueue()
    {
        const QString dir = tourWalletDir(), file = m_out + QStringLiteral("/queue.bin");
        QFile f(file);
        f.open(QIODevice::WriteOnly);
        f.write("queue");
        f.close();
        step(1500, [this, dir] { m_mgr.restoreFromSeed(dir, QStringLiteral("q"), QStringLiteral("violet-orbit-lantern-42"), qEnvironmentVariable("BELDEX_GUI_TOUR_SEED_A"), 1, 0, {}); });
        waitFor(300, 30, [this] { return m_mgr.wallet() && m_mgr.wallet()->blockHeight() > 2000; });
        auto clock = std::make_shared<QElapsedTimer>();
        auto worst = std::make_shared<qint64>(0);
        auto slow = std::make_shared<int>(0), scanning = std::make_shared<int>(0);
        const int rounds = 60;
        for (int i = 0; i < rounds; ++i) {
            step(100 + (i * 37) % 500, [this, clock, file, scanning] {
                m_toolGot = std::make_shared<bool>(false);
                *scanning += !m_mgr.wallet()->synchronized();
                connect(m_mgr.wallet(), &Wallet::toolDone, this, [got = m_toolGot](const QString &, const QVariantMap &) { *got = true; }, Qt::SingleShotConnection);
                clock->start();
                m_mgr.wallet()->runTool(QStringLiteral("verifyFile"), {{"file", file}, {"address", m_mgr.wallet()->primaryAddress()}, {"signature", "SigV1x"}});
            });
            waitFor(20, 25, [this] { return *m_toolGot; });
            step(0, [clock, worst, slow] { const qint64 ms = clock->elapsed(); *worst = qMax(*worst, ms); *slow += ms > 5000; });
        }
        step(100, [this, worst, slow, scanning, rounds] {
            qInfo("tour:   %d of %d while scanning, height %.0f; slowest answer %lld ms, %d over 5 s", *scanning, rounds, m_mgr.wallet()->blockHeight(), static_cast<long long>(*worst), *slow);
            check(*slow == 0 && *scanning > rounds / 2, "nothing the user asks for waits for the scan to end");
            qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            QCoreApplication::exit(m_failures ? 1 : 0);
        });
        next();
    }

    // BELDEX_GUI_TOUR=languages (demo build): switching the language while the app runs, and that the choice is kept.
    void startLanguages()
    {
        const QString walletDir = tourWalletDir();
        auto *l = Language::instance();
        const QString seed = QStringLiteral("orbit cedar lantern meadow quartz falcon ember tundra violet anchor pixel harbor nectar "
                                            "summit willow cobalt radar saffron timber zephyr bamboo glacier onyx velvet orbit");
        auto texts = [this] {   // what is on screen now
            QStringList out;
            std::function<void(QQuickItem *)> walk = [&](QQuickItem *it) {
                if (!it->isVisible())
                    return;
                if (it->inherits("QQuickText"))
                    out << it->property("text").toString();
                for (QQuickItem *c : it->childItems())
                    walk(c);
            };
            if (auto *win = qobject_cast<QQuickWindow *>(m_engine.rootObjects().value(0)))
                walk(win->contentItem());
            return out;
        };
        auto first = std::make_shared<QStringList>();
        step(800, [this, l] { l->setSetting(QStringLiteral("en")); });
        step(500, [this, walletDir, seed] { m_mgr.restoreFromSeed(walletDir, QStringLiteral("demo"), QStringLiteral("demo-pass-123"), seed, 1, 0, {}); });
        waitFor(500, 60, [this] { return m_mgr.wallet() && m_mgr.wallet()->synchronized() && m_mgr.wallet()->balanceKnown(); });
        step(3000, [this] { setProp("page", "settings"); });
        step(900, [this, first, texts] { *first = texts(); check(first->contains(QStringLiteral("Settings")) && first->contains(QStringLiteral("Appearance")), "English at first"); });
        for (const QVariant &v : Language::available()) {
            const QString code = v.toMap().value("value").toString();
            if (code == QLatin1String("en"))
                continue;
            step(100, [l, code] { l->setSetting(code); });
            step(900, [this, texts, first, code, l] {
                const QStringList now = texts();
                int same = 0;
                for (const QString &s : now)
                    same += s.contains(QLatin1Char(' ')) && first->contains(s);
                check(l->current() == code && !now.contains(QStringLiteral("Appearance")) && now.size() == first->size(), qPrintable(code + QStringLiteral(": the page changes at once")));
                qInfo("tour:   %s: %d of %d longer texts unchanged", qPrintable(code), same, int(now.size()));
                check(QSettings().value(QStringLiteral("beldex-gui/language")).toString() == code, qPrintable(code + QStringLiteral(": the choice is kept")));
                shot(QStringLiteral("lang-") + code);
            });
        }
        step(100, [l] { l->setSetting(QStringLiteral("nonsense")); });
        step(100, [this, l] { check(l->setting() == QLatin1String("system"), "an unknown language means the computer's"); l->setSetting(QStringLiteral("en")); });
        step(900, [this, texts, first] {
            static const QRegularExpression digits(QStringLiteral("[0-9]"));   // blocks go on arriving
            QStringList a = *first, b = texts();
            for (QStringList *l : {&a, &b})
                for (QString &s : *l)
                    s.replace(digits, QStringLiteral("0"));
            for (int i = 0; i < qMin(a.size(), b.size()); ++i)
                if (a[i] != b[i])
                    qInfo("tour:   %s <> %s", qPrintable(a[i]), qPrintable(b[i]));
            check(a == b, "back in English, everything is as before");
        });
        step(300, [this] {
            qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            QCoreApplication::exit(m_failures ? 1 : 0);
        });
        next();
    }

    // BELDEX_GUI_TOUR=secrets: show the seed and keys (and copy them) again and again, during a scan and after.
    // Reported: showing the seed a second time crashed the app.
    void startSecrets()
    {
        const QString walletDir = tourWalletDir();
        step(500, [this, walletDir] { m_mgr.createWallet(walletDir, QStringLiteral("s"), QStringLiteral("pw"), 0); });
        for (int round = 0; round < 6; ++round) {
            step(round < 3 ? 1500 : 4000, [this, round] {
                auto *w = m_mgr.wallet();
                if (!w)
                    return;
                // What the Settings page does now: ask on the worker thread, get the result as a signal.
                auto *conn = new QMetaObject::Connection;
                *conn = QObject::connect(w, &Wallet::secretsReady, this, [this, conn](const QVariantMap &m) {
                    check(m.value("seed").toString().split(' ').size() == 25, "seed arrives asynchronously");
                    QObject::disconnect(*conn);
                    delete conn;
                });
                w->requestSecrets(QStringLiteral("pw"));
                const QVariantMap a = w->secrets(QStringLiteral("pw"));
                check(a.value("seed").toString().split(' ').size() == 25, "seed shown");
                m_mgr.copySecretToClipboard(a.value("seed").toString());
                const QVariantMap b = w->secrets(QStringLiteral("pw"));
                check(a.value("seed") == b.value("seed"), "seed shown again, same words");
                check(w->secrets(QStringLiteral("wrong")).isEmpty(), "wrong password shows nothing");
                qInfo("tour: round %d height %.0f scanning=%d", round, w->blockHeight(), int(!w->synchronized()));
            });
        }
        step(500, [this] { setProp("page", "settings"); });
        step(1500, [this] { shot("secrets-settings"); m_mgr.closeWallet(); });
        step(500, [this] {
            qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            QCoreApplication::exit(m_failures ? 1 : 0);
        });
        next();
    }

    // BELDEX_GUI_TOUR=history-dump BELDEX_GUI_TOUR_WALLET=<path> BELDEX_GUI_TOUR_PASSWORD=<pw>: open a wallet, let it
    // sync, and print every history row the app shows (above BELDEX_GUI_TOUR_RESTORE_HEIGHT, if set).
    void startHistoryDump()
    {
        const QString path = qEnvironmentVariable("BELDEX_GUI_TOUR_WALLET");
        const QString pw = qEnvironmentVariable("BELDEX_GUI_TOUR_PASSWORD");
        const int net = qEnvironmentVariableIntValue("BELDEX_GUI_TOUR_NET");
        step(500, [this, path, pw, net] { m_mgr.openWallet(path, pw, net); });
        step(4000, [this] { waitSynced(0, 200, [this] { m_mgr.wallet()->refreshAll(); }); });
        step(4000, [this] {
            auto *w = m_mgr.wallet();
            const double from = qEnvironmentVariableIntValue("BELDEX_GUI_TOUR_RESTORE_HEIGHT");
            for (int i = 0; w && i < w->history()->rowCount(); ++i) {
                const QVariantMap r = w->history()->get(i);
                if (r.value("height").toDouble() < from && !r.value("pending").toBool())
                    continue;
                qInfo("tour: row h=%.0f kind=%s in=%d amount=%s %s token=%s fee=%s tx=%s", r.value("height").toDouble(),
                      qPrintable(r.value("kind").toString()), r.value("incoming").toBool(), qPrintable(r.value("amount").toString()),
                      qPrintable(r.value("unit").toString()), qPrintable(r.value("tokenId").toString().left(12)),
                      qPrintable(r.value("fee").toString()), qPrintable(r.value("hash").toString().left(12)));
            }
            m_mgr.closeWallet();
            QCoreApplication::exit(0);
        });
        next();
    }

    // BELDEX_GUI_TOUR=midscan: wallet actions and closing must not wait for a running scan to finish.
    void startMidScan()
    {
        const QString walletDir = tourWalletDir();
        const QString path = QDir(walletDir).filePath(QStringLiteral("restored/restored"));
        step(500, [this, walletDir] { setProp("wizardHold", true); m_mgr.createWallet(walletDir, QStringLiteral("orig"), QStringLiteral("x"), 0); });
        step(5000, [this, walletDir] {
            m_seed = m_mgr.newWalletSeed();
            m_mgr.closeWallet();
            setProp("wizardHold", false);
            m_mgr.restoreFromSeed(walletDir, QStringLiteral("restored"), QStringLiteral("x"), m_seed, 0, 0, {});
        });
        step(45000, [this] {
            auto *w = m_mgr.wallet();
            check(w && !w->synchronized() && w->blockHeight() > 1000, "wallet is mid-scan");
            QElapsedTimer t;
            t.start();
            const QVariantMap sec = w->secrets(QStringLiteral("x"));
            const qint64 ms = t.elapsed();
            qInfo("tour: secrets() during scan took %lld ms", ms);
            check(sec.value("seed").toString() == m_seed && ms < 15000, "seed readable during scan, quickly");
            w->addSubaddress(QStringLiteral("mid-scan"));
        });
        step(8000, [this] {
            auto *w = m_mgr.wallet();
            check(w && w->subaddresses().size() == 2, "subaddress added during scan");
            m_scanHeightBeforeClose = w ? quint64(w->blockHeight()) : 0;
        });
        step(30000, [this] {
            auto *w = m_mgr.wallet();
            check(w && !w->accounts().isEmpty(), "balance snapshot taken during scan");
            m_scanHeightBeforeClose = w ? quint64(w->blockHeight()) : 0;
            qInfo("tour: closing at scan height %llu", (unsigned long long)m_scanHeightBeforeClose);
            QElapsedTimer t;
            t.start();
            m_mgr.closeWallet();
            const qint64 ms = t.elapsed();
            qInfo("tour: closeWallet during scan took %lld ms", ms);
            check(ms < 15000, "closing during a scan returns within 15 s");
        });
        step(500, [this, path] { m_mgr.openWallet(path, QStringLiteral("x"), 0); });
        step(5000, [this] {
            auto *w = m_mgr.wallet();
            qInfo("tour: reopened at height %.0f (closed at %llu)", w ? w->blockHeight() : -1.0,
                  (unsigned long long)m_scanHeightBeforeClose);
            check(w && w->blockHeight() + 50000 > m_scanHeightBeforeClose && w->blockHeight() > 1000,
                  "reopened wallet resumes from saved scan progress");
            QElapsedTimer t;
            t.start();
            m_mgr.closeWallet();
            check(t.elapsed() < 15000, "second close during scan is quick too");
            qInfo("tour: UI stalls >300ms: %d, longest %lld ms", m_stalls, m_maxStall);
            qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            QCoreApplication::exit(m_failures ? 1 : 0);
        });
        next();
    }

    // BELDEX_GUI_TOUR=testnet-local | mainnet-local: the local node path. Creates a wallet on that network
    // with node mode Auto (testnet: no public node, so it must start beldexd) or Local (mainnet), using a
    // throwaway blockchain folder, and checks beldexd starts, answers RPC, the wallet connects, and that
    // closing the app stops the node.
    void startLocalNode(int net)
    {
        const QString walletDir = tourWalletDir();
        const QString chainDir = QDir(m_out).filePath(QStringLiteral("chain"));
        setAppSetting("daemonDataDir", chainDir);
        setAppSetting(net == 1 ? "testnetNodeMode" : net == 2 ? "devnetNodeMode" : "mainnetNodeMode",
                      net == 0 ? QStringLiteral("local") : QStringLiteral("auto"));   // test nets: Auto must fall back
        auto *dm = DaemonManager::instance();
        step(500, [this, walletDir, net] { setProp("wizardHold", true); m_mgr.createWallet(walletDir, QStringLiteral("local"), QStringLiteral("x"), net); });
        step(3000, [this] { m_mgr.clearNewWalletSeed(); setProp("wizardHold", false); setProp("page", "overview"); });
        step(net == 0 ? 60000 : 25000, [this, dm, net] {
            auto *w = m_mgr.wallet();
            qInfo("tour: daemon running=%d owns=%d net=%d height=%.0f target=%.0f peers=%d status=\"%s\"", dm->running(),
                  dm->ownsProcess(), dm->netType(), dm->height(), dm->targetHeight(), dm->peers(), qPrintable(dm->statusText()));
            qInfo("tour: wallet net=%d connected=%d daemonAddress=%s", w ? w->netType() : -1, w && w->connected(),
                  w ? qPrintable(w->daemonAddress()) : "-");
            if (net == 2) {
                // Known Beldex core bug: devnet's genesis block is v1 but its fork table starts at v7 at height 0,
                // so beldexd --devnet can't start. The app must say why instead of hanging or pretending.
                qInfo("tour: devnet node error: %s", qPrintable(dm->lastError()));
                check(!dm->running(), "devnet node is not reported as running");
                check(dm->lastError().contains(QLatin1String("genesis")), "devnet failure reported with core's reason");
            } else {
                check(dm->ownsProcess() && dm->running(), "app started beldexd and its RPC answers");
                check(dm->netType() == net, "local node runs on the wallet's network");
                check(w && w->daemonAddress() == dm->rpcAddress(), "wallet is pointed at the local node");
                check(w && w->connected(), "wallet connected to the local node");
            }
            if (net == 1 && dm->peers() == 0)
                check(!dm->synchronized(), "a peerless testnet node is not reported as synced");
            if (net == 0) {
                check(dm->peers() > 0, "local mainnet node found peers");
                check(dm->height() > 1, "local mainnet node is downloading blocks");
            }
            shot(net == 1 ? "testnet-local-overview" : net == 2 ? "devnet-local-overview" : "mainnet-local-overview");
            setProp("page", "settings");
        });
        step(1500, [this, net] { shot(net == 1 ? "testnet-local-settings" : net == 2 ? "devnet-local-settings" : "mainnet-local-settings"); });
        if (net != 0) {
            // Opening this wallet with the selector on mainnet must still open it on its own network.
            step(200, [this, walletDir] {
                m_mgr.closeWallet();
                m_mgr.openWallet(QDir(walletDir).filePath(QStringLiteral("local/local")), QStringLiteral("x"), 0);
            });
            step(6000, [this, net] {
                auto *w = m_mgr.wallet();
                check(w && w->netType() == net, "wallet opened on its own network although mainnet was selected");
            });
        }
        step(1000, [this, dm] {
            // Quit the way a user does: close the window. Main.qml saves the wallet and stops the node in
            // the background behind a shutdown screen, then quits; the UI must never freeze meanwhile.
            m_quitClock.start();
            connect(qApp, &QCoreApplication::aboutToQuit, this, [this, dm] {
                qInfo("tour: app quit %lld ms after the window was closed", m_quitClock.elapsed());
                check(!dm->ownsProcess(), "local node stopped before the app quit");
                check(!m_mgr.walletOpen() && !m_mgr.closing(), "wallet saved and closed before the app quit");
                check(m_stalls == 0, "UI never froze (no stall > 300 ms)");
                qInfo("tour: UI stalls >300ms: %d, longest %lld ms", m_stalls, m_maxStall);
                qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            });
            if (auto *win = qobject_cast<QQuickWindow *>(m_engine.rootObjects().value(0)))
                win->close();
        });
        step(1200, [this] { shot("quitting-overlay"); });
        next();
    }

    // BELDEX_GUI_TOUR=switch: one seed on two networks. Creates a mainnet wallet, switches it to testnet (a new
    // copy that scans from BELDEX_GUI_TOUR_RESTORE_HEIGHT, or the node's height when unset), waits for it to sync
    // through the testnet node, then switches back and forth and checks each side reopens with its own address.
    void startSwitch()
    {
        const QString walletDir = tourWalletDir();
        const int minutes = qEnvironmentVariableIntValue("BELDEX_GUI_TOUR_MINUTES") > 0 ? qEnvironmentVariableIntValue("BELDEX_GUI_TOUR_MINUTES") : 5;
        step(500, [this, walletDir] { m_mgr.createWallet(walletDir, QStringLiteral("acct"), QStringLiteral("x"), 0); });
        step(5000, [this] {
            auto *w = m_mgr.wallet();
            check(w && w->netType() == 0, "mainnet wallet open");
            m_mainAddr = w ? w->address() : QString();
            const QVariantMap sib = m_mgr.networkSibling(1);
            check(sib.value("name").toString() == QLatin1String("acct-testnet") && !sib.value("exists").toBool(),
                  "testnet copy will be acct-testnet (new)");
            check(!m_mgr.switchNetwork(1, QStringLiteral("wrong"), 0).isEmpty() && m_mgr.wallet() == w,
                  "wrong password is refused and the wallet stays open");
            if (auto *app = m_engine.singletonInstance<QObject *>("BeldexGui", "App"))
                QMetaObject::invokeMethod(app, "switchNetwork");
        });
        step(2500, [this] { shot("switch-dialog-new"); });
        step(200, [this] {
            const double h = qEnvironmentVariableIsSet("BELDEX_GUI_TOUR_RESTORE_HEIGHT")
                                 ? qEnvironmentVariableIntValue("BELDEX_GUI_TOUR_RESTORE_HEIGHT") : 0;
            const QString err = m_mgr.switchNetwork(1, QStringLiteral("x"), h);
            check(err.isEmpty(), "switch to testnet started");
            if (!err.isEmpty())
                qInfo("tour:   %s", qPrintable(err));
        });
        step(8000, [this, minutes] {
            auto *w = m_mgr.wallet();
            check(w && w->netType() == 1, "testnet copy open");
            check(w && m_mgr.addressValid(w->address(), 1) && w->address() != m_mainAddr, "testnet copy has a testnet address");
            m_testAddr = w ? w->address() : QString();
            shot("switch-testnet-syncing");
            waitSynced(0, minutes * 20, [this] {
                auto *w = m_mgr.wallet();
                check(w && w->synchronized(), "testnet copy syncs through the testnet node");
                check(w && w->blockHeight() + 2 >= w->daemonHeight() && w->daemonHeight() > 4000000, "testnet copy reaches the node's height");
                if (w)
                    qInfo("tour:   testnet wallet=%.0f daemon=%.0f node=%s", w->blockHeight(), w->daemonHeight(), qPrintable(w->daemonAddress()));
                shot("switch-testnet-synced");
                const QVariantMap sib = m_mgr.networkSibling(0);
                check(sib.value("name").toString() == QLatin1String("acct") && sib.value("exists").toBool(), "mainnet side found as acct");
                check(m_mgr.switchNetwork(0, QStringLiteral("x"), 0).isEmpty(), "switch back to mainnet started");
            });
        });
        step(8000, [this] {
            auto *w = m_mgr.wallet();
            check(w && w->netType() == 0 && w->address() == m_mainAddr, "back on the original mainnet wallet");
            const QVariantMap sib = m_mgr.networkSibling(1);
            check(sib.value("name").toString() == QLatin1String("acct-testnet") && sib.value("exists").toBool(), "testnet copy is found again");
            check(m_mgr.switchNetwork(1, QStringLiteral("x"), 0).isEmpty(), "switch to testnet again started");
        });
        step(8000, [this] {
            auto *w = m_mgr.wallet();
            check(w && w->netType() == 1 && w->address() == m_testAddr, "the same testnet copy reopens (no new wallet)");
            check(!QFileInfo::exists(QDir(m_out).filePath(QStringLiteral("wallets/acct/acct-testnet-2.keys"))), "no duplicate copies");
            shot("switch-testnet-reopened");
            qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            QCoreApplication::exit(m_failures ? 1 : 0);
        });
        next();
    }

    // BELDEX_GUI_TOUR=tokens (demo build): every privacy-token action on a demo testnet wallet — balances,
    // send, sweep, register, mint, burn, update, owner lookup, history — then a mainnet wallet must show none.
    void startDemoTokens()
    {
        m_walletPw = QStringLiteral("demo");
        const QString walletDir = tourWalletDir();
        const QString seed = QStringLiteral(
            "orbit cedar lantern meadow quartz falcon ember tundra violet anchor pixel harbor nectar "
            "summit willow cobalt radar saffron timber zephyr bamboo glacier onyx velvet orbit");
        step(300, [this, walletDir, seed] {
            setProp("page", "overview");
            m_mgr.restoreFromSeed(walletDir, QStringLiteral("tok"), QStringLiteral("demo"), seed, 1,
                                  m_mgr.estimateHeightForDate(0, QDate::currentDate().addDays(-90).toString(Qt::ISODate)), {});
        });
        step(4000, [this] { waitSynced(0, 20, [] {}); });
        step(500, [this] {
            auto *w = m_mgr.wallet();
            check(w && w->synchronized(), "demo testnet wallet synced");
            check(w && w->netType() == 1 && w->tokensEnabled(), "testnet wallet has tokens enabled");
            if (!w)
                return;
            watch(w);
            check(w->tokens().size() == 2, "two token balances");
            check(w->ownedTokens().size() == 1 && w->ownedTokens().value(0).toMap().value("ticker") == QLatin1String("BLINK"),
                  "BLINK is listed as ours");
            shot("tokens-overview");
            w->refreshAll();   // history reloads only every few polls while catching up
            setProp("page", "tokens");
        });
        step(1200, [this] { shot("tokens-page"); });
        step(200, [this] {
            auto *w = m_mgr.wallet();
            check(w->history()->hasTokens(), "history has token transfers");
            w->history()->setFilter(QStringLiteral("token"));
            check(w->history()->rowCount() == 3, "token filter shows the 3 token transfers");
            bool units = true;
            for (int i = 0; i < w->history()->rowCount(); ++i)
                units = units && w->history()->get(i).value("unit").toString() != QLatin1String("BDX");
            check(units, "token rows are shown in token units, not BDX");
            setProp("page", "history");
        });
        step(900, [this] { shot("tokens-history"); m_mgr.wallet()->history()->setFilter(QStringLiteral("all")); });
        // send BLINK to our own subaddress
        step(200, [this] {
            auto *w = m_mgr.wallet();
            const QString blink = tokenId(w, "BLINK");
            if (auto *app = m_engine.singletonInstance<QObject *>("BeldexGui", "App"))
            {
                const QVariant args = QVariantMap{{"token", blink}};
                QMetaObject::invokeMethod(app, "go", Q_ARG(QVariant, QStringLiteral("send")), Q_ARG(QVariant, args));
            }
            const QString someoneElse = QStringLiteral("9t") + QString(95, QLatin1Char('A'));  // demo testnet address
            w->createTransaction({QVariantMap{{"address", someoneElse}, {"amount", QStringLiteral("1500.25")}}}, false, blink);
        });
        step(1500, [this] {
            check(m_tx && m_tx->unit() == QLatin1String("BLINK") && m_tx->amount() == QLatin1String("1,500.25"),
                  "token send is confirmed in BLINK (1,500.25)");
            shot("tokens-confirm-send");
            // Without an approval nothing is broadcast, even when commitTransaction is called directly.
            auto *w = m_mgr.wallet();
            bool refused = false;
            const auto c = connect(w, &Wallet::transactionApprovalMissing, this, [&refused] { refused = true; });
            w->commitTransaction(m_tx);
            disconnect(c);
            check(refused && m_tx, "commit without an approval is refused");
            // A wrong password approves nothing.
            const QString right = m_walletPw;
            m_walletPw = QStringLiteral("wrong-password");
            bool failed = false;
            const auto c2 = connect(Security::instance(), &Security::approvalFailed, this, [&failed] { failed = true; });
            QEventLoop loop;
            QTimer::singleShot(4000, &loop, &QEventLoop::quit);
            Security::instance()->approveWithPassword(m_walletPw);
            loop.exec();
            disconnect(c2);
            m_walletPw = right;
            check(failed && !Security::instance()->hasApproval(w->path()), "wrong password grants no approval");
            commitLast();
        });
        step(1500, [this] {
            auto *w = m_mgr.wallet();
            check(balanceOf(w, "BLINK") == QLatin1String("178,499.75"), "BLINK balance drops by the amount sent");
            // too many decimals for a 2-decimal token
            w->createTransaction({QVariantMap{{"address", w->primaryAddress()}, {"amount", QStringLiteral("1.234")}}}, false,
                                 tokenId(w, "TUSD"));
        });
        step(600, [this] {
            check(m_lastError.startsWith(QLatin1String("Invalid amount")), "TUSD refuses 3 decimals");
            m_lastError.clear();
            auto *w = m_mgr.wallet();
            w->registerToken({{"ticker", "ZETA"}, {"fullName", "Zeta Points"}, {"decimals", "2"}, {"maxSupply", "5000000"},
                              {"supply", "1000"}, {"metaInfo", "demo token"}});
        });
        step(1500, [this] {
            check(m_tx && m_tx->kind() == QLatin1String("token-register") && m_tx->unit() == QLatin1String("ZETA") &&
                      !m_tx->tokenId().isEmpty(),
                  "registration shows ticker and new token id");
            shot("tokens-confirm-register");
            commitLast();
        });
        step(2000, [this] {
            auto *w = m_mgr.wallet();
            check(w->ownedTokens().size() == 2, "the new token is ours");
            check(balanceOf(w, "ZETA") == QLatin1String("1,000.00"), "initial supply arrives");
            w->mintToken(tokenId(w, "ZETA"), QStringLiteral("250.5"));
        });
        step(1200, [this] { check(m_tx && m_tx->kind() == QLatin1String("token-mint"), "mint prepared"); commitLast(); });
        step(1500, [this] {
            auto *w = m_mgr.wallet();
            check(balanceOf(w, "ZETA") == QLatin1String("1,250.50"), "mint adds to our balance");
            check(w->tokenRegistry()->get(tokenId(w, "ZETA")).value("supply") == QLatin1String("1,250.50"), "mint raises the supply");
            w->burnToken(tokenId(w, "BLINK"), QStringLiteral("99.75"));
        });
        step(1200, [this] { check(m_tx && m_tx->kind() == QLatin1String("token-burn"), "burn prepared"); commitLast(); });
        step(1500, [this] {
            auto *w = m_mgr.wallet();
            check(balanceOf(w, "BLINK") == QLatin1String("178,400.00"), "burn removes tokens");
            w->mintToken(tokenId(w, "TUSD"), QStringLiteral("1"));
        });
        step(600, [this] {
            check(m_lastError.startsWith(QLatin1String("Only the owner")), "minting someone else's token is refused");
            m_lastError.clear();
            auto *w = m_mgr.wallet();
            w->updateToken(tokenId(w, "BLINK"), QStringLiteral("https://example.invalid/blink"), {});
        });
        step(1200, [this] { check(m_tx && m_tx->kind() == QLatin1String("token-update"), "update prepared"); shot("tokens-confirm-update"); commitLast(); });
        step(1500, [this] {
            auto *w = m_mgr.wallet();
            check(w->tokenRegistry()->get(tokenId(w, "BLINK")).value("metaInfo") == QLatin1String("https://example.invalid/blink"),
                  "metadata updated");
            check(w->ownerKeyOf(w->primaryAddress()) == w->spendPublicKey(), "owner lookup by our address finds our key");
            check(w->tokenRegistry()->search({}, w->spendPublicKey()).size() == 2, "tokens_by_owner lists our 2 tokens");
            w->sweep(tokenId(w, "TUSD"), {}, false);
        });
        step(1200, [this] {
            check(m_tx && m_tx->kind() == QLatin1String("sweep") && m_tx->unit() == QLatin1String("TUSD"), "token sweep prepared");
            shot("tokens-confirm-sweep");
        });
        step(300, [this] {
            if (auto *root = m_engine.rootObjects().value(0))   // Cancel in the confirm dialog
                for (auto *d : root->findChildren<QObject *>())
                    if (QByteArray(d->metaObject()->className()).startsWith("ConfirmTxDialog"))
                        QMetaObject::invokeMethod(d, "close");
            setProp("page", "tokens");
        });
        step(1200, [this] { shot("tokens-after"); m_mgr.closeWallet(); });
        // mainnet: nothing token-related
        step(1500, [this, walletDir, seed] {
            m_mgr.restoreFromSeed(walletDir, QStringLiteral("main"), QStringLiteral("demo"), seed, 0,
                                  m_mgr.estimateHeightForDate(0, QDate::currentDate().addDays(-90).toString(Qt::ISODate)), {});
        });
        step(12000, [this] {
            auto *w = m_mgr.wallet();
            check(w && w->netType() == 0 && !w->tokensEnabled() && w->tokens().isEmpty(), "mainnet wallet has no tokens");
            if (w) {
                watch(w);
                w->createTransaction({QVariantMap{{"address", w->primaryAddress()}, {"amount", QStringLiteral("1")}}}, false,
                                     QStringLiteral("00ff"));
            }
            setProp("page", "tokens");
        });
        step(900, [this] {
            check(m_lastError.startsWith(QLatin1String("Unknown token")), "mainnet refuses a token transfer");
            shot("tokens-mainnet");
            qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            QCoreApplication::exit(m_failures ? 1 : 0);
        });
        next();
    }
    // BELDEX_GUI_TOUR=tokens-real (real build, testnet node): a new testnet wallet syncs, reads the chain's token
    // registry, and runs core's token calls up to (never including) broadcasting. Needs no funds: with an empty
    // wallet each call must come back with core's error instead of a transaction.
    void startRealTokens()
    {
        m_walletPw = QStringLiteral("x");
        const QString walletDir = tourWalletDir();
        const int minutes = qEnvironmentVariableIntValue("BELDEX_GUI_TOUR_MINUTES") > 0 ? qEnvironmentVariableIntValue("BELDEX_GUI_TOUR_MINUTES") : 15;
        step(500, [this, walletDir] { m_mgr.createWallet(walletDir, QStringLiteral("tok"), QStringLiteral("x"), 1); });
        step(5000, [this, minutes] {
            auto *w = m_mgr.wallet();
            check(w && w->netType() == 1 && w->tokensEnabled(), "testnet wallet with tokens enabled");
            if (w)
                watch(w);
            waitSynced(0, minutes * 20, [this] { check(m_mgr.wallet() && m_mgr.wallet()->synchronized(), "testnet wallet synced"); });
        });
        step(1000, [this] { m_regClock.start(); waitRegistry(0); });
        step(500, [this] {
            auto *w = m_mgr.wallet();
            auto *reg = w->tokenRegistry();
            qInfo("tour:   registry: %d tokens in %lld s, error='%s'", reg->count(), m_regClock.elapsed() / 1000, qPrintable(reg->error()));
            check(reg->count() >= 600 && reg->error().isEmpty(), "token registry read from the node (600+ tokens)");
            check(w->ownerKeyOf(w->primaryAddress()) == w->spendPublicKey() && w->spendPublicKey().size() == 64,
                  "our address decodes to our spend key");
            const QVariantMap first = reg->search({}, {}, 1).value(0).toMap();
            m_tokId = first.value("tokenId").toString();
            check(!m_tokId.isEmpty() && reg->search(first.value("ticker").toString()).size() >= 1, "search by ticker finds a token");
            check(reg->search({}, first.value("owner").toString(), 1000).size() >= 1, "tokens_by_owner finds that token's owner");
            check(w->tokenMeta(m_tokId).value("decimals").toInt() >= 0, "decimals known for registry tokens");
            setProp("page", "tokens");
            m_lastError.clear();
            w->registerToken({{"ticker", "GUITEST"}, {"fullName", "GUI test"}, {"decimals", "2"}, {"maxSupply", "1000"}, {"supply", "10"}});
        });
        step(8000, [this] {
            shot("tokens-real-page");
            check(!m_tx && !m_lastError.isEmpty(), "register: core answers (no funds) without a transaction");
            m_lastError.clear();
            m_mgr.wallet()->createTransaction({QVariantMap{{"address", m_mgr.wallet()->primaryAddress()}, {"amount", QStringLiteral("1")}}},
                                              false, m_tokId);
        });
        step(8000, [this] {
            check(!m_tx && !m_lastError.isEmpty(), "token transfer: core answers (no balance) without a transaction");
            m_lastError.clear();
            m_mgr.wallet()->sweep(m_tokId, {}, false);
        });
        step(8000, [this] {
            check(!m_tx && !m_lastError.isEmpty(), "token sweep: core answers (nothing to sweep)");
            m_lastError.clear();
            m_mgr.wallet()->burnToken(m_tokId, QStringLiteral("1"));
        });
        step(8000, [this] {
            check(!m_tx && !m_lastError.isEmpty(), "burn: core answers (no balance)");
            check(m_mgr.wallet()->tokens().isEmpty(), "new wallet holds no tokens");
            m_mgr.closeWallet();
        });
        step(3000, [this, walletDir] { m_mgr.openWallet(QDir(walletDir).filePath(QStringLiteral("tok/tok")), QStringLiteral("x"), 1); });
        step(4000, [this] {
            auto *w = m_mgr.wallet();
            check(w && w->tokenRegistry()->count() >= 600, "reopened wallet lists tokens from the saved registry at once");
            qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            QCoreApplication::exit(m_failures ? 1 : 0);
        });
        next();
    }
    // BELDEX_GUI_TOUR=tokens-chain (real build): real, funded token transactions on a private testnet.
    //   BELDEX_GUI_TOUR_NODE       node RPC (default 127.0.0.1:28081); something must be mining on it
    //   BELDEX_GUI_TOUR_SEED_A     funded testnet wallet (needs 250+ unlocked BDX: registering burns 100 and locks
    //                              another 100 as collateral for ~6 months)
    //   BELDEX_GUI_TOUR_SEED_B     second testnet wallet (receives tokens, then ownership)
    //   BELDEX_GUI_TOUR_RESTORE_HEIGHT  where wallet A starts scanning (default 0)
    // A registers a new token (checking the 100 BDX collateral is locked), mints, sends some to B, burns, updates its metadata, sweeps the rest to B and
    // hands B ownership; then B is opened and must hold the tokens and be able to mint. Each step waits for
    // the chain (balances unlocked, registry updated). Run with XDG_CONFIG_HOME/XDG_DATA_HOME set to a scratch
    // folder: it changes the testnet node setting.
    void startChainTokens()
    {
        m_walletPw = QStringLiteral("x");
        const QString walletDir = tourWalletDir();
        const QString node = qEnvironmentVariable("BELDEX_GUI_TOUR_NODE", QStringLiteral("127.0.0.1:28081"));
        const QString seedA = qEnvironmentVariable("BELDEX_GUI_TOUR_SEED_A");
        const QString seedB = qEnvironmentVariable("BELDEX_GUI_TOUR_SEED_B");
        const double fromHeight = qEnvironmentVariableIntValue("BELDEX_GUI_TOUR_RESTORE_HEIGHT");
        m_ticker = QStringLiteral("GT%1").arg(QDateTime::currentSecsSinceEpoch() % 1000000);
        setAppSetting("testnetNodeMode", QStringLiteral("remote"));
        setAppSetting("testnetNode", node);
        qInfo("tour: node %s, new token %s", qPrintable(node), qPrintable(m_ticker));

        step(500, [this, walletDir, seedA, fromHeight] {
            m_mgr.restoreFromSeed(walletDir, QStringLiteral("a"), QStringLiteral("x"), seedA, 1, fromHeight, {});
        });
        step(5000, [this] {
            auto *w = m_mgr.wallet();
            check(w && w->netType() == 1 && w->tokensEnabled(), "wallet A open on testnet with tokens");
            if (!w)
                return;
            watch(w);
            setProp("page", "tokens");
            waitSynced(0, 600, [this] { check(m_mgr.wallet()->synchronized(), "wallet A synced"); });
        });
        // The sends need B's address and spend key: restore B (from the current height), note them, back to A.
        step(500, [this] {
            auto *w = m_mgr.wallet();
            m_startHeight = quint64(w->daemonHeight());
            qInfo("tour:   A %s height %.0f, BDX %s unlocked of %s, tokens held: %lld", qPrintable(w->primaryAddress()),
                  w->blockHeight(), qPrintable(w->unlockedBalance()), qPrintable(w->balance()), qlonglong(w->tokens().size()));
            m_mgr.closeWallet();
        });
        step(2000, [this, walletDir, seedB] {
            m_mgr.restoreFromSeed(walletDir, QStringLiteral("b"), QStringLiteral("x"), seedB, 1, double(m_startHeight), {});
        });
        step(1000, [this] { waitForQuiet([this] { return m_mgr.wallet() && m_mgr.wallet()->spendPublicKey().size() == 64; }, 120); });
        step(200, [this] {
            auto *w = m_mgr.wallet();
            m_addrB = w ? w->primaryAddress() : QString();
            m_keyB = w ? w->spendPublicKey() : QString();
            qInfo("tour:   B address %s spend key %s", qPrintable(m_addrB), qPrintable(m_keyB));
            check(!m_addrB.isEmpty() && m_keyB.size() == 64, "wallet B restored (address and spend key)");
            m_mgr.closeWallet();
        });
        step(2000, [this, walletDir] { m_mgr.openWallet(QDir(walletDir).filePath(QStringLiteral("a/a")), QStringLiteral("x"), 1); });
        step(4000, [this] {
            auto *w = m_mgr.wallet();
            check(w && w->netType() == 1, "wallet A reopened");
            watch(w);
            setProp("page", "tokens");
            waitFor([this] { return bdx(m_mgr.wallet()->unlockedBalance()) >= 250; }, 300, "A has 250+ unlocked BDX");
        });
        step(200, [this] { waitBdx(); });
        step(500, [this] {
            auto *w = m_mgr.wallet();
            qInfo("tour:   A BDX unlocked %s", qPrintable(w->unlockedBalance()));
            clearTx();
            w->registerToken({{"ticker", m_ticker}, {"fullName", "GUI test token"}, {"decimals", "2"}, {"maxSupply", "1000000"},
                              {"supply", "1000"}, {"metaInfo", "made by the beldex-gui tokens-chain tour"}});
            waitTx();
        });
        step(200, [this] {
            check(m_tx && m_tx->kind() == QLatin1String("token-register") && m_tx->unit() == m_ticker && m_tx->tokenId().size() == 64,
                  "register: transaction built with ticker and token id");
            if (!m_tx)
                return;
            m_tokId = m_tx->tokenId();
            qInfo("tour:   token id %s, fee %s BDX", qPrintable(m_tokId), qPrintable(m_tx->fee()));
            shot("chain-confirm-register");
            commitAndWait();
        });
        step(200, [this] {
            check(m_commitOk == 1, "register: broadcast accepted by the node");
            waitFor([this] { return held(m_ticker, true) == QLatin1String("1,000.00"); }, 600, "A holds 1,000.00 (initial supply, unlocked)");
        });
        // The app asks the node about a held token it doesn't know yet; that takes a moment after it arrives.
        step(200, [this] { waitFor([this] { return !supply().isEmpty(); }, 60, "the app looks up the new token in the registry"); });
        step(200, [this] { waitBdx(); });
        step(200, [this] {
            auto *w = m_mgr.wallet();
            const QVariantMap t = w->tokenRegistry()->get(m_tokId);
            qInfo("tour:   registry: %s", qPrintable(QString::fromUtf8(QJsonDocument::fromVariant(t).toJson(QJsonDocument::Compact))));
            check(t.value("ticker") == m_ticker && t.value("fullName") == QLatin1String("GUI test token"), "registry has ticker and name");
            check(t.value("owner").toString().compare(w->spendPublicKey(), Qt::CaseInsensitive) == 0, "registry owner is wallet A");
            check(t.value("supply") == QLatin1String("1,000.00") && t.value("decimals").toInt() == 2, "registry supply 1,000.00, 2 decimals");
            bool owned = false;
            for (const auto &v : w->ownedTokens())
                owned = owned || v.toMap().value("tokenId") == m_tokId;
            check(owned, "token listed under Your tokens");
            const double locked = bdx(w->lockedBalance());
            qInfo("tour:   A BDX locked after registering: %s", qPrintable(w->lockedBalance()));
            check(locked >= 100, "registration locks 100 BDX of collateral");
            clearTx();
            w->mintToken(m_tokId, QStringLiteral("500"));
            waitTx();
        });
        step(200, [this] {
            check(m_tx && m_tx->kind() == QLatin1String("token-mint") && m_tx->unit() == m_ticker, "mint: transaction built");
            commitAndWait();
        });
        step(200, [this] {
            check(m_commitOk == 1, "mint: broadcast accepted");
            waitFor([this] { return held(m_ticker, true) == QLatin1String("1,500.00") && supply() == QLatin1String("1,500.00"); }, 600,
                    "A holds 1,500.00 and supply is 1,500.00");
        });
        step(200, [this] { waitBdx(); });
        step(200, [this] {
            clearTx();
            m_mgr.wallet()->createTransaction({QVariantMap{{"address", m_addrB}, {"amount", QStringLiteral("250.5")}}}, false, m_tokId);
            waitTx();
        });
        step(200, [this] {
            check(m_tx && m_tx->unit() == m_ticker && m_tx->tokenId() == m_tokId, "send 250.5 to B: transaction built in token units");
            if (m_tx)
                qInfo("tour:   confirm shows %s %s, fee %s BDX", qPrintable(m_tx->amount()), qPrintable(m_tx->unit()), qPrintable(m_tx->fee()));
            shot("chain-confirm-send");
            commitAndWait();
        });
        step(200, [this] {
            check(m_commitOk == 1, "token send: broadcast accepted");
            waitFor([this] { return held(m_ticker, true) == QLatin1String("1,249.50"); }, 600, "A holds 1,249.50 after sending 250.50");
        });
        step(200, [this] { waitBdx(); });
        step(200, [this] {
            clearTx();
            m_mgr.wallet()->createTransaction({QVariantMap{{"address", m_addrB}, {"amount", QStringLiteral("20")}}}, false);
            waitTx();
        });
        step(200, [this] { check(m_tx && m_tx->unit() == QLatin1String("BDX"), "send 20 BDX to B: built"); commitAndWait(); });
        step(200, [this] { waitBdx(); });
        step(200, [this] {
            check(m_commitOk == 1, "BDX send: broadcast accepted");
            clearTx();
            m_mgr.wallet()->burnToken(m_tokId, QStringLiteral("49.5"));
            waitTx();
        });
        step(200, [this] { check(m_tx && m_tx->kind() == QLatin1String("token-burn"), "burn 49.5: transaction built"); commitAndWait(); });
        step(200, [this] {
            check(m_commitOk == 1, "burn: broadcast accepted");
            waitFor([this] { return held(m_ticker, true) == QLatin1String("1,200.00"); }, 600, "A holds 1,200.00 after burning 49.50");
        });
        step(3000, [this] {
            m_mgr.wallet()->tokenRegistry()->refreshToken(m_tokId);
        });
        step(200, [this] { waitBdx(); });
        step(3000, [this] {
            qInfo("tour:   supply after burn: %s", qPrintable(supply()));
            check(supply() == QLatin1String("1,450.50"), "burn lowers the supply to 1,450.50");
            clearTx();
            m_mgr.wallet()->updateToken(m_tokId, QStringLiteral("updated by the beldex-gui tokens-chain tour"), {});
            waitTx();
        });
        step(200, [this] { check(m_tx && m_tx->kind() == QLatin1String("token-update"), "update metadata: transaction built"); commitAndWait(); });
        step(200, [this] {
            check(m_commitOk == 1, "update: broadcast accepted");
            waitFor([this] {
                m_mgr.wallet()->tokenRegistry()->refreshToken(m_tokId);
                return m_mgr.wallet()->tokenRegistry()->get(m_tokId).value("metaInfo") ==
                       QLatin1String("updated by the beldex-gui tokens-chain tour");
            }, 600, "registry shows the new metadata");
        });
        step(200, [this] {
            setProp("page", "history");
            m_mgr.wallet()->refreshAll();
        });
        step(200, [this] { waitBdx(); });
        step(2000, [this] {
            auto *w = m_mgr.wallet();
            QSet<QString> kinds;
            bool outInUnits = false;
            for (int i = 0; i < w->history()->rowCount(); ++i) {
                const QVariantMap r = w->history()->get(i);
                if (r.value("tokenId") != m_tokId)
                    continue;
                kinds << r.value("kind").toString();
                qInfo("tour:   history %-15s %s %s", qPrintable(r.value("kind").toString()), qPrintable(r.value("amount").toString()),
                      qPrintable(r.value("unit").toString()));
                outInUnits = outInUnits || (r.value("kind") == QLatin1String("out") && r.value("unit") == m_ticker);
            }
            check(kinds.contains("token-register") && kinds.contains("token-mint") && kinds.contains("token-burn") &&
                      kinds.contains("token-update"), "history lists register, mint, burn and update");
            check(outInUnits, "history shows the token send in token units");
            shot("chain-history-a");
            setProp("page", "tokens");
            clearTx();
            w->sweep(m_tokId, m_addrB, false);
            waitTx();
        });
        step(1500, [this] {
            shot("chain-confirm-sweep");
            check(m_tx && m_tx->kind() == QLatin1String("sweep") && m_tx->unit() == m_ticker, "sweep token to B: transaction built");
            commitAndWait();
        });
        step(200, [this] {
            check(m_commitOk == 1, "sweep: broadcast accepted");
            waitFor([this] { const QString h = held(m_ticker, false); return h.isEmpty() || h == QLatin1String("0.00"); }, 600,
                    "A holds none after the sweep");
        });
        step(200, [this] { waitBdx(); });
        step(200, [this] {
            clearTx();
            m_mgr.wallet()->updateToken(m_tokId, QStringLiteral("updated by the beldex-gui tokens-chain tour"), m_addrB);
            waitTx();
        });
        step(200, [this] { check(m_tx && m_tx->kind() == QLatin1String("token-update"), "hand ownership to B: transaction built"); commitAndWait(); });
        step(200, [this] {
            check(m_commitOk == 1, "ownership update: broadcast accepted");
            waitFor([this] {
                m_mgr.wallet()->tokenRegistry()->refreshToken(m_tokId);
                return m_mgr.wallet()->tokenRegistry()->get(m_tokId).value("owner").toString().compare(m_keyB, Qt::CaseInsensitive) == 0;
            }, 600, "registry owner is now B");
        });
        step(3000, [this] {
            bool owned = false;
            for (const auto &v : m_mgr.wallet()->ownedTokens())
                owned = owned || v.toMap().value("tokenId") == m_tokId;
            check(!owned, "A no longer lists the token as its own");
            shot("chain-tokens-a");
            m_mgr.closeWallet();
        });
        step(2000, [this, walletDir] { m_mgr.openWallet(QDir(walletDir).filePath(QStringLiteral("b/b")), QStringLiteral("x"), 1); });
        step(4000, [this] {
            auto *w = m_mgr.wallet();
            check(w && w->primaryAddress() == m_addrB, "wallet B open");
            watch(w);
            setProp("page", "tokens");
            waitFor([this] { return held(m_ticker, true) == QLatin1String("1,450.50") && bdx(m_mgr.wallet()->unlockedBalance()) >= 20; },
                    900, "B holds 1,450.50 of the token and 20 BDX, unlocked");
        });
        step(200, [this] { waitBdx(); });
        step(3000, [this] {
            auto *w = m_mgr.wallet();
            bool owned = false;
            for (const auto &v : w->ownedTokens())
                owned = owned || v.toMap().value("tokenId") == m_tokId;
            check(owned, "B lists the token as its own");
            int in = 0;
            for (int i = 0; i < w->history()->rowCount(); ++i) {
                const QVariantMap r = w->history()->get(i);
                if (r.value("tokenId") == m_tokId && r.value("incoming").toBool() && r.value("unit") == m_ticker)
                    ++in;
            }
            check(in >= 2, "B's history shows the 2 incoming token transfers in token units");
            shot("chain-tokens-b");
            clearTx();
            w->mintToken(m_tokId, QStringLiteral("1"));
            waitTx();
        });
        step(200, [this] { check(m_tx && m_tx->kind() == QLatin1String("token-mint"), "B (new owner) can mint: built"); commitAndWait(); });
        step(200, [this] {
            check(m_commitOk == 1, "B's mint: broadcast accepted");
            waitFor([this] { return held(m_ticker, true) == QLatin1String("1,451.50"); }, 600, "B holds 1,451.50 after minting 1");
        });
        step(1000, [this] {
            shot("chain-done");
            m_mgr.closeWallet();
            qInfo("tour: UI stalls >300ms: %d, longest %lld ms", m_stalls, m_maxStall);
            qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            QCoreApplication::exit(m_failures ? 1 : 0);
        });
        next();
    }
    // Polls `done` every 3 s (up to maxSec), records the check, then resumes the tour.
    void waitFor(std::function<bool()> done, int maxSec, const char *what, int waited = 0)
    {
        m_hold = true;
        const bool ok = m_mgr.wallet() && done();
        if (ok || waited >= maxSec) {
            qInfo("tour:   (%d s)", waited);
            check(ok, what);
            m_hold = false;
            if (!ok)
                return stopTour();
            if (waited > 0)   // finished on the first poll: the step itself goes on
                next();
            return;
        }
        // Debug aid: BELDEX_GUI_TOUR_ABORT_ON_STALL=1 aborts (for a debugger) once the wallet height stops moving for 60 s.
        if (auto *w = m_mgr.wallet(); w && qEnvironmentVariableIsSet("BELDEX_GUI_TOUR_ABORT_ON_STALL")) {
            const quint64 h = quint64(w->blockHeight());
            m_stuckSec = h == m_lastHeight ? m_stuckSec + 3 : 0;
            m_lastHeight = h;
            if (m_stuckSec >= 60) {
                qWarning("tour: wallet height stuck at %llu for 60 s (node %.0f), aborting", (unsigned long long)h, w->daemonHeight());
                std::abort();
            }
        }
        if (waited % 30 == 0 && m_mgr.wallet())
            qInfo("tour:   waiting: %s (height %.0f, %s held %s)", what, m_mgr.wallet()->blockHeight(), qPrintable(m_ticker),
                  qPrintable(held(m_ticker, false)));
        QTimer::singleShot(3000, this, [this, done, maxSec, what, waited] { waitFor(done, maxSec, what, waited + 3); });
    }
    // Every transaction locks its BDX change for 10 blocks; wait until some BDX is unlocked for the next fee.
    void waitBdx()
    {
        waitForQuiet([this] { return bdx(m_mgr.wallet()->unlockedBalance()) >= 10; }, 300);
    }
    void clearTx()
    {
        m_tx = nullptr;
        m_lastError.clear();
    }
    // Waits for the wallet action started after clearTx() to give a transaction or an error.
    void waitTx()
    {
        waitForQuiet([this] { return m_tx || !m_lastError.isEmpty(); }, 120);
    }
    void commitAndWait()
    {
        m_commitOk = -1;
        if (!m_tx) {
            check(false, qPrintable(QStringLiteral("transaction built (wallet error: %1)").arg(m_lastError)));
            return stopTour();
        }
        approveAndCommit();
        m_tx = nullptr;
        waitForQuiet([this] { return m_commitOk != -1; }, 120);
    }
    // Approves the next transaction the way the confirmation dialog does (Settings › Security › "Approve every
    // transaction" is on by default): the wallet password, checked off the GUI thread. Waits up to 15 s.
    bool approveNext()
    {
        auto *sec = Security::instance();
        if (!sec || !sec->txApproval())
            return true;
        QEventLoop loop;
        bool ok = false;
        const auto c1 = connect(sec, &Security::approvalGranted, &loop, [&] { ok = true; loop.quit(); });
        const auto c2 = connect(sec, &Security::approvalFailed, &loop, [&](const QString &m) {
            qWarning("tour: approval failed: %s", qPrintable(m));
            loop.quit();
        });
        QTimer::singleShot(15000, &loop, &QEventLoop::quit);
        sec->approveWithPassword(m_walletPw);
        loop.exec();
        disconnect(c1);
        disconnect(c2);
        check(ok, "transaction approved with the wallet password");
        return ok;
    }
    // Approves m_tx and commits it. An open confirmation dialog commits by itself once approved (as for a user who
    // touched the reader or typed the password there); only when nothing took it is it committed here.
    void approveAndCommit()
    {
        auto *sec = Security::instance();
        if (sec && sec->txApproval()) {
            if (!approveNext() || !sec->hasApproval(m_mgr.wallet()->path()))
                return;
        }
        m_mgr.wallet()->commitTransaction(m_tx);
    }
    // A chain step failed: later steps depend on it, so stop here.
    void stopTour()
    {
        m_i = m_steps.size();
        m_hold = true;
        if (m_mgr.walletOpen())
            m_mgr.closeWallet();
        qInfo("tour: FAILED (%d failure%s)", m_failures, m_failures == 1 ? "" : "s");
        QCoreApplication::exit(1);
    }
    // Like waitFor, without recording a check (the next step checks the outcome).
    void waitForQuiet(std::function<bool()> done, int maxSec, int waited = 0)
    {
        m_hold = true;
        if (done() || waited >= maxSec) {
            m_hold = false;
            if (waited > 0)
                next();
            return;
        }
        QTimer::singleShot(1000, this, [this, done, maxSec, waited] { waitForQuiet(done, maxSec, waited + 1); });
    }
    // Balance of a token by ticker ("" if not held); unlockedOnly: only once all of it is unlocked.
    QString held(const QString &ticker, bool unlockedOnly)
    {
        for (const auto &v : m_mgr.wallet()->tokens()) {
            const QVariantMap m = v.toMap();
            if (m.value("ticker") == ticker)
                return unlockedOnly && m.value("locked").toBool() ? QString() : m.value("balance").toString();
        }
        return {};
    }
    QString supply()
    {
        return m_mgr.wallet()->tokenRegistry()->get(m_tokId).value("supply").toString();
    }
    static double bdx(QString formatted) { return formatted.remove(QLatin1Char(',')).toDouble(); }

    void waitRegistry(int i)
    {
        m_hold = true;
        auto *w = m_mgr.wallet();
        auto *reg = w ? w->tokenRegistry() : nullptr;
        if (!reg || (!reg->loading() && reg->count() > 0) || i > 120) {
            m_hold = false;
            next();
            return;
        }
        if (i % 5 == 0)
            qInfo("tour:   registry %d / %d", reg->loaded(), reg->total());
        QTimer::singleShot(2000, this, [this, i] { waitRegistry(i + 1); });
    }

    void watch(Wallet *w)
    {
        connect(w, &Wallet::transactionCreated, this, [this](PendingTransaction *tx) { m_tx = tx; });
        connect(w, &Wallet::transactionCommitted, this, [this](bool ok, const QString &msg, const QStringList &ids) {
            m_commitOk = ok ? 1 : 0;
            qInfo("tour:   commit %s: %s %s", ok ? "ok" : "FAILED", qPrintable(msg), qPrintable(ids.join(' ')));
        });
        connect(w, &Wallet::error, this, [this](const QString &e) {
            m_lastError = e;
            qInfo("tour:   wallet error: %s", qPrintable(e));
        });
    }
    void commitLast()
    {
        if (m_tx)
            approveAndCommit();
        m_tx = nullptr;
    }
    static QString tokenId(Wallet *w, const char *ticker)
    {
        for (const auto &v : w->tokenRegistry()->search(QString::fromLatin1(ticker)))
            if (v.toMap().value("ticker") == QLatin1String(ticker))
                return v.toMap().value("tokenId").toString();
        return {};
    }
    static QString balanceOf(Wallet *w, const char *ticker)
    {
        for (const auto &v : w->tokens())
            if (v.toMap().value("ticker") == QLatin1String(ticker))
                return v.toMap().value("balance").toString();
        return {};
    }

    void startReal()
    {
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("tokens-real")) {
            startRealTokens();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("nodes")) {
            startNodes();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("ram")) {
            startRam();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("security")) {
            startSecurity();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("recover")) {
            startRecover();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("secrets")) {
            startSecrets();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("history-dump")) {
            startHistoryDump();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("tokens-chain")) {
            startChainTokens();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("switch")) {
            startSwitch();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("testnet-local")) {
            startLocalNode(1);
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("devnet-local")) {
            startLocalNode(2);
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("mainnet-local")) {
            startLocalNode(0);
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("cli")) {
            startCli();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("names")) {
            startNames();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("queue")) {
            startQueue();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("files")) {
            startFiles();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("locks")) {
            startLocks();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("restored")) {
            startRestored();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("finger")) {
            startFinger();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("values")) {
            startValues();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("midscan")) {
            startMidScan();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("resume")) {
            startResume();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("reopen")) {
            startReopen();
            return;
        }
        if (qEnvironmentVariable("BELDEX_GUI_TOUR") == QLatin1String("restore")) {
            startRestoreSync();
            return;
        }
        const QString walletDir = tourWalletDir();
        step(1500, [this] { shot("01-wizard"); });
        step(100, [this, walletDir] {
            setProp("wizardHold", true);
            m_mgr.createWallet(walletDir, QStringLiteral("smoke"), QStringLiteral("smoke"), 0);
        });
        step(6000, [this] {
            shot("02-new-wallet-seed");
            check(m_mgr.walletOpen(), "wallet created through WalletManager");
            check(m_mgr.newWalletSeed().split(' ', Qt::SkipEmptyParts).size() == 25, "seed shown has 25 words");
            m_mgr.clearNewWalletSeed();
            setProp("wizardHold", false);
            setProp("page", "overview");
        });
        step(25000, [this] {
            shot("03-overview");
            auto *w = m_mgr.wallet();
            check(w && w->primaryAddress().startsWith(QStringLiteral("bx")), "primary address is bx…");
            check(w && w->connected(), "connected to node");
            check(w && w->daemonHeight() > 5000000, "network height read");
            check(w && w->synchronized(), "new wallet synchronized");
            if (w)
                qInfo("tour: node %s height %.0f wallet height %.0f hf v%d", qPrintable(w->daemonAddress()),
                      w->daemonHeight(), w->blockHeight(), w->hardFork());
        });
        const char *pages[] = {"send", "receive", "history", "staking", "bns", "contacts", "settings"};
        int n = 4;
        for (const char *p : pages) {
            const QString page = QString::fromLatin1(p);
            const QString name = QStringLiteral("%1-%2").arg(n++, 2, 10, QLatin1Char('0')).arg(page);
            step(300, [this, page] { setProp("page", page); });
            step(1200, [this, name] { shot(name); });
        }
        step(100, [this] {
            if (auto *w = m_mgr.wallet())
                w->addSubaddress(QStringLiteral("tour"));
            setProp("page", "receive");
        });
        step(4000, [this] {   // adding a subaddress also saves the wallet file
            shot("11-receive-subaddress");
            check(m_mgr.wallet() && m_mgr.wallet()->subaddresses().size() == 2, "subaddress added");
            // Regression: with no reachable node, core throws no_connection_to_daemon out of
            // estimateTransactionFee & co. That used to abort the app (QUnhandledException).
            if (auto *w = m_mgr.wallet()) {
                connect(w, &Wallet::error, this, [this](const QString &e) { ++m_walletErrors; qInfo("tour: wallet error: %s", qPrintable(e)); });
                w->connectToDaemon(QStringLiteral("127.0.0.1:1"));
            }
        });
        step(4000, [this] {
            if (auto *w = m_mgr.wallet()) {
                w->estimateFee(1, false);
                w->stake(QString(64, QLatin1Char('a')), QStringLiteral("1"));
                w->refreshAll();
            }
        });
        step(4000, [this] {
            shot("12-node-down");
            check(m_mgr.walletOpen(), "app survives core exceptions with the node down");
            check(m_walletErrors > 0, "node-down errors reported to the UI");
            m_mgr.closeWallet();
        });
        step(1000, [this] {
            check(!m_mgr.walletOpen(), "wallet closed");
            qInfo("tour: UI stalls >300ms: %d, longest %lld ms", m_stalls, m_maxStall);
            qInfo("tour: %s (%d failure%s)", m_failures ? "FAILED" : "OK", m_failures, m_failures == 1 ? "" : "s");
            QCoreApplication::exit(m_failures ? 1 : 0);
        });
        next();
    }

private:
    void check(bool ok, const char *what)
    {
        qInfo("tour: %s  %s", ok ? "PASS" : "FAIL", what);
        if (!ok)
            ++m_failures;
    }
    std::shared_ptr<bool> m_toolGot;
    QMetaObject::Connection m_payConn, m_errConn;
    std::shared_ptr<double> m_rescanLow;
    std::shared_ptr<bool> m_rescanEarly;
    void step(int delayMs, std::function<void()> fn) { m_steps.push_back({delayMs, std::move(fn)}); }
    // Look every `delayMs` until `ready`, for at most `seconds`; then go on either way (the next step checks).
    void waitFor(int delayMs, int seconds, std::function<bool()> ready)
    {
        auto left = std::make_shared<int>(seconds * 1000 / delayMs);
        step(delayMs, [this, ready, left] {
            if (!ready() && --*left > 0)
                --m_i;   // this step again
        });
    }
    // Payments of 3.25 BDX to somebody else (the test sends that amount), confirmed ones only if asked.
    int payments325(bool confirmed) const
    {
        int n = 0;
        if (m_mgr.wallet())
            for (const auto &t : m_mgr.wallet()->history()->all())
                n += !t.incoming && t.fee > 0 && (t.amount == 3250000000ULL || t.amount == 4250000000ULL) && (!confirmed || (!t.pending && t.blockHeight > 0));
        return n;
    }
    void next()
    {
        if (m_i >= m_steps.size())
            return;
        auto &s = m_steps[m_i++];
        QTimer::singleShot(s.first, this, [this, &s] {
            s.second();
            if (!m_hold)   // an async step (waitSynced) resumes the sequence itself
                next();
        });
    }
    void setProp(const char *name, const QVariant &v)
    {
        if (auto *app = m_engine.singletonInstance<QObject *>("BeldexGui", "App"))
            app->setProperty(name, v);
    }
    // <shots>/wallets, emptied for a fresh run -- but only if this tour created it (marker file). Pointed at a
    // folder that holds real wallets, the tour leaves it alone and uses a new folder next to it instead.
    QString tourWalletDir() const
    {
        static const QString marker = QStringLiteral(".beldex-gui-tour");
        QString dir = QDir(m_out).filePath(QStringLiteral("wallets"));
        if (QFileInfo::exists(QDir(dir).filePath(marker)))
            QDir(dir).removeRecursively();
        else if (QFileInfo::exists(dir))
            dir += QStringLiteral("-tour-") + QString::number(QDateTime::currentMSecsSinceEpoch());
        QDir().mkpath(dir);
        QFile f(QDir(dir).filePath(marker));
        f.open(QIODevice::WriteOnly);
        return dir;
    }
    void setWizardStep(const char *step)
    {
        if (m_engine.rootObjects().isEmpty())
            return;
        if (auto *wiz = m_engine.rootObjects().first()->findChild<QObject *>(QStringLiteral("wizard")))
            wiz->setProperty("step", QString::fromLatin1(step));
    }
    // BELDEX_GUI_TOUR_TEXTS=1: with every screenshot, what each visible text says and where, one JSON line each, in
    // <shots>/texts.jsonl. scripts/check-layout.py finds the ones that are cut off, overlap or are still English.
    void dumpTexts(const QString &shotName)
    {
        auto *win = qobject_cast<QQuickWindow *>(m_engine.rootObjects().value(0));
        if (!win)
            return;
        QFile f(m_out + QStringLiteral("/texts.jsonl"));
        if (!f.open(QIODevice::Append))
            return;
        std::function<void(QQuickItem *, QRectF, QString, QString, QString)> walk = [&](QQuickItem *it, QRectF seen, QString layer, QString box, QString panel) {
            if (!it->isVisible() || it->opacity() < 0.05)
                return;
            const QRectF at = it->mapRectToScene(QRectF(0, 0, it->width(), it->height()));
            const QString cls = QString::fromLatin1(it->metaObject()->className());
            if (cls.contains(QLatin1String("PopupItem")))
                layer = QStringLiteral("popup%1").arg(quintptr(it));
            if (it->clip())
                seen = seen.intersected(at);
            if (cls.startsWith(QLatin1String("Panel_QML")))
                panel = QStringLiteral("%1,%2").arg(at.left()).arg(at.right());
            if (it->inherits("QQuickAbstractButton"))
                box = QStringLiteral("%1,%2").arg(at.left()).arg(at.right());
            if (it->inherits("QQuickText")) {
                const QString text = it->property("text").toString();
                const double w = it->property("contentWidth").toDouble(), h = it->property("contentHeight").toDouble();
                const int align = it->property("effectiveHorizontalAlignment").toInt();
                double x = at.left();
                if (align == Qt::AlignRight) x = at.right() - w;
                else if (align == Qt::AlignHCenter) x = at.center().x() - w / 2;
                const QRectF ink(x, at.top(), w, h);
                if (!text.trimmed().isEmpty() && seen.intersects(ink))
                    f.write(QJsonDocument(QJsonObject{{"shot", shotName}, {"text", text}, {"x", x}, {"y", at.top()}, {"w", w}, {"h", h}, {"itemW", it->width()},
                                                      {"cut", it->property("truncated").toBool()}, {"layer", layer}, {"box", box}, {"panel", panel}, {"winW", win->width()}})
                                .toJson(QJsonDocument::Compact) + '\n');
            }
            for (QQuickItem *c : it->childItems())
                walk(c, seen, layer, box, panel);
        };
        walk(win->contentItem(), QRectF(0, 0, win->width(), win->height()), QStringLiteral("page"), QString(), QString());
    }

    void shot(const QString &name)
    {
        if (qEnvironmentVariableIsSet("BELDEX_GUI_TOUR_TEXTS"))
            dumpTexts(name);
        if (m_engine.rootObjects().isEmpty())
            return;
        if (auto *win = qobject_cast<QQuickWindow *>(m_engine.rootObjects().first())) {
            const QString f = QDir(m_out).filePath(name + QStringLiteral(".png"));
            win->grabWindow().save(f);
            qInfo("screenshot: %s", qPrintable(f));
        }
    }

    QQmlApplicationEngine &m_engine;
    WalletManager &m_mgr;
    QString m_out;
    std::vector<std::pair<int, std::function<void()>>> m_steps;
    std::shared_ptr<QStringList> m_seen = std::make_shared<QStringList>();
    size_t m_i = 0;
    int m_failures = 0;
    int m_walletErrors = 0;
    QElapsedTimer m_stallClock, m_runClock, m_quitClock;
    int m_stalls = 0;
    qint64 m_maxStall = 0;
    QString m_seed;
    quint64 m_tip = 0, m_h = 0, m_h2 = 0;
    bool m_hold = false;
    QString m_mainAddr, m_testAddr;
    QPointer<PendingTransaction> m_tx;
    QString m_walletPw;   // the tour wallet's password, for transaction approval
    QString m_uiWalletDir;
    qreal m_glideEarly = 0;
    bool m_switchFailed = false;
    QString m_lastError;
    QString m_tokId;
    QString m_ticker, m_addrB, m_keyB;
    quint64 m_startHeight = 0;
    int m_commitOk = -1;
    quint64 m_lastHeight = 0;
    int m_stuckSec = 0;
    QElapsedTimer m_regClock;
    quint64 m_scanHeightBeforeClose = 0;
};

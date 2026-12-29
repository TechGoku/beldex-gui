// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#include "Security.h"

#include "Biometric.h"
#include "Hardening.h"
#include "SecureStore.h"
#include "main/WindowChrome.h"
#include "libwalletqt/WalletManager.h"

#include <QCryptographicHash>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QSettings>
#include <QSet>
#include <QWindow>
#include <QtConcurrent>

#include <cmath>
#include <utility>
#include <vector>

#if defined(Q_OS_WIN)
#include <QAbstractNativeEventFilter>

#include <windows.h>
#include <wtsapi32.h>

namespace {
// Windows session events for Security::watchSession (the slots reuse the Linux handling).
class WinSessionFilter : public QAbstractNativeEventFilter {
public:
    bool nativeEventFilter(const QByteArray &type, void *message, qintptr *) override
    {
        if (type != "windows_generic_MSG" || !Security::instance())
            return false;
        const MSG *msg = static_cast<const MSG *>(message);
        if (msg->message == WM_WTSSESSION_CHANGE && (msg->wParam == WTS_SESSION_LOCK || msg->wParam == WTS_SESSION_UNLOCK))
            QMetaObject::invokeMethod(Security::instance(), "onScreenSaverActive", Qt::QueuedConnection,
                                      Q_ARG(bool, msg->wParam == WTS_SESSION_LOCK));
        else if (msg->message == WM_POWERBROADCAST && msg->wParam == PBT_APMSUSPEND)
            QMetaObject::invokeMethod(Security::instance(), "onPrepareForSleep", Qt::QueuedConnection, Q_ARG(bool, true));
        return false;   // never swallow the message
    }
};
}  // namespace
#endif

#if defined(Q_OS_LINUX)
#include <QDBusConnection>
#endif

namespace {
Security *s_instance = nullptr;

constexpr auto kNodePasswordKey = "node-rpc-password";
constexpr auto kQuickUnlockGroup = "quickUnlock";

// The most used passwords and the obvious wallet ones. Not exhaustive: length and variety do most of the work.
const QSet<QString> &commonPasswords()
{
    static const QSet<QString> s = [] {
        QSet<QString> out;
        for (const char *p : {"password", "password1", "password12", "password123", "passw0rd", "p@ssw0rd", "p@ssword",
                              "12345678", "123456789", "1234567890", "0123456789", "11111111", "00000000", "87654321",
                              "qwertyui", "qwertyuiop", "qwerty123", "asdfghjk", "asdfghjkl", "zxcvbnm1", "1q2w3e4r",
                              "1qaz2wsx", "qazwsxedc", "iloveyou", "sunshine", "princess", "football", "baseball",
                              "superman", "trustno1", "letmein1", "welcome1", "dragon12", "monkey12", "shadow12",
                              "master12", "abc12345", "abcd1234", "aaaaaaaa", "changeme", "computer", "internet",
                              "beldex", "beldex123", "beldex1234", "beldexwallet", "bdxwallet", "wallet123",
                              "mywallet", "mywallet1", "crypto123", "bitcoin1", "bitcoin123", "monero123", "secret12",
                              "secret123", "admin123", "administrator", "default1"})
            out.insert(QString::fromLatin1(p));
        return out;
    }();
    return s;
}

// Runs `work` on `pool` and hands its result to `done` on the GUI thread (in `ctx`).
template <typename R, typename W, typename D> void async(QThreadPool *pool, QObject *ctx, W work, D done)
{
    auto *watcher = new QFutureWatcher<R>(ctx);
    QObject::connect(watcher, &QFutureWatcher<R>::finished, ctx, [watcher, done = std::move(done)]() mutable {
        watcher->deleteLater();
        done(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(pool, std::move(work)));
}
}  // namespace

Security::Security(QObject *parent) : QObject(parent), m_bio(new BiometricAuth(this))
{
    Q_ASSERT(!s_instance);
    s_instance = this;
    m_pool.setMaxThreadCount(1);
    m_pool.setExpiryTimeout(-1);
    m_checkPool.setMaxThreadCount(1);

    m_idle.setSingleShot(true);
    connect(&m_idle, &QTimer::timeout, this, &Security::lock);
    QSettings st;
    m_autoLockMinutes = st.value(QStringLiteral("security/autoLockMinutes"), 5).toInt();
    m_txApproval = st.value(QStringLiteral("security/approveTransactions"), true).toBool();
    m_useBiometric = st.value(QStringLiteral("security/useBiometric"), true).toBool();
    if (qApp)
        qApp->installEventFilter(this);

    connect(m_bio, &BiometricAuth::prompt, this, [this](const QString &m) {
        m_bioPrompt = m;
        emit biometricStateChanged();
    });

    if (auto *wm = WalletManager::instance())
        connect(wm, &WalletManager::walletChanged, this, [this] {
            clearApproval();       // an approval belongs to the wallet it was given for
            if (!WalletManager::instance()->walletOpen())
                setLocked(false);  // the lock belongs to an open wallet
            else if (m_screenSaverActive || std::exchange(m_lockWhenOpened, false))
                setLocked(true);   // the screen was locked, or the computer slept, while it was opening
            resetIdle();
        });

    // What this machine offers, and the node password, without blocking the start.
    struct Caps {
        bool store = false, bio = false;
        QString bioName;
        QString nodePassword;
    };
    async<Caps>(&m_pool, this,
                [] {
                    Caps c;
                    c.store = bdx::secure::available();
                    c.bio = BiometricAuth::available(&c.bioName);
                    if (c.store)
                        if (auto v = bdx::secure::read(QString::fromLatin1(kNodePasswordKey))) {
                            c.nodePassword = QString::fromUtf8(*v);
                            bdx::secure::wipe(*v);
                        }
                    return c;
                },
                [this](Caps c) {
                    m_capsKnown = true;
                    m_storeAvailable = c.store;
                    m_bioAvailable = c.bio && c.store;  // opening a wallet with it needs both
                    m_bioPresent = c.bio;               // unlock and approval of an open wallet need only the OS check
                    m_bioName = c.bioName;
                    emit capabilitiesChanged();
                    emit useBiometricChanged();   // biometricConfirm depends on what was just found
                    if (m_nodePassword.isEmpty() && !c.nodePassword.isEmpty()) {
                        m_nodePassword = c.nodePassword;
                        emit nodePasswordChanged();
                        emit nodePasswordLoaded();
                    }
                    bdx::secure::wipe(c.nodePassword);
                });
    watchSession();
}

Security::~Security()
{
    m_checkPool.waitForDone();
    m_pool.waitForDone();
    bdx::secure::wipe(m_nodePassword);
    s_instance = nullptr;
}

Security *Security::create(QQmlEngine *, QJSEngine *)
{
    QQmlEngine::setObjectOwnership(s_instance, QQmlEngine::CppOwnership);
    return s_instance;
}

Security *Security::instance() { return s_instance; }

bool Security::biometricBusy() const { return m_bio->running(); }
bool Security::biometricModal() const { return BiometricAuth::showsOwnDialog(); }

void Security::setAutoLockMinutes(int minutes)
{
    minutes = std::clamp(minutes, 0, 240);
    if (minutes == m_autoLockMinutes)
        return;
    m_autoLockMinutes = minutes;
    QSettings().setValue(QStringLiteral("security/autoLockMinutes"), minutes);
    resetIdle();
    emit autoLockMinutesChanged();
}

// --- password policy ------------------------------------------------------------------------------------------------

QVariantMap Security::passwordStrength(const QString &password) const
{
    const int len = int(password.size());
    bool lower = false, upper = false, digit = false, symbol = false, other = false;
    QSet<QChar> distinct;
    for (const QChar c : password) {
        distinct.insert(c);
        if (c.unicode() > 127) other = true;
        else if (c.isLower()) lower = true;
        else if (c.isUpper()) upper = true;
        else if (c.isDigit()) digit = true;
        else symbol = true;
    }
    int pool = (lower ? 26 : 0) + (upper ? 26 : 0) + (digit ? 10 : 0) + (symbol ? 33 : 0) + (other ? 100 : 0);
    // Entropy if every character were random from that pool, then discounted for patterns people use.
    double bits = len > 0 && pool > 0 ? len * std::log2(double(pool)) : 0;
    int runs = 0;  // steps of +1/-1 (abcd, 4321) or repeats (aaaa)
    for (int i = 1; i < len; ++i) {
        const int d = password.at(i).unicode() - password.at(i - 1).unicode();
        if (d == 0 || d == 1 || d == -1)
            ++runs;
    }
    if (len > 1)
        bits *= 1.0 - 0.7 * double(runs) / double(len - 1);
    if (distinct.size() <= 3)
        bits = std::min(bits, 10.0);
    const QString lowered = password.toLower();
    const bool common = commonPasswords().contains(lowered) || commonPasswords().contains(lowered.left(len - 1))
                        || lowered.contains(QLatin1String("password")) || lowered.contains(QLatin1String("qwerty"));
    if (common)
        bits = std::min(bits, 12.0);

    const int score = bits < 28 ? 0 : bits < 40 ? 1 : bits < 60 ? 2 : bits < 80 ? 3 : 4;
    //: how strong a password is
    static const char *labels[] = {QT_TR_NOOP("Very weak"), QT_TR_NOOP("Weak"), QT_TR_NOOP("Fair"), QT_TR_NOOP("Strong"), QT_TR_NOOP("Very strong")};
    QString hint;
    if (len == 0)
        hint.clear();  // the screen around it says what the password is for
    else if (len < kMinPasswordLength)
        hint = tr("Use at least %1 characters.").arg(kMinPasswordLength);
    else if (common)
        hint = tr("This password is too common. Choose something less guessable.");
    else if (score < 2)
        hint = tr("Make it longer, or mix in words, numbers and symbols. Four random words work well.");
    else if (score < 3)
        hint = tr("Acceptable. Longer is stronger.");
    const bool acceptable = len >= kMinPasswordLength && score >= 2 && !common;
    return {{QStringLiteral("score"), len == 0 ? 0 : score},
            {QStringLiteral("label"), len == 0 ? QString() : tr(labels[score])},
            {QStringLiteral("acceptable"), acceptable},
            {QStringLiteral("hint"), hint}};
}

// --- lock screen ----------------------------------------------------------------------------------------------------

QString Security::openWalletPath() const
{
    auto *wm = WalletManager::instance();
    return wm && wm->wallet() ? wm->wallet()->path() : QString();
}

void Security::setLocked(bool locked)
{
    if (locked == m_locked)
        return;
    m_locked = locked;
    if (locked) {
        setScreenCaptureBlocked(false);  // nothing secret stays on screen behind the lock
        clearApproval();
    }
    emit lockedChanged();
}

void Security::lock()
{
    if (openWalletPath().isEmpty())
        return;
    cancelBiometric();
    setLocked(true);
}

void Security::beginCheck()
{
    if (m_checking++ == 0)
        emit checkingChanged();
}

void Security::endCheck()
{
    if (--m_checking == 0)
        emit checkingChanged();
}

void Security::unlockWithPassword(const QString &password)
{
    const QString path = openWalletPath();
    if (path.isEmpty()) {
        setLocked(false);
        return;
    }
    beginCheck();
    auto pw = std::make_shared<QString>(password);
    async<bool>(&m_checkPool, this,
                [path, pw] {
                    const bool ok = WalletManager::instance()->verifyWalletPassword(path, *pw);
                    bdx::secure::wipe(*pw);
                    return ok;
                },
                [this, path](bool ok) {
                    endCheck();
                    if (openWalletPath() != path)
                        return;   // another wallet is open by now: this password says nothing about it
                    if (ok) {
                        setLocked(false);
                        resetIdle();
                    } else {
                        emit unlockFailed(tr("Wrong password"));
                    }
                });
}

void Security::resetIdle()
{
    if (m_autoLockMinutes > 0 && !openWalletPath().isEmpty() && !m_locked)
        m_idle.start(m_autoLockMinutes * 60 * 1000);
    else
        m_idle.stop();
}

bool Security::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::KeyPress:
    case QEvent::MouseButtonPress:
    case QEvent::MouseMove:
    case QEvent::Wheel:
    case QEvent::TouchBegin:
        if (m_idle.isActive() && m_idle.remainingTime() < m_idle.interval() - 1000)  // restart at most once a second
            m_idle.start();
        break;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

void Security::checkPasswordMissing()
{
    const QString path = openWalletPath();
    if (path.isEmpty())
        return;
    async<bool>(&m_checkPool, this, [path] { return WalletManager::instance()->verifyWalletPassword(path, QString()); },
                [this, path](bool empty) {
                    if (empty && openWalletPath() == path)
                        emit passwordMissing();
                });
}

void Security::watchSession()
{
#if defined(Q_OS_LINUX)
    // Screen locked (GNOME, KDE, Xfce, … through the freedesktop name) and about to suspend: lock the wallet too.
    auto session = QDBusConnection::sessionBus();
    for (const char *svc : {"org.freedesktop.ScreenSaver", "org.gnome.ScreenSaver"}) {
        const QString name = QString::fromLatin1(svc);
        session.connect(QString(), QString(), name, QStringLiteral("ActiveChanged"), this, SLOT(onScreenSaverActive(bool)));
    }
    QDBusConnection::systemBus().connect(QStringLiteral("org.freedesktop.login1"), QStringLiteral("/org/freedesktop/login1"),
                                         QStringLiteral("org.freedesktop.login1.Manager"), QStringLiteral("PrepareForSleep"),
                                         this, SLOT(onPrepareForSleep(bool)));
#elif defined(Q_OS_WIN)
    // Session locked (Win+L, lid, idle policy) and about to sleep: lock the wallet too. The session notifications go to
    // a window registered with WTSRegisterSessionNotification: the wallet window, once it exists.
    static WinSessionFilter filter;
    qApp->installNativeEventFilter(&filter);
    connect(qApp, &QGuiApplication::focusWindowChanged, this, [](QWindow *w) {
        static HWND registered = nullptr;
        if (!w || registered)
            return;
        registered = reinterpret_cast<HWND>(w->winId());
        WTSRegisterSessionNotification(registered, NOTIFY_FOR_THIS_SESSION);
    });
#endif
}

void Security::onScreenSaverActive(bool active)
{
    m_screenSaverActive = active;
    if (active) {
        cancelBiometric();   // the OS lock screen may want the reader
        lock();
    } else if (m_locked && biometricConfirm() && !BiometricAuth::showsOwnDialog()) {
        // Back at the desktop: offer the fingerprint at once, after the OS has let go of the reader.
        QTimer::singleShot(1500, this, [this] {
            if (m_locked && !m_screenSaverActive)
                unlockWithBiometric();
        });
    }
}

void Security::onPrepareForSleep(bool sleeping)
{
    if (!sleeping)
        return;
    auto *wm = WalletManager::instance();
    if (openWalletPath().isEmpty() && wm && wm->busy())
        m_lockWhenOpened = true;
    lock();
}

// --- quick unlock ---------------------------------------------------------------------------------------------------

QString Security::walletKey(const QString &walletPath)
{
    const QByteArray canonical = QFileInfo(walletPath).absoluteFilePath().toUtf8();
    return QStringLiteral("wallet-password:")
           + QString::fromLatin1(QCryptographicHash::hash(canonical, QCryptographicHash::Sha256).toHex());
}

bool Security::quickUnlockEnabled(const QString &walletPath) const
{
    if (!m_bioAvailable || walletPath.isEmpty())
        return false;
    QSettings st;
    return st.value(QString::fromLatin1(kQuickUnlockGroup) + QLatin1Char('/') + walletKey(walletPath).mid(16), false).toBool();
}

void Security::enableQuickUnlock(const QString &walletPath, const QString &password, bool background)
{
    if (!m_bioAvailable) {
        emit quickUnlockChanged(walletPath, false, tr("Not available on this system"));
        return;
    }
    // In the background (after an ordinary opening) a keyring waiting for its own password must not hold up unlocking or
    // approving, which wait while `checking`.
    if (!background)
        beginCheck();
    const QString key = walletKey(walletPath);
    const QString label = tr("Beldex Wallet: %1").arg(QFileInfo(walletPath).fileName());
    auto pw = std::make_shared<QString>(password);
    async<int>(&m_pool, this,
               [walletPath, pw, key, label]() -> int {
                   int r = 0;
                   if (!WalletManager::instance()->verifyWalletPassword(walletPath, *pw))
                       r = 1;
                   else {
                       QByteArray b = pw->toUtf8();
                       r = bdx::secure::write(key, b, label) ? 0 : 2;
                       bdx::secure::wipe(b);
                   }
                   bdx::secure::wipe(*pw);
                   return r;
               },
               [this, walletPath, key, background](int r) {
                   if (!background)
                       endCheck();
                   if (r == 0)
                       setQuickUnlockDeclined(walletPath, false);
                   if (r == 0)
                       QSettings().setValue(QString::fromLatin1(kQuickUnlockGroup) + QLatin1Char('/') + key.mid(16), true);
                   emit quickUnlockChanged(walletPath, r == 0,
                                           r == 0 ? QString() : r == 1 ? tr("Wrong password")
                                                                       : tr("The system keyring refused to store it"));
               });
}

static QString declinedKey(const QString &key) { return QStringLiteral("security/quickUnlockDeclined/") + key.mid(16); }

bool Security::quickUnlockDeclined(const QString &walletPath) const
{
    return QSettings().value(declinedKey(walletKey(walletPath)), false).toBool();
}

void Security::setQuickUnlockDeclined(const QString &walletPath, bool declined)
{
    if (declined)
        QSettings().setValue(declinedKey(walletKey(walletPath)), true);
    else
        QSettings().remove(declinedKey(walletKey(walletPath)));
}

void Security::openAndRemember(const QString &walletPath, const QString &password, int netType)
{
    auto *wm = WalletManager::instance();
    auto pw = std::make_shared<QString>(password);
    auto conns = std::make_shared<std::vector<QMetaObject::Connection>>();
    auto done = [conns, pw] {
        for (const auto &c : *conns)
            disconnect(c);
        bdx::secure::wipe(*pw);
    };
    conns->push_back(connect(wm, &WalletManager::walletOpened, this, [this, wm, walletPath, pw, done] {
        const QString opened = wm->wallet() ? wm->wallet()->path() : QString();
        // Only the wallet asked for, and only with a password: without one there is nothing to protect or to remember.
        if (!pw->isEmpty() && QFileInfo(opened).absoluteFilePath() == QFileInfo(walletPath).absoluteFilePath()) {
            auto told = std::make_shared<QMetaObject::Connection>();
            *told = connect(this, &Security::quickUnlockChanged, this, [this, told, walletPath](const QString &path, bool on, const QString &message) {
                if (path != walletPath)
                    return;
                disconnect(*told);
                emit quickUnlockRemembered(on, message);
            });
            enableQuickUnlock(walletPath, *pw, true);
        }
        done();
    }));
    conns->push_back(connect(wm, &WalletManager::walletError, this, [done](const QString &) { done(); }));
    conns->push_back(connect(wm, &WalletManager::switchFailed, this, [done](const QString &) { done(); }));
    if (wm->walletOpen())
        wm->switchWallet(walletPath, password, netType);
    else
        wm->openWallet(walletPath, password, netType);
}

void Security::disableQuickUnlock(const QString &walletPath)
{
    setQuickUnlockDeclined(walletPath, true);   // turned off by hand: don't tick it again
    const QString key = walletKey(walletPath);
    async<bool>(&m_pool, this, [key] { return bdx::secure::remove(key); },
                [this, walletPath, key](bool removed) {
                    // Off only once the password is really gone (a locked keyring can refuse).
                    if (removed)
                        QSettings().remove(QString::fromLatin1(kQuickUnlockGroup) + QLatin1Char('/') + key.mid(16));
                    emit quickUnlockChanged(walletPath, !removed,
                                            removed ? QString() : tr("The stored password could not be removed. Unlock the system keyring and try again"));
                });
}

void Security::quickUnlock(const QString &walletPath, const QString &purpose, int netType)
{
    if (!quickUnlockEnabled(walletPath) || m_bio->running() || m_screenSaverActive)
        return;
    m_bioCancelling = false;
    m_bioPrompt.clear();
    // One-shot connection for this request.
    auto conn = std::make_shared<QMetaObject::Connection>();
    *conn = connect(m_bio, &BiometricAuth::finished, this, [this, conn, walletPath, purpose, netType](bool ok, const QString &msg) {
        disconnect(*conn);
        const bool cancelled = std::exchange(m_bioCancelling, false);
        m_bioPrompt.clear();
        emit biometricStateChanged();
        if (cancelled)
            return;   // the password was typed instead, or the dialog closed
        if (!ok) {
            emit quickUnlockFailed(msg);
            return;
        }
        beginCheck();
        struct Got {
            int state = 0;  // 0 ok, 1 not stored, 2 stale (password changed since), 3 the keyring stayed locked
            QString password;
        };
        const QString key = walletKey(walletPath);
        const quint64 gen = m_quickGeneration;
        async<Got>(&m_pool, this,
                   [walletPath, key] {
                       Got g;
                       bool denied = false;
                       auto v = bdx::secure::read(key, &denied);
                       if (!v) {
                           g.state = denied ? 3 : 1;
                           return g;
                       }
                       g.password = QString::fromUtf8(*v);
                       bdx::secure::wipe(*v);
                       if (!WalletManager::instance()->verifyWalletPassword(walletPath, g.password)) {
                           bdx::secure::wipe(g.password);
                           bdx::secure::remove(key);
                           g.state = 2;
                       }
                       return g;
                   },
                   [this, walletPath, purpose, netType, key, gen](Got g) {
                       endCheck();
                       if (gen != m_quickGeneration) {   // cancelled, or the wallet locked, since the touch
                           bdx::secure::wipe(g.password);
                           return;
                       }
                       if (g.state == 3) {
                           emit quickUnlockFailed(tr("The system keyring is locked. Unlock it, or use the password"));
                           return;
                       }
                       if (g.state != 0) {
                           QSettings().remove(QString::fromLatin1(kQuickUnlockGroup) + QLatin1Char('/') + key.mid(16));
                           emit quickUnlockChanged(walletPath, false, QString());
                           emit quickUnlockFailed(g.state == 1 ? tr("Quick unlock isn't set up for this wallet any more")
                                                               : tr("The wallet password has changed. Unlock with it, then turn quick unlock on again"));
                           return;
                       }
                       if (purpose == QLatin1String("open")) {
                           // From another open wallet this is a switch: no start screen in between.
                           auto *wm = WalletManager::instance();
                           if (wm->walletOpen())
                               wm->switchWallet(walletPath, g.password, netType);
                           else
                               wm->openWallet(walletPath, g.password, netType);
                       } else if (openWalletPath() == walletPath) {
                           setLocked(false);
                           resetIdle();
                       }
                       bdx::secure::wipe(g.password);
                   });
    });
    m_bio->verify(purpose == QLatin1String("open") ? tr("Open your Beldex wallet") : tr("Unlock your Beldex wallet"));
    emit biometricStateChanged();
}

// --- transaction approval -------------------------------------------------------------------------------------------

void Security::grantApproval(const QString &walletPath)
{
    m_approvedPath = walletPath;
    m_approvalDeadline.setRemainingTime(std::chrono::seconds(kApprovalSeconds));
    resetIdle();
    emit approvalGranted();
}

void Security::clearApproval()
{
    ++m_approvalGeneration;   // also voids a check still running for the transaction that is gone
    m_approvedPath.clear();
    m_approvalDeadline = QDeadlineTimer(0);   // already expired
}

bool Security::consumeApproval(const QString &walletPath)
{
    const bool ok = !m_locked && !m_approvedPath.isEmpty() && m_approvedPath == walletPath && !m_approvalDeadline.hasExpired();
    clearApproval();   // spent, or not valid for this commit: either way it is gone
    return ok;
}

void Security::approveWithPassword(const QString &password)
{
    const QString path = openWalletPath();
    if (path.isEmpty() || m_locked) {
        emit approvalFailed(tr("The wallet is locked or was closed"));
        return;
    }
    beginCheck();
    auto pw = std::make_shared<QString>(password);
    async<bool>(&m_checkPool, this,
                [path, pw] {
                    const bool ok = WalletManager::instance()->verifyWalletPassword(path, *pw);
                    bdx::secure::wipe(*pw);
                    return ok;
                },
                [this, path, gen = m_approvalGeneration](bool ok) {
                    endCheck();
                    if (gen != m_approvalGeneration)
                        return;   // asked for a transaction that was cancelled meanwhile
                    if (!ok)
                        emit approvalFailed(tr("Wrong password"));
                    else if (openWalletPath() != path || m_locked)
                        emit approvalFailed(tr("The wallet is locked or was closed"));
                    else
                        grantApproval(path);
                });
}

// The OS confirms the user (fingerprint, Windows Hello, Touch ID). For a wallet that is already open that is all the
// lock screen and a transaction approval need: no stored password is involved.
void Security::confirmPresence(const QString &reason, std::function<void()> confirmed)
{
    if (!biometricConfirm() || m_bio->running() || m_screenSaverActive)
        return;
    m_bioPrompt.clear();
    m_bioCancelling = false;
    auto conn = std::make_shared<QMetaObject::Connection>();
    *conn = connect(m_bio, &BiometricAuth::finished, this, [this, conn, confirmed](bool ok, const QString &msg) {
        disconnect(*conn);
        const bool cancelled = m_bioCancelling;
        m_bioCancelling = false;
        m_bioPrompt.clear();
        emit biometricStateChanged();
        if (ok && !cancelled)
            confirmed();
        else if (!cancelled)
            emit biometricFailed(msg);
    });
    m_bio->verify(reason);
    emit biometricStateChanged();
}

void Security::unlockWithBiometric()
{
    if (!m_locked || openWalletPath().isEmpty())
        return;
    const QString path = openWalletPath();
    confirmPresence(tr("Unlock your Beldex wallet"), [this, path] {
        if (m_locked && openWalletPath() == path) {
            setLocked(false);
            resetIdle();
        }
    });
}

void Security::approveWithBiometric()
{
    const QString path = openWalletPath();
    if (path.isEmpty() || m_locked) {
        emit approvalFailed(tr("The wallet is locked or was closed"));
        return;
    }
    confirmPresence(tr("Approve a Beldex transaction"), [this, path, gen = m_approvalGeneration] {
        if (gen != m_approvalGeneration)
            return;
        if (openWalletPath() == path && !m_locked)
            grantApproval(path);
        else
            emit approvalFailed(tr("The wallet is locked or was closed"));
    });
}

void Security::setUseBiometric(bool on, const QString &password)
{
    if (on == m_useBiometric)
        return;
    auto apply = [this](bool value) {
        m_useBiometric = value;
        if (!value)
            cancelBiometric();
        QSettings().setValue(QStringLiteral("security/useBiometric"), value);
        emit useBiometricChanged();
    };
    if (!on) {
        apply(false);
        return;
    }
    const QString path = openWalletPath();
    if (path.isEmpty()) {
        apply(true);
        return;
    }
    beginCheck();
    auto pw = std::make_shared<QString>(password);
    async<bool>(&m_checkPool, this,
                [path, pw] {
                    const bool ok = WalletManager::instance()->verifyWalletPassword(path, *pw);
                    bdx::secure::wipe(*pw);
                    return ok;
                },
                [this, apply](bool ok) {
                    endCheck();
                    if (ok)
                        apply(true);
                    else {
                        emit approvalFailed(tr("Wrong password"));
                        emit useBiometricChanged();   // the switch goes back
                    }
                });
}

void Security::enableTxApproval()
{
    if (m_txApproval)
        return;
    m_txApproval = true;
    QSettings().setValue(QStringLiteral("security/approveTransactions"), true);
    emit txApprovalChanged();
}

void Security::disableTxApproval(const QString &password)
{
    const QString path = openWalletPath();
    if (!m_txApproval || path.isEmpty())
        return;
    beginCheck();
    auto pw = std::make_shared<QString>(password);
    async<bool>(&m_checkPool, this,
                [path, pw] {
                    const bool ok = WalletManager::instance()->verifyWalletPassword(path, *pw);
                    bdx::secure::wipe(*pw);
                    return ok;
                },
                [this](bool ok) {
                    endCheck();
                    if (!ok) {
                        emit approvalFailed(tr("Wrong password"));
                        emit txApprovalChanged();   // the switch goes back to on
                        return;
                    }
                    m_txApproval = false;
                    clearApproval();
                    QSettings().setValue(QStringLiteral("security/approveTransactions"), false);
                    emit txApprovalChanged();
                });
}

void Security::cancelBiometric()
{
    ++m_quickGeneration;
    if (m_bio->running()) {
        m_bioCancelling = true;
        m_bio->cancel();
    }
}

// --- other secrets --------------------------------------------------------------------------------------------------

void Security::setNodePassword(const QString &password)
{
    if (password == m_nodePassword)
        return;
    bdx::secure::wipe(m_nodePassword);
    m_nodePassword = password;
    emit nodePasswordChanged();
    auto pw = std::make_shared<QString>(password);
    async<bool>(&m_pool, this,
                [pw] {
                    bool ok;
                    if (pw->isEmpty()) {
                        ok = bdx::secure::remove(QString::fromLatin1(kNodePasswordKey));
                    } else {
                        QByteArray b = pw->toUtf8();
                        ok = bdx::secure::write(QString::fromLatin1(kNodePasswordKey), b, QObject::tr("Beldex Wallet: node RPC password"));
                        bdx::secure::wipe(b);
                    }
                    bdx::secure::wipe(*pw);
                    return ok;
                },
                [this](bool ok) { emit nodePasswordStored(ok); });
}

void Security::setTitleBarDark(bool dark)
{
    for (QWindow *w : QGuiApplication::topLevelWindows())
        bdx::chrome::setDarkTitleBar(w, dark);
}

void Security::setScreenCaptureBlocked(bool blocked)
{
    for (QWindow *w : QGuiApplication::topLevelWindows())
        bdx::hardening::setCaptureExcluded(w, blocked);
}

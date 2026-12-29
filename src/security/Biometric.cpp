// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#include "Biometric.h"

#include <QTimer>

// =====================================================================================================================
#if defined(Q_OS_LINUX)
// fprintd: net.reactivated.Fprint on the system bus. Polkit lets the active local session verify its own user's
// fingerprints without a password (action net.reactivated.fprint.device.verify).
#include "FprintListener.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusReply>

namespace {
constexpr auto kSvc = "net.reactivated.Fprint";
constexpr auto kDevIface = "net.reactivated.Fprint.Device";
constexpr int kTimeoutMs = 5000;
constexpr int kAsyncTimeoutMs = 60000;   // nobody waits for these; giving up early would overlap the next call
constexpr int kVerifyWindowMs = 30000;

QDBusMessage fcall(const QString &path, const char *iface, const char *method, const QVariantList &args = {}, int timeoutMs = kTimeoutMs)
{
    QDBusMessage m = QDBusMessage::createMethodCall(QString::fromLatin1(kSvc), path, QString::fromLatin1(iface),
                                                    QString::fromLatin1(method));
    m.setArguments(args);
    return QDBusConnection::systemBus().call(m, QDBus::Block, timeoutMs);
}

// The same call without waiting: the GUI thread never blocks on fprintd (claiming the reader can take half a second).
QDBusPendingCall acall(const QString &path, const char *iface, const char *method, const QVariantList &args = {})
{
    QDBusMessage m = QDBusMessage::createMethodCall(QString::fromLatin1(kSvc), path, QString::fromLatin1(iface),
                                                    QString::fromLatin1(method));
    m.setArguments(args);
    return QDBusConnection::systemBus().asyncCall(m, kAsyncTimeoutMs);
}

// Runs `then(reply)` when an async call answers, on the GUI thread.
template <typename F> void whenDone(QObject *ctx, const QDBusPendingCall &call, F then)
{
    auto *w = new QDBusPendingCallWatcher(call, ctx);
    QObject::connect(w, &QDBusPendingCallWatcher::finished, ctx, [w, then](QDBusPendingCallWatcher *) {
        w->deleteLater();
        then(w->reply());
    });
}

QString defaultDevice()
{
    const QDBusMessage r = fcall(QStringLiteral("/net/reactivated/Fprint/Manager"), "net.reactivated.Fprint.Manager",
                                 "GetDefaultDevice");
    if (r.type() != QDBusMessage::ReplyMessage || r.arguments().isEmpty())
        return {};
    return qvariant_cast<QDBusObjectPath>(r.arguments().at(0)).path();
}

QString describe(const QString &result)
{
    if (result == QLatin1String("verify-retry-scan")) return QObject::tr("Didn't catch that. Touch the reader again");
    if (result == QLatin1String("verify-swipe-too-short")) return QObject::tr("Too short. Try again");
    if (result == QLatin1String("verify-finger-not-centered")) return QObject::tr("Center your finger and try again");
    if (result == QLatin1String("verify-remove-and-retry")) return QObject::tr("Lift your finger and try again");
    if (result == QLatin1String("verify-no-match")) return QObject::tr("Fingerprint not recognised");
    if (result == QLatin1String("verify-disconnected")) return QObject::tr("The fingerprint reader was disconnected");
    qWarning("fprintd: %s", qPrintable(result));
    return QObject::tr("The fingerprint check failed");
}
}  // namespace

struct BiometricAuth::Impl {
    enum Phase { Idle, Claiming, Verifying, Ending };   // of the calls to fprintd, whether or not anybody still waits
    Phase phase = Idle;
    int retries = 0;
    quint64 listening = 0;   // the generation whose check VerifyStatus reports on
    QString device;
    void start(BiometricAuth *q);
    void claimed(BiometricAuth *q, quint64 gen, const QDBusMessage &reply);
    void stop(BiometricAuth *q);
    void release(BiometricAuth *q);
    void settled(BiometricAuth *q);
    quint64 generation = 0;   // replies from an attempt that was cancelled meanwhile are recognised and dropped
    FprintListener listener;
    QTimer timeout;
};

bool BiometricAuth::showsOwnDialog() { return false; }   // fprintd: the app shows the hints

bool BiometricAuth::available(QString *name)
{
    if (name)
        *name = QStringLiteral("Fingerprint");   // App.biometricLabel translates it
    if (!QDBusConnection::systemBus().isConnected())
        return false;
    const QString dev = defaultDevice();
    if (dev.isEmpty())
        return false;
    const QDBusMessage r = fcall(dev, kDevIface, "ListEnrolledFingers", {QString()});
    return r.type() == QDBusMessage::ReplyMessage && !r.arguments().isEmpty() && !r.arguments().at(0).toStringList().isEmpty();
}

BiometricAuth::BiometricAuth(QObject *parent) : QObject(parent), d(new Impl)
{
    d->timeout.setSingleShot(true);
    connect(&d->timeout, &QTimer::timeout, this, [this] { finish(false, tr("Timed out")); });
    connect(&d->listener, &FprintListener::status, this, [this](const QString &result, bool done) {
        // Only for the check it was made for: a touch that ends one just being cancelled must not confirm the next.
        if (!m_running || d->phase == Impl::Ending || d->phase == Impl::Idle || d->listening != d->generation)
            return;
        if (result == QLatin1String("verify-match")) {
            finish(true, {});
        } else if (done) {
            finish(false, describe(result));
        } else {
            emit prompt(describe(result));
        }
    });
}

BiometricAuth::~BiometricAuth()
{
    m_running = false;
    // Quitting in the middle of a check: end it properly, in order, or the reader stays taken. (Any other phase ends with
    // the bus connection.)
    if (d->phase == Impl::Verifying) {
        const QDBusMessage stopped = fcall(d->device, kDevIface, "VerifyStop", {}, 1500);
        if (!stopped.errorName().endsWith(QLatin1String("NoReply")) && !stopped.errorName().endsWith(QLatin1String("Timeout")))
            fcall(d->device, kDevIface, "Release", {}, 1500);
    }
    delete d;
}

void BiometricAuth::verify(const QString &reason)
{
    Q_UNUSED(reason);  // fprintd has no prompt text of its own; the app shows `reason` itself
    if (m_running)
        return;
    m_running = true;
    ++d->generation;
    d->retries = 0;
    emit prompt(tr("Starting the fingerprint reader…"));
    if (d->phase == Impl::Idle)
        d->start(this);
    // else: the last check is still being ended; settled() starts this one.
}

// GetDefaultDevice -> Claim -> VerifyStart, and to end it VerifyStop -> Release: one call at a time, each after the answer
// to the last. fprintd does not cope with overlapping calls: a Release sent while it was still stopping a check left the
// reader claimed by nobody, refused to every program (the login screen too) until fprintd was restarted.
void BiometricAuth::Impl::start(BiometricAuth *q)
{
    phase = Claiming;
    const quint64 gen = generation;
    whenDone(q, acall(QStringLiteral("/net/reactivated/Fprint/Manager"), "net.reactivated.Fprint.Manager", "GetDefaultDevice"),
             [this, q, gen](const QDBusMessage &r) {
        const bool ok = r.type() == QDBusMessage::ReplyMessage && !r.arguments().isEmpty();
        if (gen != generation || !q->m_running || !ok) {
            settled(q);
            if (!ok && gen == generation)
                q->finish(false, tr("No fingerprint reader"));
            return;
        }
        device = qvariant_cast<QDBusObjectPath>(r.arguments().at(0)).path();
        whenDone(q, acall(device, kDevIface, "Claim", {QString()}), [this, q, gen](const QDBusMessage &c) { claimed(q, gen, c); });
    });
}

void BiometricAuth::Impl::claimed(BiometricAuth *q, quint64 gen, const QDBusMessage &c)
{
    const bool wanted = gen == generation && q->m_running;
    if (c.type() != QDBusMessage::ReplyMessage) {
        qWarning("fprintd Claim: %s %s", qPrintable(c.errorName()), qPrintable(c.errorMessage()));
        const bool inUse = c.errorName().endsWith(QLatin1String("AlreadyInUse"));
        if (wanted && inUse && retries < 2) {   // the login screen or sudo may be just letting go of it
            ++retries;
            QTimer::singleShot(1200, q, [this, q] { settled(q); });
            return;
        }
        const bool unanswered = c.errorName().endsWith(QLatin1String("NoReply")) || c.errorName().endsWith(QLatin1String("Timeout"));
        if (unanswered)
            release(q);   // it may still be granted
        else
            settled(q);
        if (wanted)
            q->finish(false, inUse ? tr("The fingerprint reader is in use by another program")
                             : c.errorName().endsWith(QLatin1String("PermissionDenied"))
                                 ? tr("The system doesn't allow this session to use the fingerprint reader")
                                 : tr("The fingerprint reader can't be used right now"));
        return;
    }
    if (!wanted) {   // cancelled while claiming: hand the reader straight back
        release(q);
        return;
    }
    listening = gen;
    QDBusConnection::systemBus().connect(QString::fromLatin1(kSvc), device, QString::fromLatin1(kDevIface),
                                         QStringLiteral("VerifyStatus"), &listener, SLOT(onVerifyStatus(QString, bool)));
    whenDone(q, acall(device, kDevIface, "VerifyStart", {QStringLiteral("any")}), [this, q, gen](const QDBusMessage &v) {
        const bool started = v.type() == QDBusMessage::ReplyMessage;
        if (gen == generation && q->m_running && started) {
            phase = Verifying;
            timeout.start(kVerifyWindowMs);
            emit q->prompt(tr("Touch the fingerprint reader"));
            return;
        }
        if (started)
            stop(q);
        else
            release(q);
        if (!started) {
            qWarning("fprintd VerifyStart: %s %s", qPrintable(v.errorName()), qPrintable(v.errorMessage()));
            if (gen == generation)
                q->finish(false, tr("The fingerprint check could not start"));
        }
    });
}

void BiometricAuth::Impl::stop(BiometricAuth *q)
{
    phase = Ending;
    whenDone(q, acall(device, kDevIface, "VerifyStop"), [this, q](const QDBusMessage &) { release(q); });
}

void BiometricAuth::Impl::release(BiometricAuth *q)
{
    phase = Ending;
    QDBusConnection::systemBus().disconnect(QString::fromLatin1(kSvc), device, QString::fromLatin1(kDevIface),
                                            QStringLiteral("VerifyStatus"), &listener, SLOT(onVerifyStatus(QString, bool)));
    whenDone(q, acall(device, kDevIface, "Release"), [this, q](const QDBusMessage &) { settled(q); });
}

// The reader is ours no more. A check asked for meanwhile starts now.
void BiometricAuth::Impl::settled(BiometricAuth *q)
{
    phase = Idle;
    if (q->m_running)
        QTimer::singleShot(0, q, [this, q] {
            if (q->m_running && phase == Idle)
                start(q);
        });
}

void BiometricAuth::cancel()
{
    if (m_running)
        finish(false, tr("Cancelled"));
}

void BiometricAuth::finish(bool ok, const QString &message)
{
    if (!m_running)
        return;
    m_running = false;
    d->timeout.stop();
    if (d->phase == Impl::Verifying)
        d->stop(this);   // while claiming, the answer still to come ends it
    emit finished(ok, message);
}

// =====================================================================================================================
#elif defined(Q_OS_WIN) && defined(BELDEX_GUI_WINDOWS_HELLO)
// Windows Hello (fingerprint, face, PIN) through the WinRT ABI. MinGW ships no windows.security.credentials.ui.h, so
// the few interfaces used are declared here. Their IIDs are the Windows SDK's; the two IAsyncOperation<enum> IIDs are
// derived from their WinRT signatures (UUIDv5, the same way the SDK gets them). The prompt is owned by the wallet window
// (IUserConsentVerifierInterop), so it opens in front of it rather than somewhere behind. The verification runs on a
// worker thread that polls the async operation; cancel() closes the prompt.
#include <QGuiApplication>
#include <QWindow>
#include <QtConcurrent>

#include <atomic>
#include <memory>
#include <string>

#include <inspectable.h>
#include <roapi.h>
#include <windows.h>
#include <winstring.h>

namespace {
// Windows.Security.Credentials.UI enums (Int32).
enum : int { kAvailable = 0 };                                     // UserConsentVerifierAvailability
enum : int { kVerified = 0, kCanceled = 6, kRetriesExhausted = 5,  // UserConsentVerificationResult
             kDeviceNotPresent = 1, kNotConfigured = 2, kDisabledByPolicy = 3, kDeviceBusy = 4 };
enum : int { kStarted = 0, kCompleted = 1 };                       // AsyncStatus

// IAsyncOperation<enum>: IInspectable, then put_Completed, get_Completed, GetResults.
struct IAsyncOpEnum : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE put_Completed(IUnknown *handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(IUnknown **handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResults(int *result) = 0;
};
struct IAsyncInfoAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Id(unsigned *id) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Status(int *status) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ErrorCode(HRESULT *code) = 0;
    virtual HRESULT STDMETHODCALLTYPE Cancel() = 0;
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
};
struct IUserConsentVerifierStaticsAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE CheckAvailabilityAsync(IAsyncOpEnum **op) = 0;
    virtual HRESULT STDMETHODCALLTYPE RequestVerificationAsync(HSTRING message, IAsyncOpEnum **op) = 0;
};
struct IUserConsentVerifierInteropAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE RequestVerificationForWindowAsync(HWND window, HSTRING message, REFIID riid, void **op) = 0;
};

constexpr GUID kIidStatics = {0xAF4F3F91, 0x564C, 0x4DDC, {0xB8, 0xB5, 0x97, 0x34, 0x47, 0x62, 0x7C, 0x65}};
constexpr GUID kIidInterop = {0x39E050C3, 0x4E74, 0x441A, {0x8D, 0xC0, 0xB8, 0x11, 0x04, 0xDF, 0x94, 0x9C}};
constexpr GUID kIidAsyncInfo = {0x00000036, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
// IAsyncOperation<UserConsentVerificationResult>: pinterface({9fc2b0bb-…};enum(…UserConsentVerificationResult;i4))
constexpr GUID kIidOpResult = {0xFD596FFD, 0x2318, 0x558F, {0x9D, 0xBE, 0xD2, 0x1D, 0xF4, 0x37, 0x64, 0xA5}};

template <typename T> struct Com {
    T *p = nullptr;
    Com() = default;
    Com(const Com &) = delete;
    Com &operator=(const Com &) = delete;
    ~Com() { if (p) p->Release(); }
    T **put() { return &p; }
    void **putVoid() { return reinterpret_cast<void **>(&p); }
    T *operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

struct HStr {
    HSTRING h = nullptr;
    explicit HStr(const std::wstring &s) { WindowsCreateString(s.c_str(), UINT32(s.size()), &h); }
    HStr(const HStr &) = delete;
    HStr &operator=(const HStr &) = delete;
    ~HStr() { if (h) WindowsDeleteString(h); }
};

template <typename T> bool factory(const GUID &iid, Com<T> &out)
{
    HStr cls(L"Windows.Security.Credentials.UI.UserConsentVerifier");
    return SUCCEEDED(RoGetActivationFactory(cls.h, iid, out.putVoid()));
}

// Polls an async operation until it ends (worker thread only). `cancelled` ends it early and closes its prompt.
bool waitFor(IAsyncOpEnum *op, int *result, const std::atomic<bool> *cancelled, int maxMs)
{
    Com<IAsyncInfoAbi> info;
    if (FAILED(op->QueryInterface(kIidAsyncInfo, info.putVoid())))
        return false;
    int st = kStarted;
    for (int waited = 0; SUCCEEDED(info->get_Status(&st)) && st == kStarted; waited += 100) {
        if (waited >= maxMs || (cancelled && *cancelled)) {
            info->Cancel();   // closes the prompt
            break;
        }
        Sleep(100);
    }
    return st == kCompleted && SUCCEEDED(op->GetResults(result));
}

QString resultText(int r)
{
    switch (r) {
    case kCanceled: return QObject::tr("Cancelled");
    case kRetriesExhausted: return QObject::tr("Too many attempts. Use the password");
    case kDeviceNotPresent: return QObject::tr("No Windows Hello device found");
    case kNotConfigured: return QObject::tr("Windows Hello isn't set up for this account");
    case kDisabledByPolicy: return QObject::tr("Windows Hello is turned off by policy");
    case kDeviceBusy: return QObject::tr("Windows Hello is busy. Try again");
    default: return QObject::tr("Windows Hello didn't confirm");
    }
}
}  // namespace

struct BiometricAuth::Impl {
    // One per request, shared with its worker thread, which may outlive this object when the app quits.
    std::shared_ptr<std::atomic<bool>> cancelled;
};

bool BiometricAuth::available(QString *name)
{
    if (name)
        *name = QStringLiteral("Windows Hello");
    RoInitialize(RO_INIT_MULTITHREADED);
    Com<IUserConsentVerifierStaticsAbi> s;
    if (!factory(kIidStatics, s))
        return false;
    Com<IAsyncOpEnum> op;
    if (FAILED(s->CheckAvailabilityAsync(op.put())) || !op)
        return false;
    int a = -1;
    return waitFor(op.p, &a, nullptr, 10000) && a == kAvailable;
}

bool BiometricAuth::showsOwnDialog() { return true; }

BiometricAuth::BiometricAuth(QObject *parent) : QObject(parent), d(new Impl) {}
BiometricAuth::~BiometricAuth()
{
    cancel();
    delete d;
}

void BiometricAuth::verify(const QString &reason)
{
    if (m_running)
        return;
    m_running = true;
    emit prompt(tr("Confirm with Windows Hello"));
    // The prompt's owner: the wallet window (asked here, on the GUI thread).
    HWND owner = nullptr;
    QWindow *w = QGuiApplication::focusWindow();
    if (!w && !QGuiApplication::topLevelWindows().isEmpty())
        w = QGuiApplication::topLevelWindows().first();
    if (w)
        owner = reinterpret_cast<HWND>(w->winId());
    const std::wstring msg = reason.toStdWString();
    d->cancelled = std::make_shared<std::atomic<bool>>(false);
    auto fut = QtConcurrent::run([msg, owner, cancelled = d->cancelled]() -> int {
        RoInitialize(RO_INIT_MULTITHREADED);
        HStr m(msg);
        if (*cancelled)
            return kCanceled;   // before the prompt was up
        Com<IAsyncOpEnum> op;
        Com<IUserConsentVerifierInteropAbi> interop;
        if (owner && factory(kIidInterop, interop))
            interop->RequestVerificationForWindowAsync(owner, m.h, kIidOpResult, op.putVoid());
        if (!op) {   // older Windows 10: no interop; the prompt then has no owner window
            Com<IUserConsentVerifierStaticsAbi> s;
            if (!factory(kIidStatics, s) || FAILED(s->RequestVerificationAsync(m.h, op.put())) || !op)
                return -1;
        }
        int r = -1;
        return waitFor(op.p, &r, cancelled.get(), 120000) && !*cancelled ? r : kCanceled;
    });
    auto *watcher = new QFutureWatcher<int>(this);
    connect(watcher, &QFutureWatcher<int>::finished, this, [this, watcher] {
        watcher->deleteLater();
        const int r = watcher->result();
        finish(r == kVerified, r == kVerified ? QString() : resultText(r));
    });
    watcher->setFuture(fut);
}

void BiometricAuth::cancel()
{
    // The worker sees it within 100 ms, closes the Hello prompt and ends the check (finished() follows).
    if (d && d->cancelled)
        *d->cancelled = true;
}

void BiometricAuth::finish(bool ok, const QString &message)
{
    if (!m_running)
        return;
    m_running = false;
    emit finished(ok, message);
}

// =====================================================================================================================
#elif defined(Q_OS_MACOS) && defined(BELDEX_GUI_TOUCH_ID)
// Implemented in Biometric_mac.mm (LocalAuthentication needs Objective-C++).

// =====================================================================================================================
#else
struct BiometricAuth::Impl {};
bool BiometricAuth::available(QString *) { return false; }
bool BiometricAuth::showsOwnDialog() { return false; }
BiometricAuth::BiometricAuth(QObject *parent) : QObject(parent), d(new Impl) {}
BiometricAuth::~BiometricAuth() { delete d; }
void BiometricAuth::verify(const QString &) { emit finished(false, tr("Not available on this system")); }
void BiometricAuth::cancel() {}
void BiometricAuth::finish(bool ok, const QString &message) { emit finished(ok, message); }
#endif

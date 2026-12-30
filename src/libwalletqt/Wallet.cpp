// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#include "CoreMessages.h"
#include "Wallet.h"
#include "security/Security.h"

#include <typeinfo>

#include "Amount.h"
#include "PendingTransaction.h"
#include "TokenRegistry.h"

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRegularExpression>
#include <cmath>
#include <QTemporaryFile>
#include <QUrl>
#include <QUrlQuery>
#include <QtConcurrent>

#include <atomic>
#include <limits>
#include <stdexcept>

using namespace bdx;

// ---------------------------------------------------------------------------------------------
// Receives callbacks on the wallet library's refresh thread and forwards them, coalesced, to the
// GUI thread. newBlock fires thousands of times per second while syncing, so at most one
// "updated" event is in flight at a time.
class WalletListenerProxy final : public IWalletListener {
public:
    explicit WalletListenerProxy(Wallet *w) : m_wallet(w) {}
    void detach() { m_wallet = nullptr; }
    void resetHeight() { m_scanHeight = 0; }

    void moneySpent(const QString &txid, quint64 amount) override
    {
        post([txid, amount](Wallet *w) {
            emit w->moneySpent(txid, formatAtomic(amount, 9));
            w->onListenerUpdated(true);
        });
    }
    void moneyReceived(const QString &txid, quint64 amount) override
    {
        post([txid, amount](Wallet *w) {
            // Core reports every new output, the wallet's own change and tokens (as if they were BDX) included. The
            // history tells what it was, so the announcement waits for it.
            Q_UNUSED(amount);
            w->noteReceived(txid);
            w->onListenerUpdated(true);
        });
    }
    void unconfirmedMoneyReceived(const QString &txid, quint64 amount) override { moneyReceived(txid, amount); }
    // Core's cached height only moves when a scan finishes; newBlock carries the live scan height.
    void newBlock(quint64 height) override
    {
        m_scanHeight = height;
        coalesced(false);
    }
    void updated() override { coalesced(true); }
    void refreshed() override { coalesced(true); }

private:
    void coalesced(bool history)
    {
        if (history)
            m_historyDirty = true;
        if (m_pending.exchange(true))
            return;
        post([this](Wallet *w) {
            m_pending = false;
            w->onListenerUpdated(m_historyDirty.exchange(false), m_scanHeight.load());
        });
    }
    template <typename F> void post(F &&f)
    {
        QPointer<Wallet> w = m_wallet.load();
        if (!w)
            return;
        QMetaObject::invokeMethod(
            w.data(), [w, f = std::forward<F>(f)]() mutable { if (w) f(w.data()); }, Qt::QueuedConnection);
    }
    std::atomic<Wallet *> m_wallet;
    std::atomic<bool> m_pending{false}, m_historyDirty{false};
    std::atomic<quint64> m_scanHeight{0};
};

// ---------------------------------------------------------------------------------------------
Wallet::Wallet(IEngine *engine, std::unique_ptr<IWallet> wallet, QObject *parent)
    : QObject(parent), m_engine(engine), m_w(std::move(wallet)), m_listener(std::make_unique<WalletListenerProxy>(this)),
      m_history(new TransactionHistoryModel(this))
{
    m_worker.setMaxThreadCount(1);
    m_worker.setExpiryTimeout(-1);

    m_path = m_w->path();
    m_net = m_w->netType();
    m_watchOnly = m_w->watchOnly();
    m_primaryAddress = m_w->address(0, 0);
    m_restoreHeight = m_w->refreshFromHeight();
    m_spendKey = m_w->publicSpendKey().toLower();
    m_height = m_w->blockHeight();   // saved in the wallet file (lock-free)
    if (const QString from = m_w->attribute(QString::fromLatin1(kRestoreHeightAttr)); !from.isEmpty())
        m_restoreHeight = from.toULongLong();
    m_description = m_w->attribute(QString::fromLatin1(kDescriptionAttr));
    m_historyUnread = m_w->attribute(QString::fromLatin1(kRestorePendingAttr)) == QLatin1String("1");
    m_w->setListener(m_listener.get());

    connect(&m_unblock, &QTimer::timeout, this, [this] {
        if (m_userWaiting <= 0 || m_releasing || !m_w)
            m_unblock.stop();
        else if (m_userRunning == 0 && !m_committing)
            m_w->stopScan();   // lock-free
    });
    m_registry = new TokenRegistry(int(m_net), this);
    if (tokensEnabled()) {
        connect(m_registry, &TokenRegistry::changed, this, [this] { m_tokensLoaded ? applyTokenBalances(m_tokenBalances) : updateTokenMeta(); });
        if (engine->isDemo()) {
            m_registry->setOffline(true);
            loadDemoTokens();
        } else {
            m_registry->loadCache();
        }
    }

    m_poll.setInterval(engine->isDemo() ? 700 : 2000);
    connect(&m_poll, &QTimer::timeout, this, &Wallet::pollStatus);
    m_poll.start();

    reloadBalances();
    reloadSubaddresses();
    reloadAddressBook();
    reloadHistory();
    // Stakes and BNS records are queried from the node; they load once the wallet has synced.
}

Wallet::~Wallet()
{
    m_poll.stop();
    m_listener->detach();
    m_worker.waitForDone();
    if (m_w)
        m_w->setListener(nullptr);
}

std::unique_ptr<IWallet> Wallet::release()
{
    beginRelease();
    return finishRelease();
}

// GUI thread, never blocks: stop polling and interrupt a running scan; no new jobs start after this.
void Wallet::beginRelease()
{
    m_releasing = true;
    m_poll.stop();
    m_listener->detach();
    if (m_w) {
        // Both calls are lock-free. Stopping the scan releases core's refresh lock within one batch, so
        // queued jobs finish and closing saves the progress made so far instead of waiting for the scan.
        m_w->pauseRefresh();
        if (!m_committing)   // stopScan() also cancels the node request in flight, which would be the payment
            m_w->stopScan();
    }
}

// Any thread (WalletManager runs it off the GUI thread): wait for queued jobs, hand the wallet back.
static bool stopScanUntilIdle(IWallet &w, qint64 maxMs);

std::unique_ptr<IWallet> Wallet::finishRelease()
{
    // Queued jobs (and closing) wait on the scan's lock, and a queued job may start the scan again (a
    // reconnect does), so keep stopping it until the jobs are done, then make sure it has ended.
    // While a transaction is being sent, only wait: cancelling its request would abort the payment, or leave it sent
    // but not recorded.
    while (!m_worker.waitForDone(100))
        if (m_w) {
            m_w->pauseRefresh();
            if (!m_committing)
                m_w->stopScan();
        }
    if (m_w)
        stopScanUntilIdle(*m_w, 60000);
    if (m_w)
        m_w->setListener(nullptr);
    return std::move(m_w);
}

// --- async plumbing --------------------------------------------------------------------------

// Beldex's wallet_api lets some wallet2 exceptions escape (e.g. tools::error::no_connection_to_daemon
// from estimateTransactionFee / hardForkVersion / listCurrentStakes). An exception that leaves a
// QtConcurrent task is rethrown as QUnhandledException on the GUI thread and aborts the app, so every
// call into the wallet goes through guarded(): it returns a default value plus the error text.
template <typename R> using Guarded = std::pair<R, QString>;

// Stop a running scan and wait (up to maxMs) until it has really ended. One stop request is not enough:
// a scan that is just starting sets core's run flag again and would carry on (minutes, on a restore).
static bool stopScanUntilIdle(IWallet &w, qint64 maxMs)
{
    QElapsedTimer t;
    t.start();
    w.pauseRefresh();
    while (w.isRefreshing()) {  // try-lock with a short wait
        w.stopScan();
        if (t.elapsed() > maxMs)
            return false;
    }
    return true;
}

// Core holds its refresh lock for a whole scan, so a wallet call made during a scan waits for the scan to
// end. For things the user asked for, pause the scan, do the call, and resume it.
template <typename R, typename F> static R withScanPaused(F &work, IWallet &w)
{
    // Also when no scan runs right now but one may start: beginning a moment after this check, it held the call for its
    // whole length (minutes for the first scan: "Show seed & keys" straight after opening a new wallet).
    const bool scanning = w.refreshEnabled() || w.isRefreshing();
    if (scanning)
        stopScanUntilIdle(w, 20000);
    struct Resume {
        IWallet &w;
        bool on;
        ~Resume() { if (on) w.startRefresh(); }
    } resume{w, scanning};
    return work(w);
}

// A background read that looks for a scan just before one begins waits for the whole scan (minutes, on a restore), and all
// that is queued behind it waits too. So while something the user asked for hasn't begun, keep interrupting the scan: each
// time, the read gets its turn. Progress is kept and the scan goes on afterwards. Never while a job of the user's runs:
// stopping also cancels the request it may be making to the node.
struct Wallet::UserJob {
    Wallet *w;
    explicit UserJob(Wallet *wallet) : w(wallet)
    {
        if (w) {
            ++w->m_userRunning;   // first this one, so that there is no moment with neither
            --w->m_userWaiting;
        }
    }
    ~UserJob() { if (w) --w->m_userRunning; }
    UserJob(const UserJob &) = delete;
};

void Wallet::expectUserJob()
{
    ++m_userWaiting;
    if (!m_unblock.isActive())
        m_unblock.start(400);
}

template <typename R, typename F> static Guarded<R> guarded(F &work, IWallet &w, bool pauseScan = false)
{
    try {
        if (pauseScan)
            return {withScanPaused<R>(work, w), QString()};
        return {work(w), QString()};
    } catch (const std::exception &e) {
        return {R{}, QString::fromLocal8Bit(e.what())};
    } catch (...) {
        return {R{}, QStringLiteral("unknown error")};
    }
}

static QString friendlyError(const QString &raw)
{
    if (raw.contains(QLatin1String("connection to daemon"), Qt::CaseInsensitive) || raw.contains(QLatin1String("no_connection_to_daemon")) || raw.contains(QLatin1String("daemon_busy")))
        return QObject::tr("No connection to the node. Check Settings › Node.");
    // Core's own exceptions carry its source file, line and type name: for the log, not for the reader.
    if (raw.contains(QLatin1String("daemon is busy"), Qt::CaseInsensitive))
        return QObject::tr("The node is busy. Try again in a moment.");
    if (raw.contains(QLatin1String("tools::error::")) || raw.startsWith(QLatin1String("RPC error:"))) {
        qWarning("wallet: %s", qPrintable(raw));
        return QObject::tr("The node could not answer this request. Try again, or choose another node in Settings › Node.");
    }
    return bdx::coreText(raw);
}

template <typename R>
void Wallet::run(const QString &busyText, std::function<R(IWallet &)> work, std::function<void(R)> done)
{
    if (m_releasing || !m_w)
        return;
    if (!busyText.isEmpty())
        beginBusy(busyText);
    IWallet *w = m_w.get();
    const bool userAction = !busyText.isEmpty();
    // BELDEX_GUI_TRACE_JOBS=1: log every wallet job that holds the worker for more than half a second (the
    // worker runs jobs one at a time, so a slow one delays everything queued behind it).
    static const bool trace = qEnvironmentVariableIsSet("BELDEX_GUI_TRACE_JOBS");
    const QString label = trace ? (busyText.isEmpty() ? QString::fromLatin1(typeid(R).name()) : busyText) : QString();
    if (userAction)
        expectUserJob();
    QFuture<Guarded<R>> fut = QtConcurrent::run(&m_worker, [this, w, userAction, label, work = std::move(work)]() mutable {
        UserJob mine(userAction ? this : nullptr);   // the worker is waited for before this object goes (finishRelease)
        QElapsedTimer t;
        if (trace) {
            t.start();
            if (qEnvironmentVariableIntValue("BELDEX_GUI_TRACE_JOBS") > 1)
                qInfo("wallet job: start  %s", qPrintable(label));
        }
        auto r = guarded<R>(work, *w, userAction);
        if (trace && t.elapsed() > 500)
            qInfo("wallet job: %lld ms  %s", qint64(t.elapsed()), qPrintable(label));
        return r;
    });
    auto *watcher = new QFutureWatcher<Guarded<R>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, fut, busyText, done = std::move(done)]() mutable {
        watcher->deleteLater();
        if (!busyText.isEmpty())
            endBusy();
        Guarded<R> r = fut.takeResult();
        if (!r.second.isEmpty()) {
            qWarning("wallet: %s", qPrintable(r.second));
            if (!busyText.isEmpty())      // user-initiated: tell them; background polls stay quiet
                emit error(explainTxError(r.second));
        }
        if (done)
            done(std::move(r.first));
    });
    watcher->setFuture(fut);
}

// A user edit (label, subaddress, contact, note…): pause a running scan, apply the change, save, and read
// back the affected data in the same job, so the UI updates at once even mid-scan (normal reloads are
// deferred while scanning).
void Wallet::act(std::function<void(IWallet &)> change, int refreshMask, const QString &doneText)
{
    if (m_releasing || !m_w)
        return;
    struct Fresh {
        std::vector<AccountRecord> accounts;
        std::vector<SubaddressRecord> subs;
        std::vector<AddressBookRecord> book;
        std::vector<TxRecord> txs;
    };
    const quint32 acct = quint32(m_account);
    IWallet *w = m_w.get();
    expectUserJob();
    QFuture<Guarded<Fresh>> fut = QtConcurrent::run(&m_worker, [this, w, acct, refreshMask, change = std::move(change)]() mutable {
        UserJob mine(this);
        auto job = [&](IWallet &x) {
            change(x);
            x.store();
            Fresh f;
            if (refreshMask & (1 << int(Reload::Balances))) f.accounts = x.accounts();
            if (refreshMask & (1 << int(Reload::Subaddresses))) f.subs = x.subaddresses(acct);
            if (refreshMask & (1 << int(Reload::AddressBook))) f.book = x.addressBook();
            if (refreshMask & (1 << int(Reload::History))) f.txs = x.history();
            return f;
        };
        return guarded<Fresh>(job, *w, true);
    });
    auto *watcher = new QFutureWatcher<Guarded<Fresh>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, fut, refreshMask, acct, doneText]() mutable {
        watcher->deleteLater();
        Guarded<Fresh> r = fut.takeResult();
        if (!r.second.isEmpty()) {
            qWarning("wallet: %s", qPrintable(r.second));
            emit error(friendlyError(r.second));
            return;
        }
        Fresh &f = r.first;
        if (refreshMask & (1 << int(Reload::Balances))) applyAccounts(f.accounts);
        if ((refreshMask & (1 << int(Reload::Subaddresses))) && acct == quint32(m_account)) applySubaddresses(f.subs);
        if (refreshMask & (1 << int(Reload::AddressBook))) applyAddressBook(f.book);
        if (refreshMask & (1 << int(Reload::History))) applyHistory(std::move(f.txs));
        if (!doneText.isEmpty())
            emit info(doneText);
    });
    watcher->setFuture(fut);
}

void Wallet::run(std::function<void(IWallet &)> work, std::function<void()> done)
{
    run<bool>(QString(), [work = std::move(work)](IWallet &w) { work(w); return true; },
              [done = std::move(done)](bool) { if (done) done(); });
}

template <typename R> R Wallet::runSync(std::function<R(IWallet &)> work)
{
    if (m_releasing || !m_w)
        return R{};
    IWallet *w = m_w.get();
    Guarded<R> r = QtConcurrent::run(&m_worker, [w, work = std::move(work)]() mutable { return guarded<R>(work, *w, true); }).takeResult();
    if (!r.second.isEmpty()) {
        qWarning("wallet: %s", qPrintable(r.second));
        emit error(friendlyError(r.second));
    }
    return std::move(r.first);
}

void Wallet::beginBusy(const QString &text)
{
    ++m_busyCount;
    m_busyText = text;
    emit busyChanged();
}

void Wallet::endBusy()
{
    m_busyCount = std::max(0, m_busyCount - 1);
    if (!m_busyCount)
        m_busyText.clear();
    emit busyChanged();
}

// --- identity --------------------------------------------------------------------------------

QString Wallet::name() const { return QFileInfo(m_path).fileName(); }   // names may contain dots

QString Wallet::netName() const
{
    switch (m_net) {
    case NetType::Testnet: return QStringLiteral("TESTNET");
    case NetType::Devnet: return QStringLiteral("DEVNET");
    default: return QStringLiteral("MAINNET");
    }
}

void Wallet::setAccountIndex(int i)
{
    if (i == m_account || i < 0 || i >= m_accounts.size())
        return;
    m_account = i;
    // Everything on screen belongs to the new account from this moment. Its balance and main address are known; its
    // tokens and subaddresses are read next, even in the middle of a scan.
    if (size_t(i) < m_accountRecords.size()) {
        const AccountRecord &a = m_accountRecords[size_t(i)];
        m_balance = a.balance;
        m_unlocked = a.unlocked;
        m_subaddresses = {QVariantMap{{"index", 0}, {"address", a.address}, {"label", a.label}}};
    } else {
        m_subaddresses.clear();
    }
    m_tokenBalances.clear();
    m_tokens.clear();
    m_tokensLoaded = false;
    m_subsLoaded = false;
    emit accountIndexChanged();
    emit balanceChanged();
    emit subaddressesChanged();
    emit tokensChanged();
    updateTokenMeta();
    loadAccountLists();
}

// The selected account's subaddresses and tokens, pausing a running scan for the moment it takes.
void Wallet::loadAccountLists()
{
    struct Lists {
        std::vector<SubaddressRecord> subs;
        std::vector<TokenBalance> tokens;
        bool ok = false;
    };
    const quint32 acct = quint32(m_account);
    const bool tokens = tokensEnabled();
    run<Lists>(QString(),
               [acct, tokens](IWallet &w) {
                   auto read = [acct, tokens](IWallet &x) {
                       return Lists{x.subaddresses(acct), tokens ? x.tokenBalances(acct) : std::vector<TokenBalance>{}, true};
                   };
                   return withScanPaused<Lists>(read, w);
               },
               [this, acct, tokens](Lists l) {
                   if (acct != quint32(m_account))
                       return;
                   if (!l.ok) {
                       reloadSubaddresses();
                       reloadBalances();
                       return;
                   }
                   applySubaddresses(l.subs);
                   if (tokens)
                       applyTokenBalances(l.tokens);
               });
}

QString Wallet::address() const
{
    if (m_account < m_accounts.size())
        return m_accounts[m_account].toMap().value("address").toString();
    return m_primaryAddress;
}

QString Wallet::balance() const { return formatAtomic(m_balance, 4); }
QString Wallet::unlockedBalance() const { return formatAtomic(m_unlocked, 4); }
QString Wallet::lockedBalance() const { return formatAtomic(m_balance > m_unlocked ? m_balance - m_unlocked : 0, 4); }
QString Wallet::totalBalance() const { return formatAtomic(m_totalBalance, 4); }
QString Wallet::stakedBalance() const { return formatAtomic(m_staked, 4); }

double Wallet::syncProgress() const
{
    if (m_synced)
        return 1.0;
    // Unknown: no node has said how long the chain is, or everything it had is scanned and the node still has to
    // confirm that this was the end.
    if (m_daemonHeight == 0 || m_height >= m_daemonHeight)
        return -1.0;
    // Measured from the restore height at the earliest: a new wallet reports height 1 at its first poll, before core
    // jumps to the restore height, and progress from block 1 showed "93%" with months of blocks still to scan.
    const quint64 start = std::min(std::max(m_syncStartHeight, m_restoreHeight), m_height);
    if (m_daemonHeight <= start)
        return -1.0;
    return std::clamp(double(m_height - start) / double(m_daemonHeight - start), 0.0, 1.0);
}

double Wallet::estimatedHeight() const
{
    if (m_daemonHeight > 0)
        return double(m_daemonHeight);
    return m_lastNetHeight ? double(m_lastNetHeight + quint64(m_lastNetClock.elapsed() / 30000)) : 0.0;
}

void Wallet::updateSyncRate()
{
    // Below the restore height core only fetches block hashes, hundreds of times faster than the scan
    // after it; that rate says nothing about the time left, so the estimate starts at the restore height.
    if (m_synced || m_daemonHeight == 0 || m_height >= m_daemonHeight || m_height < m_restoreHeight) {
        m_rateSamples.clear();
        m_syncSecondsLeft = -1;
        return;
    }
    if (!m_rateClock.isValid())
        m_rateClock.start();
    const qint64 now = m_rateClock.elapsed();
    if (!m_rateSamples.empty() && m_height < m_rateSamples.back().second)
        m_rateSamples.clear();  // a rescan started over
    m_rateSamples.emplace_back(now, m_height);
    while (m_rateSamples.size() > 2 && now - m_rateSamples.front().first > 60000)
        m_rateSamples.pop_front();
    const auto [t0, h0] = m_rateSamples.front();
    if (now - t0 < 10000 || m_height <= h0) {
        m_syncSecondsLeft = -1;  // too early to tell, or stalled
        return;
    }
    const double blocksPerSec = double(m_height - h0) * 1000.0 / double(now - t0);
    m_syncSecondsLeft = double(m_daemonHeight - m_height) / blocksPerSec;
}

QVariantList Wallet::recentTransactions() const
{
    QVariantList out;
    const auto &all = m_history->all();
    for (size_t i = 0; i < all.size() && i < 8; ++i)
        out << m_history->toMap(all[i]);
    return out;
}

// --- daemon / sync ---------------------------------------------------------------------------

void Wallet::connectToDaemon(const QString &address, const QString &user, const QString &password, bool trusted)
{
    m_daemonAddress = address;
    if (!m_engine->isDemo())
        m_registry->setNode(address);
    // Nothing the last node said counts for this one. What the wallet itself knows (height, balance, stakes) stays.
    const bool wasSynced = m_synced;
    ++m_epoch;
    const quint64 epoch = ++m_connectEpoch;
    m_conn = ConnStatus::Disconnected;
    m_connecting = true;
    m_nodeMisses = 0;
    m_synced = false;
    m_daemonHeight = 0;
    m_hardFork = 0;
    m_syncSecondsLeft = -1;
    m_rateSamples.clear();
    emit connectionChanged();
    emit syncChanged();
    if (wasSynced)
        emit synchronizedChanged(false);
    struct Initial {
        ConnStatus conn = ConnStatus::Disconnected;
        quint64 daemonHeight = 0;
        quint64 restoreHeight = 0;
        int hf = 0;
        bool rescan = false;
    };
    run<Initial>(tr("Connecting to %1…").arg(address),
                 [address, user, password, trusted](IWallet &w) {
                     Initial r;
                     r.restoreHeight = 0;
                     // A restore that never got to scan (closed or crashed first) must resume as a restore;
                     // otherwise core sees a never-synced wallet, calls it new and skips its whole history.
                     if (w.blockHeight() <= 1 && w.attribute(QString::fromLatin1(kRestorePendingAttr)) == QLatin1String("1"))
                         w.setRecovering(true);
                     // Core keeps only the height the wallet was made with. A rescan's own starting block has to be given
                     // again every time, or core skips every block below the first one.
                     if (const QString from = w.attribute(QString::fromLatin1(kRestoreHeightAttr)); !from.isEmpty())
                         w.setRefreshFromHeight(from.toULongLong());
                     w.init(address, user, password, trusted);
                     // Ask the node for its state now: once the refresh thread starts, these calls block
                     // until the whole scan is finished (see IWallet::isRefreshing).
                     r.conn = w.connectionStatus();
                     if (r.conn == ConnStatus::Connected) {
                         r.daemonHeight = w.daemonHeight();
                         if (r.daemonHeight)
                             r.daemonHeight = std::max(r.daemonHeight, w.daemonTargetHeight());
                         else
                             r.conn = ConnStatus::Disconnected;   // core remembers that a node once answered
                         try {
                             r.hf = w.hardForkVersion().value_or(0);
                         } catch (const std::exception &) {
                         }
                     }
                     r.restoreHeight = w.refreshFromHeight();
                     if (const QString over = w.attribute(QString::fromLatin1(kRescanOverAttr)); !over.isEmpty() && w.blockHeight() >= over.toULongLong()) {
                         r.rescan = true;
                         w.rescanAsync();   // asked for before the app closed, and not begun
                     }
                     w.startRefresh();
                     return r;
                 },
                 [this, epoch](Initial r) {
                     if (epoch != m_connectEpoch)
                         return;   // another node was chosen meanwhile
                     m_connecting = false;
                     m_conn = r.conn;
                     m_daemonHeight = r.daemonHeight;
                     if (r.daemonHeight) {
                         m_lastNetHeight = r.daemonHeight;
                         m_lastNetClock.start();
                     }
                     m_hardFork = r.hf;
                     m_restoreHeight = r.restoreHeight;
                     if (r.rescan) {   // the height starts over
                         m_staleHeight = std::max<quint64>(m_height, 1);
                         m_staleClock.start();
                         m_height = 0;
                         m_syncStartHeight = m_restoreHeight;
                     }
                     emit connectionChanged();
                     emit syncChanged();
                     pollStatus();
                 });
}

void Wallet::pollStatus()
{
    if (m_pollInFlight || !m_w)
        return;
    m_pollInFlight = true;
    struct Status {
        bool scanning = false;  // core refresh thread busy: only local values were read
        ConnStatus conn = ConnStatus::Disconnected;
        quint64 height = 0, daemonHeight = 0, restoreHeight = 0;
        bool ok = false, synced = false, nodeReady = false;
        int hf = 0;
    };
    run<Status>(QString(),
                [](IWallet &w) {
                    Status s;
                    s.ok = true;
                    s.scanning = w.isRefreshing();       // try-lock, never blocks
                    s.height = w.blockHeight();          // lock-free
                    s.restoreHeight = w.refreshFromHeight();  // lock-free
                    if (s.scanning)
                        return s;                        // anything else would wait for the scan to end
                    s.conn = w.connectionStatus();
                    if (s.conn == ConnStatus::Connected) {
                        const quint64 node = w.daemonHeight();
                        if (!node) {   // core remembers that a node once answered; this one doesn't now
                            s.conn = ConnStatus::Disconnected;
                            return s;
                        }
                        // A node that is still catching up knows (from its peers) how long the chain really is.
                        s.daemonHeight = std::max(node, w.daemonTargetHeight());
                        // The node's height can be up to 30 s old, so allow a few blocks either way. A wallet far ahead
                        // of its node can't have its state confirmed by it.
                        s.nodeReady = node + 3 >= s.daemonHeight;
                        s.synced = w.synchronized() && s.nodeReady && s.restoreHeight <= node + 10 && s.height + 1 >= node && s.height <= node + 10;
                        try {
                            s.hf = w.hardForkVersion().value_or(0);
                        } catch (const std::exception &) {
                            s.hf = 0;  // node briefly unreachable; keep the rest of the status
                        }
                    }
                    return s;
                },
                [this, epoch = m_epoch](Status s) {
                    m_pollInFlight = false;
                    if (!s.ok || epoch != m_epoch || m_connecting)
                        return;   // the read failed, or it is about the last node or from before a rescan
                    if (m_staleHeight) {
                        // Core reports the old height until the rescan has really begun.
                        const bool begun = !m_rescanQueued && s.height < m_staleHeight;
                        if (!s.nodeReady)
                            m_staleClock.restart();   // it waits for a node that is up to date
                        if (!begun && m_staleClock.elapsed() < 120000) {
                            s.height = 0;
                            s.synced = false;
                        } else {
                            m_staleHeight = 0;
                        }
                    }
                    // One unanswered question is not a lost node.
                    if (!s.scanning && s.conn == ConnStatus::Disconnected && m_conn == ConnStatus::Connected && ++m_nodeMisses < 2)
                        return;
                    if (s.conn == ConnStatus::Connected)
                        m_nodeMisses = 0;
                    if (s.scanning) {
                        // Core is busy, perhaps only waiting for a node that never answers: that says nothing new
                        // about the node (onListenerUpdated counts it as connected when blocks arrive). Keep the live
                        // scan height from newBlock; the cached height lags until the scan ends.
                        s.height = std::max(s.height, m_height);
                        s.conn = m_conn;
                        s.daemonHeight = m_daemonHeight ? std::max(m_daemonHeight, s.height) : 0;
                        s.hf = m_hardFork;
                        // Looking for one new block every few seconds is not falling out of sync; many blocks are.
                        s.synced = m_synced && s.height <= m_syncedHeight + 5;
                    } else {
                        if (s.daemonHeight) {
                            m_lastNetHeight = s.daemonHeight;
                            m_lastNetClock.start();
                        }
                        if (s.synced)
                            m_syncedHeight = s.height;
                        if (s.conn == ConnStatus::Connected && !s.hf)
                            s.hf = m_hardFork;
                    }
                    const bool connChanged = s.conn != m_conn;
                    const bool heightChanged = s.height != m_height;
                    const bool syncFlip = s.synced != m_synced;
                    if (m_syncStartHeight == 0 || s.height < m_syncStartHeight)
                        m_syncStartHeight = s.height;
                    const bool scanEnded = m_scanning && !s.scanning;
                    m_scanning = s.scanning;
                    m_conn = s.conn;
                    m_height = s.height;
                    m_restoreHeight = s.restoreHeight;
                    m_daemonHeight = s.daemonHeight;
                    m_synced = s.synced;
                    m_hardFork = s.hf;
                    const bool wasUnread = m_historyUnread;
                    if (m_synced)   // until then "nothing found" is not "nothing there"
                        m_historyUnread = false;
                    if (wasUnread != m_historyUnread)
                        emit balanceChanged();
                    updateSyncRate();
                    if (scanEnded)
                        flushDeferredReloads();
                    else if (m_scanning)
                        snapshotDuringScan();
                    if (connChanged)
                        emit connectionChanged();
                    emit syncChanged();
                    if (syncFlip)
                        emit synchronizedChanged(m_synced);
                    if (syncFlip && m_synced)
                        run([](IWallet &w) {
                            if (w.attribute(QString::fromLatin1(kRestorePendingAttr)) == QLatin1String("1")) {
                                w.setAttribute(QString::fromLatin1(kRescanOverAttr), QString());
                                w.setAttribute(QString::fromLatin1(kRestorePendingAttr), QStringLiteral("0"));
                                w.store();
                            }
                        });
                    if (heightChanged || syncFlip)
                        reloadBalances();
                    // History is expensive; while catching up refresh it only every ~8 polls.
                    if (syncFlip || (heightChanged && (m_synced || ++m_pollTick % 8 == 0))) {
                        reloadHistory();
                        if (syncFlip && m_synced) {
                            reloadStakes();
                            reloadBns();
                            syncTokenRegistry();
                        }
                    }
                });
}

void Wallet::onListenerUpdated(bool historyMayChange, quint64 scanHeight)
{
    if (scanHeight > m_height && !m_rescanQueued && !m_connecting) {
        m_staleHeight = 0;
        m_height = scanHeight;
        if (m_daemonHeight && m_daemonHeight < m_height)
            m_daemonHeight = m_height;
        if (m_conn == ConnStatus::Disconnected) {   // blocks arrive: the node answers after all
            m_conn = ConnStatus::Connected;
            m_nodeMisses = 0;
            emit connectionChanged();
        }
        emit syncChanged();
    }
    reloadBalances();
    if (historyMayChange) {
        reloadHistory();
        if (m_synced && m_bnsWanted && (!m_bnsLoaded || m_bnsFailed) && (!m_bnsRetry.isValid() || m_bnsRetry.elapsed() > 30000))
            reloadBns();     // the last read failed
        if (m_synced)
            reloadStakes();  // needs the node; while scanning it would block the worker until the scan ends
    }
}

void Wallet::refreshAll()
{
    run([](IWallet &w) { w.refreshAsync(); });
    if (tokensEnabled() && m_engine->isDemo())
        loadDemoTokens();
    reloadBalances();
    reloadHistory();
    reloadSubaddresses();
    reloadAddressBook();
    reloadStakes();
    reloadBns();
}

void Wallet::rescanBlockchain() { startRescan(std::nullopt); }
void Wallet::rescanBlockchainFrom(double height) { startRescan(quint64(std::max(0.0, height))); }

void Wallet::startRescan(std::optional<quint64> from)
{
    if (from && m_daemonHeight && *from > m_daemonHeight) {
        emit error(tr("The chain has only %1 blocks").arg(m_daemonHeight));
        return;
    }
    const bool wasSynced = m_synced;
    const quint64 epoch = ++m_epoch;
    m_staleHeight = std::max<quint64>(m_height, 1);
    m_staleClock.start();
    m_rescanQueued = true;
    m_synced = false;
    m_height = 0;               // progress comes back through newBlock as the rescan runs
    if (from)
        m_restoreHeight = *from;
    m_syncStartHeight = m_restoreHeight;
    m_syncSecondsLeft = -1;
    m_rateSamples.clear();
    m_historyUnread = true;
    emit syncChanged();
    emit balanceChanged();
    if (wasSynced)
        emit synchronizedChanged(false);
    // A user action: a scan that is running ends first, so the rescan starts now and no old height arrives after it.
    auto *listener = m_listener.get();
    run<bool>(tr("Starting the rescan…"),
              [from, listener](IWallet &w) {
                  listener->resetHeight();
                  if (from)
                      w.setRefreshFromHeight(*from);
                  // Closed before the scan has got anywhere, it must go on as a restore: core would take the empty wallet
                  // for a new one and skip its history. Cleared once synced, like after a restore.
                  w.setAttribute(QString::fromLatin1(kRestoreHeightAttr), QString::number(from ? *from : w.refreshFromHeight()));
                  w.setAttribute(QString::fromLatin1(kRestorePendingAttr), QStringLiteral("1"));
                  w.setAttribute(QString::fromLatin1(kRescanOverAttr), QString::number(w.blockHeight()));
                  w.rescanAsync();
                  return true;
              },
              [this, epoch, from](bool ok) {
                  m_rescanQueued = false;
                  if (!ok || epoch != m_epoch)
                      return;
                  m_staleClock.restart();
                  emit info(from ? tr("Rescanning from block %1").arg(*from) : tr("Rescan started"));
              });
}

void Wallet::store()
{
    run<bool>(tr("Saving wallet…"), [](IWallet &w) { return w.store(); },
              [this](bool ok) { if (!ok) emit error(tr("Could not save the wallet file")); });
}

// --- reloads ---------------------------------------------------------------------------------

// At most one reload of each kind is queued or running. Requests that arrive meanwhile set a dirty flag
// and trigger exactly one more run. Without this, scan progress events (many per second during a long
// restore) queued thousands of reloads; their QFutureWatchers piled up and made shutdown take minutes.
// A background reload on the wallet's single worker. Started while no scan ran, it can still meet one that
// began in the meantime: core's lock would then hold the worker (and every user action queued behind it)
// until the scan ends, minutes on a restore. So it steps aside and runs again when the scan is over.
template <typename R>
void Wallet::runReload(Reload r, std::function<R(IWallet &)> work, std::function<void(R)> apply, std::function<void()> failed)
{
    struct Res {
        bool deferred = false, ok = false;
        R value{};
    };
    run<Res>(QString(),
             [work = std::move(work)](IWallet &w) {
                 Res x;
                 if (w.isRefreshing())
                     x.deferred = true;
                 else {
                     x.value = work(w);
                     x.ok = true;
                 }
                 return x;
             },
             [this, r, apply = std::move(apply), failed = std::move(failed)](Res x) {
                 endReload(r);
                 if (x.deferred) {
                     m_reloadDirty |= 1 << int(r);
                     m_scanning = true;  // flushDeferredReloads runs when the poll sees the scan end
                     return;
                 }
                 if (x.ok)   // a read that failed says nothing: keep what is shown
                     apply(std::move(x.value));
                 else if (failed)
                     failed();
             });
}

bool Wallet::beginReload(Reload r)
{
    const int bit = 1 << int(r);
    if ((m_reloadInFlight & bit) || m_scanning) {
        m_reloadDirty |= bit;   // while scanning: core's lock would block the worker; run when the scan ends
        return false;
    }
    if (!m_w)
        return false;
    m_reloadInFlight |= bit;
    return true;
}

void Wallet::flushDeferredReloads()
{
    const int dirty = m_reloadDirty;
    m_reloadDirty = 0;
    for (int r = 0; r <= int(Reload::Bns); ++r)
        if (dirty & (1 << r))
            switch (Reload(r)) {
            case Reload::Balances: reloadBalances(); break;
            case Reload::History: reloadHistory(); break;
            case Reload::Subaddresses: reloadSubaddresses(); break;
            case Reload::AddressBook: reloadAddressBook(); break;
            case Reload::Stakes: reloadStakes(); break;
            case Reload::Bns: reloadBns(); break;
            }
}

void Wallet::endReload(Reload r)
{
    const int bit = 1 << int(r);
    m_reloadInFlight &= ~bit;
    if ((m_reloadDirty & bit) && !m_scanning) {
        m_reloadDirty &= ~bit;
        QMetaObject::invokeMethod(this, [this, r] {
            switch (r) {
            case Reload::Balances: reloadBalances(); break;
            case Reload::History: reloadHistory(); break;
            case Reload::Subaddresses: reloadSubaddresses(); break;
            case Reload::AddressBook: reloadAddressBook(); break;
            case Reload::Stakes: reloadStakes(); break;
            case Reload::Bns: reloadBns(); break;
            }
        }, Qt::QueuedConnection);
    }
}

void Wallet::reloadBalances()
{
    if (!beginReload(Reload::Balances))
        return;
    struct B {
        std::vector<AccountRecord> accounts;
        std::vector<TokenBalance> tokens;
    };
    const bool tokens = tokensEnabled();
    const quint32 acct = quint32(m_account);
    runReload<B>(Reload::Balances,
           [tokens, acct](IWallet &w) {
               B b{w.accounts(), {}};
               if (tokens)
                   b.tokens = w.tokenBalances(acct);
               return b;
           },
           [this, tokens, acct](B b) {
               applyAccounts(b.accounts);
               if (tokens && !b.accounts.empty() && acct == quint32(m_account))
                   applyTokenBalances(b.tokens);
           });
}

void Wallet::applyAccounts(const std::vector<AccountRecord> &accounts)
{
    if (accounts.empty())
        return;  // a wallet always has account #0; empty means the read failed, so keep what is shown
    QVariantList accs;
    quint64 total = 0;
    for (const auto &a : accounts) {
        accs << QVariantMap{{"index", a.index}, {"address", a.address}, {"label", a.label},
                            {"balance", formatAtomic(a.balance, 4)}, {"unlocked", formatAtomic(a.unlocked, 4)}};
        total += a.balance;
    }
    const bool accChanged = accs != m_accounts;
    const bool first = !m_accountsLoaded;
    m_accountsLoaded = true;
    m_accountRecords = accounts;
    m_accounts = accs;
    if (m_account >= int(accounts.size()))
        m_account = 0;
    const AccountRecord &cur = accounts[size_t(m_account)];
    const bool balChanged = cur.balance != m_balance || cur.unlocked != m_unlocked || total != m_totalBalance || first;
    m_balance = cur.balance;
    m_unlocked = cur.unlocked;
    m_totalBalance = total;
    if (accChanged) {
        emit accountsChanged();
        emit accountIndexChanged();
    }
    if (balChanged)
        emit balanceChanged();
}

void Wallet::reloadHistory()
{
    if (!beginReload(Reload::History))
        return;
    runReload<std::vector<TxRecord>>(Reload::History, [](IWallet &w) { return w.history(); },
                               [this](std::vector<TxRecord> txs) {
                                   applyHistory(std::move(txs));
                               });
}

void Wallet::applyHistory(std::vector<TxRecord> txs)
{
    m_history->setTransactions(std::move(txs));
    if (tokensEnabled())
        updateTokenMeta();
    emit historyChanged();
    announceReceived();
    qsizetype mined = 0;
    for (const TxRecord &t : m_history->all())
        if (!t.pending && !t.failed && (t.kind == TxRecord::Kind::Stake || t.kind == TxRecord::Kind::Bns))
            ++mined;
    if (mined != std::exchange(m_minedNodeTxs, mined) && m_bnsLoaded) {   // a name or stake of ours is in a block now
        reloadBns();
        reloadStakes();
    }
}

// "Received …": once per payment, from the history, which knows change, tokens and rewards from payments. Transactions
// seen before (a rescan finds them all again) are not news.
void Wallet::announceReceived()
{
    for (const TxRecord &t : m_history->all()) {
        if (m_historySeen && m_receivedIds.contains(t.hash) && !m_knownTxs.contains(t.hash) && t.incoming && !t.failed && t.amount) {
            const bool known = m_history->amountKnown(t);
            emit moneyReceived(t.hash, known ? m_history->amountText(t, 9) : QString(), known ? m_history->unit(t) : QString());
        }
    }
    for (const TxRecord &t : m_history->all()) {
        m_knownTxs.insert(t.hash);
        m_receivedIds.remove(t.hash);
    }
    m_historySeen = true;
}

// During a long scan normal reloads are deferred (core's lock would block them until the scan ends).
// Every 60 s, briefly pause the scan to show the balance and transactions found so far, then resume.
void Wallet::snapshotDuringScan()
{
    // Only once the scan is past the restore height: below it core just fetches block hashes (nothing of
    // ours can be there), and interrupting that fast phase makes it markedly slower.
    // Except when the node was lost and came back with a scan at once: then nobody has said yet how long the chain is.
    const bool heightUnknown = m_daemonHeight == 0 && m_conn == ConnStatus::Connected;
    if (m_staleHeight || (!heightUnknown && m_height < m_restoreHeight + 1000))
        return;
    if (m_snapshotInFlight || (m_snapshotClock.isValid() && m_snapshotClock.elapsed() < (heightUnknown ? 15000 : 60000)))
        return;
    m_snapshotInFlight = true;
    m_snapshotClock.restart();
    struct Snap {
        std::vector<AccountRecord> accounts;
        std::vector<TxRecord> txs;
        quint64 daemonHeight = 0;
    };
    run<Snap>(QString(),
              [heightUnknown](IWallet &w) {
                  auto read = [heightUnknown](IWallet &x) {
                      Snap s{x.accounts(), x.history(), 0};
                      if (heightUnknown && x.connectionStatus() == ConnStatus::Connected)
                          if (const quint64 node = x.daemonHeight())
                              s.daemonHeight = std::max(node, x.daemonTargetHeight());
                      return s;
                  };
                  return withScanPaused<Snap>(read, w);
              },
              [this, epoch = m_epoch](Snap s) {
                  m_snapshotInFlight = false;
                  if (epoch != m_epoch)
                      return;   // another node, or a rescan, since
                  if (s.daemonHeight && !m_daemonHeight) {
                      m_daemonHeight = m_lastNetHeight = std::max(s.daemonHeight, m_height);
                      m_lastNetClock.start();
                      emit syncChanged();
                  }
                  if (s.accounts.empty())
                      return;  // the call failed; keep what is shown
                  applyAccounts(s.accounts);
                  applyHistory(std::move(s.txs));
              });
}

void Wallet::reloadSubaddresses()
{
    if (!beginReload(Reload::Subaddresses))
        return;
    const quint32 acct = quint32(m_account);
    runReload<std::vector<SubaddressRecord>>(Reload::Subaddresses, [acct](IWallet &w) { return w.subaddresses(acct); },
                                       [this, acct](std::vector<SubaddressRecord> subs) {
                                           if (acct == quint32(m_account))
                                               applySubaddresses(subs);
                                       });
}

void Wallet::applySubaddresses(const std::vector<SubaddressRecord> &subs)
{
    if (subs.empty())
        return;  // index 0 always exists; empty means the read failed
    QVariantList out;
    for (const auto &s : subs)
        out << QVariantMap{{"index", s.index}, {"address", s.address}, {"label", s.label}};
    m_subaddresses = out;
    m_subsLoaded = true;
    emit subaddressesChanged();
}

void Wallet::reloadAddressBook()
{
    if (!beginReload(Reload::AddressBook))
        return;
    runReload<std::vector<AddressBookRecord>>(Reload::AddressBook, [](IWallet &w) { return w.addressBook(); },
                                        [this](std::vector<AddressBookRecord> rows) {
                                            applyAddressBook(rows);
                                        });
}

void Wallet::applyAddressBook(const std::vector<AddressBookRecord> &rows)
{
    QVariantList out;
    for (const auto &r : rows)
        out << QVariantMap{{"rowId", r.rowId}, {"address", r.address}, {"description", r.description}};
    m_addressBook = out;
    emit addressBookChanged();
}

void Wallet::reloadStakes()
{
    if (!m_synced)   // needs a node that is up to date; pollStatus asks once it is
        return;
    if (!beginReload(Reload::Stakes))
        return;
    runReload<std::vector<StakeRecord>>(Reload::Stakes, [](IWallet &w) { return w.stakes(); },
                                  [this](std::vector<StakeRecord> st) {
                                      QVariantList out;
                                      quint64 total = 0;
                                      for (const auto &s : st) {
                                          total += s.amount;
                                          QString state = s.decommissioned ? QStringLiteral("decommissioned")
                                                          : s.awaiting     ? QStringLiteral("awaiting")
                                                          : s.unlockHeight ? QStringLiteral("unlocking")
                                                                           : QStringLiteral("active");
                                          out << QVariantMap{{"masterNodeKey", s.masterNodeKey},
                                                             {"amount", formatAtomic(s.amount, 4)},
                                                             {"unlockHeight", s.unlockHeight ? double(*s.unlockHeight) : 0.0},
                                                             {"state", state}};
                                      }
                                      m_stakes = out;
                                      m_staked = total;
                                      m_stakesLoaded = true;
                                      emit stakesChanged();
                                  });
}

void Wallet::setBnsWanted(bool wanted)
{
    if (wanted == m_bnsWanted)
        return;
    m_bnsWanted = wanted;
    emit bnsChanged();
    // Going back and forth between pages doesn't ask again each time.
    if (wanted && (!m_bnsLoaded || m_bnsFailed || m_bnsStale || !m_bnsRetry.isValid() || m_bnsRetry.elapsed() > 60000))
        reloadBns();
}

void Wallet::reloadBns()
{
    if (!m_bnsWanted) {   // only while the page is open, see bnsWanted
        m_bnsStale = true;
        return;
    }
    if (!m_synced || !beginReload(Reload::Bns))
        return;
    m_bnsStale = false;
    m_bnsRetry.start();
    runReload<std::vector<BnsRecord>>(Reload::Bns, [](IWallet &w) { return w.bnsRecords(); },
                                [this](std::vector<BnsRecord> recs) {
                                    QVariantList out;
                                    for (const auto &b : recs)
                                        out << QVariantMap{{"name", b.name}, {"nameHash", b.nameHash}, {"owner", b.owner},
                                                           {"backupOwner", b.backupOwner}, {"bchat", b.bchat},
                                                           {"wallet", b.wallet}, {"belnet", b.belnet}, {"eth", b.eth},
                                                           {"updateHeight", double(b.updateHeight)},
                                                           {"expirationHeight", double(b.expirationHeight)}};
                                    m_bns = out;
                                    m_bnsLoaded = true;
                                    m_bnsFailed = false;
                                    emit bnsChanged();
                                },
                                [this] {
                                    m_bnsFailed = true;
                                    emit bnsChanged();
                                });
}

// --- receive ---------------------------------------------------------------------------------

void Wallet::addSubaddress(const QString &label)
{
    const quint32 acct = quint32(m_account);
    act([acct, label](IWallet &w) { w.addSubaddress(acct, label); }, 1 << int(Reload::Subaddresses));
}

void Wallet::setSubaddressLabel(int index, const QString &label)
{
    const quint32 acct = quint32(m_account);
    act([acct, index, label](IWallet &w) { w.setSubaddressLabel(acct, quint32(index), label); },
        (1 << int(Reload::Subaddresses)) | (1 << int(Reload::Balances)));
}

void Wallet::addAccount(const QString &label)
{
    act([label](IWallet &w) { w.addAccount(label); }, 1 << int(Reload::Balances), tr("Account created"));
}

void Wallet::setAccountLabel(int index, const QString &label)
{
    act([index, label](IWallet &w) { w.setAccountLabel(quint32(index), label); }, 1 << int(Reload::Balances));
}

QString Wallet::makePaymentUri(const QString &address, const QString &amount, const QString &description) const
{
    QUrlQuery q;
    if (!amount.trimmed().isEmpty())
        q.addQueryItem(QStringLiteral("tx_amount"), amount.trimmed());
    if (!description.trimmed().isEmpty())
        q.addQueryItem(QStringLiteral("tx_description"), QString::fromLatin1(QUrl::toPercentEncoding(description.trimmed())));
    const QString query = q.toString(QUrl::FullyEncoded);
    return QStringLiteral("beldex:") + address + (query.isEmpty() ? QString() : QLatin1Char('?') + query);
}

// --- send ------------------------------------------------------------------------------------

// Core's "not enough money … available only 0" also happens when the funds are there but still locked: every
// transaction locks its change (and anything received) for 10 blocks. Say so when part of the balance is locked.
QString Wallet::explainTxError(const QString &raw) const
{
    QString msg = friendlyError(raw);
    if ((raw.contains(QLatin1String("not enough money"), Qt::CaseInsensitive) ||
         raw.contains(QLatin1String("not enough unlocked"), Qt::CaseInsensitive) ||
         raw.contains(QLatin1String("No unlocked balance"), Qt::CaseInsensitive)) &&
        m_balance > m_unlocked)
        msg += QStringLiteral("\n") +
               tr("Part of this account's balance is still locked: change and received funds unlock 10 blocks (about 5 "
                  "minutes) after their transaction. Time-locked payments take longer. Try again then.");
    return msg;
}

void Wallet::emitCreated(std::unique_ptr<IPendingTx> tx, const QString &kind, const QStringList &dests, bool flash,
                         const QString &note, const QString &tokenId, const QString &unit, const QString &amountText)
{
    if (!tx)
        return;  // the call threw; run() already reported it
    if (!tx->ok()) {
        emit error(explainTxError(tx->errorString()));
        return;
    }
    auto *p = new PendingTransaction(std::move(tx), kind, dests, flash, note, this);
    if (!unit.isNull())
        p->setToken(tokenId, unit, amountText);
    QQmlEngine::setObjectOwnership(p, QQmlEngine::CppOwnership);
    emit transactionCreated(p);
}

bool Wallet::parseDestinations(const QVariantList &destinations, std::optional<int> decimals, QStringList &addrs, QList<quint64> &amounts)
{
    for (const auto &v : destinations) {
        const auto m = v.toMap();
        const QString a = m.value("address").toString().trimmed();
        const auto amt = decimals ? bdx::parseUnits(m.value("amount").toString(), *decimals)
                                  : m_engine->amountFromString(m.value("amount").toString());
        if (!m_engine->addressValid(a, m_net)) {
            emit error(tr("Invalid %1 address: %2").arg(netName().toLower(), a.left(14) + QStringLiteral("…")));
            return false;
        }
        if (!amt || *amt == 0) {
            emit error(tr("Invalid amount: %1").arg(m.value("amount").toString()));
            return false;
        }
        addrs << a;
        amounts << *amt;
    }
    if (addrs.isEmpty()) {
        emit error(tr("Add at least one recipient"));
        return false;
    }
    return true;
}

QString Wallet::blocksAsTime(double blocks)
{
    const double minutes = blocks / 2;   // a block every 30 seconds
    auto text = [](double v) { return QString::number(v, 'f', v < 10 && std::round(v * 10) != std::round(v) * 10 ? 1 : 0); };
    if (minutes < 1.5)
        return tr("about a minute");
    if (minutes < 90)
        //: %1 is a number from 2 to 90, sometimes with a decimal. Use an abbreviation if the word would have to change with the number.
        return tr("about %1 minutes").arg(std::round(minutes));
    if (minutes < 48 * 60)
        //: %1 is a number like 3 or 3.5. Use an abbreviation if the word would have to change with the number.
        return tr("about %1 hours").arg(text(minutes / 60));
    //: %1 is a number like 3 or 3.5. Use an abbreviation if the word would have to change with the number.
    return tr("about %1 days").arg(text(minutes / 60 / 24));
}

void Wallet::createLocked(const QVariantList &destinations, double blocks, bool all)
{
    if (!(blocks >= 1 && blocks <= 1000000)) {
        emit error(tr("Lock for 1 to 1,000,000 blocks"));
        return;
    }
    if (m_watchOnly) {
        emit error(tr("A view-only wallet can't make time-locked payments"));
        return;
    }
    QStringList addrs;
    QList<quint64> amounts;
    if (all) {
        const QString to = destinations.size() == 1 ? destinations.first().toMap().value("address").toString().trimmed() : QString();
        if (destinations.size() > 1) {
            emit error(tr("Sending everything needs a single recipient"));
            return;
        }
        if (!to.isEmpty() && !m_engine->addressValid(to, m_net)) {
            emit error(tr("Invalid %1 address: %2").arg(netName().toLower(), to.left(14) + QStringLiteral("…")));
            return;
        }
        addrs << (to.isEmpty() ? address() : to);
    } else if (!parseDestinations(destinations, std::nullopt, addrs, amounts)) {
        return;
    }
    QVariantList atomic;
    for (quint64 a : std::as_const(amounts))
        atomic << a;
    const QVariantMap args{{"addresses", addrs}, {"amounts", atomic}, {"blocks", quint64(blocks)}};
    const quint32 acct = quint32(m_account);
    QString note = tr("Nobody can spend these coins before that block, the receiver included, and nobody can lift the lock.");
    if (all)
        note = tr("Sends the entire unlocked BDX balance of this account, from all of its addresses.") + QLatin1Char(' ') + note;
    run<std::unique_ptr<IPendingTx>>(tr("Creating transaction…"),
                                     [args, acct](IWallet &w) { return w.toolTransaction(QStringLiteral("locked"), args, PrioritySlow, acct); },
                                     [this, addrs, all, note](std::unique_ptr<IPendingTx> tx) {
                                         emitCreated(std::move(tx), all ? QStringLiteral("sweep") : QStringLiteral("transfer"), addrs, false, note);
                                     });
}

void Wallet::burnCoins(const QString &amount, const QString &txid)
{
    if (m_watchOnly) {
        emit error(tr("A view-only wallet can't burn coins"));
        return;
    }
    QVariantMap args;
    if (!amount.trimmed().isEmpty()) {
        const auto atomic = m_engine->amountFromString(amount);
        if (!atomic || *atomic == 0) {
            emit error(tr("Invalid amount: %1").arg(amount));
            return;
        }
        args[QStringLiteral("atomic")] = *atomic;
    } else {
        static const QRegularExpression hex(QStringLiteral("^[0-9a-fA-F]{64}$"));
        if (!hex.match(txid.trimmed()).hasMatch()) {
            emit error(tr("Enter an amount or a transaction ID"));
            return;
        }
        args[QStringLiteral("txid")] = txid.trimmed().toLower();
    }
    const quint32 acct = quint32(m_account);
    run<std::unique_ptr<IPendingTx>>(tr("Creating transaction…"),
                                     [args, acct](IWallet &w) { return w.toolTransaction(QStringLiteral("burn"), args, PrioritySlow, acct); },
                                     [this](std::unique_ptr<IPendingTx> tx) {
                                         emitCreated(std::move(tx), QStringLiteral("burn"), {}, false,
                                                     tr("Burned coins are destroyed. Nobody can ever get them back. The burned amount is public on the blockchain."));
                                     });
}

void Wallet::setDescription(const QString &text)
{
    const QString d = text.trimmed();
    if (d == m_description || m_releasing || !m_w)
        return;
    act([d](IWallet &w) {
            if (!w.setAttribute(QString::fromLatin1(kDescriptionAttr), d))
                throw std::runtime_error("Could not save the description");
        },
        0, tr("Description saved"));
    m_description = d;
    emit descriptionChanged();
}

void Wallet::createTransaction(const QVariantList &destinations, bool flash, const QString &tokenId)
{
    flash = flash && !m_watchOnly;   // a file to be signed elsewhere carries no flash request: don't pay for one
    std::optional<int> decimals;
    if (!tokenId.isEmpty()) {
        decimals = tokenDecimals(tokenId);
        if (!tokensEnabled() || !decimals) {
            emit error(tr("Unknown token %1").arg(tokenId.left(12) + QStringLiteral("…")));
            return;
        }
    }
    QStringList addrs;
    QList<quint64> amounts;
    if (!parseDestinations(destinations, decimals, addrs, amounts))
        return;
    const quint32 acct = quint32(m_account);
    const uint32_t prio = flash ? PriorityFlash : PrioritySlow;
    QString unit, amountText;
    if (decimals) {
        quint64 sum = 0;
        for (auto a : amounts)
            sum += a;
        unit = tokenMeta(tokenId).value("ticker").toString();
        amountText = bdx::formatUnits(sum, *decimals, *decimals);
    }
    run<std::unique_ptr<IPendingTx>>(tr("Creating transaction…"),
                                     [addrs, amounts, prio, acct, tokenId](IWallet &w) {
                                         return w.createTransaction(addrs, amounts, prio, acct, tokenId);
                                     },
                                     [this, addrs, flash, tokenId, unit, amountText](std::unique_ptr<IPendingTx> tx) {
                                         emitCreated(std::move(tx), QStringLiteral("transfer"), addrs, flash, {}, tokenId,
                                                     unit, amountText);
                                     });
}

void Wallet::createSweepAll(bool flash)
{
    flash = flash && !m_watchOnly;   // a file to be signed elsewhere carries no flash request: don't pay for one
    const quint32 acct = quint32(m_account);
    const uint32_t prio = flash ? PriorityFlash : PrioritySlow;
    run<std::unique_ptr<IPendingTx>>(tr("Creating sweep transaction…"),
                                     [prio, acct](IWallet &w) { return w.createSweepAll(prio, acct); },
                                     [this, flash](std::unique_ptr<IPendingTx> tx) {
                                         emitCreated(std::move(tx), QStringLiteral("sweep"), {m_primaryAddress}, flash,
                                                     tr("Sends the entire unlocked balance of this account, from all of its addresses, to the wallet's primary address."));
                                     });
}

void Wallet::sweep(const QString &what, const QString &address, bool flash)
{
    flash = flash && !m_watchOnly;   // a file to be signed elsewhere carries no flash request: don't pay for one
    const QString to = address.trimmed();
    if (!to.isEmpty() && !m_engine->addressValid(to, m_net)) {
        emit error(tr("Invalid %1 address: %2").arg(netName().toLower(), to.left(14) + QStringLiteral("…")));
        return;
    }
    const bool bdxOnly = what == QLatin1String("bdx");
    const bool all = what == QLatin1String("all");
    if (!bdxOnly && (!tokensEnabled() || (!all && !tokenDecimals(what)))) {
        emit error(tr("Unknown token %1").arg(what.left(12) + QStringLiteral("…")));
        return;
    }
    const quint32 acct = quint32(m_account);
    const uint32_t prio = flash ? PriorityFlash : PrioritySlow;
    const QString dest = to.isEmpty() ? this->address() : to;
    const QString where = to.isEmpty() ? tr("this account's address") : tr("the address above");
    QString unit, note;
    if (bdxOnly) {
        unit = QStringLiteral("BDX");
        note = tokensEnabled() ? tr("Sends the entire unlocked BDX balance of this account, from all of its addresses, to %1. Tokens stay.").arg(where)
                               : tr("Sends the entire unlocked balance of this account, from all of its addresses, to %1.").arg(where);
    } else if (all) {
        unit = QString(QLatin1String(""));  // mixed: BDX and tokens
        note = tr("Sends the entire unlocked BDX balance and every token of this account to %1.").arg(where);
    } else {
        unit = tokenMeta(what).value("ticker").toString();
        note = tr("Sends the entire unlocked %1 balance of this account to %2. The fee is paid in BDX.").arg(unit, where);
    }
    const int decimals = bdxOnly || all ? 0 : *tokenDecimals(what);
    run<std::unique_ptr<IPendingTx>>(tr("Creating sweep transaction…"),
                                     // `dest`, not the empty field: core's own default is account 0, not the account shown.
                                     [what, dest, prio, acct](IWallet &w) { return w.sweep(what, dest, prio, acct); },
                                     [this, flash, dest, note, what, unit, bdxOnly, all, decimals](std::unique_ptr<IPendingTx> tx) {
                                         if (bdxOnly) {
                                             emitCreated(std::move(tx), QStringLiteral("sweep"), {dest}, flash, note);
                                             return;
                                         }
                                         const QString text = all ? tr("All BDX and tokens")
                                                                  : tx && tx->ok() ? bdx::formatUnits(tx->amount(), decimals, decimals)
                                                                                   : QString();
                                         emitCreated(std::move(tx), QStringLiteral("sweep"), {dest}, flash, note,
                                                     all ? QString() : what, unit, text);
                                     });
}

void Wallet::estimateFee(int recipients, bool flash)
{
    flash = flash && !m_watchOnly;   // a file to be signed elsewhere carries no flash request: don't pay for one
    const uint32_t prio = flash ? PriorityFlash : PrioritySlow;
    run<quint64>(QString(), [prio, recipients](IWallet &w) { return w.estimateFee(prio, quint32(std::max(1, recipients))); },
                 [this](quint64 fee) { emit feeEstimated(fee ? formatAtomic(fee, 6) : QStringLiteral("—")); });
}

void Wallet::commitTransaction(PendingTransaction *tx)
{
    if (!tx || !tx->raw() || m_releasing)
        return;
    if (m_watchOnly) {
        emit error(tr("A view-only wallet can't send. Save the transaction and sign it with the full wallet"));
        emit transactionApprovalMissing();
        return;
    }
    // Never from behind the lock screen, whatever the approval setting says.
    if (auto *sec = Security::instance(); sec && sec->locked()) {
        emit error(tr("The wallet is locked"));
        emit transactionApprovalMissing();
        return;
    }
    // Nothing is broadcast without an approval (password or OS check) when the user asked for one, whatever
    // called this: the check lives here, not only in the confirmation dialog.
    if (auto *sec = Security::instance(); sec && sec->txApproval() && !sec->consumeApproval(m_path)) {
        emit error(tr("Approve the transaction with your password first"));
        emit transactionApprovalMissing();
        return;
    }
    IPendingTx *raw = tx->raw();
    const bool flash = tx->flash();
    const QString tokenOpId = tx->kind().startsWith(QLatin1String("token-")) ? tx->tokenId() : QString();
    QPointer<PendingTransaction> guard(tx);
    struct Sent {
        bool ok = false;
        QString error;
        QStringList ids;
    };
    m_committing = true;
    run<Sent>(tr("Broadcasting transaction…"),
                                  [this, raw, flash, tokenOpId](IWallet &w) {
                                      // Runs before the wallet object goes away (finishRelease waits for this job).
                                      struct Done { std::atomic<bool> &f; ~Done() { f = false; } } done{m_committing};
                                      Sent r;
                                      r.ids = raw->txids();   // core empties the pending transaction on commit
                                      r.ok = raw->commit(flash);
                                      if (r.ok) {
                                          // History can't name the token of an update (it has no token outputs).
                                          for (const QString &id : std::as_const(r.ids))
                                              if (!tokenOpId.isEmpty())
                                                  w.setAttribute(QStringLiteral("beldex-gui.token-op.") + id, tokenOpId);
                                          w.store();
                                      } else {
                                          r.error = raw->errorString();
                                      }
                                      return r;
                                  },
                                  [this, guard, tokenOpId](Sent r) {
                                      const QStringList ids = r.ids;
                                      if (r.ok && !tokenOpId.isEmpty() && !m_engine->isDemo()) {
                                          // The registry changes once the transaction is in a block (~30 s each).
                                          QPointer<Wallet> self(this);
                                          for (int ms : {40000, 100000, 200000})
                                              QTimer::singleShot(ms, this, [self, tokenOpId] {
                                                  if (self)
                                                      self->m_registry->refreshToken(tokenOpId);
                                              });
                                      }
                                      emit transactionCommitted(r.ok, r.ok ? tr("Transaction sent") : bdx::coreText(r.error), ids);
                                      if (guard)
                                          guard->deleteLater();
                                      refreshAll();
                                  });
}

void Wallet::discardTransaction(PendingTransaction *tx)
{
    if (tx)
        tx->deleteLater();
}

// --- history / address book -------------------------------------------------------------------

void Wallet::setTxNote(const QString &txid, const QString &note)
{
    act([txid, note](IWallet &w) {
            if (!w.setTxNote(txid, note))
                throw std::runtime_error("Could not save the note");
        },
        1 << int(Reload::History), tr("Note saved"));
}

QString Wallet::txKey(const QString &txid)
{
    return runSync<QString>([txid](IWallet &w) { return w.txKey(txid); });
}

bool Wallet::addAddressBookEntry(const QString &address, const QString &description)
{
    if (!m_engine->addressValid(address.trimmed(), m_net)) {
        emit error(tr("That is not a valid %1 address").arg(netName().toLower()));
        return false;
    }
    const QString a = address.trimmed();
    act([a, description](IWallet &w) {
            if (!w.addAddressBookRow(a, description))
                throw std::runtime_error("Could not save the contact");
        },
        1 << int(Reload::AddressBook), tr("Contact saved"));
    return true;
}

void Wallet::deleteAddressBookEntry(int rowId)
{
    act([rowId](IWallet &w) { w.deleteAddressBookRow(rowId); }, 1 << int(Reload::AddressBook));
}

// --- staking ---------------------------------------------------------------------------------

void Wallet::stake(const QString &masterNodeKey, const QString &amount)
{
    const QString key = masterNodeKey.trimmed();
    if (!m_engine->masterNodeKeyValid(key)) {
        emit error(tr("Master node key must be 64 hex characters"));
        return;
    }
    const auto amt = m_engine->amountFromString(amount);
    if (!amt || *amt == 0) {
        emit error(tr("Enter the amount to stake"));
        return;
    }
    run<std::unique_ptr<IPendingTx>>(tr("Preparing stake…"), [key, a = *amt](IWallet &w) { return w.stake(key, a); },
                                     [this, key](std::unique_ptr<IPendingTx> tx) {
                                         emitCreated(std::move(tx), QStringLiteral("stake"), {key}, false,
                                                     tr("Staked BDX stay in your wallet but are locked until you request an unlock."));
                                     });
}

QVariantMap Wallet::parseRegistration(const QString &text) const
{
    auto bad = [](const QString &why) { return QVariantMap{{"error", why}}; };
    QStringList t = text.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (t.isEmpty())
        return {};
    const auto start = t.indexOf(QStringLiteral("register_master_node"));
    if (start < 0)
        return bad(tr("This is not a registration command. It starts with \"register_master_node\"."));
    t = t.mid(start + 1);
    // The signature ends the command; the node prints a few more sentences after it.
    static const QRegularExpression sigRe(QStringLiteral("^[0-9a-fA-F]{128}$"));
    const auto end = t.indexOf(sigRe);
    if (end < 0)
        return bad(tr("The command is incomplete: its signature is missing. Copy all of it."));
    t = t.mid(0, end + 1);
    // <operator cut> (<address> <portion>){1..4} <expiry> <node key> <signature>
    if (t.size() < 6 || t.size() % 2 || t.size() > 12)
        return bad(tr("The command is incomplete or has extra parts. Copy it again from your node."));

    constexpr quint64 kPortions = 0xfffffffffffffffcULL;   // core's STAKING_PORTIONS: all of the stake
    // A full stake, as core's get_staking_requirement: ten times more on a chain younger than block 56,500.
    const quint64 tip = std::max(m_height, m_daemonHeight);
    const long double kStake = (tip > 1 && tip < 56500 ? 100000.0L : 10000.0L) * kAtomicPerBdx;
    bool ok = false;
    const quint64 cut = t[0].toULongLong(&ok);
    if (!ok || cut > kPortions)
        return bad(tr("The operator's share in the command is not valid."));
    QVariantList reserved;
    long double left = 1.0L;
    quint64 mine = 0;
    for (qsizetype i = 1; i + 3 < t.size(); i += 2) {
        if (!m_engine->addressValid(t[i], m_net))
            return bad(tr("Not a %1 address: %2").arg(netName().toLower(), t[i].left(14) + QStringLiteral("…")));
        const quint64 portion = t[i + 1].toULongLong(&ok);
        if (!ok || portion == 0 || portion > kPortions)
            return bad(tr("An amount in the command is not valid."));
        const long double share = (long double)portion / (long double)kPortions;
        left -= share;
        const quint64 atomic = quint64(share * kStake + 0.5L);
        if (i == 1)
            mine = atomic;
        reserved << QVariantMap{{"address", t[i]}, {"amount", formatAtomic(atomic, 4)}, {"mine", t[i] == m_primaryAddress}};
    }
    if (left < -1e-9L)
        return bad(tr("The amounts in the command add up to more than the full stake."));
    if (t[1] != m_primaryAddress)
        return bad(tr("This command is for another wallet. The first address must be this wallet's primary address."));
    const qint64 expires = t[t.size() - 3].toLongLong(&ok);
    if (!ok || expires <= 0)
        return bad(tr("The expiry time in the command is not valid."));
    if (expires <= QDateTime::currentSecsSinceEpoch() + 600)   // core's own margin
        return bad(tr("This command has expired. Run prepare_registration on your node again."));
    const QString key = t[t.size() - 2].toLower();
    if (!m_engine->masterNodeKeyValid(key))
        return bad(tr("The master node key in the command is not valid."));
    return {{"command", QStringLiteral("register_master_node ") + t.join(QLatin1Char(' '))},
            {"key", key},
            {"cut", QString::number(double((long double)cut / (long double)kPortions * 100.0L), 'f', 2)},
            {"stake", formatAtomic(mine, 4)},
            {"reserved", reserved},
            {"open", left > 1e-6L ? formatAtomic(quint64(left * kStake + 0.5L), 4) : QString()},
            {"expires", QDateTime::fromSecsSinceEpoch(expires).toString(QStringLiteral("yyyy-MM-dd HH:mm"))}};
}

void Wallet::registerMasterNode(const QString &text)
{
    const QVariantMap reg = parseRegistration(text);
    const QString command = reg.value("command").toString();
    if (command.isEmpty()) {
        emit error(reg.contains("error") ? reg.value("error").toString() : tr("Paste the registration command from your node"));
        return;
    }
    const QString key = reg.value("key").toString(), open = reg.value("open").toString();
    run<std::unique_ptr<IPendingTx>>(tr("Preparing registration…"), [command](IWallet &w) { return w.registerMasterNode(command); },
                                     [this, key, open](std::unique_ptr<IPendingTx> tx) {
                                         emitCreated(std::move(tx), QStringLiteral("register"), {key}, false,
                                                     (open.isEmpty() ? QString()
                                                                     : tr("The node starts once others have staked the remaining %1 BDX.").arg(open) + QLatin1Char(' '))
                                                         + tr("Your stake stays in your wallet but is locked until you request an unlock."));
                                     });
}

void Wallet::requestStakeUnlock(const QString &masterNodeKey)
{
    const QString key = masterNodeKey.trimmed();
    run<StakeUnlockResult>(tr("Checking unlock…"),
                           [key](IWallet &w) {
                               StakeUnlockResult can = w.canRequestStakeUnlock(key);
                               if (!can.success)
                                   return can;
                               StakeUnlockResult r = w.requestStakeUnlock(key);
                               if (r.message.isEmpty())
                                   r.message = can.message;
                               return r;
                           },
                           [this, key](StakeUnlockResult r) {
                               if (!r.success || !r.tx) {
                                   emit error(r.message.isEmpty() ? tr("Stake cannot be unlocked") : r.message);
                                   return;
                               }
                               emitCreated(std::move(r.tx), QStringLiteral("unlock"), {key}, false, r.message);
                           });
}

// --- tools -----------------------------------------------------------------------------------

static QString localFile(const QString &v)
{
    const QUrl u(v);
    return u.isLocalFile() ? u.toLocalFile() : v;
}

void Wallet::runTool(const QString &op, const QVariantMap &given)
{
    if (auto *sec = Security::instance(); sec && sec->locked())
        return;
    // Like the command line wallet, which asks for the password before each of these.
    static const QSet<QString> kPasswordTools{QStringLiteral("spendProof"), QStringLiteral("reserveProof"), QStringLiteral("exportKeyImages"),
                                              QStringLiteral("createViewOnly"), QStringLiteral("signUnsigned"), QStringLiteral("submitSigned"),
                                              QStringLiteral("encryptedSeed"), QStringLiteral("signAs"), QStringLiteral("signFile")};
    QVariantMap args = given;
    const QString password = args.take(QStringLiteral("password")).toString();
    for (const char *k : {"file", "out"})
        if (args.contains(QLatin1String(k)))
            args[QLatin1String(k)] = localFile(args.value(QLatin1String(k)).toString());
    IEngine *engine = m_engine;
    const QString keys = m_path + QStringLiteral(".keys");
    const bool check = kPasswordTools.contains(op);
    if (m_releasing || !m_w)
        return;
    const bool sending = op == QLatin1String("submitSigned");
    if (sending)
        m_committing = true;   // like commitTransaction: closing must not cut the request short
    auto *committing = &m_committing;
    run<QVariantMap>(sending ? tr("Broadcasting transaction…") : tr("Working…"),
                     [=](IWallet &w) -> QVariantMap {
                         struct Done { std::atomic<bool> *f; ~Done() { if (f) *f = false; } } done{sending ? committing : nullptr};
                         if (check && !engine->verifyPassword(keys, password))
                             return {{"error", tr("Wrong password")}};
                         // What was shown to the user is what gets signed. Core reads a private copy, so nobody can swap the
                         // file between the check and the signing.
                         QVariantMap use = args;
                         QTemporaryFile copy;
                         QByteArray hash;
                         if (!engine->isDemo() && (op == QLatin1String("loadUnsigned") || op == QLatin1String("signUnsigned"))) {
                             QFile in(args.value(QStringLiteral("file")).toString());
                             if (!in.open(QIODevice::ReadOnly) || in.size() > 256 * 1024 * 1024 || !copy.open())
                                 return {{"error", tr("Could not read the file")}};
                             const QByteArray data = in.readAll();
                             if (copy.write(data) != data.size())
                                 return {{"error", tr("Could not read the file")}};
                             copy.close();
                             hash = QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
                             if (op == QLatin1String("signUnsigned") && hash != args.value(QStringLiteral("hash")).toByteArray())
                                 return {{"error", tr("The file has changed since it was opened. Open it again")}};
                             use[QStringLiteral("file")] = copy.fileName();
                         }
                         QVariantMap r = w.tool(op, use);
                         if (r.contains(QStringLiteral("error")))
                             return r;
                         if (op == QLatin1String("loadUnsigned"))
                             r.insert(QStringLiteral("hash"), hash);
                         static const QSet<QString> changes{QStringLiteral("importKeyImages"), QStringLiteral("importOutputs"), QStringLiteral("rescanSpent"),
                                                            QStringLiteral("setTxKey"), QStringLiteral("freeze"), QStringLiteral("submitSigned")};
                         if (changes.contains(op))
                             w.store();
                         r.insert(QStringLiteral("ok"), true);
                         return r;
                     },
                     [this, op, chosen = given.value(QStringLiteral("file")).toString()](QVariantMap r) {
                         if (r.isEmpty())
                             return;   // it threw; run() has shown the message
                         if (op == QLatin1String("signFile") || op == QLatin1String("verifyFile"))
                             r.insert(QStringLiteral("file"), chosen);   // so that the page can tell which file it was
                         if (r.contains(QStringLiteral("error")))
                             r[QStringLiteral("error")] = friendlyError(r.value(QStringLiteral("error")).toString());
                         if (op == QLatin1String("coins"))
                             r[QStringLiteral("coins")] = [this, list = r.value(QStringLiteral("coins")).toList()]() mutable {
                                 for (QVariant &v : list) {   // token coins in the token's own unit
                                     QVariantMap c = v.toMap();
                                     const QString id = c.value(QStringLiteral("tokenId")).toString();
                                     c[QStringLiteral("unit")] = id.isEmpty() ? QStringLiteral("BDX") : tokenMeta(id).value(QStringLiteral("ticker")).toString();
                                     if (!id.isEmpty()) {
                                         const auto d = tokenDecimals(id);
                                         c[QStringLiteral("amount")] = d ? bdx::formatUnits(c.value(QStringLiteral("atomic")).toULongLong(), *d, 4) : QStringLiteral("—");
                                     }
                                     v = c;
                                 }
                                 return list;
                             }();
                         emit toolDone(op, r);
                         if (r.contains(QStringLiteral("ok"))
                             && (op == QLatin1String("importKeyImages") || op == QLatin1String("importOutputs") || op == QLatin1String("rescanSpent")
                                 || op == QLatin1String("freeze") || op == QLatin1String("submitSigned")))
                             refreshAll();
                     });
}

void Wallet::toolTransaction(const QString &op, const QVariantMap &given, bool flash)
{
    flash = flash && !m_watchOnly;   // a file to be signed elsewhere carries no flash request: don't pay for one
    QVariantMap args = given;
    QString to = args.value(QStringLiteral("address")).toString().trimmed();
    if (to.isEmpty())
        to = address();
    if (!m_engine->addressValid(to, m_net)) {
        emit error(tr("Invalid %1 address: %2").arg(netName().toLower(), to.left(14) + QStringLiteral("…")));
        return;
    }
    args[QStringLiteral("address")] = to;
    QString note;
    if (op == QLatin1String("sweepBelow")) {
        const auto limit = m_engine->amountFromString(args.value(QStringLiteral("amount")).toString());
        if (!limit || *limit == 0) {
            emit error(tr("Enter the amount below which coins are sent"));
            return;
        }
        args[QStringLiteral("threshold")] = *limit;
        note = tr("Sends every unlocked coin of this account that is smaller than %1 BDX. This shows on the blockchain that its addresses belong together.").arg(formatAtomic(*limit, 9));
    } else if (op == QLatin1String("sweepCoin")) {
        note = tr("Sends this one coin, whole. The fee is taken from it.");
    } else {
        note = tr("Sends old coins that can't be mixed with others back to this wallet.");
    }
    const quint32 acct = quint32(m_account);
    const uint32_t prio = flash ? PriorityFlash : PrioritySlow;
    run<std::unique_ptr<IPendingTx>>(tr("Creating transaction…"),
                                     [op, args, prio, acct](IWallet &w) { return w.toolTransaction(op, args, prio, acct); },
                                     [this, to, flash, note](std::unique_ptr<IPendingTx> tx) {
                                         emitCreated(std::move(tx), QStringLiteral("sweep"), {to}, flash, note);
                                     });
}

void Wallet::saveUnsignedTransaction(PendingTransaction *tx, const QUrl &file)
{
    if (!tx || !tx->raw() || !file.isLocalFile())
        return;
    IPendingTx *raw = tx->raw();
    QPointer<PendingTransaction> guard(tx);
    const QString path = file.toLocalFile();
    run<QString>(tr("Saving…"),
                 [raw, path](IWallet &) { return raw->saveUnsigned(path) ? QStringLiteral("ok") : QStringLiteral("!") + raw->errorString(); },
                 [this, guard, path](QString r) {
                     if (r == QLatin1String("ok"))
                         emit info(tr("Saved %1. Sign it with the wallet that has the spend key, then submit it here").arg(QFileInfo(path).fileName()));
                     else if (!r.isEmpty())
                         emit error(tr("Could not save the transaction. %1").arg(friendlyError(r.mid(1))));
                     if (guard)
                         guard->deleteLater();
                 });
}

// --- BNS -------------------------------------------------------------------------------------

static BnsRequest bnsFromMap(const QVariantMap &m)
{
    BnsRequest r;
    r.name = m.value("name").toString().trimmed().toLower();
    if (!r.name.isEmpty() && !r.name.endsWith(QStringLiteral(".bdx")))
        r.name += QStringLiteral(".bdx");
    r.years = m.value("years").toString();
    r.owner = m.value("owner").toString().trimmed();
    r.backupOwner = m.value("backupOwner").toString().trimmed();
    r.bchat = m.value("bchat").toString().trimmed();
    r.wallet = m.value("wallet").toString().trimmed();
    r.belnet = m.value("belnet").toString().trimmed();
    r.eth = m.value("eth").toString().trimmed();
    return r;
}

// "2y" -> "2 years"
static QString yearsText(const QString &years)
{
    //: how long a name is registered for; used in "Registers name.bdx for %1" and "Extends name.bdx by %1"
    return Wallet::tr("%n year(s)", "", years.chopped(1).toInt());
}

void Wallet::buyBns(const QVariantMap &fields)
{
    BnsRequest req = bnsFromMap(fields);
    const quint32 acct = quint32(m_account);
    // Core would make the paying account's address the owner, but lists only names owned by account 0: a name bought
    // from another account never showed up under "Your names", and couldn't be renewed.
    if (req.owner.trimmed().isEmpty())
        req.owner = m_primaryAddress;
    run<std::unique_ptr<IPendingTx>>(tr("Preparing BNS purchase…"), [req, acct](IWallet &w) { return w.buyBns(req, acct); },
                                     [this, req](std::unique_ptr<IPendingTx> tx) {
                                         emitCreated(std::move(tx), QStringLiteral("bns-buy"), {req.name}, false,
                                                     tr("Registers %1 for %2. The BNS fee is burned.").arg(req.name, yearsText(req.years)));
                                     });
}

void Wallet::renewBns(const QString &name, const QString &years)
{
    const quint32 acct = quint32(m_account);
    run<std::unique_ptr<IPendingTx>>(tr("Preparing BNS renewal…"), [name, years, acct](IWallet &w) { return w.renewBns(name, years, acct); },
                                     [this, name, years](std::unique_ptr<IPendingTx> tx) {
                                         emitCreated(std::move(tx), QStringLiteral("bns-renew"), {name}, false,
                                                     tr("Extends %1 by %2.").arg(name, yearsText(years)));
                                     });
}

void Wallet::updateBns(const QVariantMap &fields)
{
    const BnsRequest req = bnsFromMap(fields);
    const quint32 acct = quint32(m_account);
    run<std::unique_ptr<IPendingTx>>(tr("Preparing BNS update…"), [req, acct](IWallet &w) { return w.updateBns(req, acct); },
                                     [this, req](std::unique_ptr<IPendingTx> tx) {
                                         emitCreated(std::move(tx), QStringLiteral("bns-update"), {req.name}, false,
                                                     tr("Updates the records of %1.").arg(req.name));
                                     });
}

// --- tools / secrets -------------------------------------------------------------------------

bool Wallet::checkPassword(const QString &password)
{
    return m_engine->verifyPassword(m_path + QStringLiteral(".keys"), password);
}

QVariantMap Wallet::secrets(const QString &password)
{
    if (!checkPassword(password))
        return {};
    return runSync<QVariantMap>([](IWallet &w) {
        return QVariantMap{{"seed", w.seed()},
                           {"seedLanguage", w.seedLanguage()},
                           {"secretViewKey", w.secretViewKey()},
                           {"publicViewKey", w.publicViewKey()},
                           {"secretSpendKey", w.secretSpendKey()},
                           {"publicSpendKey", w.publicSpendKey()},
                           {"restoreHeight", double(w.refreshFromHeight())}};
    });
}

bool Wallet::changePassword(const QString &oldPassword, const QString &newPassword)
{
    if (!checkPassword(oldPassword)) {
        emit error(tr("Current password is wrong"));
        return false;
    }
    const bool ok = runSync<bool>([newPassword](IWallet &w) { return w.setPassword(newPassword); });
    if (ok)
        emit info(tr("Password changed"));
    else
        emit error(tr("Could not change password"));
    return ok;
}

void Wallet::requestSecrets(const QString &password)
{
    IEngine *engine = m_engine;
    const QString keys = m_path + QStringLiteral(".keys");
    run<QVariantMap>(tr("Reading keys…"),
                     [engine, keys, password](IWallet &w) -> QVariantMap {
                         if (!engine->verifyPassword(keys, password))
                             return {};
                         return QVariantMap{{"seed", w.seed()},
                                            {"seedLanguage", w.seedLanguage()},
                                            {"secretViewKey", w.secretViewKey()},
                                            {"publicViewKey", w.publicViewKey()},
                                            {"secretSpendKey", w.secretSpendKey()},
                                            {"publicSpendKey", w.publicSpendKey()},
                                            {"restoreHeight", double(w.refreshFromHeight())}};
                     },
                     [this](QVariantMap m) { emit secretsReady(m); });
}

void Wallet::requestChangePassword(const QString &oldPassword, const QString &newPassword)
{
    IEngine *engine = m_engine;
    const QString keys = m_path + QStringLiteral(".keys");
    run<int>(tr("Changing password…"),
             [engine, keys, oldPassword, newPassword](IWallet &w) {
                 if (!engine->verifyPassword(keys, oldPassword))
                     return 3;  // wrong current password
                 return w.setPassword(newPassword) ? 1 : 2;   // (0: the check itself failed, already reported)
             },
             [this](int r) {
                 if (r == 3)
                     emit error(tr("Current password is wrong"));
                 else if (r == 1)
                     emit info(tr("Password changed"));
                 else if (r == 2)
                     emit error(tr("Could not change password"));
                 emit passwordChangeDone(r == 1);
             });
}

void Wallet::requestSignMessage(const QString &message)
{
    run<QString>(tr("Signing…"), [message](IWallet &w) { return w.signMessage(message); },
                 [this](QString sig) { if (!sig.isEmpty()) emit messageSigned(sig); });
}

void Wallet::requestVerifyMessage(const QString &message, const QString &address, const QString &signature)
{
    run<int>(tr("Verifying…"),   // 0: the check itself failed (already reported), 1 valid, 2 not valid
             [=](IWallet &w) { return w.verifySignedMessage(message, address.trimmed(), signature.trimmed()) ? 1 : 2; },
             [this](int r) { if (r) emit messageVerified(r == 1); });
}

void Wallet::requestTxKey(const QString &txid)
{
    run<QString>(tr("Reading transaction key…"), [txid](IWallet &w) { return w.txKey(txid); },
                 [this, txid](QString key) { emit txKeyReady(txid, key); });
}

QString Wallet::signMessage(const QString &message)
{
    return runSync<QString>([message](IWallet &w) { return w.signMessage(message); });
}

bool Wallet::verifyMessage(const QString &message, const QString &address, const QString &signature)
{
    return runSync<bool>([=](IWallet &w) { return w.verifySignedMessage(message, address.trimmed(), signature.trimmed()); });
}

// --- privacy tokens --------------------------------------------------------------------------

namespace {
// Monero-style base58 (8-byte blocks -> 11 chars). Used only to read the spend key out of an address that
// core already validated, so the registry can be filtered by owner without asking about every token.
QByteArray base58Decode(const QString &text)
{
    static const QByteArray alphabet("123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz");
    static const int encodedSizes[] = {0, 2, 3, 5, 6, 7, 9, 10, 11};
    const QByteArray in = text.toLatin1();
    int lastBytes = -1;
    for (int i = 0; i <= 8; ++i)
        if (encodedSizes[i] == in.size() % 11)
            lastBytes = i;
    if (lastBytes < 0)
        return {};
    QByteArray out;
    auto block = [&](int pos, int len, int bytes) {
        quint64 v = 0;
        for (int i = 0; i < len; ++i) {
            const int d = alphabet.indexOf(in[pos + i]);
            if (d < 0 || v > (std::numeric_limits<quint64>::max() - quint64(d)) / 58)
                return false;
            v = v * 58 + quint64(d);
        }
        if (bytes < 8 && v >> (8 * bytes))
            return false;
        for (int i = bytes - 1; i >= 0; --i)
            out.append(char((v >> (8 * i)) & 0xff));
        return true;
    };
    int pos = 0;
    for (; pos + 11 <= in.size(); pos += 11)
        if (!block(pos, 11, 8))
            return {};
    if (lastBytes > 0 && !block(pos, in.size() - pos, lastBytes))
        return {};
    return out;
}
} // namespace

std::optional<int> Wallet::tokenDecimals(const QString &tokenId) const
{
    for (const auto &b : m_tokenBalances)
        if (b.tokenId == tokenId && b.decimals >= 0)
            return b.decimals;
    if (const auto t = m_registry->info(tokenId))
        return t->decimals;
    return std::nullopt;
}

QVariantMap Wallet::tokenMeta(const QString &tokenId) const
{
    QVariantMap m{{"tokenId", tokenId}, {"ticker", tokenId.left(8) + QStringLiteral("…")}, {"fullName", QString()},
                  {"decimals", -1}};
    if (const auto t = m_registry->info(tokenId)) {
        m["ticker"] = t->ticker;
        m["fullName"] = t->fullName;
        m["decimals"] = t->decimals;
        m["owner"] = t->owner;
        m["mine"] = t->owner.compare(m_spendKey, Qt::CaseInsensitive) == 0;
    }
    for (const auto &b : m_tokenBalances)
        if (b.tokenId == tokenId) {
            if (!b.ticker.isEmpty())
                m["ticker"] = b.ticker;
            if (b.decimals >= 0)
                m["decimals"] = b.decimals;
        }
    return m;
}

bool Wallet::tokenAmountValid(const QString &amount, const QString &tokenId) const
{
    const auto d = tokenDecimals(tokenId);
    return d && bdx::parseUnits(amount, *d).has_value();
}

QString Wallet::ownerKeyOf(const QString &addressOrKey) const
{
    const QString v = addressOrKey.trimmed();
    static const QRegularExpression hex(QStringLiteral("^[0-9a-fA-F]{64}$"));
    if (hex.match(v).hasMatch())
        return v.toLower();
    if (v == m_primaryAddress)
        return m_spendKey;
    if (!m_engine->addressValid(v, m_net))
        return {};
    const QByteArray raw = base58Decode(v);
    int tag = 0;  // varint network prefix
    while (tag < raw.size() && (uchar(raw[tag]) & 0x80))
        ++tag;
    ++tag;
    if (raw.size() < tag + 64 + 4)
        return {};
    return QString::fromLatin1(raw.mid(tag, 32).toHex());
}

void Wallet::applyTokenBalances(const std::vector<TokenBalance> &balances)
{
    m_tokenBalances = balances;
    QVariantList out;
    for (const auto &b : balances) {
        const auto reg = m_registry->info(b.tokenId);
        // A token we hold but the registry doesn't know yet (registered since it was read, e.g. one we just
        // created): ask the node now, so owner actions (mint, update) work without waiting for the daily read.
        if (!reg && !m_metaRequested.contains(b.tokenId)) {
            m_metaRequested.insert(b.tokenId);
            m_registry->refreshToken(b.tokenId);
        }
        // Without its decimals a balance is a number a million times too large, or worse: say "—" until they are known.
        const int d = b.decimals >= 0 ? b.decimals : reg ? reg->decimals : -1;
        auto units = [d](quint64 v, int digits, bool group) { return d < 0 ? QStringLiteral("—") : bdx::formatUnits(v, d, digits, group); };
        out << QVariantMap{{"tokenId", b.tokenId},
                           {"ticker", !b.ticker.isEmpty() ? b.ticker : reg ? reg->ticker : b.tokenId.left(8) + QStringLiteral("…")},
                           {"fullName", reg ? reg->fullName : QString()},
                           {"decimals", d},
                           {"balance", units(b.balance, 4, true)},
                           {"unlocked", units(b.unlocked, 4, true)},
                           {"unlockedFull", d < 0 ? QString() : units(b.unlocked, d, false)},
                           {"locked", b.balance > b.unlocked},
                           {"mine", reg && reg->owner.compare(m_spendKey, Qt::CaseInsensitive) == 0}};
    }
    if (out != m_tokens || !m_tokensLoaded) {
        m_tokens = out;
        m_tokensLoaded = true;
        emit tokensChanged();
    }
    updateTokenMeta();
}

// Tickers and decimals for history rows; "my tokens" from the registry. Token ids we have never seen are
// asked of the node once.
void Wallet::updateTokenMeta()
{
    QHash<QString, TransactionHistoryModel::TokenMeta> meta;
    for (const QString &id : m_history->tokenIds()) {
        const QVariantMap m = tokenMeta(id);
        meta.insert(id, {m.value("ticker").toString(), m.value("decimals").toInt()});
        if (m.value("decimals").toInt() < 0 && !m_metaRequested.contains(id)) {
            m_metaRequested.insert(id);
            m_registry->refreshToken(id);
        }
    }
    if (m_history->setTokenMeta(std::move(meta)))
        emit historyChanged();   // the overview's list is a copy

    QVariantList owned;
    for (const auto &t : m_registry->byOwner(m_spendKey)) {
        QVariantMap m = TokenRegistry::toMap(t);
        QString held = m_tokensLoaded && m_synced ? QStringLiteral("0") : QStringLiteral("—");
        for (const auto &b : m_tokenBalances)
            if (b.tokenId == t.tokenId)
                held = bdx::formatUnits(b.balance, b.decimals >= 0 ? b.decimals : t.decimals, 4);
        m["held"] = held;
        owned << m;
    }
    if (owned != m_ownedTokens) {
        m_ownedTokens = owned;
        emit ownedTokensChanged();
    }
}

void Wallet::loadDemoTokens()
{
    run<std::vector<TokenInfo>>(QString(), [](IWallet &w) { return w.knownTokens(); },
                                [this](std::vector<TokenInfo> all) { m_registry->setAll(all); });
}

void Wallet::syncTokenRegistry()
{
    if (!tokensEnabled() || m_engine->isDemo())
        return;
    // Ticker, name and decimals never change; supply, metadata and owner can. A full read takes about a
    // minute on testnet, so it runs when the copy is missing or a day old; our own tokens refresh each time.
    const QDateTime updated = QDateTime::fromString(m_registry->updated(), QStringLiteral("yyyy-MM-dd HH:mm"));
    if (m_registry->count() == 0 || !updated.isValid() || updated.secsTo(QDateTime::currentDateTime()) > 24 * 3600) {
        m_registry->refresh();
        return;
    }
    for (const auto &t : m_registry->byOwner(m_spendKey))
        m_registry->refreshToken(t.tokenId);
}

void Wallet::refreshTokens()
{
    if (!tokensEnabled())
        return;
    if (m_engine->isDemo())
        loadDemoTokens();
    else
        m_registry->refresh();
    reloadBalances();
}

void Wallet::tokenOp(const QString &busy, std::function<std::unique_ptr<IPendingTx>(IWallet &, QString *)> work,
                     const QString &kind, const QString &tokenId, const QStringList &dests, const QString &unit,
                     const QString &amountText, const QString &note)
{
    if (!tokensEnabled()) {
        emit error(tr("Privacy tokens are only available on testnet"));
        return;
    }
    struct R {
        std::unique_ptr<IPendingTx> tx;
        QString id;
    };
    run<std::shared_ptr<R>>(busy,
                            [work](IWallet &w) {
                                auto r = std::make_shared<R>();
                                r->tx = work(w, &r->id);
                                return r;
                            },
                            [this, kind, tokenId, dests, unit, amountText, note](std::shared_ptr<R> r) {
                                if (!r)
                                    return;
                                const QString id = tokenId.isEmpty() ? r->id : tokenId;
                                emitCreated(std::move(r->tx), kind, dests, false,
                                            id.isEmpty() ? note : note + QStringLiteral("\n") + tr("Token id: %1").arg(id), id,
                                            unit, amountText);
                            });
}

void Wallet::registerToken(const QVariantMap &f)
{
    const QString ticker = f.value("ticker").toString().trimmed();
    const QString name = f.value("fullName").toString().trimmed();
    const QString meta = f.value("metaInfo").toString();
    bool decOk = false;
    const int decimals = f.value("decimals").toString().trimmed().toInt(&decOk);
    if (!QRegularExpression(QStringLiteral("^[A-Za-z0-9]{1,14}$")).match(ticker).hasMatch())
        return emit error(tr("Ticker: 1–14 letters or digits"));
    if (!QRegularExpression(QStringLiteral("^[A-Za-z0-9 _.\\-]{1,64}$")).match(name).hasMatch())
        return emit error(tr("Name: 1–64 letters, digits, spaces, '_', '-' or '.'"));
    if (!decOk || decimals < 0 || decimals > 18)
        return emit error(tr("Decimals must be 0–18"));
    const auto maxSupply = bdx::parseUnits(f.value("maxSupply").toString(), decimals);
    if (!maxSupply || *maxSupply == 0)
        return emit error(tr("Maximum supply must be above zero and fit %1 decimals (at most 18,446,744,073,709,551,615 units in total)").arg(decimals));
    const QString supplyText = f.value("supply").toString().trimmed();
    const auto supply = supplyText.isEmpty() ? std::optional<quint64>(0) : bdx::parseUnits(supplyText, decimals);
    if (!supply || *supply > *maxSupply)
        return emit error(tr("Initial supply must be between 0 and the maximum supply"));
    if (meta.toUtf8().size() > 4096)
        return emit error(tr("Metadata is limited to 4096 bytes"));
    // Supplies are uint64: written as JSON text so they never pass through a double.
    QJsonObject strings{{"ticker", ticker}, {"full_name", name}, {"meta_info", meta}};
    QString json = QString::fromUtf8(QJsonDocument(strings).toJson(QJsonDocument::Compact));
    json.insert(1, QStringLiteral("\"version\":1,\"total_max_supply\":%1,\"current_supply\":%2,\"decimal_point\":%3,")
                       .arg(*maxSupply).arg(*supply).arg(decimals));
    const quint32 acct = quint32(m_account);
    tokenOp(tr("Preparing token registration…"),
            [json, acct](IWallet &w, QString *id) { return w.registerToken(json, id, PriorityDefault, acct); },
            QStringLiteral("token-register"), {}, {m_primaryAddress}, ticker,
            bdx::formatUnits(*supply, decimals, decimals),
            tr("Registers %1 (%2): max supply %3, %4 decimals. The initial supply is sent to this wallet; only "
               "this wallet can mint more. Registering costs 100 BDX on testnet (50 burned, 50 to governance) on top "
               "of the network fee, and locks another 100 BDX of this wallet as collateral for 518,400 blocks "
               "(about 6 months); it comes back to this wallet after that.")
                .arg(ticker, name, bdx::formatUnits(*maxSupply, decimals, decimals))
                .arg(decimals));
}

void Wallet::mintToken(const QString &tokenId, const QString &amount)
{
    const auto t = m_registry->info(tokenId);
    if (!t)
        return emit error(tr("Unknown token %1").arg(tokenId.left(12) + QStringLiteral("…")));
    if (t->owner.compare(m_spendKey, Qt::CaseInsensitive) != 0)
        return emit error(tr("Only the owner of %1 can mint it").arg(t->ticker));
    const auto amt = bdx::parseUnits(amount, t->decimals);
    if (!amt || *amt == 0)
        return emit error(tr("Invalid amount: %1").arg(amount));
    if (*amt > t->maxSupply - std::min(t->supply, t->maxSupply))
        return emit error(tr("At most %1 %2 can still be minted")
                              .arg(bdx::formatUnits(t->maxSupply - std::min(t->supply, t->maxSupply), t->decimals, t->decimals), t->ticker));
    const quint32 acct = quint32(m_account);
    tokenOp(tr("Preparing mint…"),
            [tokenId, a = *amt, acct](IWallet &w, QString *) { return w.mintToken(tokenId, a, PriorityDefault, acct); },
            QStringLiteral("token-mint"), tokenId, {m_primaryAddress}, t->ticker, bdx::formatUnits(*amt, t->decimals, t->decimals),
            tr("New %1 are created and sent to this wallet. Minting burns 5 BDX on testnet.").arg(t->ticker));
}

void Wallet::burnToken(const QString &tokenId, const QString &amount)
{
    const auto d = tokenDecimals(tokenId);
    if (!d)
        return emit error(tr("Unknown token %1").arg(tokenId.left(12) + QStringLiteral("…")));
    const auto amt = bdx::parseUnits(amount, *d);
    if (!amt || *amt == 0)
        return emit error(tr("Invalid amount: %1").arg(amount));
    const QString ticker = tokenMeta(tokenId).value("ticker").toString();
    const quint32 acct = quint32(m_account);
    tokenOp(tr("Preparing burn…"),
            [tokenId, a = *amt, acct](IWallet &w, QString *) { return w.burnToken(tokenId, a, PriorityDefault, acct); },
            QStringLiteral("token-burn"), tokenId, {}, ticker, bdx::formatUnits(*amt, *d, *d),
            tr("Burned %1 are destroyed publicly and the token's supply goes down. This cannot be undone.").arg(ticker));
}

void Wallet::updateToken(const QString &tokenId, const QString &metaInfo, const QString &newOwner)
{
    const auto t = m_registry->info(tokenId);
    if (!t)
        return emit error(tr("Unknown token %1").arg(tokenId.left(12) + QStringLiteral("…")));
    if (t->owner.compare(m_spendKey, Qt::CaseInsensitive) != 0)
        return emit error(tr("Only the owner of %1 can update it").arg(t->ticker));
    const QString owner = newOwner.trimmed();
    if (!owner.isEmpty() && !m_engine->addressValid(owner, m_net))
        return emit error(tr("New owner must be a %1 address").arg(netName().toLower()));
    if (metaInfo.toUtf8().size() > 4096)
        return emit error(tr("Metadata is limited to 4096 bytes"));
    if (metaInfo == t->metaInfo && (owner.isEmpty() || owner == m_primaryAddress))
        return emit error(tr("Nothing to update: change the metadata or the owner"));
    QJsonObject o{{"meta_info", metaInfo}};
    if (!owner.isEmpty())
        o.insert("owner", owner);
    const QString json = QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
    const QString note = owner.isEmpty() || owner == m_primaryAddress
                             ? tr("Replaces the metadata of %1. Updating burns 1 BDX on testnet.").arg(t->ticker)
                             : tr("Hands %1 to another wallet: after this only that wallet can mint or update it. "
                                  "Updating burns 1 BDX on testnet.").arg(t->ticker);
    tokenOp(tr("Preparing token update…"),
            [tokenId, json](IWallet &w, QString *) { return w.updateToken(tokenId, json, PriorityDefault); },
            QStringLiteral("token-update"), tokenId, owner.isEmpty() ? QStringList{} : QStringList{owner}, t->ticker, QString(),
            note);
}

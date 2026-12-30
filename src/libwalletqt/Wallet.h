// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include "engine/WalletEngine.h"
#include "model/TransactionHistoryModel.h"

#include <QFuture>
#include <QObject>
#include <QQmlEngine>
#include <QThreadPool>
#include <QElapsedTimer>
#include <QTimer>
#include <QSet>
#include <QUrl>
#include <QVariant>

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <optional>

class PendingTransaction;
class TokenRegistry;
class WalletListenerProxy;

// QML-facing wrapper around one open bdx::IWallet.
//
// Threading: every call into the wallet library runs on a private single-thread pool (m_worker),
// so calls are serialised and the GUI thread never blocks on disk or network. Results come back
// to the GUI thread and update cached properties, which QML binds to.
class Wallet : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Use WalletManager.wallet")

    // identity
    Q_PROPERTY(QString path READ path CONSTANT)
    Q_PROPERTY(QString name READ name CONSTANT)
    Q_PROPERTY(int netType READ netType CONSTANT)
    Q_PROPERTY(QString netName READ netName CONSTANT)
    Q_PROPERTY(bool watchOnly READ watchOnly CONSTANT)
    Q_PROPERTY(QString primaryAddress READ primaryAddress CONSTANT)

    // accounts / balance
    Q_PROPERTY(int accountIndex READ accountIndex WRITE setAccountIndex NOTIFY accountIndexChanged)
    Q_PROPERTY(QString address READ address NOTIFY accountIndexChanged)
    Q_PROPERTY(QVariantList accounts READ accounts NOTIFY accountsChanged)
    Q_PROPERTY(QString balance READ balance NOTIFY balanceChanged)
    Q_PROPERTY(QString unlockedBalance READ unlockedBalance NOTIFY balanceChanged)
    Q_PROPERTY(QString lockedBalance READ lockedBalance NOTIFY balanceChanged)
    Q_PROPERTY(QString totalBalance READ totalBalance NOTIFY balanceChanged)      // all accounts
    Q_PROPERTY(QString stakedBalance READ stakedBalance NOTIFY stakesChanged)
    // False until the figures have really been read. A restored wallet that has not scanned any of its history has an
    // unknown balance, not 0. The pages show "—" while these are false.
    Q_PROPERTY(bool balanceKnown READ balanceKnown NOTIFY balanceChanged)
    Q_PROPERTY(bool stakesLoaded READ stakesLoaded NOTIFY stakesChanged)
    Q_PROPERTY(bool bnsLoaded READ bnsLoaded NOTIFY bnsChanged)
    // Set while the BNS page is open. Reading the names sends the node all addresses of the first account, which lets it
    // tie them together, so it is never done in the background.
    Q_PROPERTY(bool bnsWanted READ bnsWanted WRITE setBnsWanted NOTIFY bnsChanged)
    Q_PROPERTY(bool bnsFailed READ bnsFailed NOTIFY bnsChanged)      // the last read failed (it is tried again)
    Q_PROPERTY(bool tokensLoaded READ tokensLoaded NOTIFY tokensChanged)

    // sync / daemon
    Q_PROPERTY(QString daemonAddress READ daemonAddress NOTIFY connectionChanged)
    Q_PROPERTY(int connectionStatus READ connectionStatus NOTIFY connectionChanged)  // 0 down, 1 up, 2 wrong version
    Q_PROPERTY(bool connected READ connected NOTIFY connectionChanged)
    Q_PROPERTY(double blockHeight READ blockHeight NOTIFY syncChanged)
    Q_PROPERTY(double daemonHeight READ daemonHeight NOTIFY syncChanged)
    Q_PROPERTY(double restoreHeight READ restoreHeight NOTIFY syncChanged)
    Q_PROPERTY(double syncProgress READ syncProgress NOTIFY syncChanged)            // 0..1, -1 while unknown
    Q_PROPERTY(bool restoreBeyondChain READ restoreBeyondChain NOTIFY syncChanged)  // the starting block doesn't exist: nothing is scanned
    Q_PROPERTY(bool connecting READ connecting NOTIFY connectionChanged)            // asking the node for the first time
    // The network's height now, carried on from the last answer (30 s blocks) while no node answers; 0 = never known.
    Q_PROPERTY(double estimatedHeight READ estimatedHeight NOTIFY syncChanged)
    Q_PROPERTY(bool synchronized READ synchronized NOTIFY syncChanged)
    // Estimated seconds until synced, from the scan rate over the last minute; -1 while unknown.
    Q_PROPERTY(double syncSecondsLeft READ syncSecondsLeft NOTIFY syncChanged)
    Q_PROPERTY(int hardFork READ hardFork NOTIFY syncChanged)

    // collections
    Q_PROPERTY(TransactionHistoryModel *history READ history CONSTANT)
    Q_PROPERTY(QVariantList recentTransactions READ recentTransactions NOTIFY historyChanged)
    Q_PROPERTY(QVariantList subaddresses READ subaddresses NOTIFY subaddressesChanged)
    Q_PROPERTY(bool subaddressesLoaded READ subaddressesLoaded NOTIFY subaddressesChanged)   // false: only the main address so far
    Q_PROPERTY(QVariantList addressBook READ addressBook NOTIFY addressBookChanged)
    Q_PROPERTY(QVariantList stakes READ stakes NOTIFY stakesChanged)
    Q_PROPERTY(QVariantList bnsRecords READ bnsRecords NOTIFY bnsChanged)

    // privacy tokens: testnet only (mainnet has no tokens yet)
    Q_PROPERTY(QString description READ description WRITE setDescription NOTIFY descriptionChanged)   // kept inside the wallet file
    Q_PROPERTY(bool tokensEnabled READ tokensEnabled CONSTANT)
    Q_PROPERTY(QString spendPublicKey READ spendPublicKey CONSTANT)          // token ownership is by this key
    Q_PROPERTY(TokenRegistry *tokenRegistry READ tokenRegistry CONSTANT)
    Q_PROPERTY(QVariantList tokens READ tokens NOTIFY tokensChanged)          // balances of the current account
    Q_PROPERTY(QVariantList ownedTokens READ ownedTokens NOTIFY ownedTokensChanged)

    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString busyText READ busyText NOTIFY busyChanged)

public:
    static constexpr const char *kDescriptionAttr = "wallet2.description";   // core's own: the command line wallet reads it too
    static constexpr const char *kRestoreHeightAttr = "beldex-gui.restore-height";
    static constexpr const char *kRestorePendingAttr = "beldex-gui.restore-pending";
    // The height the wallet had when a rescan was asked for; empty once synced. Still there or above on opening: the
    // rescan had not begun.
    static constexpr const char *kRescanOverAttr = "beldex-gui.rescan-over";

    Wallet(bdx::IEngine *engine, std::unique_ptr<bdx::IWallet> wallet, QObject *parent = nullptr);
    ~Wallet() override;

    // Takes the wallet back out (for WalletManager::closeWallet). Waits for queued work first.
    std::unique_ptr<bdx::IWallet> release();
    void beginRelease();                               // GUI thread, non-blocking
    std::unique_ptr<bdx::IWallet> finishRelease();     // any thread, waits for queued jobs

    QString path() const { return m_path; }
    QString name() const;
    int netType() const { return int(m_net); }
    QString netName() const;
    bool watchOnly() const { return m_watchOnly; }
    QString description() const { return m_description; }
    void setDescription(const QString &text);
    QString primaryAddress() const { return m_primaryAddress; }

    int accountIndex() const { return m_account; }
    void setAccountIndex(int i);
    QString address() const;
    QVariantList accounts() const { return m_accounts; }
    QString balance() const;
    QString unlockedBalance() const;
    QString lockedBalance() const;
    QString totalBalance() const;
    QString stakedBalance() const;

    QString daemonAddress() const { return m_daemonAddress; }
    int connectionStatus() const { return int(m_conn); }
    bool connected() const { return m_conn == bdx::ConnStatus::Connected; }
    double blockHeight() const { return double(m_height); }
    double daemonHeight() const { return double(m_daemonHeight); }
    double restoreHeight() const { return double(m_restoreHeight); }
    double syncProgress() const;
    bool restoreBeyondChain() const { return m_daemonHeight > 0 && m_restoreHeight > m_daemonHeight + 10; }
    bool connecting() const { return m_connecting; }
    double estimatedHeight() const;
    bool balanceKnown() const { return m_accountsLoaded && (!m_historyUnread || m_totalBalance > 0); }
    bool stakesLoaded() const { return m_stakesLoaded; }
    bool bnsLoaded() const { return m_bnsLoaded; }
    bool bnsWanted() const { return m_bnsWanted; }
    void setBnsWanted(bool wanted);
    bool bnsFailed() const { return m_bnsFailed; }
    bool tokensLoaded() const { return m_tokensLoaded; }
    double syncSecondsLeft() const { return m_syncSecondsLeft; }
    bool synchronized() const { return m_synced; }
    int hardFork() const { return m_hardFork; }

    TransactionHistoryModel *history() const { return m_history; }
    QVariantList recentTransactions() const;
    QVariantList subaddresses() const { return m_subaddresses; }
    bool subaddressesLoaded() const { return m_subsLoaded; }
    QVariantList addressBook() const { return m_addressBook; }
    QVariantList stakes() const { return m_stakes; }
    QVariantList bnsRecords() const { return m_bns; }

    bool tokensEnabled() const { return m_net == bdx::NetType::Testnet; }
    QString spendPublicKey() const { return m_spendKey; }
    TokenRegistry *tokenRegistry() const { return m_registry; }
    QVariantList tokens() const { return m_tokens; }
    QVariantList ownedTokens() const { return m_ownedTokens; }

    bool busy() const { return m_busyCount > 0; }
    QString busyText() const { return m_busyText; }

    // --- daemon ----------------------------------------------------------------------------
    Q_INVOKABLE void connectToDaemon(const QString &address, const QString &user = {}, const QString &password = {},
                                     bool trusted = false);
    Q_INVOKABLE void refreshAll();
    Q_INVOKABLE void rescanBlockchain();
    // Forget everything scanned and scan again starting at `height` (0 = the whole chain).
    Q_INVOKABLE void rescanBlockchainFrom(double height);
    Q_INVOKABLE void store();

    // --- receive ---------------------------------------------------------------------------
    Q_INVOKABLE void addSubaddress(const QString &label);
    Q_INVOKABLE void setSubaddressLabel(int index, const QString &label);
    Q_INVOKABLE void addAccount(const QString &label);
    Q_INVOKABLE void setAccountLabel(int index, const QString &label);
    Q_INVOKABLE QString makePaymentUri(const QString &address, const QString &amount, const QString &description) const;

    // --- send ------------------------------------------------------------------------------
    // destinations: [{address: "bx…", amount: "12.5"}]. Emits transactionCreated(tx) or error(msg).
    // tokenId: send that privacy token instead of BDX (amounts in the token's units).
    Q_INVOKABLE void createTransaction(const QVariantList &destinations, bool flash, const QString &tokenId = QString());
    Q_INVOKABLE void createSweepAll(bool flash);
    // BDX that nobody can spend for the next `blocks` blocks. all: the whole unlocked balance, to the one address given
    // (none = this account).
    Q_INVOKABLE void createLocked(const QVariantList &destinations, double blocks, bool all);
    // Destroys BDX for good: an amount, or (empty amount) the coins a transaction brought.
    Q_INVOKABLE void burnCoins(const QString &amount, const QString &txid);
    Q_INVOKABLE static QString blocksAsTime(double blocks);   // "about 3.5 days"
    // what: a token id, "bdx" or "all" (BDX and every token); address empty = this account.
    Q_INVOKABLE void sweep(const QString &what, const QString &address, bool flash);
    Q_INVOKABLE void estimateFee(int recipients, bool flash);   // emits feeEstimated
    Q_INVOKABLE void commitTransaction(PendingTransaction *tx);  // emits transactionCommitted
    Q_INVOKABLE void discardTransaction(PendingTransaction *tx);

    // --- history / address book ------------------------------------------------------------
    Q_INVOKABLE void setTxNote(const QString &txid, const QString &note);
    Q_INVOKABLE QString txKey(const QString &txid);
    Q_INVOKABLE bool addAddressBookEntry(const QString &address, const QString &description);
    Q_INVOKABLE void deleteAddressBookEntry(int rowId);

    // --- master node staking ---------------------------------------------------------------
    Q_INVOKABLE void stake(const QString &masterNodeKey, const QString &amount);
    Q_INVOKABLE void requestStakeUnlock(const QString &masterNodeKey);
    // What a registration command says, for the user to check before anything is prepared. `text` may be the node's whole
    // output. {command, key, cut, stake, reserved: [{address, amount, mine}], open, expires} or {error}; {} when empty.
    Q_INVOKABLE QVariantMap parseRegistration(const QString &text) const;
    Q_INVOKABLE void registerMasterNode(const QString &text);

    // --- tools (what else the command line wallet can do) -----------------------------------
    // One of IWallet::tool's operations, off the GUI thread -> toolDone(op, result); a failure has result.error. Files may
    // be file: URLs. Those that prove, sign, send or reveal something need args.password (see kPasswordTools).
    Q_INVOKABLE void runTool(const QString &op, const QVariantMap &args);
    // "sweepCoin" {keyImage, address}, "sweepBelow" {amount, address}, "sweepUnmixable" -> transactionCreated
    Q_INVOKABLE void toolTransaction(const QString &op, const QVariantMap &args, bool flash);
    // View-only wallet: the prepared transaction goes to a file, to be signed by the wallet with the spend key.
    Q_INVOKABLE void saveUnsignedTransaction(PendingTransaction *tx, const QUrl &file);

    // --- BNS -------------------------------------------------------------------------------
    // fields: name, years ("1y"…), owner, backupOwner, bchat, wallet, belnet, eth
    Q_INVOKABLE void buyBns(const QVariantMap &fields);
    Q_INVOKABLE void renewBns(const QString &name, const QString &years);
    Q_INVOKABLE void updateBns(const QVariantMap &fields);

    // --- privacy tokens (testnet) ----------------------------------------------------------
    // fields: ticker, fullName, maxSupply, supply, decimals, metaInfo (supplies in whole tokens, e.g. "1000000.5")
    Q_INVOKABLE void registerToken(const QVariantMap &fields);
    Q_INVOKABLE void mintToken(const QString &tokenId, const QString &amount);
    Q_INVOKABLE void burnToken(const QString &tokenId, const QString &amount);
    // newOwner: address that takes over the token (empty keeps this wallet)
    Q_INVOKABLE void updateToken(const QString &tokenId, const QString &metaInfo, const QString &newOwner);
    Q_INVOKABLE QVariantMap tokenMeta(const QString &tokenId) const;   // {ticker, fullName, decimals} (decimals -1 = unknown)
    Q_INVOKABLE bool tokenAmountValid(const QString &amount, const QString &tokenId) const;
    // Owner filter for the registry: an address becomes its public spend key; a 64-hex key passes through.
    Q_INVOKABLE QString ownerKeyOf(const QString &addressOrKey) const;
    Q_INVOKABLE void refreshTokens();   // registry (from the node) and balances

    // --- tools / secrets (password-gated) --------------------------------------------------
    Q_INVOKABLE bool checkPassword(const QString &password);
    Q_INVOKABLE QVariantMap secrets(const QString &password);  // {seed, secretViewKey, ...} or {} if wrong
    Q_INVOKABLE bool changePassword(const QString &oldPassword, const QString &newPassword);
    Q_INVOKABLE QString signMessage(const QString &message);
    // The same, on the wallet's worker thread: the window never waits on the wallet (a long reload or a slow
    // node could freeze it for seconds, which Windows reports as "not responding"). Results come as signals.
    Q_INVOKABLE void requestSecrets(const QString &password);                        // -> secretsReady
    Q_INVOKABLE void requestChangePassword(const QString &oldPassword, const QString &newPassword);  // -> passwordChangeDone
    Q_INVOKABLE void requestSignMessage(const QString &message);                    // -> messageSigned
    Q_INVOKABLE void requestVerifyMessage(const QString &message, const QString &address, const QString &signature);  // -> messageVerified
    Q_INVOKABLE void requestTxKey(const QString &txid);                             // -> txKeyReady
    Q_INVOKABLE bool verifyMessage(const QString &message, const QString &address, const QString &signature);

    // called (queued) from WalletListenerProxy
    void onListenerUpdated(bool historyMayChange, quint64 scanHeight = 0);
    void noteReceived(const QString &txid) { m_receivedIds.insert(txid); }   // announced once the history has it

signals:
    void secretsReady(const QVariantMap &secrets);  // {} if the password was wrong
    void transactionApprovalMissing();              // commitTransaction refused: no approval pending
    void passwordChangeDone(bool ok);
    void toolDone(const QString &op, const QVariantMap &result);
    void descriptionChanged();
    void messageSigned(const QString &signature);
    void messageVerified(bool valid);
    void txKeyReady(const QString &txid, const QString &key);
    void accountIndexChanged();
    void accountsChanged();
    void balanceChanged();
    void connectionChanged();
    void syncChanged();
    void historyChanged();
    void subaddressesChanged();
    void addressBookChanged();
    void stakesChanged();
    void bnsChanged();
    void tokensChanged();
    void ownedTokensChanged();
    void busyChanged();

    void moneyReceived(const QString &txid, const QString &amount, const QString &unit);  // amount empty: not known
    void moneySpent(const QString &txid, const QString &amount);
    void synchronizedChanged(bool synchronized);

    void transactionCreated(PendingTransaction *tx);
    void transactionCommitted(bool success, const QString &message, const QStringList &txids);
    void feeEstimated(const QString &fee);
    void error(const QString &message);
    void info(const QString &message);

private:
    template <typename R> void run(const QString &busyText, std::function<R(bdx::IWallet &)> work,
                                   std::function<void(R)> done);
    void run(std::function<void(bdx::IWallet &)> work, std::function<void()> done = {});
    template <typename R> R runSync(std::function<R(bdx::IWallet &)> work);
    void beginBusy(const QString &text);
    void endBusy();

    enum class Reload { Balances, History, Subaddresses, AddressBook, Stakes, Bns };
    template <typename R> void runReload(Reload r, std::function<R(bdx::IWallet &)> work, std::function<void(R)> apply,
                                         std::function<void()> failed = {});
    bool beginReload(Reload r);
    void endReload(Reload r);
    void flushDeferredReloads();
    void snapshotDuringScan();
    void updateSyncRate();
    void applyAccounts(const std::vector<bdx::AccountRecord> &accounts);
    void applyHistory(std::vector<bdx::TxRecord> txs);
    void applySubaddresses(const std::vector<bdx::SubaddressRecord> &subs);
    void applyAddressBook(const std::vector<bdx::AddressBookRecord> &rows);
    void act(std::function<void(bdx::IWallet &)> change, int refreshMask, const QString &doneText = {});
    void announceReceived();
    void startRescan(std::optional<quint64> height);
    void loadAccountLists();
    void pollStatus();
    void reloadBalances();
    QString explainTxError(const QString &raw) const;
    void reloadHistory();
    void reloadSubaddresses();
    void reloadAddressBook();
    void reloadStakes();
    void reloadBns();
    void emitCreated(std::unique_ptr<bdx::IPendingTx> tx, const QString &kind, const QStringList &dests, bool flash,
                     const QString &note, const QString &tokenId = {}, const QString &unit = {},
                     const QString &amountText = {});
    void applyTokenBalances(const std::vector<bdx::TokenBalance> &balances);
    void updateTokenMeta();
    void loadDemoTokens();
    void syncTokenRegistry();
    std::optional<int> tokenDecimals(const QString &tokenId) const;
    void tokenOp(const QString &busy, std::function<std::unique_ptr<bdx::IPendingTx>(bdx::IWallet &, QString *)> work,
                 const QString &kind, const QString &tokenId, const QStringList &dests, const QString &unit,
                 const QString &amountText, const QString &note);

    bdx::IEngine *m_engine;
    std::unique_ptr<bdx::IWallet> m_w;
    std::unique_ptr<WalletListenerProxy> m_listener;
    QThreadPool m_worker;
    // What the user asked for and hasn't begun yet, and what is running for them now (see expectUserJob).
    std::atomic<int> m_userWaiting{0}, m_userRunning{0};
    QTimer m_unblock;
    void expectUserJob();
    struct UserJob;   // on the worker, for as long as the job runs
    QTimer m_poll;
    bool m_pollInFlight = false;
    int m_pollTick = 0;
    int m_reloadInFlight = 0, m_reloadDirty = 0;
    bool m_scanning = false;
    bool m_releasing = false;
    bool m_snapshotInFlight = false;
    QElapsedTimer m_snapshotClock;  // core refresh thread is scanning (its lock blocks most wallet calls)

    QString m_path, m_primaryAddress, m_daemonAddress, m_busyText;
    bdx::NetType m_net;
    bool m_watchOnly = false;
    int m_account = 0;
    int m_busyCount = 0;

    QVariantList m_accounts, m_subaddresses, m_addressBook, m_stakes, m_bns;
    QString m_spendKey;
    TokenRegistry *m_registry = nullptr;
    std::vector<bdx::TokenBalance> m_tokenBalances;
    QVariantList m_tokens, m_ownedTokens;
    QSet<QString> m_metaRequested;   // token ids already asked of the node for their ticker/decimals
    quint64 m_balance = 0, m_unlocked = 0, m_totalBalance = 0, m_staked = 0;
    std::vector<bdx::AccountRecord> m_accountRecords;
    bool m_accountsLoaded = false, m_stakesLoaded = false, m_bnsLoaded = false, m_tokensLoaded = false;
    bool m_historyUnread = false;    // restored or rescanning, and not yet synced since
    bool m_historySeen = false;      // the first history has been read: anything new after it is news
    QSet<QString> m_knownTxs, m_receivedIds;
    qsizetype m_minedNodeTxs = 0;    // stake and BNS transactions in a block: more of them means new records
    bool m_connecting = false;
    QElapsedTimer m_bnsRetry;
    bool m_bnsFailed = false, m_subsLoaded = false;
    bool m_bnsWanted = false, m_bnsStale = false;   // stale: something of ours changed since the last read
    int m_nodeMisses = 0;
    quint64 m_epoch = 0, m_connectEpoch = 0;   // a new node or a rescan: answers to older questions are dropped
    bool m_rescanQueued = false;     // heights still arriving are the old scan's
    quint64 m_staleHeight = 0;       // rescan asked for, core still reports this height
    QElapsedTimer m_staleClock;
    quint64 m_syncedHeight = 0;      // wallet height when it was last confirmed up to date
    quint64 m_lastNetHeight = 0;
    QElapsedTimer m_lastNetClock;
    bdx::ConnStatus m_conn = bdx::ConnStatus::Disconnected;
    QString m_description;
    bool parseDestinations(const QVariantList &destinations, std::optional<int> decimals, QStringList &addrs, QList<quint64> &amounts);
    quint64 m_height = 0, m_daemonHeight = 0, m_restoreHeight = 0, m_syncStartHeight = 0;
    bool m_synced = false;
    std::atomic<bool> m_committing{false};  // a transaction is being sent: closing must not cut its request short
    std::deque<std::pair<qint64, quint64>> m_rateSamples;  // (ms, height) over the last minute
    QElapsedTimer m_rateClock;
    double m_syncSecondsLeft = -1;
    int m_hardFork = 0;
    TransactionHistoryModel *m_history;
};

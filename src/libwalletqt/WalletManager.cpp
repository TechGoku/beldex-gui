// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#include "CoreMessages.h"
#include "WalletManager.h"

#include "Wallet.h"

#include "security/Hardening.h"
#include "security/SecureStore.h"

#include <QClipboard>
#include <QDate>
#include <QDateTime>
#include <algorithm>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QMimeData>
#include <QTimer>
#include <QSet>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#include <QtConcurrent>

#ifndef BELDEX_GUI_VERSION
#define BELDEX_GUI_VERSION "0.0.0"
#endif

using namespace bdx;

static WalletManager *s_instance = nullptr;

// Record a restore in the wallet file itself, so a wallet that is closed (or crashes) before its first
// scan resumes the restore on reopen instead of being fast-forwarded as "new" (see Wallet::connectToDaemon).
static void markRestored(IWallet *w, quint64 height)
{
    if (!w)
        return;
    w->setAttribute(QString::fromLatin1(Wallet::kRestoreHeightAttr), QString::number(height));
    w->setAttribute(QString::fromLatin1(Wallet::kRestorePendingAttr), QStringLiteral("1"));
    w->store();
}

WalletManager::WalletManager(QObject *parent) : QObject(parent), m_engine(createEngine())
{
    m_pool.setMaxThreadCount(1);
    s_instance = this;
}

WalletManager::~WalletManager()
{
    closeWallet();
    m_pool.waitForDone();
    if (s_instance == this)
        s_instance = nullptr;
}

WalletManager *WalletManager::create(QQmlEngine *, QJSEngine *)
{
    auto *m = s_instance ? s_instance : new WalletManager(nullptr);
    QQmlEngine::setObjectOwnership(m, QQmlEngine::CppOwnership);
    return m;
}

WalletManager *WalletManager::instance() { return s_instance; }

QString WalletManager::defaultWalletDir() const
{
    const QString base = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return QDir(base).filePath(isDemo() ? QStringLiteral("Beldex/demo-wallets") : QStringLiteral("Beldex/wallets"));
}

QString WalletManager::version() const { return QStringLiteral(BELDEX_GUI_VERSION); }

void WalletManager::setBusy(bool b, const QString &text)
{
    m_busy = b;
    m_busyText = text;
    emit busyChanged();
}

void WalletManager::runOpen(const QString &busyText, Factory f, bool captureSeed)
{
    if (m_busy)
        return;
    closeWallet();
    setBusy(true, busyText);
    IEngine *engine = m_engine.get();
    struct Result {
        std::unique_ptr<IWallet> wallet;
        QString error, seed;
    };
    QFuture<Result> fut = QtConcurrent::run(&m_pool, [engine, f = std::move(f), captureSeed]() {
        Result r;
        try {
            r.wallet = f(*engine);
        } catch (const std::exception &e) {  // never let a core exception abort the app
            r.error = QString::fromLocal8Bit(e.what());
            return r;
        }
        if (!r.wallet)
            r.error = engine->errorString().isEmpty() ? QObject::tr("Unknown error") : engine->errorString();
        else if (captureSeed)
            r.seed = r.wallet->seed();
        return r;
    });
    auto *watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, fut]() mutable {
        watcher->deleteLater();
        Result r = fut.takeResult();
        setBusy(false);
        // A switch ends here; cleared only once the new wallet is announced (or on error), so the window never shows
        // the start screen in between.
        auto endSwitch = [this] {
            if (!m_switchingTo.isEmpty()) {
                m_switchingTo.clear();
                emit switchingChanged();
            }
        };
        if (!r.wallet) {
            endSwitch();
            if (!m_setAside.isEmpty()) {  // a restore over a set-aside wallet failed: put the old one back
                const QString e = putBackWallet();
                if (!e.isEmpty())
                    r.error += QLatin1String(" · ") + e;
            }
            emit walletError(bdx::coreText(r.error));
            return;
        }
        m_newSeed = r.seed;
        emit newWalletSeedChanged();
        m_wallet = new Wallet(m_engine.get(), std::move(r.wallet), this);
        QQmlEngine::setObjectOwnership(m_wallet, QQmlEngine::CppOwnership);
        // Wallets made by earlier versions or other apps may be readable by other users of this machine.
        bdx::hardening::restrictWalletFiles(m_wallet->path());
        if (!m_setAside.isEmpty()) {
            // The old files go only when the restored wallet is known to replace them fully. A view-only restore has
            // the same address but no spend key, and without .address.txt there is nothing to compare with.
            const QString kept = QFileInfo(m_setAside.first().second).fileName();
            if (m_wallet->watchOnly()) {
                m_setAside.clear();
                emit walletNotice(tr("Restored as a view-only wallet: it can't spend. The old wallet's files were kept as %1 … "
                                     "because they may hold the only copy of the spend key.").arg(kept), QStringLiteral("info"));
            } else if (m_setAsideAddress.isEmpty()) {
                m_setAside.clear();
                emit walletNotice(tr("Wallet restored. The old wallet's address isn't known, so check that this is the right one. "
                                     "Its files were kept as %1 …").arg(kept), QStringLiteral("info"));
            } else if (m_setAsideAddress == m_wallet->primaryAddress()) {
                const QString e = discardSetAside();
                emit walletNotice(e.isEmpty() ? tr("Wallet recovered with a new password. The old copy is in the trash.") : e,
                                  e.isEmpty() ? QStringLiteral("ok") : QStringLiteral("info"));
            } else {
                m_setAside.clear();
                emit walletNotice(tr("This seed or key belongs to a different wallet. The previous wallet's files were kept as %1 …")
                                      .arg(kept), QStringLiteral("error"));
            }
        }
        emit walletChanged();
        endSwitch();
        emit walletOpened();
    });
    watcher->setFuture(fut);
}

void WalletManager::createWallet(const QString &dir, const QString &name, const QString &password, int net)
{
    const QString path = walletPath(dir, name);
    QDir().mkpath(QFileInfo(path).absolutePath());  // wallets live in <dir>/<name>/<name>
    runOpen(tr("Creating wallet…"),
            [path, password, net](IEngine &e) { return e.createWallet(path, password, QStringLiteral("English"), NetType(net)); },
            true);
}

void WalletManager::openWallet(const QString &path, const QString &password, int net)
{
    QString p = path;
    if (p.endsWith(QStringLiteral(".keys")))
        p.chop(5);
    runOpen(tr("Opening wallet…"),
            [p, password, net](IEngine &e) {
                auto w = e.openWallet(p, password, NetType(net));
                // A wallet knows its own network; core refuses others with "Testnet wallet cannot be opened as
                // mainnet wallet". Retry on the other networks so the network selector never gets in the way.
                if (!w && e.errorString().contains(QLatin1String("cannot be opened as"))) {
                    const QString firstError = e.errorString();
                    for (int other : {0, 1, 2}) {
                        if (other == net)
                            continue;
                        if ((w = e.openWallet(p, password, NetType(other))))
                            break;
                    }
                    if (!w)
                        qWarning("wallet: %s", qPrintable(firstError));
                }
                return w;
            },
            false);
}

void WalletManager::restoreFromSeed(const QString &dir, const QString &name, const QString &password, const QString &seed,
                                    int net, double height, const QString &offset)
{
    const QString path = walletPath(dir, name);
    QDir().mkpath(QFileInfo(path).absolutePath());  // wallets live in <dir>/<name>/<name>
    runOpen(tr("Restoring wallet…"),
            [=](IEngine &e) {
                auto w = e.restoreFromSeed(path, password, seed, NetType(net), quint64(std::max(0.0, height)), offset);
                markRestored(w.get(), quint64(std::max(0.0, height)));
                return w;
            },
            false);
}

void WalletManager::restoreFromKeys(const QString &dir, const QString &name, const QString &password, int net,
                                    double height, const QString &address, const QString &viewKey, const QString &spendKey)
{
    const QString path = walletPath(dir, name);
    QDir().mkpath(QFileInfo(path).absolutePath());  // wallets live in <dir>/<name>/<name>
    runOpen(tr("Restoring wallet…"),
            [=](IEngine &e) {
                auto w = e.restoreFromKeys(path, password, NetType(net), quint64(std::max(0.0, height)), address.trimmed(),
                                           viewKey.trimmed(), spendKey.trimmed());
                markRestored(w.get(), quint64(std::max(0.0, height)));
                return w;
            },
            false);
}

static QString netSuffix(int net)
{
    return net == 1 ? QStringLiteral("testnet") : net == 2 ? QStringLiteral("devnet") : QStringLiteral("mainnet");
}

QVariantMap WalletManager::networkSibling(int net) const
{
    if (!m_wallet || net < 0 || net > 2)
        return {};
    const QFileInfo cur(m_wallet->path());
    if (net == m_wallet->netType())
        return {{"name", cur.fileName()}, {"path", cur.absoluteFilePath()}, {"exists", true}};
    const QDir dir = cur.absoluteDir();
    QString stem = cur.fileName();
    for (int n : {0, 1, 2}) {
        const QString sfx = QLatin1Char('-') + netSuffix(n);
        if (stem.size() > sfx.size() && stem.endsWith(sfx)) {
            stem.chop(sfx.size());
            break;
        }
    }
    // Which network a wallet file is on, from the address core writes next to it; -1 if unknown.
    auto netOf = [this](const QString &path) { return netOfWallet(path); };
    const QString preferred = stem + QLatin1Char('-') + netSuffix(net);
    for (const QString &name : {preferred, stem}) {
        const QString path = dir.filePath(name);
        if (name == cur.fileName() || !QFileInfo::exists(path + QStringLiteral(".keys")))
            continue;
        const int n = netOf(path);
        if (n == net || (n < 0 && name == preferred))
            return {{"name", name}, {"path", path}, {"exists", true}};
    }
    // New copy. <stem>-<net> is normally free; if a wallet on another network already has that name, number it.
    QString name = preferred;
    for (int i = 2; QFileInfo::exists(dir.filePath(name) + QStringLiteral(".keys")); ++i)
        name = preferred + QLatin1Char('-') + QString::number(i);
    return {{"name", name}, {"path", dir.filePath(name)}, {"exists", false}};
}

QString WalletManager::switchNetwork(int net, const QString &password, double height)
{
    if (!m_wallet || m_busy || net < 0 || net > 2 || net == m_wallet->netType())
        return tr("Can't switch networks right now");
    static const char *names[] = {"MAINNET", "TESTNET", "DEVNET"};
    const QString netName = QString::fromLatin1(names[net]);
    const QVariantMap sibling = networkSibling(net);
    const QString path = sibling.value(QStringLiteral("path")).toString();

    if (sibling.value(QStringLiteral("exists")).toBool()) {
        // Check before closing anything: a wrong password must leave the current wallet open.
        if (!m_engine->verifyPassword(path + QStringLiteral(".keys"), password))
            return tr("Wrong password for %1").arg(sibling.value(QStringLiteral("name")).toString());
        runOpen(tr("Switching to %1…").arg(netName),
                [path, password, net](IEngine &e) { return e.openWallet(path, password, NetType(net)); }, false);
        return {};
    }

    const QVariantMap secrets = m_wallet->secrets(password);
    if (secrets.isEmpty())
        return tr("Wrong password");
    const QString seed = secrets.value(QStringLiteral("seed")).toString();
    if (seed.trimmed().isEmpty())
        return tr("This wallet has no seed (view-only or hardware wallet), so it can't be used on %1").arg(netName);
    QDir().mkpath(QFileInfo(path).absolutePath());
    const quint64 h = quint64(std::max(0.0, height));
    runOpen(tr("Creating the %1 wallet…").arg(netName),
            [path, password, seed, net, h](IEngine &e) {
                auto w = e.restoreFromSeed(path, password, seed, NetType(net), h, {});
                markRestored(w.get(), h);
                return w;
            },
            false);
    return {};
}

void WalletManager::closeWallet()
{
    if (!m_wallet)
        return;
    Wallet *w = m_wallet;
    m_wallet = nullptr;
    emit walletChanged();
    bdx::secure::wipe(m_newSeed);   // overwrite the 25 words, not just release them
    emit newWalletSeedChanged();

    // Saving the wallet and shutting down core take a second or more (longer for big wallets), so do it
    // off the GUI thread. Opening another wallet queues behind this on the same single-thread pool.
    w->beginRelease();
    ++m_closing;
    emit closingChanged();
    IEngine *engine = m_engine.get();
    // A transaction still being sent finishes first; its result has no wallet screen to go to any more.
    connect(w, &Wallet::transactionCommitted, this, [this](bool ok, const QString &message, const QStringList &) {
        emit walletNotice(ok ? message : tr("Transaction not sent: %1").arg(message), ok ? QStringLiteral("ok") : QStringLiteral("error"));
    });
    const QString name = w->name();
    QFuture<QString> fut = QtConcurrent::run(&m_pool, [w, engine]() -> QString {
        auto raw = w->finishRelease();
        if (!raw)
            return {};
        try {
            if (!engine->closeWallet(std::move(raw), true))
                return engine->errorString().isEmpty() ? QObject::tr("unknown error") : engine->errorString();
        } catch (const std::exception &e) {
            return QString::fromLocal8Bit(e.what());
        }
        return {};
    });
    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, w, name] {
        watcher->deleteLater();
        if (const QString e = watcher->result(); !e.isEmpty()) {
            qWarning("wallet: close failed: %s", qPrintable(e));
            emit walletNotice(tr("%1 could not be saved: %2. Your funds are safe; the wallet scans the missing blocks again "
                                 "next time, but new notes and contacts may be lost.").arg(name, e), QStringLiteral("error"));
        }
        w->deleteLater();
        --m_closing;
        emit closingChanged();
        emit walletClosed();
    });
    watcher->setFuture(fut);
}

void WalletManager::waitForClose()
{
    m_pool.waitForDone();
}

bool WalletManager::verifyWalletPassword(const QString &path, const QString &password) const
{
    return !path.isEmpty() && m_engine->verifyPassword(path + QStringLiteral(".keys"), password);
}

void WalletManager::clearNewWalletSeed()
{
    bdx::secure::wipe(m_newSeed);   // overwrite the 25 words, not just release them
    emit newWalletSeedChanged();
}

// --- helpers ---------------------------------------------------------------------------------

QString WalletManager::walletPath(const QString &dir, const QString &name) const
{
    return QDir(dir).filePath(QStringLiteral("%1/%1").arg(name.trimmed()));
}

bool WalletManager::walletExists(const QString &path) const { return m_engine->walletExists(path); }

QVariantList WalletManager::findWallets(const QString &dir) const
{
    QVariantList out;
    QDir root(dir);
    if (!root.exists())
        return out;
    const auto entries = root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);
    for (const QFileInfo &d : entries) {
        const QString path = QDir(d.absoluteFilePath()).filePath(d.fileName());
        if (QFileInfo::exists(path + QStringLiteral(".keys")))
            out << QVariantMap{{"name", d.fileName()}, {"path", path},
                               {"modified", QFileInfo(path + QStringLiteral(".keys")).lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm"))}};
    }
    return out;
}

// The files that make up the wallet at `path`. Names may contain dots, so only known suffixes count:
// "a.keys" is wallet a's, while "a.b.keys" belongs to wallet "a.b".
static QStringList walletFiles(const QString &path)
{
    static const char *const suffixes[] = {"", ".keys", ".address.txt", ".lws", ".mms", ".background", ".background.keys"};
    QStringList out;
    for (const char *sfx : suffixes) {
        const QString f = path + QLatin1String(sfx);
        if (QFileInfo(f).isFile())
            out << f;
    }
    return out;
}

static QString walletBase(QString path)
{
    if (path.endsWith(QStringLiteral(".keys")))
        path.chop(5);
    return QFileInfo(path).absoluteFilePath();
}

static bool isOwnLayout(const QString &path)
{
    const QFileInfo fi(path);
    return fi.absoluteDir().dirName() == fi.fileName();
}

// The network of a wallet, from the address core writes next to it; -1 if unknown.
int WalletManager::netOfWallet(const QString &path) const
{
    QFile f(path + QStringLiteral(".address.txt"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return -1;
    const QString address = QString::fromUtf8(f.readLine(256)).trimmed();
    for (int n : {0, 1, 2})
        if (m_engine->addressValid(address, NetType(n)))
            return n;
    return -1;
}

// A recovery that was cut off (crash, power loss) between setting the old wallet aside and restoring it leaves only
// "<name>.keys.forgotten-<time>" behind, and the wallet gone from every list. Give it its name back.
static void putBackOrphans(const QString &path)
{
    const QFileInfo fi(path);
    if (QFileInfo::exists(path + QStringLiteral(".keys")))
        return;
    QDir dir = fi.absoluteDir();
    static const QString mark = QStringLiteral(".forgotten-");
    const QString prefix = fi.fileName() + QStringLiteral(".keys") + mark;
    QString stamp;   // the newest set (the time stamp sorts as text)
    for (const QString &f : dir.entryList(QDir::Files | QDir::Hidden))
        if (f.startsWith(prefix))
            stamp = std::max(stamp, f.mid(prefix.size()));
    if (stamp.isEmpty())
        return;
    qInfo("wallet: putting back the files an interrupted recovery set aside");
    for (const QString &f : dir.entryList(QDir::Files | QDir::Hidden)) {
        const QString end = mark + stamp;
        if (!f.endsWith(end) || !(f == fi.fileName() + end || f.startsWith(fi.fileName() + QLatin1Char('.'))))
            continue;
        const QString to = dir.filePath(f.chopped(end.size()));
        if (QFileInfo::exists(to))
            QFile::rename(to, to + QStringLiteral(".partial-") + stamp);   // left by the restore; keep it
        QFile::rename(dir.filePath(f), to);
    }
}

QVariantList WalletManager::knownWallets(const QString &dir, const QStringList &recent) const
{
    if (m_setAside.isEmpty() && !m_busy) {
        for (const QString &p : recent)
            putBackOrphans(walletBase(p));
        for (const QFileInfo &d : QDir(dir).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            putBackOrphans(QDir(d.absoluteFilePath()).filePath(d.fileName()));
    }
    QVariantList out;
    QSet<QString> seen;
    auto add = [&](const QString &raw) {
        const QString path = walletBase(raw);
        if (path.isEmpty() || seen.contains(path) || !QFileInfo::exists(path + QStringLiteral(".keys")))
            return;
        seen.insert(path);
        out << QVariantMap{{"name", QFileInfo(path).fileName()},
                           {"path", path},
                           {"net", netOfWallet(path)},
                           {"folder", prettyPath(QFileInfo(path).absolutePath())},
                           {"modified", QFileInfo(path + QStringLiteral(".keys")).lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm"))}};
    };
    for (const QString &p : recent)
        add(p);
    for (const QVariant &v : findWallets(dir))
        add(v.toMap().value(QStringLiteral("path")).toString());
    return out;
}

void WalletManager::switchWallet(const QString &rawPath, const QString &password, int net)
{
    const QString path = walletBase(rawPath);
    if (m_busy || !m_switchingTo.isEmpty())
        return;
    if (m_wallet && QFileInfo(m_wallet->path()).absoluteFilePath() == path) {
        emit switchFailed(tr("This wallet is already open"));
        return;
    }
    // The password check reads the keys file only; it runs beside a wallet that may be busy (or still closing).
    auto pw = std::make_shared<QString>(password);
    auto *watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, path, pw, net] {
        watcher->deleteLater();
        if (!watcher->result()) {
            bdx::secure::wipe(*pw);
            emit switchFailed(tr("Wrong password"));
            return;
        }
        m_switchingTo = QFileInfo(path).fileName();
        emit switchingChanged();
        openWallet(path, *pw, net);
        bdx::secure::wipe(*pw);
    });
    watcher->setFuture(QtConcurrent::run([this, path, pw] { return verifyWalletPassword(path, *pw); }));
}

QString WalletManager::deleteWallet(const QString &rawPath, bool permanent)
{
    const QString path = walletBase(rawPath);
    if (m_busy || m_closing > 0)
        return tr("Wait for the wallet to finish closing, then try again.");
    if (m_wallet && QFileInfo(m_wallet->path()).absoluteFilePath() == path)
        return tr("Close this wallet before deleting it.");
    const QStringList files = walletFiles(path);
    if (!files.contains(path + QStringLiteral(".keys")))
        return tr("No wallet found at %1").arg(prettyPath(path));
    QStringList failed;
    for (const QString &f : files) {
        QFile file(f);
        if (!(permanent ? file.remove() : file.moveToTrash()))
            failed << QFileInfo(f).fileName();
    }
    if (!failed.isEmpty())
        return permanent ? tr("Could not delete %1").arg(failed.join(QStringLiteral(", ")))
                         : tr("Could not move %1 to the trash").arg(failed.join(QStringLiteral(", ")));
    // This app's own folder for the wallet: remove it once only known caches are left. Anything else stays, hidden or
    // not: a wallet may be named ".cold", and its network copies live here too.
    if (isOwnLayout(path)) {
        QDir dir = QFileInfo(path).absoluteDir();
        const auto rest = dir.entryInfoList(QDir::Files | QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot);
        auto cache = [](const QFileInfo &f) {
            const QString n = f.fileName();
            return f.isFile() && (n.startsWith(QLatin1String(".output-distribution-")) || n == QLatin1String(".DS_Store")
                                  || n == QLatin1String(".directory"));
        };
        if (std::all_of(rest.begin(), rest.end(), cache)) {
            for (const QFileInfo &f : rest)
                QFile::remove(f.absoluteFilePath());
            dir.rmdir(dir.absolutePath());
        }
    }
    return {};
}

QVariantMap WalletManager::recoveryTarget(const QString &rawPath) const
{
    const QString path = walletBase(rawPath);
    const QFileInfo fi(path);
    QString address;
    QFile f(path + QStringLiteral(".address.txt"));
    if (f.open(QIODevice::ReadOnly | QIODevice::Text))
        address = QString::fromUtf8(f.readLine(256)).trimmed();
    const bool inPlace = isOwnLayout(path);
    return {{"dir", inPlace ? QFileInfo(fi.absolutePath()).absolutePath() : QString()},
            {"name", fi.fileName()},
            {"address", address},
            {"inPlace", inPlace}};
}

QString WalletManager::setAsideWallet(const QString &rawPath)
{
    if (m_busy || m_closing > 0)
        return tr("Wait for the wallet to finish closing, then try again.");
    if (!m_setAside.isEmpty())
        return tr("Another recovery is still in progress.");
    const QString path = walletBase(rawPath);
    if (m_wallet && QFileInfo(m_wallet->path()).absoluteFilePath() == path)
        closeWallet();
    if (!QFileInfo::exists(path + QStringLiteral(".keys")))
        return tr("No wallet found at %1").arg(prettyPath(path));
    // The address core wrote next to the wallet: the restore is checked against it.
    m_setAsideAddress = recoveryTarget(path).value(QStringLiteral("address")).toString();
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    for (const QString &f : walletFiles(path)) {
        const QString to = f + QStringLiteral(".forgotten-") + stamp;
        if (!QFile::rename(f, to)) {
            putBackWallet();
            return tr("Could not move %1 aside").arg(QFileInfo(f).fileName());
        }
        m_setAside << qMakePair(f, to);
    }
    return {};
}

QString WalletManager::putBackWallet()
{
    QStringList failed;
    for (const auto &p : std::as_const(m_setAside)) {
        if (QFileInfo::exists(p.first))
            QFile::remove(p.first);  // a partial file from the failed restore
        if (!QFile::rename(p.second, p.first))
            failed << QFileInfo(p.second).fileName();
    }
    m_setAside.clear();
    return failed.isEmpty() ? QString() : tr("Could not put back %1").arg(failed.join(QStringLiteral(", ")));
}

QString WalletManager::discardSetAside()
{
    QStringList failed;
    for (const auto &p : std::as_const(m_setAside)) {
        QFile f(p.second);
        if (!f.moveToTrash())
            failed << QFileInfo(p.second).fileName();
    }
    m_setAside.clear();
    return failed.isEmpty() ? QString() : tr("Kept %1 (no trash available)").arg(failed.join(QStringLiteral(", ")));
}

QString WalletManager::urlToLocalFile(const QUrl &url) const { return url.isLocalFile() ? url.toLocalFile() : url.toString(); }

QString WalletManager::localFileToUrl(const QString &path) const { return QUrl::fromLocalFile(path).toString(); }

bool WalletManager::addressValid(const QString &address, int net) const
{
    return m_engine->addressValid(address.trimmed(), NetType(net));
}

bool WalletManager::masterNodeKeyValid(const QString &key) const { return m_engine->masterNodeKeyValid(key.trimmed()); }

bool WalletManager::amountValid(const QString &amount) const
{
    const auto a = m_engine->amountFromString(amount);
    return a && *a > 0;
}

double WalletManager::estimateHeightForDate(int net, const QString &isoDate) const
{
    return double(m_engine->estimateHeightForDate(NetType(net), QDate::fromString(isoDate, Qt::ISODate)));
}

QVariantMap WalletManager::parseUri(const QString &uri) const
{
    QString u = uri.trimmed();
    if (!u.startsWith(QStringLiteral("beldex:"), Qt::CaseInsensitive))
        return {{"address", u}};
    u = u.mid(7);
    const int q = u.indexOf(QLatin1Char('?'));
    QVariantMap out{{"address", q < 0 ? u : u.left(q)}};
    if (q >= 0) {
        const QUrlQuery query(u.mid(q + 1));
        out["amount"] = query.queryItemValue(QStringLiteral("tx_amount"));
        out["description"] = query.queryItemValue(QStringLiteral("tx_description"), QUrl::FullyDecoded);
    }
    return out;
}

void WalletManager::copyToClipboard(const QString &text) const
{
    if (auto *cb = QGuiApplication::clipboard())
        cb->setText(text);
}

void WalletManager::copySecretToClipboard(const QString &text) const
{
    auto *cb = QGuiApplication::clipboard();
    if (!cb)
        return;
    auto *mime = new QMimeData;
    mime->setText(text);
    // Windows: not in clipboard history (Win+V), not synced to the cloud, skipped by clipboard monitors.
    const QByteArray zero(4, '\0');
    mime->setData(QStringLiteral("application/x-qt-windows-mime;value=\"CanIncludeInClipboardHistory\""), zero);
    mime->setData(QStringLiteral("application/x-qt-windows-mime;value=\"CanUploadToCloudClipboard\""), zero);
    mime->setData(QStringLiteral("application/x-qt-windows-mime;value=\"ExcludeClipboardContentFromMonitorProcessing\""), zero);
    // KDE Klipper and other Linux clipboard managers that honour it: don't keep this in their history.
    mime->setData(QStringLiteral("x-kde-passwordManagerHint"), QByteArrayLiteral("secret"));
    cb->setMimeData(mime);
    // Clear it after a minute, unless something else was copied since.
    QTimer::singleShot(60000, cb, [cb, text] {
        if (cb->text() == text)
            cb->clear();
    });
}

bool WalletManager::saveTextFile(const QUrl &url, const QString &text) const
{
    QFile f(urlToLocalFile(url));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return false;
    return f.write(text.toUtf8()) >= 0;
}

QString WalletManager::prettyPath(const QString &path) const
{
    const QString home = QDir::homePath();
    const QString p = QDir::toNativeSeparators(path);
    const QString h = QDir::toNativeSeparators(home);
    if (!h.isEmpty() && (p == h || p.startsWith(h + QDir::separator())))
        return QStringLiteral("~") + p.mid(h.size());
    return p;
}

QString WalletManager::shortAddress(const QString &a, int keep) const
{
    if (a.size() <= keep * 2 + 1)
        return a;
    return a.left(keep) + QStringLiteral("…") + a.right(keep);
}

// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#include "DaemonManager.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

#if defined(Q_OS_UNIX)
#include <csignal>
#include <unistd.h>
#endif
#if defined(Q_OS_LINUX)
#include <sys/prctl.h>
#endif

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX  // keep std::max / std::clamp usable
#endif
#include <windows.h>  // CREATE_NO_WINDOW
#endif

#ifndef BELDEX_GUI_DAEMON_HINT
#define BELDEX_GUI_DAEMON_HINT ""
#endif

static DaemonManager *s_daemonManager = nullptr;

DaemonManager::DaemonManager(QObject *parent) : QObject(parent), m_net_(new QNetworkAccessManager(this))
{
    s_daemonManager = this;
    m_binary = findBinary();
    m_poll.setInterval(3000);
    connect(&m_poll, &QTimer::timeout, this, &DaemonManager::poll);
    connect(this, &DaemonManager::stateChanged, this, &DaemonManager::statusChanged);   // statusText says both
}

DaemonManager::~DaemonManager()
{
    shutdown(5000);
    if (s_daemonManager == this)
        s_daemonManager = nullptr;
}

DaemonManager *DaemonManager::create(QQmlEngine *, QJSEngine *)
{
    auto *d = s_daemonManager ? s_daemonManager : new DaemonManager(nullptr);
    QQmlEngine::setObjectOwnership(d, QQmlEngine::CppOwnership);
    return d;
}

DaemonManager *DaemonManager::instance() { return s_daemonManager; }

quint16 DaemonManager::defaultRpcPort(int net)
{
    return net == 1 ? 29091 : net == 2 ? 39091 : 19091;  // cryptonote_config.h RPC_DEFAULT_PORT
}

QString DaemonManager::netName(int net) { return net == 1 ? QStringLiteral("testnet") : net == 2 ? QStringLiteral("devnet") : QStringLiteral("mainnet"); }

QString DaemonManager::rpcAddress() const { return QStringLiteral("127.0.0.1:%1").arg(defaultRpcPort(m_net)); }

double DaemonManager::syncProgress() const
{
    if (synchronized())
        return 1.0;
    if (!m_target)
        return 0.0;
    return std::clamp(double(m_height) / double(m_target), 0.0, 1.0);
}

QString DaemonManager::statusText() const
{
    if (!m_running)
        return m_starting ? tr("Starting local node…") : tr("Local node stopped");
    const QString peers = tr("%n peer(s)", "", m_peers);
    if (m_peers == 0 && !synchronized())
        return m_net == 1 && m_upSince.isValid() && m_upSince.elapsed() > 60000 ? tr("Local testnet node can't reach any peers · block %1 (add a testnet peer in Settings › Node)").arg(m_height)
                          : tr("Local node looking for peers · block %1").arg(m_height);
    if (!synchronized() && !m_target)
        return tr("Local node checking with its peers · block %1 · %2").arg(m_height).arg(peers);
    if (!synchronized())   // rounded down: 100% is for a synced node
        return tr("Local node syncing %1% · %2 / %3 · %4")
            .arg(std::min(99.9, std::floor(syncProgress() * 1000) / 10), 0, 'f', 1).arg(m_height).arg(m_target).arg(peers);
    return tr("Local node synced · block %1 · %2").arg(m_height).arg(peers);
}

QString DaemonManager::logPath() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(dir).filePath(QStringLiteral("beldexd-%1.log").arg(netName(m_net)));
}

QString DaemonManager::defaultDataDir(int net) const
{
    const QString base = QDir::home().filePath(QStringLiteral(".beldex"));
    return net == 1 ? QDir(base).filePath(QStringLiteral("testnet")) : net == 2 ? QDir(base).filePath(QStringLiteral("devnet")) : base;
}

// beldexd lookup: explicit path, next to the app, the bundled Beldex core build, then PATH.
QString DaemonManager::findBinary() const
{
    const QString exe = QStringLiteral("beldexd") + (QSysInfo::productType() == QLatin1String("windows") ? QStringLiteral(".exe") : QString());
    const QStringList candidates = {
        QDir(QCoreApplication::applicationDirPath()).filePath(exe),
        QStringLiteral(BELDEX_GUI_DAEMON_HINT),
        QStandardPaths::findExecutable(QStringLiteral("beldexd")),
    };
    for (const QString &c : candidates)
        if (!c.isEmpty() && QFileInfo(c).isExecutable())
            return QFileInfo(c).absoluteFilePath();
    return {};
}

void DaemonManager::setBinaryPath(const QString &path)
{
    const QString p = path.trimmed().isEmpty() ? findBinary() : path.trimmed();
    if (p == m_binary)
        return;
    m_binary = p;
    emit binaryChanged();
}

bool DaemonManager::binaryFound() const { return !m_binary.isEmpty() && QFileInfo(m_binary).isExecutable(); }

void DaemonManager::setRunning(bool running)
{
    if (running == m_running)
        return;
    m_running = running;
    m_settling.invalidate();
    if (running) {
        m_starting = false;
        m_upSince.start();
    }
    emit stateChanged();
    emit statusChanged();
}

void DaemonManager::postRpc(const QString &address, const QString &method,
                            std::function<void(bool, const QJsonObject &)> done, int timeoutMs, bool *unauthorized)
{
    // "host:port" means plain HTTP; an address with a scheme (https://host:port) is used as given, like core does.
    const QString base = address.contains(QLatin1String("://")) ? address : QStringLiteral("http://") + address;
    QNetworkRequest req(QUrl(base + QStringLiteral("/json_rpc")));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setTransferTimeout(timeoutMs);
    const QByteArray body = QJsonDocument(QJsonObject{{"jsonrpc", "2.0"}, {"id", "0"}, {"method", method}}).toJson(QJsonDocument::Compact);
    QNetworkReply *reply = m_net_->post(req, body);
    connect(reply, &QNetworkReply::finished, this, [reply, unauthorized, done = std::move(done)] {
        reply->deleteLater();
        if (unauthorized)
            *unauthorized = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 401;
        if (reply->error() != QNetworkReply::NoError) {
            done(false, {});
            return;
        }
        const QJsonObject result = QJsonDocument::fromJson(reply->readAll()).object().value("result").toObject();
        done(!result.isEmpty(), result);
    });
}

void DaemonManager::probe(const QString &address, int net, bool hasLogin)
{
#ifdef BELDEX_GUI_MOCK
    // The demo never touches the network, and doesn't depend on whether a public node is up.
    Q_UNUSED(net)
    Q_UNUSED(hasLogin)
    QTimer::singleShot(0, this, [this, address] { emit probed(address, true, 5953938, {}); });   // MockEngine's height
    return;
#endif
    const QString want = netName(net);
    auto denied = std::make_shared<bool>(false);
    postRpc(address, QStringLiteral("get_info"), [this, address, want, hasLogin, denied](bool ok, const QJsonObject &r) {
        if (!ok && hasLogin && *denied) {
            emit probed(address, true, 0, {});
            return;
        }
        if (!ok) {
            emit probed(address, false, 0, tr("%1 is not answering").arg(address));
            return;
        }
        const QString nettype = r.value("nettype").toString(want);
        if (nettype != want) {
            emit probed(address, false, 0, tr("%1 is a %2 node, not %3").arg(address, nettype, want));
            return;
        }
        emit probed(address, true, r.value("height").toDouble(), {});
    }, 4000, denied.get());
}

bool DaemonManager::stopping() const
{
    return m_proc && m_proc->state() != QProcess::NotRunning && m_proc->property("stopping").toBool();
}

void DaemonManager::start(int net, const QString &dataDir, const QStringList &extraArgs)
{
    const Start want{net, m_binary, dataDir, extraArgs};
    if ((m_running || m_starting) && net == m_net && !stopping()) {
        // Other settings (blockchain folder, peers, pruning, program) need a restart of the node this app runs.
        const bool ours = m_proc && m_proc->state() != QProcess::NotRunning && m_started;
        if (!ours || *m_started == want) {
            if (m_running && m_announced)
                emit readyForWallet(rpcAddress());
            return;
        }
        stop();
    } else if ((m_running || m_starting) && !stopping()) {
        stop();  // switching networks
    }
    const quint64 gen = ++m_generation;
    m_net = net;
    m_error.clear();
    m_height = m_target = 0;
    m_peers = 0;
    m_announced = false;
    m_starting = true;
    emit stateChanged();
    emit statusChanged();
    // The previous beldexd still answers, holds its port and is writing its database: start when it has exited.
    if (stopping()) {
        m_next = want;
        return;
    }

    // A node may already be running (started outside the app). Use it if it is on the right network.
    postRpc(rpcAddress(), QStringLiteral("get_info"), [this, gen, want, net, dataDir, extraArgs](bool ok, const QJsonObject &r) {
        if (gen != m_generation)
            return;   // stopped, or started differently, meanwhile
        if (ok) {
            const QString nettype = r.value("nettype").toString(netName(net));
            if (nettype != netName(net)) {
                m_starting = false;
                m_error = tr("Port %1 is used by a %2 node, not %3").arg(defaultRpcPort(net)).arg(nettype, netName(net));
                emit stateChanged();
                emit error(m_error);
                return;
            }
            // Ours from an earlier run (the app was killed before it could stop it): stop it on exit again.
            m_adopted = startedByUs(net);
            if (m_adopted)
                qInfo("daemon: beldexd from an earlier run is still running; the app will stop it on exit");
            m_poll.start();
            poll();
            emit stateChanged();
            return;
        }
        if (!binaryFound()) {
            m_starting = false;
            m_error = tr("beldexd not found. Build it (scripts/build-beldex-core.sh) or set its path in Settings › Node.");
            emit stateChanged();
            emit error(m_error);
            return;
        }
        QStringList args{QStringLiteral("--non-interactive"), QStringLiteral("--log-file"), logPath()};
        if (net == 1)
            args << QStringLiteral("--testnet");
        else if (net == 2)
            args << QStringLiteral("--devnet");
        if (!dataDir.trimmed().isEmpty())
            args << QStringLiteral("--data-dir") << dataDir.trimmed();
        args << extraArgs;
        QDir().mkpath(QFileInfo(logPath()).absolutePath());

        auto *proc = new QProcess(this);
#ifdef Q_OS_WIN
        // beldexd is a console program; don't pop up a console window next to the wallet.
        proc->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
#endif
        proc->setProgram(m_binary);
        proc->setArguments(args);
        proc->setStandardOutputFile(QProcess::nullDevice());   // everything goes to --log-file
        proc->setStandardErrorFile(QProcess::nullDevice());
#if defined(Q_OS_LINUX)
        // If the app dies (crash, force quit), the kernel sends beldexd SIGTERM, which it handles by saving and exiting.
        proc->setChildProcessModifier([] { ::prctl(PR_SET_PDEATHSIG, SIGTERM); });
#endif
        connect(proc, &QProcess::started, this, [this, proc, net] {
            tieToApp(proc);
            QFile f(pidFile(net));
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                f.write(QByteArray::number(proc->processId()));
        });
        connect(proc, &QProcess::finished, this, [this, proc, net](int code, QProcess::ExitStatus) {
            QFile::remove(pidFile(net));
            const bool expected = proc->property("stopping").toBool();
            proc->deleteLater();
            if (m_proc != proc)
                return;   // not the current node: leave its state alone
            m_proc = nullptr;
            m_started.reset();
            if (m_next) {
                const Start n = *std::exchange(m_next, std::nullopt);
                m_starting = false;
                m_binary = n.binary;
                start(n.net, n.dataDir, n.args);
                return;
            }
            m_poll.stop();
            m_starting = false;
            if (!expected) {
                const QString why = lastLogError();
                m_error = why.isEmpty() ? tr("beldexd exited (code %1). See %2").arg(code).arg(logPath())
                                        : tr("beldexd stopped: %1").arg(why);
                emit error(m_error);
            }
            setRunning(false);
            emit stateChanged();
        });
        connect(proc, &QProcess::errorOccurred, this, [this, proc](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart && m_proc == proc) {
                m_poll.stop();
                m_proc = nullptr;
                m_started.reset();
                proc->deleteLater();
                m_starting = false;
                m_error = tr("Could not start %1: %2").arg(m_binary, proc->errorString());
                emit stateChanged();
                emit error(m_error);
            }
        });
        qInfo("daemon: starting %s %s", qPrintable(m_binary), qPrintable(args.join(' ')));
        m_proc = proc;
        m_started = want;
        proc->start();
        m_poll.start();
        emit stateChanged();
    });
}

QString DaemonManager::pidFile(int net) const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return QDir(dir).filePath(QStringLiteral("beldexd-%1.pid").arg(netName(net)));
}

bool DaemonManager::startedByUs(int net) const
{
    QFile f(pidFile(net));
    if (!f.open(QIODevice::ReadOnly))
        return false;
    bool ok = false;
    const qint64 pid = f.readAll().trimmed().toLongLong(&ok);
    if (!ok || pid <= 0)
        return false;
#if defined(Q_OS_WIN)
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
    if (!h)
        return false;
    DWORD code = 0;
    const bool alive = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
    CloseHandle(h);
    return alive;
#else
    return ::kill(pid_t(pid), 0) == 0;
#endif
}

void DaemonManager::tieToApp(QProcess *proc)
{
#if defined(Q_OS_WIN)
    // A job object closed with the app (however it ends) kills the processes in it. A normal quit stops
    // beldexd cleanly first (stop RPC), so this only matters after a crash or a forced close.
    if (!m_job) {
        m_job = CreateJobObjectW(nullptr, nullptr);
        if (m_job) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
            info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &info, sizeof info);
        }
    }
    if (m_job) {
        HANDLE h = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, DWORD(proc->processId()));
        if (h) {
            AssignProcessToJobObject(m_job, h);
            CloseHandle(h);
        }
    }
#else
    Q_UNUSED(proc);  // Linux: PR_SET_PDEATHSIG in the child; macOS: the pid file covers the next launch
#endif
}

// First real error beldexd wrote to its log in this run (fields are tab-separated: time, thread, level,
// category, location, message), e.g. "Failed to add genesis block to blockchain".
QString DaemonManager::lastLogError() const
{
    QFile f(logPath());
    if (!f.open(QIODevice::ReadOnly))
        return {};
    if (f.size() > 65536)
        f.seek(f.size() - 65536);
    const QStringList lines = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'));
    QStringList errors;
    for (const QString &line : lines) {
        if (line.contains(QLatin1String("New log categories")))
            errors.clear();  // a new run started; only report this one
        const QStringList fields = line.split(QLatin1Char('\t'));
        if (fields.size() < 6 || (fields[2] != QLatin1String("ERROR") && fields[2] != QLatin1String("FATAL")))
            continue;
        const QString msg = fields.mid(5).join(QLatin1Char(' ')).remove(QRegularExpression(QStringLiteral("\\x1b\\[[0-9;]*m"))).trimmed();
        if (!msg.startsWith(QLatin1String("Failed to deinitialize")) && !errors.contains(msg))
            errors << msg;
    }
    return errors.mid(0, 2).join(QStringLiteral(" · "));
}

void DaemonManager::poll()
{
    postRpc(rpcAddress(), QStringLiteral("get_info"), [this, gen = m_generation](bool ok, const QJsonObject &r) {
        if (gen != m_generation)
            return;   // the node was stopped while it was answering
        if (!ok) {
            if (!ownsProcess() && m_running) {  // external node went away
                setRunning(false);
                m_poll.stop();
            }
            return;
        }
        if (r.value("nettype").toString(netName(m_net)) != netName(m_net))
            return;
        m_height = quint64(r.value("height").toDouble());
        m_target = quint64(r.value("target_height").toDouble());
        m_peers = r.value("outgoing_connections_count").toInt() + r.value("incoming_connections_count").toInt();
        setRunning(true);
        if (m_target || m_peers == 0)
            m_settling.invalidate();
        else if (!m_settling.isValid())
            m_settling.start();
        emit statusChanged();
        if (!m_announced) {
            m_announced = true;
            emit readyForWallet(rpcAddress());
        }
    });
}

void DaemonManager::stop()
{
    m_poll.stop();
    m_announced = false;
    ++m_generation;
    m_next.reset();
    if (stopping()) {
        // already on its way out
    } else if (m_proc && m_proc->state() != QProcess::NotRunning) {
        m_proc->setProperty("stopping", true);
        QPointer<QProcess> p = m_proc;
        // Ask beldexd to save and exit (works on every OS). terminate() is the Unix fallback (SIGTERM);
        // on Windows it can't stop a console program, so kill() is only the last resort.
        postRpc(rpcAddress(), QStringLiteral("stop_daemon"), [](bool, const QJsonObject &) {}, 5000);
        QTimer::singleShot(10000, this, [p] {
            if (p && p->state() != QProcess::NotRunning)
                p->terminate();
        });
        QTimer::singleShot(45000, this, [p] {
            if (p && p->state() != QProcess::NotRunning)
                p->kill();
        });
    } else if (m_adopted) {
        // Not our child process, so the stop RPC is the way to end it.
        postRpc(rpcAddress(), QStringLiteral("stop_daemon"), [](bool, const QJsonObject &) {}, 5000);
        QFile::remove(pidFile(m_net));
        m_adopted = false;
    }
    m_starting = false;
    setRunning(false);
    emit stateChanged();
}

void DaemonManager::shutdown(int ms)
{
    m_poll.stop();
    m_next.reset();
    if (m_adopted && !(m_proc && m_proc->state() != QProcess::NotRunning)) {
        QEventLoop loop;
        postRpc(rpcAddress(), QStringLiteral("stop_daemon"), [&loop](bool, const QJsonObject &) { loop.quit(); }, 3000);
        QTimer::singleShot(4000, &loop, &QEventLoop::quit);  // never wait on the reply longer than its timeout
        loop.exec();
        QFile::remove(pidFile(m_net));
        m_adopted = false;
    }
    if (m_proc && m_proc->state() != QProcess::NotRunning) {
        m_proc->setProperty("stopping", true);
        // Same order as stop(), synchronously: RPC stop, then terminate, then kill.
        QEventLoop loop;
        postRpc(rpcAddress(), QStringLiteral("stop_daemon"), [&loop](bool, const QJsonObject &) { loop.quit(); }, 3000);
        QTimer::singleShot(4000, &loop, &QEventLoop::quit);  // never wait on the reply longer than its timeout
        loop.exec();
        if (!m_proc->waitForFinished(std::max(1000, ms / 2))) {
            m_proc->terminate();
            if (!m_proc->waitForFinished(ms / 2)) {
                m_proc->kill();
                m_proc->waitForFinished(2000);
            }
        }
    }
}

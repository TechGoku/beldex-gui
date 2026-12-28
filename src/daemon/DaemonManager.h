// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QQmlEngine>
#include <QTimer>

#include <functional>
#include <optional>

class QNetworkAccessManager;

// Runs and watches a local beldexd (like monero-gui's DaemonManager), and probes remote nodes.
//
//  * start(net) launches beldexd for that network with its own data dir and log, RPC on 127.0.0.1.
//    If something already answers on that RPC port with the right network, it is used as-is.
//  * get_info is polled every few seconds: height, target height, peers, synced.
//  * stop() asks the node to exit cleanly (stop_daemon RPC, then SIGTERM, then kill).
//  * probe(address, net) checks whether a remote node answers and is on the right network.
class DaemonManager : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool running READ running NOTIFY stateChanged)          // RPC answers
    Q_PROPERTY(bool starting READ starting NOTIFY stateChanged)        // process up, RPC not yet
    Q_PROPERTY(bool ownsProcess READ ownsProcess NOTIFY stateChanged)  // we launched it
    Q_PROPERTY(int netType READ netType NOTIFY stateChanged)
    Q_PROPERTY(QString rpcAddress READ rpcAddress NOTIFY stateChanged)
    Q_PROPERTY(double height READ height NOTIFY statusChanged)
    Q_PROPERTY(double targetHeight READ targetHeight NOTIFY statusChanged)
    Q_PROPERTY(bool synchronized READ synchronized NOTIFY statusChanged)
    Q_PROPERTY(double syncProgress READ syncProgress NOTIFY statusChanged)
    Q_PROPERTY(int peers READ peers NOTIFY statusChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY stateChanged)
    Q_PROPERTY(QString binaryPath READ binaryPath WRITE setBinaryPath NOTIFY binaryChanged)
    Q_PROPERTY(bool binaryFound READ binaryFound NOTIFY binaryChanged)
    Q_PROPERTY(QString logPath READ logPath NOTIFY stateChanged)

public:
    explicit DaemonManager(QObject *parent);
    ~DaemonManager() override;
    static DaemonManager *create(QQmlEngine *, QJSEngine *);
    static DaemonManager *instance();

    static quint16 defaultRpcPort(int net);   // 19091 / 29091 / 39091

    bool running() const { return m_running; }
    bool starting() const { return m_starting; }
    // We launched it: in this run, or in an earlier one that ended without stopping it (see the pid file).
    bool ownsProcess() const { return (m_proc && m_proc->state() != QProcess::NotRunning) || m_adopted; }
    int netType() const { return m_net; }
    QString rpcAddress() const;
    double height() const { return double(m_height); }
    double targetHeight() const { return double(m_target); }
    // A node that has never reached a peer reports target 0 at block 1; that is "no network", not synced.
    // Target 0 with peers is what a synced node says, but also one that has only just met its first peer and hasn't
    // heard yet how far behind it is: believe it once it has lasted.
    bool synchronized() const
    {
        if (!m_running || m_height <= 1)
            return false;
        if (m_target)
            return m_height >= m_target;
        return m_peers > 0 && m_settling.isValid() && m_settling.elapsed() >= kSettleMs;
    }
    double syncProgress() const;
    int peers() const { return m_peers; }
    QString statusText() const;
    QString lastError() const { return m_error; }
    QString binaryPath() const { return m_binary; }
    void setBinaryPath(const QString &path);
    bool binaryFound() const;
    QString logPath() const;

    // dataDir empty = ~/.beldex (beldexd default, plus testnet/ or devnet/ per network).
    // extraArgs: e.g. ["--add-peer", "1.2.3.4:29090", "--prune-blockchain"].
    Q_INVOKABLE void start(int netType, const QString &dataDir = {}, const QStringList &extraArgs = {});
    Q_INVOKABLE void stop();
    // `hasLogin`: the node wants a login the probe doesn't send. Its "401 Unauthorized" then counts as an answer (the
    // wallet connects with the login; a wrong network is refused there).
    Q_INVOKABLE void probe(const QString &address, int netType, bool hasLogin = false);
    Q_INVOKABLE QString defaultDataDir(int netType) const;

    // Called on app exit: stop a node we started, waiting up to `ms`.
    void shutdown(int ms = 20000);

signals:
    void stateChanged();
    void statusChanged();
    void binaryChanged();
    void readyForWallet(const QString &rpcAddress);     // RPC answers on the requested network
    void probed(const QString &address, bool ok, double height, const QString &message);
    void error(const QString &message);

private:
    void poll();
    void postRpc(const QString &address, const QString &method, std::function<void(bool ok, const QJsonObject &result)> done,
                 int timeoutMs = 4000, bool *unauthorized = nullptr);
    bool stopping() const;   // our beldexd was asked to exit and hasn't yet
    void setRunning(bool running);
    QString findBinary() const;
    QString lastLogError() const;
    static QString netName(int net);
    QString pidFile(int net) const;          // pid of the beldexd this app started for `net`
    bool startedByUs(int net) const;          // that pid file names a process that is still alive
    void tieToApp(QProcess *proc);            // the node must not outlive the app (Windows job object)

    QNetworkAccessManager *m_net_ = nullptr;
    QPointer<QProcess> m_proc;
    QTimer m_poll;
    int m_net = 0;
    bool m_running = false, m_starting = false, m_announced = false;
    // One start at a time: a start asked for while the previous beldexd is still exiting waits for it.
    struct Start {
        int net = 0;
        QString binary, dataDir;
        QStringList args;
        bool operator==(const Start &o) const
        {
            return net == o.net && binary == o.binary && dataDir == o.dataDir && args == o.args;
        }
    };
    std::optional<Start> m_next;      // to start once m_proc has exited
    std::optional<Start> m_started;   // what m_proc was started with
    quint64 m_generation = 0;         // replies to requests made before a start or stop are ignored
    bool m_adopted = false;   // a node this app started in an earlier run is answering; stop it like our own
#ifdef Q_OS_WIN
    void *m_job = nullptr;    // job object that kills beldexd if the app dies
#endif
    static constexpr int kSettleMs = 30000;
    quint64 m_height = 0, m_target = 0;
    QElapsedTimer m_settling;    // since when the node has had peers and no target
    QElapsedTimer m_upSince;     // since when its RPC answers
    int m_peers = 0;
    QString m_error, m_binary, m_dataDir;
};

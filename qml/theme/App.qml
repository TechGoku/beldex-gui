pragma Singleton
import QtQuick
import QtCore
import BeldexGui

// App-wide state, persisted settings and UI service hooks (toasts, password prompt, navigation).
QtObject {
    id: app

    // --- navigation ----------------------------------------------------------------------------
    property string page: "overview"
    property var pageArgs: ({})
    function go(p, args) { pageArgs = args || ({}); page = p }

    // Wizard stays on screen after a create until the user has backed up the seed.
    property bool wizardHold: false
    // Set by the lock screen's "Forgot password?": the wizard offers recovery for this wallet when it shows.
    property string recoverPath: ""
    // Set by Settings › Delete wallet…: the wizard asks to confirm the delete once the wallet has closed.
    property string deletePath: ""

    // --- UI services (Main.qml connects these) -------------------------------------------------
    signal toastRequested(string text, string tone)
    signal passwordRequested(string message, var callback)
    function toast(text, tone) { toastRequested(text, tone || "info") }
    function askPassword(message, callback) { passwordRequested(message, callback) }
    signal txDetailsRequested(var tx)
    signal networkSwitchRequested()
    function switchNetwork() { networkSwitchRequested() }
    function showTx(tx) { txDetailsRequested(tx) }
    // Wallets to offer in the switcher and on the start screen: recent ones first, then the wallet folder's.
    function knownWallets() {
        const recent = (settings.recentWallets || []).slice()
        if (settings.lastWalletPath.length > 0 && recent.indexOf(settings.lastWalletPath) < 0)
            recent.unshift(settings.lastWalletPath)   // from before the recent list existed
        return WalletManager.knownWallets(walletDir, recent)
    }
    function rememberWallet(path) {
        const list = (settings.recentWallets || []).filter(p => p !== path)
        list.unshift(path)
        settings.recentWallets = list.slice(0, 10)
    }

    // --- biometrics ------------------------------------------------------------------------------
    // The name of the unlock method: standing alone or starting a label, and inside a sentence.
    readonly property string biometricLabel: Security.biometricName === "Fingerprint" ? qsTr("Fingerprint") : Security.biometricName
    readonly property string biometricWord: Security.biometricName === "Fingerprint"
        //: in the middle of a sentence, e.g. Use fingerprint
        ? qsTr("fingerprint") : Security.biometricName

    // --- settings --------------------------------------------------------------------------------
    // Appearance: Theme follows the saved choice.
    property Binding _themeBinding: Binding { target: Theme; property: "mode"; value: app.settings.theme }
    property Binding _motionBinding: Binding { target: Theme; property: "reduceMotion"; value: app.settings.reduceMotion }
    // Theme changes cross-fade (Main.qml takes a snapshot, switches, fades the snapshot out).
    signal themeChangeRequested(string mode)
    // The window's content, for the frosted backdrop behind dialogs (Main.qml sets it).
    property Item backdropSource: null
    function setTheme(mode) { if (mode !== settings.theme) themeChangeRequested(mode) }

    property Settings settings: Settings {
        category: "beldex-gui"
        property string walletDir: ""
        property int netType: 0
        property string lastWalletPath: ""
        property var recentWallets: []            // most recent first (paths), for the wallet switcher and the list
        property string mainnetNode: "publicnode1.rpcnode.stream:29095"
        property string testnetNode: ""          // optional custom remote testnet node (Auto also tries the public one)
        property string devnetNode: ""
        // Per network: "auto" (public node if one answers, else a local beldexd), "remote" or "local".
        property string mainnetNodeMode: "auto"
        property string testnetNodeMode: "auto"
        property string devnetNodeMode: "auto"
        property string daemonPath: ""           // beldexd; empty = auto-detect
        property string daemonDataDir: ""        // empty = ~/.beldex (+ /testnet, /devnet)
        property string testnetPeers: ""         // extra peers for the local node, "host:port, host:port"
        property bool daemonPrune: false
        property string nodeUser: ""
        property string nodePassword: ""        // legacy: plain text from 0.1.x, moved to the keyring at start
        property bool nodeTrusted: false
        property bool hideBalance: false
        property string theme: "dark"            // "dark" | "light" | "system"
        property bool reduceMotion: false
    }

    readonly property string walletDir: settings.walletDir.length > 0 ? settings.walletDir : WalletManager.defaultWalletDir

    // 0.1.x kept the node's RPC password in the settings file in plain text: move it to the system keyring.
    Component.onCompleted: {
        if (settings.nodePassword.length > 0) {
            _migratingNodePassword = true
            Security.setNodePassword(settings.nodePassword)
        }
    }
    property bool _migratingNodePassword: false
    property Connections _securityEvents: Connections {
        target: Security
        function onNodePasswordStored(ok) {
            if (app._migratingNodePassword) {
                app._migratingNodePassword = false
                app.settings.nodePassword = ""   // never left in plain text
            }
            if (!ok && Security.nodePassword.length > 0)
                app.toast(qsTr("The node's RPC password could not be saved in the system keyring. It is kept until the app closes."), "info")
        }
        // The keyring can answer after a wallet has already connected (its unlock prompt): log in to the node again.
        function onNodePasswordLoaded() {
            const w = WalletManager.wallet
            if (w && app.settings.nodeUser.length > 0 && !app.usingLocalNode && app.nodeState !== "probing"
                    && w.daemonAddress === app.nodeFor(w.netType))
                app.connectWallet()
        }
    }

    // Public remote nodes (from the Beldex Electron wallet). publicnode* verified live on 2026-11-24.
    readonly property var remoteNodes: [
        "publicnode1.rpcnode.stream:29095",
        "publicnode2.rpcnode.stream:29095",
        "publicnode3.rpcnode.stream:29095",
        "publicnode4.rpcnode.stream:29095",
        "publicnode5.rpcnode.stream:29095",
        "mainnet.beldex.io:29095"   // listed by the Electron wallet; not answering RPC on 2026-11-24
    ]
    // Public testnet node (testnet, hard fork v22, verified 2026-11-25). Without an answer, Auto runs a local node.
    readonly property var testnetRemoteNodes: [
        "209.126.86.93:29091"
    ]

    readonly property var netNames: ["MAINNET", "TESTNET", "DEVNET"]

    function nodeFor(net) {
        return net === 1 ? settings.testnetNode : net === 2 ? settings.devnetNode : settings.mainnetNode
    }
    function setNodeFor(net, address) {
        if (net === 1) settings.testnetNode = address
        else if (net === 2) settings.devnetNode = address
        else settings.mainnetNode = address
    }
    function publicNodesFor(net) { return net === 0 ? remoteNodes : net === 1 ? testnetRemoteNodes : [] }
    function nodeModeFor(net) {
        return net === 1 ? settings.testnetNodeMode : net === 2 ? settings.devnetNodeMode : settings.mainnetNodeMode
    }
    function setNodeModeFor(net, mode) {
        if (net === 1) settings.testnetNodeMode = mode
        else if (net === 2) settings.devnetNodeMode = mode
        else settings.mainnetNodeMode = mode
    }

    // --- connecting ------------------------------------------------------------------------------
    // What the wallet is (about to be) connected to, for the status strip.
    property string nodeState: ""            // "", "probing", "local-starting", "local", "remote"
    property bool usingLocalNode: nodeState === "local" || nodeState === "local-starting"
    // A local node that is still catching up can't give the wallet a true balance yet.
    readonly property bool nodeReady: !usingLocalNode || DaemonManager.synchronized
    // Still finding or asking a node: neither connected nor "offline" yet.
    readonly property bool connecting: nodeState === "probing" || nodeState === "local-starting"
                                       || (WalletManager.wallet ? WalletManager.wallet.connecting : false)
    property var _candidates: []
    property int _connectNet: 0

    function connectWallet() {
        const w = WalletManager.wallet
        if (!w) return
        _connectNet = w.netType
        const mode = nodeModeFor(w.netType)
        // A local node this app runs is only kept in the modes that use it.
        if (mode !== "local" && mode !== "hybrid" && DaemonManager.ownsProcess)
            DaemonManager.stop()
        if (mode === "local") {
            startLocalNode(w.netType)
            return
        }
        // hybrid: run the local node, but use a remote node until it has caught up (see _daemonEvents).
        if (mode === "hybrid")
            DaemonManager.start(w.netType, settings.daemonDataDir, _localNodeArgs(w.netType))
        _connectRemote(w, mode)
    }
    function _connectRemote(w, mode) {
        // auto / hybrid: the configured node, then the public list. remote: only the configured node
        // (the public list only if none is configured). Never starts beldexd on its own.
        const custom = nodeFor(w.netType)
        let list = custom.length ? [custom] : []
        if (mode !== "remote" || list.length === 0)
            for (const n of publicNodesFor(w.netType))
                if (list.indexOf(n) < 0) list.push(n)
        if (list.length === 0) {
            nodeState = ""
            if (mode === "hybrid")
                //: %1 is a network name, e.g. DEVNET
                toast(qsTr("%1: no public node; the wallet connects once the local node has synced").arg(netNames[w.netType]), "info")
            else
                //: %1 is a network name, e.g. devnet
                toast(qsTr("No node set for %1. Add one, or use a local node, in Settings › Node").arg(netNames[w.netType].toLowerCase()), "error")
            return
        }
        _candidates = list
        nodeState = "probing"
        _probeNext()
    }
    function _probeNext() {
        const a = _candidates[0]
        DaemonManager.probe(a, _connectNet, a === nodeFor(_connectNet) && settings.nodeUser.length > 0)
    }

    function _localNodeArgs(net) {
        DaemonManager.binaryPath = settings.daemonPath
        let extra = []
        if (net === 1)
            for (const p of settings.testnetPeers.split(/[\s,]+/).filter(x => x.length))
                extra.push("--add-peer", p)
        if (settings.daemonPrune)
            extra.push("--prune-blockchain")
        return extra
    }
    function startLocalNode(net) {
        nodeState = "local-starting"
        DaemonManager.start(net, settings.daemonDataDir, _localNodeArgs(net))
    }
    // Local + remote: once the local node has caught up, move the wallet from the remote node to it (and back, should
    // it turn out to be behind after all).
    function _maybeUseSyncedLocal() {
        const w = WalletManager.wallet
        if (w && nodeState === "local" && nodeModeFor(w.netType) === "hybrid"
                && (DaemonManager.running ? DaemonManager.targetHeight > DaemonManager.height + 20 : !DaemonManager.starting)) {
            _connectRemote(w, "hybrid")
            return
        }
        if (!w || nodeModeFor(w.netType) !== "hybrid" || usingLocalNode || !DaemonManager.synchronized
                || DaemonManager.netType !== w.netType)
            return
        nodeState = "local"
        w.connectToDaemon(DaemonManager.rpcAddress, "", "", DaemonManager.ownsProcess)
        toast(qsTr("Local node synced: the wallet now uses it"), "ok")
    }

    function _useRemote(address) {
        const w = WalletManager.wallet
        if (!w) return
        nodeState = "remote"
        // The login and "trusted" belong to the node the user configured. Auto mode may fall back to a public
        // node: that one gets neither (its operator must not receive the credentials or be trusted).
        const own = address === nodeFor(w.netType)
        w.connectToDaemon(address, own ? settings.nodeUser : "", own ? Security.nodePassword : "", own && settings.nodeTrusted)
    }

    property Connections _daemonEvents: Connections {
        target: DaemonManager
        function onProbed(address, ok, height, message) {
            if (app.nodeState !== "probing" || address !== app._candidates[0])
                return
            if (ok) {
                app._useRemote(address)
                return
            }
            console.info("node probe:", message)
            app._candidates = app._candidates.slice(1)
            if (app._candidates.length > 0) {
                // Leaving the user's own node for a public one is worth saying.
                if (address === app.nodeFor(app._connectNet) && app.publicNodesFor(app._connectNet).indexOf(address) < 0)
                    //: Follows an error message about the user's own node, after a "·"
                    app.toast(message + " · " + qsTr("using a public node"), "info")
                app._probeNext()
            } else if (app.nodeModeFor(app._connectNet) !== "remote") {
                app.nodeState = ""
                app.toast(app.nodeModeFor(app._connectNet) === "hybrid"
                          ? qsTr("No public node answered; the wallet connects once the local node has synced")
                          : qsTr("No public node answered. Try again, or use a local node in Settings › Node"), "error")
            } else {
                app.nodeState = ""
                app.toast(message, "error")
                // still hand the address to the wallet so it keeps retrying
                if (WalletManager.wallet) WalletManager.wallet.connectToDaemon(app.nodeFor(app._connectNet), app.settings.nodeUser, Security.nodePassword, app.settings.nodeTrusted)
            }
        }
        function onStatusChanged() { app._maybeUseSyncedLocal() }
        function onReadyForWallet(rpcAddress) {
            const w = WalletManager.wallet
            if (!w || app.nodeState !== "local-starting" || w.netType !== DaemonManager.netType)
                return
            app.nodeState = "local"
            // Trusted only if this app started it: anything else listening on the port could be any process.
            w.connectToDaemon(rpcAddress, "", "", DaemonManager.ownsProcess)
        }
        function onError(message) {
            const w = WalletManager.wallet
            if (app.usingLocalNode) {
                app.toast(message, "error")
                app.nodeState = ""
                if (w && app.nodeModeFor(w.netType) === "hybrid")
                    app._connectRemote(w, "hybrid")   // not connectWallet(): that would start a crashing beldexd again
            } else if (w && app.nodeModeFor(w.netType) === "hybrid") {
                // Local + remote: the wallet carries on with the remote node; only report the local failure.
                //: %1 is an error message
                app.toast(qsTr("Local node: %1").arg(message), "error")
            }
        }
    }

    // --- links -----------------------------------------------------------------------------------
    function explorerBase(net) { return net === 0 ? "https://explorer.beldex.io" : "https://testnet.beldex.dev" }
    function openTx(hash) { Qt.openUrlExternally(explorerBase(WalletManager.wallet ? WalletManager.wallet.netType : 0) + "/tx/" + hash) }
    function openMasterNode(key) { Qt.openUrlExternally(explorerBase(WalletManager.wallet ? WalletManager.wallet.netType : 0) + "/mn/" + key) }

    // --- formatting ------------------------------------------------------------------------------
    function money(v) { return settings.hideBalance ? "••••••" : v }
    // Progress 0..1 (negative: unknown) of something not finished: rounded down, so 100 is only ever said when done.
    function percent(p, digits) {
        if (!(p >= 0)) return "—"
        const f = Math.pow(10, digits)
        return (Math.min(100 * f - 1, Math.floor(p * 100 * f)) / f).toFixed(digits)
    }
    // Seconds left -> "about 5 min left" (empty while unknown).
    function fmtTimeLeft(s) {
        if (!(s >= 0)) return ""
        if (s < 60) return qsTr("less than a minute left")
        const m = Math.round(s / 60)
        //: Time left; %1 is a number of minutes
        if (m < 60) return qsTr("about %1 min left").arg(m)
        const h = Math.floor(m / 60)
        //: Time left; %1 is a number of hours, %2 of minutes
        return m % 60 ? qsTr("about %1 h %2 min left").arg(h).arg(m % 60)
                      /*: Time left; %1 is a number of hours */
                      : qsTr("about %1 h left").arg(h)
    }
    function fmtHeight(h) { return Number(h).toLocaleString(Qt.locale("en_US"), "f", 0) }
    // Block height -> approx. date, using Beldex's 30 s block time.
    function heightToDate(h) {
        const w = WalletManager.wallet
        if (!w || w.estimatedHeight <= 0) return ""
        const d = new Date(Date.now() + (h - w.estimatedHeight) * 30 * 1000)
        return d.toISOString().slice(0, 10)
    }
}

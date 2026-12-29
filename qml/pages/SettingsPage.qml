import QtQuick
import QtQuick.Layouts
import BeldexGui

BdxPage {
    id: page
    wideAt: 1060   // two columns need this much room
    readonly property var w: WalletManager.wallet
    property var secrets: ({})
    readonly property bool secretsShown: secrets.seed !== undefined
    property int quickRev: 0
    readonly property bool quickOn: Security.biometricAvailable && quickRev >= 0 && w && Security.quickUnlockEnabled(w.path)

    // Seeds and keys never stay on screen: hidden after a minute, when the page is left or the app locks, and kept
    // out of screenshots / screen sharing while shown (Windows).
    onSecretsShownChanged: Security.setScreenCaptureBlocked(secretsShown)
    // Drops the seed and keys; the collection pass frees the strings now rather than whenever the engine gets to it.
    function hideSecrets() {
        if (secrets.seed === undefined) return
        secrets = ({})
        gc()
    }
    Timer { interval: 60000; running: page.secretsShown; onTriggered: { page.hideSecrets(); App.toast("Seed and keys hidden", "info") } }
    Connections {
        target: Security
        function onLockedChanged() { if (Security.locked) page.hideSecrets() }
        function onQuickUnlockChanged(path, enabled, message) {
            page.quickRev++
            if (!page.visible) return
            if (message.length) App.toast(message, "error")
            else if (page.w && path === page.w.path) App.toast(enabled ? "This wallet now opens with " + Security.biometricName.toLowerCase() : "Opening with " + Security.biometricName.toLowerCase() + " is off", "ok")
        }
    }

    title: "Settings"
    subtitle: w ? WalletManager.prettyPath(w.path) : ""

    GridLayout {
        Layout.fillWidth: true
        columns: page.wide ? 2 : 1   // one column in narrow windows
        columnSpacing: 22
        rowSpacing: 22

        ColumnLayout {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop
            spacing: 22

            Panel {
                title: "Node"
                note: App.usingLocalNode ? (DaemonManager.starting ? "local node starting" : !DaemonManager.running ? "local node stopped"
                                            : DaemonManager.synchronized ? "local node" : "local node syncing")
                    : App.nodeState === "probing" ? "finding a node…" : page.w.connected ? "connected" : App.connecting ? "connecting…" : "disconnected"
                Layout.fillWidth: true

                readonly property int net: page.w.netType
                readonly property string mode: App.nodeModeFor(net)

                Mono {
                    text: ({
                        "auto": "Auto: your node if you set one, otherwise a public node. Nothing runs on this computer.",
                        "remote": "Remote: only the node you set below.",
                        "local": "Local: runs beldexd on this computer and waits for it to sync. Best privacy; the first sync takes hours.",
                        "hybrid": "Local + remote: runs beldexd on this computer, uses a remote node while it syncs, then switches to it."
                    })[App.nodeModeFor(page.w.netType)] || ""
                    color: Theme.textDim
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                ChipGroup {
                    current: App.nodeModeFor(page.w.netType)
                    model: [{ value: "auto", label: "Auto" }, { value: "remote", label: "Remote" },
                            { value: "local", label: "Local" }, { value: "hybrid", label: "Local + remote" }]
                    // Takes effect at once (and stops a local node this app runs if the new mode has none).
                    onPicked: v => { App.setNodeModeFor(page.w.netType, v); App.connectWallet() }
                }

                // ---- remote --------------------------------------------------------------------
                ColumnLayout {
                    visible: App.nodeModeFor(page.w.netType) !== "local"
                    spacing: 12
                    Layout.fillWidth: true
                    ColumnLayout {
                        visible: App.publicNodesFor(page.w.netType).length > 0
                        spacing: 8
                        Layout.fillWidth: true
                        Caption { text: "Public remote nodes" }
                        Flow {
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1   // wraps to the width it gets instead of asking for one long row
                            spacing: 6
                            Repeater {
                                model: App.publicNodesFor(page.w.netType)
                                BdxButton {
                                    required property string modelData
                                    compact: true
                                    text: /^[0-9.]+:/.test(modelData) ? modelData : modelData.split(".")[0]   // IPs in full, hosts by name
                                    variant: nodeField.text === modelData ? "accent" : "ghost"
                                    onClicked: nodeField.text = modelData
                                }
                            }
                        }
                    }
                    Mono {
                        visible: App.publicNodesFor(page.w.netType).length === 0
                        text: "There is no public " + page.w.netName.toLowerCase() + " node. Enter one you know, or use a local node."
                        color: Theme.amber
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                    BdxTextField {
                        id: nodeField
                        label: "Node address (host:port)"
                        text: App.nodeFor(page.w.netType)
                        placeholderText: page.w.netType === 1 ? "host:29091" : "host:19091"
                        help: "Use https://host:port for a node that serves TLS. Login and \"trusted\" are only sent to this node, never to a public fallback."
                    }
                    RowLayout {
                        spacing: 12
                        Layout.fillWidth: true
                        BdxTextField { id: nodeUser; label: "RPC login (optional)"; text: App.settings.nodeUser; Layout.fillWidth: true }
                        BdxTextField {
                            id: nodePass
                            label: "RPC password"
                            text: Security.nodePassword
                            echoMode: TextInput.Password
                            help: !Security.capabilitiesKnown ? "Checking the system keyring…" : Security.nodePasswordPersistent ? "Kept in the system keyring, not in the settings file."
                                                                  : "No system keyring found: kept only until the app closes."
                            Layout.fillWidth: true
                        }
                    }
                    BdxSwitch {
                        id: trusted
                        text: "Trusted node"
                        description: "Only enable for a node you run yourself: the wallet then trusts it for some privacy-sensitive requests."
                        checked: App.settings.nodeTrusted
                        Layout.fillWidth: true
                    }
                }

                // ---- local ---------------------------------------------------------------------
                ColumnLayout {
                    visible: App.nodeModeFor(page.w.netType) === "local" || App.nodeModeFor(page.w.netType) === "hybrid"
                    spacing: 12
                    Layout.fillWidth: true
                    Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Rectangle {
                            width: 8; height: 8; radius: 4
                            color: DaemonManager.running ? (DaemonManager.synchronized ? Theme.green : Theme.amber)
                                 : DaemonManager.starting ? Theme.amber : Theme.textFaint
                        }
                        Mono {
                            text: DaemonManager.statusText + (DaemonManager.running && !DaemonManager.ownsProcess ? " (started outside the app)" : "")
                            color: Theme.text
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                        }
                        BdxButton {
                            compact: true
                            text: DaemonManager.running || DaemonManager.starting ? "Stop" : "Start"
                            variant: DaemonManager.running || DaemonManager.starting ? "danger" : "accent"
                            enabled: DaemonManager.ownsProcess || !DaemonManager.running
                            onClicked: {
                                if (DaemonManager.running || DaemonManager.starting) DaemonManager.stop()
                                else App.startLocalNode(page.w.netType)
                            }
                        }
                    }
                    Rectangle {
                        visible: DaemonManager.running && !DaemonManager.synchronized
                        Layout.fillWidth: true
                        implicitHeight: 3
                        color: Theme.border
                        Rectangle { height: parent.height; width: parent.width * DaemonManager.syncProgress; color: Theme.amber }
                    }
                    Mono {
                        visible: DaemonManager.lastError.length > 0
                        text: DaemonManager.lastError
                        color: Theme.red
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                    BdxTextField {
                        id: daemonPath
                        label: "beldexd program"
                        text: App.settings.daemonPath.length ? App.settings.daemonPath : DaemonManager.binaryPath
                        placeholderText: "path to beldexd"
                        monoSmall: true
                        error: !DaemonManager.binaryFound && text.length === 0 ? "beldexd not found — run scripts/build-beldex-core.sh" : ""
                    }
                    BdxTextField {
                        id: dataDir
                        label: "Blockchain folder"
                        text: App.settings.daemonDataDir
                        placeholderText: WalletManager.prettyPath(DaemonManager.defaultDataDir(page.w.netType))
                        monoSmall: true
                        help: page.w.netType === 0 ? "Mainnet needs about 45 GB (less when pruned) and several hours for the first sync."
                                                   : "Testnet is small; the first sync takes minutes to an hour."
                    }
                    BdxTextField {
                        id: peers
                        visible: page.w.netType === 1
                        label: "Testnet peers (host:port, comma separated)"
                        text: App.settings.testnetPeers
                        placeholderText: "1.2.3.4:29090"
                        monoSmall: true
                        help: "Used in addition to the built-in testnet seed nodes."
                    }
                    BdxSwitch {
                        id: prune
                        text: "Prune blockchain"
                        description: "Keeps about a third of the chain data. Your wallet works the same."
                        checked: App.settings.daemonPrune
                        Layout.fillWidth: true
                    }
                    Mono {
                        text: "Log: " + WalletManager.prettyPath(DaemonManager.logPath)
                        color: Theme.textFaint
                        font.pixelSize: 10
                        wrapMode: Text.WrapAnywhere
                        Layout.fillWidth: true
                    }
                }

                RowLayout {
                    Item { Layout.fillWidth: true }
                    BdxButton {
                        text: "Save & connect"
                        variant: "primary"
                        onClicked: {
                            const net = page.w.netType
                            if (App.nodeModeFor(net) !== "local") {
                                App.setNodeFor(net, nodeField.text.trim())
                                App.settings.nodeUser = nodeUser.text
                                Security.setNodePassword(nodePass.text)
                                App.settings.nodeTrusted = trusted.checked
                            }
                            if (App.nodeModeFor(net) === "local" || App.nodeModeFor(net) === "hybrid") {
                                App.settings.daemonPath = daemonPath.text.trim() === DaemonManager.binaryPath ? "" : daemonPath.text.trim()
                                App.settings.daemonDataDir = dataDir.text.trim()
                                App.settings.testnetPeers = peers.text.trim()
                                App.settings.daemonPrune = prune.checked
                            }
                            App.connectWallet()
                        }
                    }
                }
            }

            Panel {
                title: "Sign / verify message"
                Layout.fillWidth: true
                BdxTextArea { id: msg; label: "Message"; minHeight: 70 }
                RowLayout {
                    spacing: 10
                    BdxButton {
                        text: "Sign with this wallet"
                        variant: "accent"
                        enabled: msg.text.length > 0 && !page.w.watchOnly   // a view-only wallet has no key to sign with
                        onClicked: page.w.requestSignMessage(msg.text)
                    }
                    Item { Layout.fillWidth: true }
                }
                BdxTextField { id: signer; label: "Signer address"; monoSmall: true }
                BdxTextField { id: sig; label: "Signature"; monoSmall: true }
                RowLayout {
                    Item { Layout.fillWidth: true }
                    BdxButton {
                        text: "Verify"
                        enabled: msg.text.length > 0 && sig.text.length > 0 && signer.text.length > 0
                        onClicked: page.w.requestVerifyMessage(msg.text, signer.text, sig.text)
                    }
                }
            }
        }

        ColumnLayout {
            Layout.preferredWidth: page.wide ? 460 : -1
            Layout.fillWidth: !page.wide
            Layout.alignment: Qt.AlignTop
            spacing: 22

            Panel {
                title: "Wallet"
                Layout.fillWidth: true
                KeyValue { key: "Name"; keyWidth: 170; value: page.w.name }
                KeyValue { key: "Network"; keyWidth: 170; value: page.w.netName }
                KeyValue { key: "Restore height"; keyWidth: 170; value: App.fmtHeight(page.w.restoreHeight) }
                KeyValue { key: "Type"; keyWidth: 170; value: page.w.watchOnly ? "view-only" : "full (can spend)" }

                Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border }

                Flow {
                    Layout.fillWidth: true

                    Layout.preferredWidth: 1   // wraps to the width it gets instead of asking for one long row
                    spacing: 8
                    BdxButton {
                        text: "Switch network"
                        visible: WalletManager.showTestNetworks
                        onClicked: App.switchNetwork()
                    }
                    BdxButton {
                        text: "Show seed & keys"
                        variant: "accent"
                        onClicked: App.askPassword("Your seed gives full control of your funds. Make sure nobody can see your screen.",
                                                   pw => page.w.requestSecrets(pw))
                    }
                    BdxButton { text: "Change password"; onClicked: pwDialog.open() }
                    BdxButton { text: "Rescan…"; onClicked: rescanDialog.open() }
                    BdxButton { text: "Close wallet"; variant: "danger"; onClicked: WalletManager.closeWallet() }
                    BdxButton {
                        text: "Delete wallet…"
                        variant: "danger"
                        onClicked: { App.deletePath = page.w.path; WalletManager.closeWallet() }  // confirmed on the wallet list
                    }
                }

                ColumnLayout {
                    visible: page.secrets.seed !== undefined
                    spacing: 12
                    Layout.fillWidth: true
                    Mono {
                        visible: !page.secrets.seed
                        text: page.w.watchOnly ? "A view-only wallet has no seed and no secret spend key."
                                               : "This wallet was restored from its keys, so it has no seed. Keep both secret keys."
                        color: Theme.amber
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                    CopyField { visible: !!page.secrets.seed; label: "Mnemonic seed" + (page.secrets.seedLanguage ? " (" + page.secrets.seedLanguage + ")" : ""); value: page.secrets.seed || ""; secret: true; valueColor: Theme.amber }
                    CopyField { label: "Secret view key"; value: page.secrets.secretViewKey || ""; secret: true }
                    CopyField { label: "Public view key"; value: page.secrets.publicViewKey || "" }
                    CopyField { visible: !page.w.watchOnly; label: "Secret spend key"; value: page.secrets.secretSpendKey || ""; secret: true; valueColor: Theme.amber }
                    CopyField { label: "Public spend key"; value: page.secrets.publicSpendKey || "" }
                    BdxButton { text: "Hide secrets"; onClicked: page.hideSecrets() }
                }
            }

            Panel {
                title: "Security"
                Layout.fillWidth: true

                Caption { text: "Lock after inactivity" }
                ChipGroup {
                    current: Security.autoLockMinutes
                    model: [{ value: 1, label: "1 min" }, { value: 5, label: "5 min" }, { value: 15, label: "15 min" },
                            { value: 30, label: "30 min" }, { value: 0, label: "Never" }]
                    onPicked: v => Security.autoLockMinutes = v
                }
                Mono {
                    text: (Security.autoLockMinutes === 0 ? "Auto-lock is off. " : "")
                        + "The wallet also locks when your screen locks or the computer sleeps. It keeps syncing while locked."
                    color: Security.autoLockMinutes === 0 ? Theme.amber : Theme.textFaint
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                BdxSwitch {
                    text: "Approve every transaction"
                    description: "Sending, sweeping, staking, BNS and token actions ask for "
                        + (Security.biometricConfirm ? Security.biometricName.toLowerCase() + " or the wallet password" : "the wallet password")
                        + " before anything is broadcast. Turning this off takes the password."
                    checked: Security.txApproval
                    enabled: !Security.checking
                    Layout.fillWidth: true
                    onClicked: {
                        checked = Qt.binding(() => Security.txApproval)   // follows the real state
                        if (Security.txApproval)
                            App.askPassword("Enter the wallet password to stop asking before each transaction.",
                                            pw => Security.disableTxApproval(pw))
                        else
                            Security.enableTxApproval()
                    }
                }
                Mono {
                    visible: !Security.txApproval
                    text: "Transactions are sent without asking again. Anyone at this computer while the wallet is unlocked can spend."
                    color: Theme.amber
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                BdxSwitch {
                    visible: Security.biometricPresent
                    text: "Use " + Security.biometricName + " to unlock and approve"
                    description: "The lock screen and transaction approvals accept " + Security.biometricName.toLowerCase()
                        + " as well as the password. It starts by itself; the password always works too. Nothing is stored for this."
                    checked: Security.useBiometric
                    enabled: !Security.checking
                    Layout.fillWidth: true
                    onClicked: {
                        checked = Qt.binding(() => Security.useBiometric)
                        if (Security.useBiometric)
                            Security.setUseBiometric(false)
                        else
                            App.askPassword("Enter the wallet password to use " + Security.biometricName.toLowerCase() + " again.",
                                            pw => Security.setUseBiometric(true, pw))
                    }
                }
                BdxSwitch {
                    visible: Security.biometricAvailable
                    text: "Open this wallet with " + Security.biometricName
                    description: "From the wallet list, without typing the password. This keeps the password in the system keyring, "
                        + "handed out only after " + Security.biometricName.toLowerCase() + ". Changing the password turns this off "
                        + "until you turn it on again."
                    checked: page.quickOn
                    enabled: !Security.checking
                    Layout.fillWidth: true
                    onClicked: {
                        checked = Qt.binding(() => page.quickOn)   // the switch follows the real state
                        if (page.quickOn) Security.disableQuickUnlock(page.w.path)
                        else App.askPassword("Enter the wallet password to open this wallet with " + Security.biometricName.toLowerCase() + ".",
                                             pw => Security.enableQuickUnlock(page.w.path, pw))
                    }
                }
                Mono {
                    visible: Security.capabilitiesKnown && !Security.biometricPresent
                    text: Qt.platform.os === "linux"
                        ? "Fingerprint unlock and approval appear here when the computer has a fingerprint reader with a finger enrolled (fprintd)."
                        : "Unlock with Windows Hello or Touch ID isn't available in this build."
                    color: Theme.textFaint
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                RowLayout {
                    spacing: 8
                    BdxButton { text: "Lock now"; variant: "accent"; onClicked: Security.lock() }
                    Item { Layout.fillWidth: true }
                }
            }

            Panel {
                title: "Appearance"
                Layout.fillWidth: true
                ChipGroup {
                    current: App.settings.theme
                    model: [{ value: "dark", label: "Dark" }, { value: "light", label: "Light" }, { value: "system", label: "System" }]
                    onPicked: v => App.setTheme(v)
                }
                Mono {
                    text: "System follows your computer's light or dark setting."
                    color: Theme.textFaint
                    font.pixelSize: 11
                }
                BdxSwitch {
                    text: "Reduce motion"
                    description: "Changes happen at once instead of sliding and fading."
                    checked: App.settings.reduceMotion
                    Layout.fillWidth: true
                    onClicked: App.settings.reduceMotion = checked
                }
            }

            Panel {
                title: "About"
                Layout.fillWidth: true
                KeyValue { key: "Version"; keyWidth: 170; value: "beldex-gui " + WalletManager.version }
                KeyValue { key: "Wallet engine"; keyWidth: 170; value: WalletManager.engineName; valueColor: WalletManager.isDemo ? Theme.amber : Theme.text }
                KeyValue { key: "Log file"; keyWidth: 170; value: WalletManager.prettyPath(WalletManager.logPath); visible: WalletManager.logPath.length > 0; valueColor: Theme.textDim }
                KeyValue { key: "Toolkit"; keyWidth: 170; value: "Qt 6 / QML · native C++" }
                RowLayout {
                    spacing: 8
                    BdxButton { compact: true; text: "beldex.io"; onClicked: Qt.openUrlExternally("https://beldex.io") }
                    BdxButton { compact: true; text: "Explorer"; onClicked: Qt.openUrlExternally(App.explorerBase(page.w.netType)) }
                }
            }
        }
    }

    BdxDialog {
        id: rescanDialog
        objectName: "rescanDialog"
        title: "Rescan blockchain"
        dialogWidth: 520
        onOpened: { rescanHeight.text = String(page.w.restoreHeight); rescanDate.text = ""; rescanDate.error = "" }
        Mono {
            text: "Forgets what this wallet has scanned and scans again from the block below. Use it if your balance "
                + "looks wrong, or if a restored wallet skipped its history. Block 0 scans the whole chain (about an hour)."
            color: Theme.textDim
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        RowLayout {
            spacing: 12
            Layout.fillWidth: true
            BdxTextField {
                id: rescanHeight
                label: "Start at block"
                readonly property bool beyond: page.w.daemonHeight > 0 && Number(text || 0) > page.w.daemonHeight
                error: beyond ? "The chain has only " + App.fmtHeight(page.w.daemonHeight) + " blocks" : ""
                validator: IntValidator { bottom: 0 }
                Layout.fillWidth: true
            }
            BdxTextField {
                id: rescanDate
                label: "…or date (YYYY-MM-DD)"
                placeholderText: "2024-01-31"
                Layout.preferredWidth: 220
                visible: page.w.netType === 0   // dates can only be turned into blocks on mainnet
                field.onTextEdited: {
                    rescanDate.error = ""
                    if (!/^\d{4}-\d{2}-\d{2}$/.test(field.text)) return
                    const h = WalletManager.estimateHeightForDate(page.w.netType, field.text)
                    if (h >= 0) rescanHeight.text = String(h)
                    else rescanDate.error = "Enter a date in the past"
                }
            }
        }
        footer: [
            BdxButton { text: "From block 0"; onClicked: rescanHeight.text = "0" },
            Item { Layout.fillWidth: true },
            BdxButton { text: "Cancel"; onClicked: rescanDialog.close() },
            BdxButton {
                text: "Rescan"
                variant: "primary"
                enabled: rescanHeight.text.length > 0 && !rescanHeight.beyond && page.w.connected && !page.w.busy   // core drops a rescan it can't start
                onClicked: { page.w.rescanBlockchainFrom(Number(rescanHeight.text)); rescanDialog.close(); App.go("overview") }
            }
        ]
    }

    BdxDialog {
        id: pwDialog
        objectName: "pwDialog"
        title: "Change password"
        dialogWidth: 520
        onOpened: { oldPw.text = ""; newPass.clear(); oldPw.field.forceActiveFocus() }
        onClosed: { oldPw.text = ""; newPass.clear() }
        BdxTextField { id: oldPw; label: "Current password"; echoMode: TextInput.Password; onAccepted: newPass.focusFirst() }
        NewPasswordFields { id: newPass; label: "New password"; onAccepted: if (changeBtn.enabled) changeBtn.clicked() }
        footer: [
            Item { Layout.fillWidth: true },
            BdxButton { text: "Cancel"; onClicked: pwDialog.close() },
            BdxButton {
                id: changeBtn
                text: "Change"
                variant: "primary"
                enabled: oldPw.text.length > 0 && newPass.valid && newPass.password !== oldPw.text && !page.w.busy
                onClicked: {
                    page.pendingQuickPassword = page.quickOn ? newPass.password : ""
                    page.w.requestChangePassword(oldPw.text, newPass.password)
                }
            }
        ]
    }
    // Quick unlock keeps the password in the keyring: after a change, store the new one (then forget it here).
    property string pendingQuickPassword: ""

    onVisibleChanged: if (!visible) hideSecrets()

    // Results of the wallet calls above (they run off the UI thread).
    Connections {
        target: page.w
        function onSecretsReady(m) { if (page.visible) page.secrets = m }
        function onMessageSigned(s) { sig.text = s; signer.text = page.w.primaryAddress }
        function onMessageVerified(ok) {
            App.toast(ok ? "Signature is valid" : "Signature is NOT valid for this address", ok ? "ok" : "error")
        }
        function onPasswordChangeDone(ok) {
            if (ok) {
                pwDialog.close()
                if (page.pendingQuickPassword.length)
                    Security.enableQuickUnlock(page.w.path, page.pendingQuickPassword)
            }
            page.pendingQuickPassword = ""
        }
    }
}

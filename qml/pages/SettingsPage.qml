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
    Timer { interval: 60000; running: page.secretsShown; onTriggered: { page.hideSecrets(); App.toast(qsTr("Seed and keys hidden"), "info") } }
    Connections {
        target: Security
        function onLockedChanged() { if (Security.locked) page.hideSecrets() }
        function onQuickUnlockChanged(path, enabled, message) {
            page.quickRev++
            if (!page.visible) return
            if (message.length) App.toast(message, "error")
            else if (page.w && path === page.w.path) App.toast(enabled ? /*: %1 is the biometric method, e.g. fingerprint */ qsTr("This wallet now opens with %1").arg(App.biometricWord)
                                                                                     /*: %1 is the biometric method, e.g. fingerprint */
                                                                                     : qsTr("Opening with %1 is off").arg(App.biometricWord), "ok")
        }
    }

    title: qsTr("Settings")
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
                title: qsTr("Node")
                //: State of the node connection, shown small beside the title "Node"
                note: App.usingLocalNode ? (DaemonManager.starting ? qsTr("local node starting") : !DaemonManager.running ? qsTr("local node stopped")
                                            : DaemonManager.synchronized ? qsTr("local node") : qsTr("local node syncing"))
                    : App.nodeState === "probing" ? qsTr("finding a node…") : page.w.connected ? qsTr("connected") : App.connecting ? qsTr("connecting…") : qsTr("disconnected")
                Layout.fillWidth: true

                readonly property int net: page.w.netType
                readonly property string mode: App.nodeModeFor(net)

                Mono {
                    text: ({
                        "auto": qsTr("Auto: your node if you set one, otherwise a public node. Nothing runs on this computer."),
                        "remote": qsTr("Remote: only the node you set below."),
                        "local": qsTr("Local: runs beldexd on this computer and waits for it to sync. Best privacy; the first sync takes hours."),
                        "hybrid": qsTr("Local + remote: runs beldexd on this computer, uses a remote node while it syncs, then switches to it.")
                    })[App.nodeModeFor(page.w.netType)] || ""
                    color: Theme.textDim
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                ChipGroup {
                    current: App.nodeModeFor(page.w.netType)
                    //: Node mode: chosen automatically
                    model: [{ value: "auto", label: qsTr("Auto") }, { value: "remote", label: qsTr("Remote") },
                            { value: "local", label: qsTr("Local") }, { value: "hybrid", label: qsTr("Local + remote") }]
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
                        Caption { text: qsTr("Public remote nodes") }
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
                        //: %1 is a network name in lower case, e.g. testnet
                        text: qsTr("There is no public %1 node. Enter one you know, or use a local node.").arg(page.w.netName.toLowerCase())
                        color: Theme.amber
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                    BdxTextField {
                        id: nodeField
                        label: qsTr("Node address (host:port)")
                        text: App.nodeFor(page.w.netType)
                        placeholderText: page.w.netType === 1 ? "host:29091" : "host:19091"
                        help: qsTr("Use https://host:port for a node that serves TLS. Login and \"trusted\" are only sent to this node, never to a public fallback.")
                    }
                    RowLayout {
                        spacing: 12
                        Layout.fillWidth: true
                        BdxTextField { id: nodeUser; label: qsTr("RPC login (optional)"); text: App.settings.nodeUser; Layout.fillWidth: true }
                        BdxTextField {
                            id: nodePass
                            label: qsTr("RPC password")
                            text: Security.nodePassword
                            echoMode: TextInput.Password
                            help: !Security.capabilitiesKnown ? qsTr("Checking the system keyring…") : Security.nodePasswordPersistent ? qsTr("Kept in the system keyring, not in the settings file.")
                                                                  : qsTr("No system keyring found: kept only until the app closes.")
                            Layout.fillWidth: true
                        }
                    }
                    BdxSwitch {
                        id: trusted
                        text: qsTr("Trusted node")
                        description: qsTr("Only enable for a node you run yourself: the wallet then trusts it for some privacy-sensitive requests.")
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
                            text: DaemonManager.statusText + (DaemonManager.running && !DaemonManager.ownsProcess ? " " + qsTr("(started outside the app)") : "")
                            color: Theme.text
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                        }
                        BdxButton {
                            compact: true
                            //: Buttons: stop or start the local node
                            text: DaemonManager.running || DaemonManager.starting ? qsTr("Stop") : qsTr("Start")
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
                        label: qsTr("beldexd program")
                        text: App.settings.daemonPath.length ? App.settings.daemonPath : DaemonManager.binaryPath
                        placeholderText: qsTr("path to beldexd")
                        monoSmall: true
                        error: !DaemonManager.binaryFound && text.length === 0 ? qsTr("beldexd not found — run scripts/build-beldex-core.sh") : ""
                    }
                    BdxTextField {
                        id: dataDir
                        label: qsTr("Blockchain folder")
                        text: App.settings.daemonDataDir
                        placeholderText: WalletManager.prettyPath(DaemonManager.defaultDataDir(page.w.netType))
                        monoSmall: true
                        help: page.w.netType === 0 ? qsTr("Mainnet needs about 45 GB (less when pruned) and several hours for the first sync.")
                                                   : qsTr("Testnet is small; the first sync takes minutes to an hour.")
                    }
                    BdxTextField {
                        id: peers
                        visible: page.w.netType === 1
                        label: qsTr("Testnet peers (host:port, comma separated)")
                        text: App.settings.testnetPeers
                        placeholderText: "1.2.3.4:29090"
                        monoSmall: true
                        help: qsTr("Used in addition to the built-in testnet seed nodes.")
                    }
                    BdxSwitch {
                        id: prune
                        text: qsTr("Prune blockchain")
                        description: qsTr("Keeps about a third of the chain data. Your wallet works the same.")
                        checked: App.settings.daemonPrune
                        Layout.fillWidth: true
                    }
                    Mono {
                        //: %1 is the path of the log file
                        text: qsTr("Log: %1").arg(WalletManager.prettyPath(DaemonManager.logPath))
                        color: Theme.textFaint
                        font.pixelSize: 10
                        wrapMode: Text.WrapAnywhere
                        Layout.fillWidth: true
                    }
                }

                RowLayout {
                    Item { Layout.fillWidth: true }
                    BdxButton {
                        //: Button: save the node settings and connect to the node
                        text: qsTr("Save & connect")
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
                title: qsTr("Sign / verify message")
                Layout.fillWidth: true
                Mono { text: qsTr("For whole files: Tools › Sign files."); color: Theme.textFaint; font.pixelSize: 11 }
                BdxTextArea { id: msg; label: qsTr("Message"); minHeight: 70 }
                RowLayout {
                    spacing: 10
                    BdxButton {
                        text: qsTr("Sign with this wallet")
                        variant: "accent"
                        enabled: msg.text.length > 0 && !page.w.watchOnly   // a view-only wallet has no key to sign with
                        onClicked: page.w.requestSignMessage(msg.text)
                    }
                    Item { Layout.fillWidth: true }
                }
                BdxTextField { id: signer; label: qsTr("Signer address"); monoSmall: true }
                BdxTextField { id: sig; label: qsTr("Signature"); monoSmall: true }
                RowLayout {
                    Item { Layout.fillWidth: true }
                    BdxButton {
                        //: Button: check the signature
                        text: qsTr("Verify")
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
                title: qsTr("Wallet")
                Layout.fillWidth: true
                //: Name of the wallet
                KeyValue { key: qsTr("Name"); keyWidth: 170; value: page.w.name }
                KeyValue { key: qsTr("Network"); keyWidth: 170; value: page.w.netName }
                //: Block number the wallet was restored from
                KeyValue { key: qsTr("Restore height"); keyWidth: 170; value: App.fmtHeight(page.w.restoreHeight) }
                //: Kind of wallet: view-only or full
                KeyValue { key: qsTr("Type"); keyWidth: 170; value: page.w.watchOnly ? qsTr("view-only") : qsTr("full (can spend)") }
                BdxTextField {
                    id: descr
                    objectName: "walletDescription"
                    label: qsTr("Description")
                    placeholderText: qsTr("e.g. savings, shop, node rewards")
                    field.maximumLength: 200
                    readonly property string saved: page.w ? page.w.description : ""
                    onSavedChanged: text = saved   // also when another wallet is opened
                    Component.onCompleted: text = saved
                    onAccepted: page.w.description = text
                    trailing: BdxButton {
                        compact: true
                        //: Button: save the description
                        text: qsTr("Save")
                        enabled: descr.text.trim() !== page.w.description
                        onClicked: page.w.description = descr.text
                    }
                }

                Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border }

                Flow {
                    Layout.fillWidth: true

                    Layout.preferredWidth: 1   // wraps to the width it gets instead of asking for one long row
                    spacing: 8
                    BdxButton {
                        text: qsTr("Switch network")
                        visible: WalletManager.showTestNetworks
                        onClicked: App.switchNetwork()
                    }
                    BdxButton {
                        text: qsTr("Show seed & keys")
                        variant: "accent"
                        onClicked: App.askPassword(qsTr("Your seed gives full control of your funds. Make sure nobody can see your screen."),
                                                   pw => page.w.requestSecrets(pw))
                    }
                    BdxButton { text: qsTr("Change password"); onClicked: pwDialog.open() }
                    BdxButton { text: qsTr("Rescan…"); onClicked: rescanDialog.open() }
                    BdxButton { text: qsTr("Close wallet"); variant: "danger"; onClicked: WalletManager.closeWallet() }
                    BdxButton {
                        text: qsTr("Delete wallet…")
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
                        text: page.w.watchOnly ? qsTr("A view-only wallet has no seed and no secret spend key.")
                                               : qsTr("This wallet was restored from its keys, so it has no seed. Keep both secret keys.")
                        color: Theme.amber
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                    CopyField { visible: !!page.secrets.seed; label: page.secrets.seedLanguage ? /*: %1 is the language of the seed words */ qsTr("Mnemonic seed (%1)").arg(page.secrets.seedLanguage) : qsTr("Mnemonic seed"); value: page.secrets.seed || ""; secret: true; valueColor: Theme.amber }
                    CopyField { label: qsTr("Secret view key"); value: page.secrets.secretViewKey || ""; secret: true }
                    CopyField { label: qsTr("Public view key"); value: page.secrets.publicViewKey || "" }
                    CopyField { visible: !page.w.watchOnly; label: qsTr("Secret spend key"); value: page.secrets.secretSpendKey || ""; secret: true; valueColor: Theme.amber }
                    CopyField { label: qsTr("Public spend key"); value: page.secrets.publicSpendKey || "" }
                    BdxButton { text: qsTr("Hide secrets"); onClicked: page.hideSecrets() }
                }
            }

            Panel {
                title: qsTr("Security")
                Layout.fillWidth: true

                Caption { text: qsTr("Lock after inactivity") }
                ChipGroup {
                    current: Security.autoLockMinutes
                    model: [{ value: 1, label: /*: %1 is a number of minutes */ qsTr("%1 min").arg(1) }, { value: 5, label: qsTr("%1 min").arg(5) }, { value: 15, label: qsTr("%1 min").arg(15) },
                            { value: 30, label: qsTr("%1 min").arg(30) }, { value: 0, label: /*: Lock after inactivity: never */ qsTr("Never") }]
                    onPicked: v => Security.autoLockMinutes = v
                }
                Mono {
                    text: (Security.autoLockMinutes === 0 ? qsTr("Auto-lock is off.") + " " : "")
                        + qsTr("The wallet also locks when your screen locks or the computer sleeps. It keeps syncing while locked.")
                    color: Security.autoLockMinutes === 0 ? Theme.amber : Theme.textFaint
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                BdxSwitch {
                    text: qsTr("Approve every transaction")
                    description: Security.biometricConfirm
                        /*: %1 is the biometric method, e.g. fingerprint */
                        ? qsTr("Sending, sweeping, staking, BNS and token actions ask for %1 or the wallet password before anything is broadcast. Turning this off takes the password.").arg(App.biometricWord)
                        : qsTr("Sending, sweeping, staking, BNS and token actions ask for the wallet password before anything is broadcast. Turning this off takes the password.")
                    checked: Security.txApproval
                    enabled: !Security.checking
                    Layout.fillWidth: true
                    onClicked: {
                        checked = Qt.binding(() => Security.txApproval)   // follows the real state
                        if (Security.txApproval)
                            App.askPassword(qsTr("Enter the wallet password to stop asking before each transaction."),
                                            pw => Security.disableTxApproval(pw))
                        else
                            Security.enableTxApproval()
                    }
                }
                Mono {
                    visible: !Security.txApproval
                    text: qsTr("Transactions are sent without asking again. Anyone at this computer while the wallet is unlocked can spend.")
                    color: Theme.amber
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                BdxSwitch {
                    visible: Security.biometricPresent
                    //: %1 is the biometric method, e.g. Fingerprint
                    text: qsTr("Use %1 to unlock and approve").arg(App.biometricLabel)
                    //: %1 is the biometric method, e.g. fingerprint
                    description: qsTr("The lock screen and transaction approvals accept %1 as well as the password. It starts by itself; the password always works too. Nothing is stored for this.").arg(App.biometricWord)
                    checked: Security.useBiometric
                    enabled: !Security.checking
                    Layout.fillWidth: true
                    onClicked: {
                        checked = Qt.binding(() => Security.useBiometric)
                        if (Security.useBiometric)
                            Security.setUseBiometric(false)
                        else
                            //: %1 is the biometric method, e.g. fingerprint
                            App.askPassword(qsTr("Enter the wallet password to use %1 again.").arg(App.biometricWord),
                                            pw => Security.setUseBiometric(true, pw))
                    }
                }
                BdxSwitch {
                    visible: Security.biometricAvailable
                    //: %1 is the biometric method, e.g. Fingerprint
                    text: qsTr("Open this wallet with %1").arg(App.biometricLabel)
                    //: %1 is the biometric method, e.g. fingerprint
                    description: qsTr("From the wallet list, without typing the password. This keeps the password in the system keyring, handed out only after %1. Changing the password turns this off until you turn it on again.").arg(App.biometricWord)
                    checked: page.quickOn
                    enabled: !Security.checking
                    Layout.fillWidth: true
                    onClicked: {
                        checked = Qt.binding(() => page.quickOn)   // the switch follows the real state
                        if (page.quickOn) Security.disableQuickUnlock(page.w.path)
                        //: %1 is the biometric method, e.g. fingerprint
                        else App.askPassword(qsTr("Enter the wallet password to open this wallet with %1.").arg(App.biometricWord),
                                             pw => Security.enableQuickUnlock(page.w.path, pw))
                    }
                }
                Mono {
                    visible: Security.capabilitiesKnown && !Security.biometricPresent
                    text: Qt.platform.os === "linux"
                        ? qsTr("Fingerprint unlock and approval appear here when the computer has a fingerprint reader with a finger enrolled (fprintd).")
                        : qsTr("Unlock with Windows Hello or Touch ID isn't available in this build.")
                    color: Theme.textFaint
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                RowLayout {
                    spacing: 8
                    BdxButton { text: qsTr("Lock now"); variant: "accent"; onClicked: Security.lock() }
                    Item { Layout.fillWidth: true }
                }
            }

            Panel {
                title: qsTr("Appearance")
                Layout.fillWidth: true
                Caption { text: qsTr("Language") }
                ChipGroup {
                    objectName: "languageChips"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    current: Language.setting
                    model: [{ value: "system", label: qsTr("System", "language") }].concat(Language.available)
                    onPicked: v => Language.setting = v
                }
                Mono {
                    text: qsTr("The seed words and technical details stay in English.")
                    color: Theme.textFaint
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                Caption { text: qsTr("Colours") }
                ChipGroup {
                    current: App.settings.theme
                    //: Colour theme
                    model: [{ value: "dark", label: qsTr("Dark") }, { value: "light", label: qsTr("Light") }, { value: "system", label: qsTr("System") }]
                    onPicked: v => App.setTheme(v)
                }
                Mono {
                    text: qsTr("System follows your computer's light or dark setting.")
                    color: Theme.textFaint
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                BdxSwitch {
                    text: qsTr("Reduce motion")
                    description: qsTr("Changes happen at once instead of sliding and fading.")
                    checked: App.settings.reduceMotion
                    Layout.fillWidth: true
                    onClicked: App.settings.reduceMotion = checked
                }
            }

            Panel {
                title: qsTr("About")
                Layout.fillWidth: true
                KeyValue { key: qsTr("Version"); keyWidth: 170; value: "beldex-gui " + WalletManager.version }
                KeyValue { key: qsTr("Wallet engine"); keyWidth: 170; value: WalletManager.engineName; valueColor: WalletManager.isDemo ? Theme.amber : Theme.text }
                KeyValue { key: qsTr("Log file"); keyWidth: 170; value: WalletManager.prettyPath(WalletManager.logPath); visible: WalletManager.logPath.length > 0; valueColor: Theme.textDim }
                KeyValue { key: qsTr("Toolkit"); keyWidth: 170; value: "Qt 6 / QML · " + qsTr("native C++") }
                RowLayout {
                    spacing: 8
                    BdxButton { compact: true; text: "beldex.io"; onClicked: Qt.openUrlExternally("https://beldex.io") }
                    BdxButton { compact: true; text: /*: Button: open the block explorer website */ qsTr("Explorer"); onClicked: Qt.openUrlExternally(App.explorerBase(page.w.netType)) }
                }
            }
        }
    }

    BdxDialog {
        id: rescanDialog
        objectName: "rescanDialog"
        title: qsTr("Rescan blockchain")
        dialogWidth: 520
        onOpened: { rescanHeight.text = String(page.w.restoreHeight); rescanDate.text = ""; rescanDate.error = "" }
        Mono {
            text: qsTr("Forgets what this wallet has scanned and scans again from the block below. Use it if your balance looks wrong, or if a restored wallet skipped its history. Block 0 scans the whole chain (about an hour).")
            color: Theme.textDim
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        RowLayout {
            spacing: 12
            Layout.fillWidth: true
            BdxTextField {
                id: rescanHeight
                label: qsTr("Start at block")
                readonly property bool beyond: page.w.daemonHeight > 0 && Number(text || 0) > page.w.daemonHeight
                //: %1 is a block count, already formatted
                error: beyond ? qsTr("The chain has only %1 blocks").arg(App.fmtHeight(page.w.daemonHeight)) : ""
                validator: IntValidator { bottom: 0 }
                Layout.fillWidth: true
            }
            BdxTextField {
                id: rescanDate
                //: Follows the field "Start at block"; keep the YYYY-MM-DD order of the date
                label: qsTr("…or date (YYYY-MM-DD)")
                placeholderText: "2024-01-31"
                Layout.preferredWidth: 220
                visible: page.w.netType === 0   // dates can only be turned into blocks on mainnet
                field.onTextEdited: {
                    rescanDate.error = ""
                    if (!/^\d{4}-\d{2}-\d{2}$/.test(field.text)) return
                    const h = WalletManager.estimateHeightForDate(page.w.netType, field.text)
                    if (h >= 0) rescanHeight.text = String(h)
                    else rescanDate.error = qsTr("Enter a date in the past")
                }
            }
        }
        footer: [
            BdxButton { text: qsTr("From block 0"); onClicked: rescanHeight.text = "0" },
            Item { Layout.fillWidth: true },
            BdxButton { text: qsTr("Cancel"); onClicked: rescanDialog.close() },
            BdxButton {
                //: Button: start the rescan
                text: qsTr("Rescan")
                variant: "primary"
                enabled: rescanHeight.text.length > 0 && !rescanHeight.beyond && page.w.connected && !page.w.busy   // core drops a rescan it can't start
                onClicked: { page.w.rescanBlockchainFrom(Number(rescanHeight.text)); rescanDialog.close(); App.go("overview") }
            }
        ]
    }

    BdxDialog {
        id: pwDialog
        objectName: "pwDialog"
        title: qsTr("Change password")
        dialogWidth: 520
        onOpened: { oldPw.text = ""; newPass.clear(); oldPw.field.forceActiveFocus() }
        onClosed: { oldPw.text = ""; newPass.clear() }
        BdxTextField { id: oldPw; label: qsTr("Current password"); echoMode: TextInput.Password; onAccepted: newPass.focusFirst() }
        NewPasswordFields { id: newPass; label: qsTr("New password"); repeatLabel: qsTr("Repeat new password"); onAccepted: if (changeBtn.enabled) changeBtn.clicked() }
        footer: [
            Item { Layout.fillWidth: true },
            BdxButton { text: qsTr("Cancel"); onClicked: pwDialog.close() },
            BdxButton {
                id: changeBtn
                //: Button: change the password
                text: qsTr("Change")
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
            App.toast(ok ? qsTr("Signature is valid") : qsTr("Signature is NOT valid for this address"), ok ? "ok" : "error")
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

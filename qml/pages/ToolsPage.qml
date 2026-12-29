import QtQuick
import QtQuick.Dialogs
import QtQuick.Layouts
import BeldexGui

// What the command line wallet can do beyond everyday use: payment proofs, key images and offline signing, single coins,
// and a few lookups. Every action goes through Wallet.runTool(op, args) and answers with toolDone(op, result).
BdxPage {
    id: page
    wideAt: 1060   // two columns need this much room
    readonly property var w: WalletManager.wallet
    property string section: "proofs"
    property var results: ({})      // op -> last result
    readonly property bool online: w !== null && w.connected && w.synchronized && App.nodeReady && !w.busy
    readonly property string idHelp: qsTr("64 characters, from the transaction's details")

    title: qsTr("Tools")
    subtitle: qsTr("Payment proofs, key images, offline signing, single coins and signed files.")

    function result(op) { return results[op] || ({}) }
    function set(op, r) { const all = Object.assign({}, results); all[op] = r; results = all }
    function run(op, args) { set(op, ({})); w.runTool(op, args) }
    // For what proves, signs, sends or reveals something: the wallet password first, like the command line wallet.
    function runLocked(op, args, why) { App.askPassword(why, pw => run(op, Object.assign({ password: pw }, args))) }
    function pickFile(title, save, name, then) {
        fileDialog.title = title
        fileDialog.fileMode = save ? FileDialog.SaveFile : FileDialog.OpenFile
        if (save) fileDialog.currentFile = "file:///" + name
        fileDialog.then = then
        fileDialog.open()
    }
    function fileName(url) {
        const n = url.substring(url.lastIndexOf("/") + 1)
        try { return decodeURIComponent(n) } catch (e) { return n }   // a name that isn't UTF-8
    }
    // Also when the same file is chosen again: it may have changed. A choice made while one is being read is dropped.
    function chooseSign(f) { if (w.busy) return; set("signFile", ({})); signPath = f }
    function chooseCheck(f) { if (w.busy) return; set("verifyFile", ({})); checkPath = f }
    onWChanged: { results = ({}); signPath = ""; checkPath = "" }
    property string signPath: ""    // the file to sign and the one to check, as chosen
    property string checkPath: ""
    onSignPathChanged: set("signFile", ({}))
    onCheckPathChanged: set("verifyFile", ({}))
    function loadCoins() { if (w && !w.busy) run("coins", {}) }
    onSectionChanged: { set("encryptedSeed", ({})); if (section === "coins") loadCoins() }
    onVisibleChanged: if (!visible) set("encryptedSeed", ({}))
    // The encrypted seed gets what Settings gives the seed: off screenshots, and gone after a minute.
    readonly property bool seedShown: !!result("encryptedSeed").seed
    onSeedShownChanged: Security.setScreenCaptureBlocked(seedShown)
    Timer { interval: 60000; running: page.seedShown; onTriggered: page.set("encryptedSeed", ({})) }

    FileDialog { id: fileDialog; property var then: null; onAccepted: if (then) then(selectedFile.toString()) }

    Connections {
        target: page.w
        function onToolDone(op, r) {
            // Not kept if it arrives behind the lock screen or after leaving: secrets don't wait on a page nobody looks at.
            const secret = op === "encryptedSeed"
            // Never shown next to another file than the one that was read.
            const otherFile = (op === "signFile" && r.file !== page.signPath) || (op === "verifyFile" && r.file !== page.checkPath)
            if (!Security.locked && !otherFile && !(secret && (!page.visible || page.section !== "more"))) page.set(op, r)
            if (r.error) { App.toast(r.error, "error"); return }
            const said = { exportKeyImages: qsTr("Key images saved"), exportOutputs: qsTr("Outputs saved"), importOutputs: qsTr("Outputs imported"),
                           rescanSpent: qsTr("Spent coins checked again"), createViewOnly: qsTr("View-only wallet saved"), signUnsigned: qsTr("Signed. Submit the file with the online wallet"),
                           submitSigned: qsTr("Transaction sent"), setTxKey: qsTr("Transaction key saved") }[op]
            if (said) App.toast(said, "ok")
            if (op === "freeze" || op === "submitSigned") page.loadCoins()
        }
        function onTransactionCommitted(success) { if (success) { burnAmount.text = ""; burnTx.text = "" } if (success && page.section === "coins") page.loadCoins() }
    }
    Connections { target: Security; function onLockedChanged() { if (Security.locked) page.results = ({}) } }

    // A result line that says yes or no in words as well as in colour.
    component Verdict: Mono {
        property var r: ({})
        property string good: qsTr("Valid")
        property string bad: qsTr("NOT valid")
        visible: r.good !== undefined
        text: r.good ? "✓ " + good : "✗ " + bad
        color: r.good ? Theme.green : Theme.red
        font.bold: true
        wrapMode: Text.WordWrap
        Layout.fillWidth: true
    }
    component Hint: Mono { color: Theme.textFaint; font.pixelSize: 11; wrapMode: Text.WordWrap; Layout.fillWidth: true }
    component FileRow: RowLayout {
        id: fileRow
        property string path: ""
        property string title: ""
        signal chosen(string file)
        spacing: 12
        Layout.fillWidth: true
        BdxButton { text: qsTr("Choose file…"); enabled: !page.w.busy; onClicked: page.pickFile(fileRow.title, false, "", f => fileRow.chosen(f)) }
        Mono {
            text: fileRow.path.length > 0 ? page.fileName(fileRow.path) : qsTr("No file chosen")
            color: fileRow.path.length > 0 ? Theme.text : Theme.textFaint
            elide: Text.ElideMiddle
            Layout.fillWidth: true
        }
    }
    component Go: BdxButton { variant: "accent"; Layout.alignment: Qt.AlignRight }

    ChipGroup {
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        current: page.section
        model: [{ value: "proofs", label: qsTr("Proofs") }, { value: "offline", label: qsTr("Key images & offline") }, { value: "coins", label: qsTr("Coins") }, { value: "files", label: qsTr("Sign files") }, { value: "more", label: /*: tab: further tools */ qsTr("More") }]
        onPicked: v => page.section = v
    }

    // ============================================================== proofs
    GridLayout {
        visible: page.section === "proofs"
        Layout.fillWidth: true
        columns: page.wide ? 2 : 1
        columnSpacing: 22
        rowSpacing: 22

        Panel {
            title: qsTr("Create a proof")
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignTop
            property string kind: "txProof"
            id: make
            ChipGroup {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                current: make.kind
                //: kind of proof: a payment went to an address
                model: [{ value: "txProof", label: qsTr("I paid") }, { value: "spendProof", label: /*: kind of proof: this wallet made the transaction */ qsTr("I sent this") }, { value: "reserveProof", label: /*: kind of proof: this wallet holds at least some amount */ qsTr("I own") }]
                onPicked: v => { make.kind = v; page.set(v, ({})) }
            }
            Hint {
                text: ({ txProof: qsTr("Proves that a payment went to an address, for the sender or the receiver."),
                         spendProof: qsTr("Proves that this wallet made the transaction, without saying whom it paid."),
                         reserveProof: qsTr("Proves that this account holds at least the amount below. Whoever gets it can see when those coins are spent.") })[make.kind]
            }
            BdxTextField { id: mTx; enabled: !page.w.busy; onTextChanged: page.set(make.kind, ({})); visible: make.kind !== "reserveProof"; label: qsTr("Transaction ID"); monoSmall: true; help: page.idHelp }
            BdxTextField { id: mAddr; enabled: !page.w.busy; onTextChanged: page.set(make.kind, ({})); visible: make.kind === "txProof"; label: qsTr("Address that was paid"); monoSmall: true }
            BdxTextField {
                id: mAmount
                enabled: !page.w.busy
                onTextChanged: page.set(make.kind, ({}))
                visible: make.kind === "reserveProof"
                label: qsTr("Amount (empty = everything in the wallet)")
                suffix: "BDX"
                validator: RegularExpressionValidator { regularExpression: /^\d{0,10}(\.\d{0,9})?$/ }
            }
            BdxTextField { id: mMsg; enabled: !page.w.busy; onTextChanged: page.set(make.kind, ({})); label: qsTr("Message (optional)"); help: qsTr("Usually a text chosen by the person who asked. They need the same text to check.") }
            Go {
                text: page.w.busy ? page.w.busyText : qsTr("Create proof")
                enabled: !page.w.busy && page.w.connected && (make.kind === "reserveProof" || mTx.text.trim().length === 64)
                         && (make.kind !== "txProof" || mAddr.text.trim().length > 0)
                onClicked: {
                    const a = { txid: mTx.text, address: mAddr.text, message: mMsg.text, amount: mAmount.text, account: page.w.accountIndex }
                    if (make.kind === "txProof") page.run("txProof", a)
                    else page.runLocked(make.kind, a, qsTr("This proof is signed with your spend key."))
                }
            }
            CopyField { label: qsTr("Proof"); value: page.result(make.kind).proof || ""; visible: value.length > 0 }
        }

        Panel {
            id: verify
            title: qsTr("Check a proof")
            property string kind: "checkTxProof"
            readonly property var r: page.result(kind)
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignTop
            ChipGroup {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                current: verify.kind
                //: what to check: a payment to an address
                model: [{ value: "checkTxProof", label: qsTr("Payment") }, { value: "checkTxKey", label: qsTr("Transaction key") },
                        //: what to check: who made a transaction
                        { value: "checkSpendProof", label: qsTr("Sender") }, { value: "checkReserveProof", label: /*: what to check: how much a wallet holds */ qsTr("Balance") }]
                onPicked: v => { verify.kind = v; page.set(v, ({})) }
            }
            BdxTextField { id: cTx; enabled: !page.w.busy; onTextChanged: page.set(verify.kind, ({})); visible: verify.kind !== "checkReserveProof"; label: qsTr("Transaction ID"); monoSmall: true; help: page.idHelp }
            BdxTextField { id: cAddr; enabled: !page.w.busy; onTextChanged: page.set(verify.kind, ({})); visible: verify.kind !== "checkSpendProof"; label: verify.kind === "checkReserveProof" ? qsTr("Main address of the owner") : qsTr("Address that was paid"); monoSmall: true }
            BdxTextField { id: cKey; enabled: !page.w.busy; onTextChanged: page.set(verify.kind, ({})); visible: verify.kind === "checkTxKey"; label: qsTr("Transaction key"); monoSmall: true }
            BdxTextArea { id: cProof; enabled: !page.w.busy; onTextChanged: page.set(verify.kind, ({})); visible: verify.kind !== "checkTxKey"; label: qsTr("Proof"); minHeight: 70 }
            BdxTextField { id: cMsg; enabled: !page.w.busy; onTextChanged: page.set(verify.kind, ({})); visible: verify.kind !== "checkTxKey"; label: qsTr("Message (as given when it was made)") }
            Go {
                //: button: check the proof or signature
                text: page.w.busy ? page.w.busyText : qsTr("Check")
                enabled: !page.w.busy && page.w.connected
                onClicked: page.run(verify.kind, { txid: cTx.text, address: cAddr.text, key: cKey.text, proof: cProof.text, message: cMsg.text })
            }
            Verdict {
                r: verify.r
                good: verify.kind === "checkSpendProof" ? qsTr("Valid: the signer made this transaction") : verify.kind === "checkReserveProof" ? qsTr("Valid") : qsTr("Paid to this address")
                bad: verify.r.tokens ? qsTr("No BDX, but privacy tokens went to this address")
                     : verify.kind === "checkTxKey" || verify.r.signed ? qsTr("No BDX in this transaction went to this address") : qsTr("NOT valid")
            }
            KeyValue { key: qsTr("Received"); keyWidth: 130; visible: !!verify.r.good && verify.r.received !== undefined && verify.kind !== "checkReserveProof"; value: (verify.r.received || "") + " BDX" }
            KeyValue { key: qsTr("Confirmations"); keyWidth: 130; visible: !!verify.r.good && verify.r.confirmations !== undefined; value: verify.r.inPool ? qsTr("not in a block yet") : App.fmtHeight(verify.r.confirmations || 0) }
            KeyValue { key: qsTr("Total proven"); keyWidth: 130; visible: !!verify.r.good && verify.kind === "checkReserveProof"; value: (verify.r.total || "") + " BDX" }
            //: amount spent after the proof was made
            KeyValue { key: qsTr("Spent since"); keyWidth: 130; visible: !!verify.r.good && verify.kind === "checkReserveProof"; value: (verify.r.spent || "") + " BDX"; valueColor: Theme.amber }
        }
    }

    // ============================================================== key images & offline
    GridLayout {
        visible: page.section === "offline"
        Layout.fillWidth: true
        columns: page.wide ? 2 : 1
        columnSpacing: 22
        rowSpacing: 22

        Panel {
            title: qsTr("Key images")
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignTop
            Hint { text: qsTr("A view-only wallet sees what you receive, but not what you spend. Import the key images of the full wallet and its balance is right.") }
            Flow {   // wraps where the words are longer
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                spacing: 10
                BdxButton {
                    //: button: save to a file
                    text: qsTr("Export…")
                    enabled: !page.w.busy && !page.w.watchOnly
                    onClicked: page.pickFile(qsTr("Save key images"), true, page.w.name + "-key-images", f =>
                        page.runLocked("exportKeyImages", { file: f }, qsTr("Key images show which of your coins are spent. Give them only to your own view-only wallet.")))
                }
                BdxButton {
                    //: button: read from a file
                    text: qsTr("Import…")
                    enabled: page.online
                    onClicked: page.pickFile(qsTr("Open key images"), false, "", f => page.run("importKeyImages", { file: f }))
                }
                BdxButton { text: qsTr("Check spent coins"); enabled: page.online; onClicked: page.run("rescanSpent", {}) }
            }
            Hint { text: qsTr("Importing and checking spent coins tell the node which coins are yours, so they need a node marked as trusted: your own local node, or \"Trusted node\" in Settings.") }
            Mono {
                visible: !!page.result("importKeyImages").ok
                //: %1 is a block number, %2 and %3 are amounts
                text: qsTr("Imported up to block %1: %2 BDX unspent, %3 BDX spent.").arg(App.fmtHeight(page.result("importKeyImages").height || 0))
                      .arg(App.money(page.result("importKeyImages").unspent || "")).arg(App.money(page.result("importKeyImages").spent || ""))
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
        }

        Panel {
            id: offline
            title: qsTr("Offline signing")
            readonly property var tx: page.result("loadUnsigned")
            property string file: ""
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignTop
            Hint { text: qsTr("Keep the spend key on a computer that is never online: the view-only wallet prepares a payment (Send), the offline wallet signs the file here, and the view-only wallet submits it.") }
            Flow {   // wraps where the words are longer
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                spacing: 10
                BdxButton {
                    //: button: open the file of an unsigned transaction
                    text: qsTr("Open unsigned…")
                    enabled: !page.w.busy && !page.w.watchOnly
                    onClicked: page.pickFile(qsTr("Open an unsigned transaction"), false, "", f => { offline.file = f; page.run("loadUnsigned", { file: f }) })
                }
                BdxButton {
                    //: button: send a signed transaction from a file
                    text: qsTr("Submit signed…")
                    enabled: page.online
                    onClicked: page.pickFile(qsTr("Open a signed transaction"), false, "", f =>
                        page.runLocked("submitSigned", { file: f }, qsTr("This sends the signed transaction. It can't be undone.")))
                }
            }
            ColumnLayout {
                visible: !!offline.tx.ok
                spacing: 8
                Layout.fillWidth: true
                KeyValue { key: qsTr("Amount"); keyWidth: 130; value: (offline.tx.amount || "") + " BDX" }
                KeyValue { key: qsTr("Network fee"); keyWidth: 130; value: (offline.tx.fee || "") + " BDX" }
                Repeater {
                    model: offline.tx.to || []
                    delegate: KeyValue { required property var modelData; key: /*: label before an amount and the address that gets it */ qsTr("Pays"); keyWidth: 130; value: /*: %1 is an amount, %2 an address */ qsTr("%1 BDX to %2").arg(modelData.amount).arg(modelData.address); valueColor: Theme.green }
                }
                Mono { visible: (offline.tx.to || []).length === 0; text: qsTr("Everything goes back to this wallet."); color: Theme.textDim }
                Go {
                    text: qsTr("Sign and save…")
                    variant: "primary"
                    enabled: !page.w.busy
                    onClicked: page.pickFile(qsTr("Save the signed transaction"), true, "signed_beldex_tx", out =>
                        page.runLocked("signUnsigned", { file: offline.file, out: out, hash: offline.tx.hash }, qsTr("Check every amount and address first. Signing allows these payments.")))
                }
            }
        }

        Panel {
            //: transaction outputs of the wallet, exchanged as a file
            title: qsTr("Outputs")
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignTop
            Hint { text: qsTr("An offline wallet has never seen the blockchain. Export the outputs from the view-only wallet and import them there, so it knows which coins it can sign for.") }
            Flow {   // wraps where the words are longer
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                spacing: 10
                //: button: save to a file
                BdxButton { text: qsTr("Export…"); enabled: !page.w.busy; onClicked: page.pickFile(qsTr("Save outputs"), true, page.w.name + "-outputs", f => page.run("exportOutputs", { file: f })) }
                //: button: read from a file
                BdxButton { text: qsTr("Import…"); enabled: !page.w.busy && !page.w.watchOnly; onClicked: page.pickFile(qsTr("Open outputs"), false, "", f => page.run("importOutputs", { file: f })) }
            }
        }

        Panel {
            title: qsTr("View-only copy")
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignTop
            Hint { text: qsTr("A second wallet file that can watch this wallet but never spend. Anyone who has it sees every payment you receive.") }
            NewPasswordFields { id: viewPw; label: qsTr("Password for the copy"); repeatLabel: qsTr("Repeat password for the copy") }
            Go {
                //: button: make a view-only copy of the wallet
                text: qsTr("Create…")
                enabled: !page.w.busy && !page.w.watchOnly && viewPw.valid
                onClicked: page.pickFile(qsTr("Save the view-only wallet"), true, page.w.name + "-view-only", f => {
                    const np = viewPw.password
                    page.runLocked("createViewOnly", { file: f, newPassword: np }, qsTr("The copy contains your private view key."))
                    viewPw.clear()
                })
            }
        }
    }

    // ============================================================== coins
    ColumnLayout {
        visible: page.section === "coins"
        spacing: 22
        Layout.fillWidth: true

        Panel {
            id: coinPanel
            readonly property real actionWidth: Math.max(190, Math.max(freezeSize.implicitWidth, thawSize.implicitWidth) + sendSize.implicitWidth + 6)
            BdxButton { id: freezeSize; visible: false; compact: true; text: qsTr("Freeze") }
            BdxButton { id: thawSize; visible: false; compact: true; text: qsTr("Unfreeze") }
            BdxButton { id: sendSize; visible: false; compact: true; text: qsTr("Send") }
            title: qsTr("Unspent coins")
            readonly property var list: page.result("coins").coins || []
            property int shown: 50
            note: page.result("coins").ok ? qsTr("%n coin(s)", "", list.length) : "—"
            headerExtra: BdxButton { compact: true; text: qsTr("Refresh"); enabled: !page.w.busy; onClicked: page.loadCoins() }
            contentPadding: 0
            spacing: 0
            Layout.fillWidth: true

            TableHeader { cols: [[qsTr("Amount"), -1], [/*: table column: block number */ qsTr("Block"), 110], [qsTr("Address"), 100], [/*: table column: frozen, ready or locked */ qsTr("State"), 90], ["", coinPanel.actionWidth]] }
            Repeater {
                model: coinPanel.list.slice(0, coinPanel.shown)
                delegate: TableRow {
                    id: coin
                    required property var modelData
                    Mono { text: App.money(coin.modelData.amount) + " " + coin.modelData.unit; font.bold: true; elide: Text.ElideRight; Layout.fillWidth: true }
                    //: shown instead of a block number: not in a block yet
                    Mono { text: coin.modelData.height > 0 ? App.fmtHeight(coin.modelData.height) : qsTr("mempool"); color: Theme.textDim; Layout.preferredWidth: 110 }
                    Mono { text: "#" + coin.modelData.account + " / " + coin.modelData.index; color: Theme.textDim; Layout.preferredWidth: 100 }
                    Mono {
                        //: state of a coin: set aside by the user, never spent
                        text: coin.modelData.frozen ? qsTr("frozen") : coin.modelData.unlocked ? /*: state of a coin: can be spent */ qsTr("ready") : /*: state of a coin: can't be spent yet */ qsTr("locked")
                        color: coin.modelData.frozen ? Theme.blue : coin.modelData.unlocked ? Theme.green : Theme.amber
                        Layout.preferredWidth: 90
                    }
                    RowLayout {
                        Layout.preferredWidth: coinPanel.actionWidth
                        Layout.fillWidth: false   // nested layouts fill by default, which shifts the columns
                        spacing: 6
                        Item { Layout.fillWidth: true }
                        BdxButton {
                            compact: true
                            //: button: allow payments to use this coin again
                            text: coin.modelData.frozen ? qsTr("Unfreeze") : /*: button: never use this coin for payments */ qsTr("Freeze")
                            enabled: !page.w.busy && coin.modelData.keyImage.length > 0
                            onClicked: page.run("freeze", { keyImage: coin.modelData.keyImage, on: !coin.modelData.frozen })
                        }
                        BdxButton {
                            compact: true
                            //: button: send this one coin
                            text: qsTr("Send")
                            variant: "accent"
                            visible: coin.modelData.tokenId.length === 0   // tokens: Tokens › Sweep
                            enabled: page.online && coin.modelData.unlocked && !coin.modelData.frozen && coin.modelData.keyImage.length > 0 && coinTo.error.length === 0
                            onClicked: page.w.toolTransaction("sweepCoin", { keyImage: coin.modelData.keyImage, address: coinTo.text }, false)
                        }
                    }
                }
            }
            RowLayout {
                visible: coinPanel.list.length > coinPanel.shown
                Layout.margins: Theme.pad
                BdxButton { compact: true; text: qsTr("Show more"); onClicked: coinPanel.shown += 200 }
            }
            Mono {
                visible: coinPanel.list.length === 0
                text: page.w.busy ? qsTr("Reading the coins…") : page.result("coins").ok ? (page.w.synchronized ? qsTr("No unspent coins.") : qsTr("Coins appear as the wallet syncs.")) : qsTr("Press Refresh to read the coins.")
                color: Theme.textFaint
                font.italic: true
                Layout.margins: Theme.pad
            }
        }
        Panel {
            title: qsTr("Send coins")
            Layout.fillWidth: true
            Hint { text: qsTr("A frozen coin is never used for a payment. \"Send\" above sends one coin, whole, to this address.") }
            BdxTextField {
                id: coinTo
                label: qsTr("To address")
                placeholderText: qsTr("empty = this account")
                monoSmall: true
                error: text.trim().length === 0 || WalletManager.addressValid(text.trim(), page.w.netType) ? "" : /*: %1 is a network name, like mainnet */ qsTr("Not a valid %1 address").arg(page.w.netName.toLowerCase())
            }
            RowLayout {
                spacing: 12
                Layout.fillWidth: true
                BdxTextField {
                    id: below
                    label: qsTr("Send all coins smaller than")
                    suffix: "BDX"
                    validator: RegularExpressionValidator { regularExpression: /^\d{0,10}(\.\d{0,9})?$/ }
                    Layout.preferredWidth: 340
                    Layout.fillWidth: false
                }
                BdxButton {
                    //: button: look at the transaction before sending it
                    text: qsTr("Review")
                    variant: "accent"
                    enabled: page.online && WalletManager.amountValid(below.text) && coinTo.error.length === 0
                    Layout.alignment: Qt.AlignBottom
                    onClicked: page.w.toolTransaction("sweepBelow", { amount: below.text, address: coinTo.text }, false)
                }
                Item { Layout.fillWidth: true }
            }
        }
        Panel {
            title: qsTr("Burn coins")
            visible: !page.w.watchOnly
            Layout.fillWidth: true
            Hint { text: qsTr("Destroys BDX for good: nobody can ever get it back, and the burned amount is public. Give an amount, or a transaction whose coins are burned whole (minus the fee).") }
            RowLayout {
                spacing: 12
                Layout.fillWidth: true
                BdxTextField {
                    id: burnAmount
                    objectName: "burnAmount"
                    label: qsTr("Amount")
                    suffix: "BDX"
                    enabled: burnTx.text.length === 0
                    validator: RegularExpressionValidator { regularExpression: /^\d{0,10}(\.\d{0,9})?$/ }
                    onTextChanged: burnSure.checked = false
                    Layout.preferredWidth: 240
                    Layout.fillWidth: false
                    Layout.alignment: Qt.AlignTop
                }
                BdxTextField {
                    id: burnTx
                    objectName: "burnTx"
                    label: qsTr("Or the coins of transaction")
                    placeholderText: page.idHelp
                    monoSmall: true
                    enabled: burnAmount.text.length === 0
                    error: text.trim().length === 0 || /^[0-9a-fA-F]{64}$/.test(text.trim()) ? "" : qsTr("Not a transaction ID")
                    onTextChanged: burnSure.checked = false
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                }
            }
            BdxSwitch {
                id: burnSure
                objectName: "burnSure"
                text: qsTr("I want to destroy these coins")
                description: qsTr("You still see the exact amount and approve it before anything is sent.")
                Layout.fillWidth: true
            }
            BdxButton {
                objectName: "burnGo"
                text: qsTr("Review burn")
                variant: "danger"
                enabled: page.online && burnSure.checked && (WalletManager.amountValid(burnAmount.text) || /^[0-9a-fA-F]{64}$/.test(burnTx.text.trim()))
                onClicked: { burnSure.checked = false; page.w.burnCoins(burnAmount.text, burnTx.text) }
            }
        }
    }

    // ============================================================== files
    GridLayout {
        visible: page.section === "files"
        Layout.fillWidth: true
        columns: page.wide ? 2 : 1
        columnSpacing: 22
        rowSpacing: 22

        Panel {
            id: signer
            title: qsTr("Sign a file")
            readonly property var r: page.result("signFile")
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignTop
            Hint { text: page.w.watchOnly ? qsTr("A view-only wallet has no key to sign with. It can check files.") : qsTr("Makes a signature: a short text that shows this file came from you and hasn't changed since. The file itself stays as it is, and nothing is sent.") }
            FileRow { path: page.signPath; title: qsTr("Choose the file to sign"); onChosen: f => page.chooseSign(f) }
            BdxTextField {
                id: signIndex
                enabled: !page.w.busy
                onTextChanged: page.set("signFile", ({}))
                label: qsTr("Sign as address number (0 = main address)")
                text: "0"
                validator: IntValidator { bottom: 0; top: Math.max(0, page.w.subaddresses.length - 1) }
            }
            Go {
                //: button
                text: page.w.busy ? page.w.busyText : qsTr("Sign")
                enabled: !page.w.busy && !page.w.watchOnly && page.signPath.length > 0 && signIndex.text.length > 0 && Number(signIndex.text) < page.w.subaddresses.length
                onClicked: page.runLocked("signFile", { file: page.signPath, account: page.w.accountIndex, index: Number(signIndex.text) },
                                          /*: %1 is a file name */ qsTr("Signs \"%1\" with your spend key. Everyone with the signature can link the file to your address.").arg(page.fileName(page.signPath)))
            }
            ColumnLayout {
                visible: !!signer.r.signature
                spacing: 12
                Layout.fillWidth: true
                Mono { text: "✓ " + /*: %1 is a file name */ qsTr("Signed %1").arg(page.fileName(page.signPath)); color: Theme.green; font.bold: true; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
                CopyField { label: qsTr("Signature"); value: signer.r.signature || "" }
                CopyField { label: qsTr("Signed by address"); value: signer.r.address || "" }
                Hint { text: qsTr("Give others the file, the signature and this address. They need all three to check it. If the file changes, sign it again.") }
            }
        }

        Panel {
            id: checker
            title: qsTr("Check a file")
            readonly property var r: page.result("verifyFile")
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignTop
            Hint { text: qsTr("Shows whether a file was signed by the owner of an address and is unchanged. Get the address from a place you trust: a forger would give you their own.") }
            FileRow { path: page.checkPath; title: qsTr("Choose the file to check"); onChosen: f => page.chooseCheck(f) }
            BdxTextField {
                id: checkAddr
                objectName: "checkFileAddress"
                enabled: !page.w.busy
                onTextChanged: page.set("verifyFile", ({}))
                label: qsTr("Address of the signer")
                monoSmall: true
                error: text.trim().length === 0 || WalletManager.addressValid(text.trim(), page.w.netType) ? "" : /*: %1 is a network name, like mainnet */ qsTr("Not a valid %1 address").arg(page.w.netName.toLowerCase())
            }
            BdxTextField {
                id: checkSig
                objectName: "checkFileSignature"
                enabled: !page.w.busy
                onTextChanged: page.set("verifyFile", ({}))
                label: qsTr("Signature")
                monoSmall: true
                error: text.trim().length === 0 || text.trim().startsWith("SigV1") ? "" : qsTr("A signature starts with SigV1")
            }
            Go {
                objectName: "checkFileGo"
                //: button: check the proof or signature
                text: page.w.busy ? page.w.busyText : qsTr("Check")
                enabled: !page.w.busy && page.checkPath.length > 0 && checkAddr.text.trim().length > 0 && checkAddr.error.length === 0 && checkSig.text.trim().length > 0 && checkSig.error.length === 0
                onClicked: page.run("verifyFile", { file: page.checkPath, address: checkAddr.text, signature: checkSig.text })
            }
            Verdict {
                objectName: "checkFileVerdict"
                r: checker.r
                good: qsTr("Valid: the owner of this address signed this exact file")
                bad: qsTr("NOT valid: the file was changed, or this address did not sign it")
            }
        }
    }

    // ============================================================== more
    GridLayout {
        visible: page.section === "more"
        Layout.fillWidth: true
        columns: page.wide ? 2 : 1
        columnSpacing: 22
        rowSpacing: 22

        Panel {
            title: qsTr("Look up a BNS name")
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignTop
            id: lookup
            readonly property var r: page.result("bnsLookup")
            BdxTextField { id: bnsName; enabled: !page.w.busy; onTextChanged: page.set("bnsLookup", ({})); label: /*: a BNS name */ qsTr("Name"); placeholderText: "yourname.bdx"; onAccepted: if (bnsGo.enabled) bnsGo.clicked() }
            Go {
                id: bnsGo
                text: qsTr("Look up")
                enabled: !page.w.busy && page.w.connected && bnsName.text.trim().length > 0
                onClicked: { const n = bnsName.text.trim().toLowerCase(); page.run("bnsLookup", { name: n.endsWith(".bdx") ? n : n + ".bdx" }) }
            }
            Mono { visible: lookup.r.found === false; text: qsTr("Nobody has registered this name."); color: Theme.green }
            ColumnLayout {
                visible: !!lookup.r.found
                spacing: 8
                Layout.fillWidth: true
                KeyValue { key: qsTr("Owner"); keyWidth: 110; value: lookup.r.owner || "" }
                KeyValue { key: qsTr("Wallet"); keyWidth: 110; value: lookup.r.wallet || ""; visible: !!lookup.r.wallet }
                KeyValue { key: "BChat ID"; keyWidth: 110; value: lookup.r.bchat || ""; visible: !!lookup.r.bchat }
                KeyValue { key: "BelNet"; keyWidth: 110; value: lookup.r.belnet || ""; visible: !!lookup.r.belnet }
                KeyValue { key: "ETH"; keyWidth: 110; value: lookup.r.eth || ""; visible: !!lookup.r.eth }
                KeyValue { key: qsTr("Expires"); keyWidth: 110; visible: lookup.r.expirationHeight > 0; value: "≈ " + App.heightToDate(lookup.r.expirationHeight || 0) + "  ·  " + /*: %1 is a block number */ qsTr("block %1").arg(App.fmtHeight(lookup.r.expirationHeight || 0)) }
            }
        }

        Panel {
            title: qsTr("Integrated address")
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignTop
            Hint { text: qsTr("Your main address with a payment ID inside, so you can tell payers apart. Subaddresses (Receive) are more private.") }
            BdxTextField { id: payId; label: qsTr("Payment ID (empty = random)"); placeholderText: qsTr("16 hexadecimal characters"); monoSmall: true }
            //: button: make an integrated address
            Go { text: qsTr("Create"); enabled: !page.w.busy; onClicked: page.run("integrated", { paymentId: payId.text }) }
            CopyField { label: qsTr("Integrated address"); value: page.result("integrated").address || ""; visible: value.length > 0 }
            KeyValue { key: qsTr("Payment ID"); keyWidth: 110; value: page.result("integrated").paymentId || ""; visible: value.length > 0 }
        }

        Panel {
            title: qsTr("Sign as a subaddress")
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignTop
            Hint { text: qsTr("Signs with one of this account's own addresses. Check a signature in Settings › Sign / verify message.") }
            BdxTextField { id: subIndex; enabled: !page.w.busy; onTextChanged: page.set("signAs", ({})); label: qsTr("Address number (0 = main address)"); text: "0"; validator: IntValidator { bottom: 0; top: Math.max(0, page.w.subaddresses.length - 1) } }
            BdxTextArea { id: subMsg; enabled: !page.w.busy; onTextChanged: page.set("signAs", ({})); label: qsTr("Message"); minHeight: 60 }
            Go {
                //: button
                text: qsTr("Sign")
                enabled: !page.w.busy && !page.w.watchOnly && subMsg.text.length > 0 && Number(subIndex.text) < page.w.subaddresses.length
                onClicked: page.runLocked("signAs", { message: subMsg.text, account: page.w.accountIndex, index: Number(subIndex.text) }, qsTr("The message is signed with your spend key."))
            }
            CopyField { label: qsTr("Signature"); value: page.result("signAs").signature || ""; visible: value.length > 0 }
        }

        Panel {
            title: qsTr("Encrypted seed")
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignTop
            Hint { text: qsTr("Your 25 words, encrypted with a passphrase. Restoring needs both (\"Seed offset\" when restoring). Without the passphrase, or with a wrong one, a different, empty wallet opens.") }
            BdxTextField { id: pass1; label: qsTr("Passphrase"); echoMode: TextInput.Password }
            BdxTextField { id: pass2; label: qsTr("Passphrase again"); echoMode: TextInput.Password; error: text.length > 0 && text !== pass1.text ? qsTr("The passphrases differ") : "" }
            Go {
                text: qsTr("Show encrypted seed")
                enabled: !page.w.busy && !page.w.watchOnly && pass1.text.length > 0 && pass1.text === pass2.text
                onClicked: { const p = pass1.text; page.runLocked("encryptedSeed", { passphrase: p }, qsTr("Make sure nobody can see your screen.")); pass1.text = ""; pass2.text = "" }
            }
            CopyField { label: qsTr("Encrypted seed"); value: page.result("encryptedSeed").seed || ""; visible: value.length > 0; secret: true; valueColor: Theme.amber }
        }

        Panel {
            title: qsTr("Transaction key")
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignTop
            Hint { text: qsTr("A payment made with the same seed on another device has its key only there. Save it here to prove that payment from this wallet too.") }
            BdxTextField { id: kTx; label: qsTr("Transaction ID"); monoSmall: true; help: page.idHelp }
            BdxTextField { id: kKey; label: qsTr("Transaction key"); monoSmall: true }
            Go { text: qsTr("Save key"); enabled: !page.w.busy && page.w.connected && kTx.text.trim().length === 64 && kKey.text.trim().length >= 64; onClicked: page.run("setTxKey", { txid: kTx.text, key: kKey.text }) }
        }

        Panel {
            title: qsTr("Maintenance")
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignTop
            Hint { text: qsTr("Very old coins that can't be mixed with others can only be moved this way. Most wallets have none.") }
            Go { text: qsTr("Sweep unmixable coins"); enabled: page.online && !page.w.watchOnly; onClicked: page.w.toolTransaction("sweepUnmixable", {}, false) }
            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border }
            BdxTextField { id: rTx; label: qsTr("Ring of a transaction you sent"); placeholderText: qsTr("transaction ID"); monoSmall: true; help: qsTr("The outputs yours was hidden among.") }
            //: ring: the group of outputs a spent coin is hidden among
            Go { text: qsTr("Show ring"); enabled: !page.w.busy && rTx.text.trim().length === 64; onClicked: page.run("ring", { txid: rTx.text }) }
            Repeater {
                model: page.result("ring").rings || []
                delegate: KeyValue { required property var modelData; key: modelData.keyImage.slice(0, 8) + "…"; keyWidth: 110; value: modelData.members }
            }
        }
    }
}

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import BeldexGui

BdxPage {
    id: page
    readonly property var w: WalletManager.wallet
    property string feeEstimate: "—"
    // Testnet: "" sends BDX, a token id sends that privacy token (the fee is still BDX).
    property string asset: ""
    readonly property var token: {
        if (!w || asset === "") return null
        for (const t of w.tokens) if (t.tokenId === asset) return t
        return null
    }
    readonly property string unit: token ? token.ticker : asset === "" ? "BDX" : "…"
    readonly property int decimals: token ? token.decimals : 9
    // Token spent, or not in the account switched to (known once its tokens are read). The amounts were in the token's
    // units: they must not turn into BDX.
    readonly property bool assetGone: w !== null && asset !== "" && token === null && w.tokensLoaded
    onAssetGoneChanged: if (assetGone) {
        asset = ""
        for (let i = 0; i < recipients.count; ++i) recipients.setProperty(i, "amount", "")
    }

    //: Page title. %1 is the coin or token to send, e.g. BDX
    title: qsTr("Send %1").arg(unit)
    //: %1 is the account's number, %2 the amount that can be spent now with its unit, e.g. "12.5 BDX"
    subtitle: !w ? "" : qsTr("From account #%1 · unlocked %2").arg(w.accountIndex)
              .arg(token ? App.money(token.unlocked) + " " + token.ticker : asset !== "" ? "—" : (w.balanceKnown ? App.money(w.unlockedBalance) + " BDX" : "—"))

    // A time lock: BDX only, never flash, and not from a view-only wallet.
    readonly property bool locking: lock.checked && lock.visible
    readonly property int lockFor: Number(lockBlocks.text)
    readonly property bool lockValid: lockFor >= 1 && lockFor <= 1000000

    ListModel { id: recipients; ListElement { address: ""; amount: "" } }

    function destinations() {
        const out = []
        for (let i = 0; i < recipients.count; ++i)
            out.push({ address: recipients.get(i).address, amount: recipients.get(i).amount })
        return out
    }
    // A lock belongs to the payment it was set for: another recipient, asset or account starts without one.
    function clearLock() { lock.checked = false; lockBlocks.text = "" }
    onAssetChanged: { clearLock(); inputsChanged() }
    function reset() {
        recipients.clear()
        recipients.append({ address: "", amount: "" })
        clearLock()
        inputsChanged()
    }
    // The fee needs the node (fork rules + base fee), so only ask once connected.
    function inputsChanged() { feeEstimate = "—"; refreshFee() }   // the old figure was for something else
    function refreshFee() { if (w && w.connected && w.synchronized) w.estimateFee(recipients.count, flash.checked) }

    Connections {
        target: page.w
        function onFeeEstimated(fee) { page.feeEstimate = fee }
        function onSynchronizedChanged() { page.refreshFee() }
        function onAccountIndexChanged() { page.clearLock() }
        function onTransactionCommitted(success) { if (success) page.reset() }
    }
    Component.onCompleted: { refreshFee(); applyArgs() }   // also when created by the first visit (WalletShell loads pages lazily)

    // Prefill from Contacts / URI / Tokens. App.go() sets pageArgs before page, so apply on either change.
    function applyArgs() {
        if (App.page !== "send") return
        if (App.pageArgs.token !== undefined)
            page.asset = App.pageArgs.token
        if (App.pageArgs.address) {
            clearLock()
            recipients.setProperty(0, "address", App.pageArgs.address)
            if (App.pageArgs.amount) recipients.setProperty(0, "amount", App.pageArgs.amount)
        }
    }
    Connections {
        target: App
        function onPageArgsChanged() { page.applyArgs() }
        function onPageChanged() { page.applyArgs() }
    }

    GridLayout {
        Layout.fillWidth: true
        columns: page.wide ? 2 : 1   // one column in narrow windows
        columnSpacing: 22
        rowSpacing: 22

        Panel {
            title: qsTr("Recipients")
            note: qsTr("%n destination(s)", "", recipients.count)
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop

            RowLayout {
                visible: page.w.tokensEnabled
                spacing: 12
                Layout.fillWidth: true
                //: What to send: BDX or a privacy token
                Caption { text: qsTr("Asset") }
                BdxButton {
                    //: %1 is an amount: how much of the token can be spent now
                    text: (page.token ? page.token.ticker + "  ·  " + qsTr("%1 unlocked").arg(App.money(page.token.unlocked)) : page.unit) + "  ▾"
                    Layout.minimumWidth: implicitWidth  // the asset and its balance must not be cut off
                    onClicked: assetMenu.popup()
                }
                Mono {
                    text: page.w.tokens.length === 0 ? (page.w.synchronized && page.w.tokensLoaded ? qsTr("No privacy tokens in this account yet") : qsTr("Token balances appear once the wallet has synced")) : qsTr("Token transfers pay their fee in BDX")
                    color: Theme.textFaint
                    font.pixelSize: 11
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
            }

            Repeater {
                model: recipients
                delegate: RowLayout {
                    id: rcpt
                    required property int index
                    required property string address
                    required property string amount
                    readonly property bool addrOk: address.length === 0 || WalletManager.addressValid(address, page.w.netType)
                    readonly property bool amtOk: amount.length === 0
                        || (page.asset === "" ? WalletManager.amountValid(amount) : page.w.tokenAmountValid(amount, page.asset))
                    Layout.fillWidth: true
                    spacing: 12

                    BdxTextField {
                        //: %1 is the recipient's number in the list
                        label: recipients.count > 1 ? qsTr("Address #%1").arg(rcpt.index + 1) : qsTr("Recipient address")
                        //: "bx…" is how addresses start and "beldex:" how payment links start: keep both as they are
                        placeholderText: qsTr("bx… or beldex: payment link")
                        text: rcpt.address
                        monoSmall: true
                        //: %1 is a network name: mainnet, testnet or devnet
                        error: rcpt.addrOk ? "" : qsTr("Not a valid %1 address").arg(page.w.netName.toLowerCase())
                        Layout.fillWidth: true
                        field.onTextEdited: {
                            let v = field.text.trim()
                            if (v.toLowerCase().startsWith("beldex:")) {
                                const p = WalletManager.parseUri(v)
                                v = p.address
                                if (p.amount) recipients.setProperty(rcpt.index, "amount", p.amount)
                            }
                            recipients.setProperty(rcpt.index, "address", v)
                        }
                        trailing: BdxButton {
                            compact: true
                            //: Small button that opens the address book (noun)
                            text: qsTr("Book")
                            visible: page.w.addressBook.length > 0
                            onClicked: bookMenu.openFor(rcpt.index)
                        }
                    }
                    BdxTextField {
                        label: qsTr("Amount")
                        placeholderText: "0.00"
                        suffix: page.unit
                        text: rcpt.amount
                        Layout.preferredWidth: 220
                        error: rcpt.amtOk ? "" : qsTr("Invalid amount")
                        validator: RegularExpressionValidator {
                            regularExpression: page.asset === "" ? /^\d{0,10}(\.\d{0,9})?$/
                                : page.decimals > 0 ? new RegExp("^\\d{0,20}(\\.\\d{0," + page.decimals + "})?$") : /^\d{0,20}$/
                        }
                        field.onTextEdited: recipients.setProperty(rcpt.index, "amount", field.text)
                    }
                    BdxButton {
                        text: "×"
                        compact: true
                        visible: recipients.count > 1
                        Layout.topMargin: 18
                        onClicked: { recipients.remove(rcpt.index); page.inputsChanged() }
                    }
                }
            }

            RowLayout {
                spacing: 10
                BdxButton {
                    text: "+ " + qsTr("Add recipient")
                    compact: true
                    enabled: recipients.count < 15
                    onClicked: { recipients.append({ address: "", amount: "" }); page.inputsChanged() }
                }
                Item { Layout.fillWidth: true }
            }

            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border }

            BdxSwitch {
                id: flash
                visible: !page.w.watchOnly && !page.locking   // the file a view-only wallet saves can't ask for it
                //: Flash is the name of Beldex's instant transactions
                text: qsTr("Flash transaction")
                description: qsTr("Confirmed by master node quorums in seconds instead of waiting for a block. Costs about 3× the normal fee.")
                Layout.fillWidth: true
                onToggled: page.inputsChanged()
            }

            BdxSwitch {
                id: lock
                objectName: "lockSwitch"
                visible: !page.w.watchOnly && page.asset === ""
                text: qsTr("Time lock")
                description: qsTr("Nobody can spend the coins until a block you choose, the receiver included. It can't be undone.")
                Layout.fillWidth: true
                onToggled: { if (checked) flash.checked = false; page.inputsChanged() }
            }
            RowLayout {
                visible: page.locking
                spacing: 12
                Layout.fillWidth: true
                BdxTextField {
                    id: lockBlocks
                    objectName: "lockBlocks"
                    //: Label of a field for a number of blocks
                    label: qsTr("Lock for")
                    //: Unit shown after the number typed in "Lock for"
                    suffix: qsTr("blocks")
                    placeholderText: "2880"
                    validator: RegularExpressionValidator { regularExpression: /^\d{0,7}$/ }
                    error: text.length === 0 || (page.lockFor >= 1 && page.lockFor <= 1000000) ? "" : qsTr("1 to 1,000,000")
                    Layout.preferredWidth: 220
                    Layout.fillWidth: false
                    Layout.alignment: Qt.AlignTop
                }
                ColumnLayout {
                    spacing: 8
                    Layout.fillWidth: true
                    Layout.topMargin: 18
                    Flow {
                        spacing: 6
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        Repeater {
                            model: [[qsTr("1 day"), 2880], [qsTr("1 week"), 20160], [qsTr("30 days"), 86400], [qsTr("180 days"), 518400]]
                            delegate: BdxButton { required property var modelData; compact: true; text: modelData[0]; onClicked: lockBlocks.text = String(modelData[1]) }
                        }
                    }
                    Mono {
                        text: !page.lockValid ? qsTr("Blocks take about 30 seconds each.")
                            //: %1 is a duration, e.g. "about 24 hours", %2 a block height
                            : (page.lockFor <= 10 ? qsTr("%1, until about block %2. Every payment is locked for 10 blocks anyway.")
                                                  /*: %1 is a duration, e.g. "about 24 hours", %2 a block height */
                                                  : qsTr("%1, until about block %2"))
                              .arg(page.w.blocksAsTime(page.lockFor)).arg(App.fmtHeight(page.w.daemonHeight + page.lockFor))
                        color: page.lockValid ? Theme.amber : Theme.textFaint
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 6
                spacing: 12
                ColumnLayout {
                    spacing: 6
                    Caption { text: qsTr("Estimated fee") }
                    Mono { text: page.feeEstimate === "—" ? "—" : page.feeEstimate + " BDX"; color: flash.checked ? Theme.amber : Theme.text; font.bold: true }
                }
                Flow {   // the buttons go below each other where the words are too long for one row
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    layoutDirection: Qt.RightToLeft
                    spacing: 12
                    BdxButton {
                        text: page.w.busy ? page.w.busyText : qsTr("Review & send")
                        variant: "primary"
                        enabled: page.w.connected && page.w.synchronized && App.nodeReady && !page.w.busy && (page.asset === "" || page.token !== null) && (!page.locking || page.lockValid)
                        onClicked: page.locking ? page.w.createLocked(page.destinations(), page.lockFor, false)
                            : page.asset === "" ? page.w.createTransaction(page.destinations(), flash.checked)
                            : page.w.createTransaction(page.destinations(), flash.checked, page.asset)
                    }
                    BdxButton {
                        //: Button: send the whole balance
                        text: page.asset === "" ? qsTr("Send all") : /*: %1 is a token's ticker */ qsTr("Send all %1").arg(page.unit)
                        enabled: recipients.count === 1 && page.w.connected && page.w.synchronized && App.nodeReady && !page.w.busy && (page.asset === "" || page.token !== null) && (!page.locking || page.lockValid)
                        // To the recipient above, or to this account when no address is filled in.
                        onClicked: page.locking ? page.w.createLocked(page.destinations(), page.lockFor, true)
                            : page.w.sweep(page.asset === "" ? "bdx" : page.asset, recipients.get(0).address.trim(), flash.checked)
                    }
                }
            }
            Mono {
                visible: !page.w.synchronized || !App.nodeReady
                text: !App.nodeReady ? (DaemonManager.targetHeight > 0 ? qsTr("Sending unlocks once the local node has caught up with the network.") : qsTr("Sending unlocks once the local node has checked with its peers."))
                    : page.w.connected ? qsTr("Sending unlocks once the wallet has finished syncing.") : qsTr("Connect to a node first (Settings › Node).")
                color: Theme.amber
                font.pixelSize: 11
            }
        }

        Panel {
            title: qsTr("Network parameters")
            Layout.preferredWidth: page.wide ? 360 : -1
            Layout.fillWidth: !page.wide
            Layout.alignment: Qt.AlignTop
            // By hard fork; the part for the transaction's size comes on top.
            KeyValue {
                key: qsTr("Normal fee"); keyWidth: 120
                //: %1 is a number. "output": one of the coins a transaction creates; "its size": the transaction's size
                value: page.w.hardFork <= 0 ? "—" : qsTr("%1 BDX / output\n+ a part for its size").arg(page.w.hardFork >= 22 ? "0.01" : "0.0001")
            }
            KeyValue { key: qsTr("Flash fee"); keyWidth: 120; value: qsTr("3 × the normal fee") }
            //: How long received coins wait before they can be spent
            KeyValue { key: qsTr("Unlock"); keyWidth: 120; value: qsTr("10 blocks (~5 min)") }
            KeyValue { key: qsTr("Block time"); keyWidth: 120; value: qsTr("30 seconds") }
            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border }
            Mono {
                text: qsTr("Amounts and recipients are encrypted on-chain with ring signatures, stealth addresses and RingCT.")
                color: Theme.textFaint
                font.pixelSize: 11
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
        }
    }

    BdxMenu {
        id: assetMenu
        BdxMenuItem { text: "BDX"; active: page.asset === ""; onTriggered: page.asset = "" }
        Instantiator {
            model: page.w && page.w.tokensEnabled ? page.w.tokens : []
            delegate: BdxMenuItem {
                required property var modelData
                //: %1 is an amount: how much of the token can be spent now
                text: modelData.ticker + "  ·  " + qsTr("%1 unlocked").arg(App.money(modelData.unlocked)) + (modelData.fullName ? "  ·  " + modelData.fullName : "")
                active: page.asset === modelData.tokenId
                onTriggered: page.asset = modelData.tokenId
            }
            onObjectAdded: (index, object) => assetMenu.insertItem(index + 1, object)
            onObjectRemoved: (index, object) => assetMenu.removeItem(object)
        }
    }

    BdxMenu {
        id: bookMenu
        property int target: 0
        function openFor(i) { target = i; popup() }
        Instantiator {
            model: page.w ? page.w.addressBook : []
            delegate: BdxMenuItem {
                required property var modelData
                text: modelData.description + "  ·  " + WalletManager.shortAddress(modelData.address, 6)
                onTriggered: recipients.setProperty(bookMenu.target, "address", modelData.address)
            }
            onObjectAdded: (index, object) => bookMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => bookMenu.removeItem(object)
        }
    }
}

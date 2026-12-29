import QtQuick
import QtQuick.Layouts
import BeldexGui

BdxDialog {
    id: root
    property var tx: ({})
    property string txKey: ""
    // Counted from the network's height, live; without a node the wallet's own count is only a lower bound.
    readonly property string confirmations: {
        const w = WalletManager.wallet
        if (!w || !tx.height) return "—"
        if (w.daemonHeight > tx.height) return App.fmtHeight(w.daemonHeight - tx.height)
        //: %1 is a number of confirmations
        return tx.confirmations > 0 ? qsTr("at least %1").arg(App.fmtHeight(tx.confirmations)) : "—"
    }
    title: qsTr("Transaction details")
    dialogWidth: 720

    function show(t) {
        tx = t
        txKey = ""
        note.text = t.note || ""
        open()
    }

    RowLayout {
        spacing: 10
        KindBadge { kind: root.tx.kind || "in"; pending: !!root.tx.pending; failed: !!root.tx.failed }
        Mono {
            text: root.tx.amountFull === undefined ? ""
                : root.tx.kind === "token-update" ? ""
                : /^[0.]*$/.test(root.tx.amountFull) ? (root.tx.kind === "stake" ? qsTr("Amount not recorded in this wallet")
                                                       : root.tx.kind === "bns" ? qsTr("Name fee (see Fee)")
                                                       : root.tx.kind === "burn" ? qsTr("Burned coins are in the fee (a rescan separates them)") : qsTr("To this wallet itself"))
                : (root.tx.incoming || root.tx.kind === "token-register" || root.tx.kind === "token-mint" ? "+" : "−")
                  + App.money(root.tx.amountFull) + " " + (root.tx.unit || "BDX")
            color: root.tx.incoming ? Theme.green : Theme.text
            font.pixelSize: 18
            font.bold: true
        }
    }
    CopyField { label: qsTr("Transaction ID"); value: root.tx.hash || "" }
    CopyField { label: qsTr("Token ID"); value: root.tx.tokenId || ""; visible: !!root.tx.tokenId }
    KeyValue { key: qsTr("Date"); value: root.tx.dateText || "" }
    KeyValue { key: qsTr("Block height"); value: root.tx.failed ? qsTr("Not sent: the network dropped this transaction") : root.tx.pending ? /*: In place of the block height: the transaction waits to be put in a block */ qsTr("in mempool") : App.fmtHeight(root.tx.height || 0) }
    KeyValue { key: qsTr("Confirmations"); value: root.confirmations; visible: !root.tx.pending && !root.tx.failed }
    KeyValue {   // every payment waits 10 blocks; this is for the ones locked for longer
        key: qsTr("Locked until")
        readonly property real until: root.tx.unlockTime || 0
        readonly property real now: WalletManager.wallet ? WalletManager.wallet.daemonHeight : 0
        visible: !root.tx.failed && now > 0 && until > now && until < 500000000 && until > (root.tx.height || now) + 10
        //: %1 is a block height
        value: !visible ? "" : qsTr("block %1").arg(App.fmtHeight(until)) + "  ·  " + WalletManager.wallet.blocksAsTime(until - now)
        valueColor: Theme.amber
    }
    KeyValue { key: qsTr("Fee"); value: (root.tx.fee || "0") + " BDX"; visible: !root.tx.incoming }
    KeyValue { key: qsTr("Payment ID"); value: root.tx.paymentId || ""; visible: !!root.tx.paymentId && !/^0+$/.test(root.tx.paymentId) }
    KeyValue {
        key: qsTr("Destinations")
        value: (root.tx.destinations || []).join("\n")
        valueColor: Theme.green
        visible: (root.tx.destinations || []).length > 0
    }
    CopyField { label: qsTr("Transaction key (proof of payment)"); value: root.txKey; visible: root.txKey.length > 0; secret: true }

    BdxTextField {
        id: note
        label: qsTr("Note (stored only in this wallet)")
        placeholderText: qsTr("Add a note…")
        trailing: BdxButton {
            compact: true
            text: qsTr("Save")
            onClicked: { WalletManager.wallet.setTxNote(root.tx.hash, note.text) }
        }
    }

    Connections {
        target: WalletManager.wallet
        function onTxKeyReady(txid, key) {
            if (!root.tx || txid !== root.tx.hash) return
            root.txKey = key
            if (!key.length) App.toast(qsTr("This wallet has no key for this transaction"), "info")
        }
    }

    footer: [
        BdxButton { text: qsTr("View on explorer"); variant: "accent"; onClicked: App.openTx(root.tx.hash) },
        BdxButton {
            text: qsTr("Get tx key")
            visible: !root.tx.incoming
            enabled: !(WalletManager.wallet && WalletManager.wallet.busy)
            onClicked: WalletManager.wallet.requestTxKey(root.tx.hash)
        },
        Item { Layout.fillWidth: true },
        BdxButton { text: qsTr("Close"); onClicked: root.close() }
    ]
}

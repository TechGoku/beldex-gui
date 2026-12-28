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
        return tx.confirmations > 0 ? "at least " + App.fmtHeight(tx.confirmations) : "—"
    }
    title: "Transaction details"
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
                : /^[0.]*$/.test(root.tx.amountFull) ? (root.tx.kind === "stake" ? "Amount not recorded in this wallet"
                                                       : root.tx.kind === "bns" ? "Name fee (see Fee)" : "To this wallet itself")
                : (root.tx.incoming || root.tx.kind === "token-register" || root.tx.kind === "token-mint" ? "+" : "−")
                  + App.money(root.tx.amountFull) + " " + (root.tx.unit || "BDX")
            color: root.tx.incoming ? Theme.green : Theme.text
            font.pixelSize: 18
            font.bold: true
        }
    }
    CopyField { label: "Transaction ID"; value: root.tx.hash || "" }
    CopyField { label: "Token ID"; value: root.tx.tokenId || ""; visible: !!root.tx.tokenId }
    KeyValue { key: "Date"; value: root.tx.dateText || "" }
    KeyValue { key: "Block height"; value: root.tx.failed ? "Not sent: the network dropped this transaction" : root.tx.pending ? "in mempool" : App.fmtHeight(root.tx.height || 0) }
    KeyValue { key: "Confirmations"; value: root.confirmations; visible: !root.tx.pending && !root.tx.failed }
    KeyValue { key: "Fee"; value: (root.tx.fee || "0") + " BDX"; visible: !root.tx.incoming }
    KeyValue { key: "Payment ID"; value: root.tx.paymentId || ""; visible: !!root.tx.paymentId && !/^0+$/.test(root.tx.paymentId) }
    KeyValue {
        key: "Destinations"
        value: (root.tx.destinations || []).join("\n")
        valueColor: Theme.green
        visible: (root.tx.destinations || []).length > 0
    }
    CopyField { label: "Transaction key (proof of payment)"; value: root.txKey; visible: root.txKey.length > 0; secret: true }

    BdxTextField {
        id: note
        label: "Note (stored only in this wallet)"
        placeholderText: "Add a note…"
        trailing: BdxButton {
            compact: true
            text: "Save"
            onClicked: { WalletManager.wallet.setTxNote(root.tx.hash, note.text) }
        }
    }

    Connections {
        target: WalletManager.wallet
        function onTxKeyReady(txid, key) {
            if (!root.tx || txid !== root.tx.hash) return
            root.txKey = key
            if (!key.length) App.toast("This wallet has no key for this transaction", "info")
        }
    }

    footer: [
        BdxButton { text: "View on explorer"; variant: "accent"; onClicked: App.openTx(root.tx.hash) },
        BdxButton {
            text: "Get tx key"
            visible: !root.tx.incoming
            enabled: !(WalletManager.wallet && WalletManager.wallet.busy)
            onClicked: WalletManager.wallet.requestTxKey(root.tx.hash)
        },
        Item { Layout.fillWidth: true },
        BdxButton { text: "Close"; onClicked: root.close() }
    ]
}

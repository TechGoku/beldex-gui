import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import BeldexGui

// Shows a PendingTransaction and commits it on confirm.
BdxDialog {
    id: root
    property var tx: null
    property bool committing: false
    closePolicy: committing ? Popup.NoAutoClose : Popup.CloseOnEscape   // stays until the result is known
    readonly property bool bdx: !tx || tx.unit === "BDX"
    // Settings › Security › "Approve every transaction": the password, or the OS check where quick unlock is on.
    readonly property bool needsApproval: Security.txApproval
    // Fingerprint / Windows Hello / Touch ID by default (Settings › Security), the password always.
    readonly property bool quick: Security.biometricConfirm
    property string approvalError: ""
    property string bioMessage: ""

    // Send: approve first when asked to (WalletManager refuses to broadcast without an approval in that case).
    function confirm() {
        if (!tx || committing) return
        approvalError = ""
        if (!needsApproval) { commit(); return }
        if (approvePw.text.length > 0) {
            Security.cancelBiometric()   // the password was typed instead
            const p = approvePw.text
            approvePw.text = ""
            Security.approveWithPassword(p)
        } else if (quick) {
            Security.approveWithBiometric()
        } else {
            approvalError = "Enter the wallet password"
        }
    }
    function commit() {
        committing = true
        WalletManager.wallet.commitTransaction(tx)
    }

    title: !tx ? "" : {
        "transfer": "Confirm transaction", "sweep": "Confirm sweep", "stake": "Confirm stake",
        "unlock": "Request stake unlock", "bns-buy": "Confirm BNS purchase",
        "bns-renew": "Confirm BNS renewal", "bns-update": "Confirm BNS update",
        "token-register": "Confirm token registration", "token-mint": "Confirm mint",
        "token-burn": "Confirm burn", "token-update": "Confirm token update"
    }[tx.kind] || "Confirm"

    function show(t) { tx = t; committing = false; approvalError = ""; bioMessage = ""; approvePw.text = ""; open() }

    // The OS check starts by itself: touch the reader, or type the password and press Send.
    onOpened: {
        if (!needsApproval) return
        approvePw.field.forceActiveFocus()
        // fprintd starts by itself; Windows Hello / Touch ID show their own prompt, so they start on Send.
        if (quick && !Security.biometricModal) Security.approveWithBiometric()
    }
    onClosed: {
        approvePw.text = ""
        // Locking has already cancelled this dialog's check; the one running now would be the lock screen's own.
        if (!Security.locked) Security.cancelBiometric()
        Security.clearApproval()
        if (tx && !committing && WalletManager.wallet)
            WalletManager.wallet.discardTransaction(tx)
        tx = null
    }

    KeyValue {
        key: !root.tx ? "" : root.tx.kind === "stake" ? "Stake amount" : root.tx.kind === "token-register" ? "Initial supply"
           : root.tx.kind === "token-mint" ? "Mint" : root.tx.kind === "token-burn" ? "Burn" : "Amount"
        value: !root.tx ? "" : root.bdx ? root.tx.amount + " BDX" : root.tx.amount + (root.tx.unit ? " " + root.tx.unit : "")
        valueColor: root.bdx ? Theme.text : Theme.green
        visible: root.tx && root.tx.kind !== "unlock" && !root.tx.kind.startsWith("bns-") && root.tx.kind !== "token-update"
    }
    KeyValue { // names and token actions pay their price through the fee
        key: root.tx && (root.tx.kind === "bns-buy" || root.tx.kind === "bns-renew" || root.tx.kind === "token-register" || root.tx.kind === "token-mint" || root.tx.kind === "token-update")
             ? "Cost incl. fee" : "Network fee"; value: root.tx ? root.tx.fee + " BDX" : "" }
    KeyValue {
        key: "Total"
        value: root.tx ? root.tx.total + " BDX" : ""
        valueColor: Theme.green
        visible: root.tx && root.bdx && root.tx.kind !== "unlock" && !root.tx.kind.startsWith("bns-")
    }
    KeyValue {
        key: root.tx && root.tx.kind.indexOf("bns") === 0 ? "Name"
           : root.tx && (root.tx.kind === "stake" || root.tx.kind === "unlock") ? "Master node"
           : root.tx && root.tx.kind === "token-update" ? "New owner" : "To"
        value: root.tx ? root.tx.destinations.join("\n") : ""
        valueColor: Theme.green
        visible: root.tx && root.tx.destinations.length > 0
    }
    KeyValue { key: "Speed"; value: "FLASH · confirmed in seconds"; valueColor: Theme.amber; visible: root.tx && root.tx.flash }
    KeyValue { key: "Transactions"; value: root.tx ? String(root.tx.txCount) : ""; visible: root.tx && root.tx.txCount > 1 }
    Mono {
        text: root.tx ? root.tx.note : ""
        visible: text.length > 0
        color: Theme.textDim
        font.pixelSize: 11
        wrapMode: Text.WordWrap
        Layout.fillWidth: true
        Layout.topMargin: 4
    }

    // --- approval ------------------------------------------------------------------------------------------------
    ColumnLayout {
        visible: root.needsApproval
        spacing: 10
        Layout.fillWidth: true
        Layout.topMargin: 6
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border }
        BdxTextField {
            id: approvePw
            label: root.quick ? "Approve with your password or " + Security.biometricName.toLowerCase() : "Approve with your wallet password"
            echoMode: TextInput.Password
            enabled: !root.committing && !Security.checking
            error: root.approvalError
            onAccepted: root.confirm()
        }
        RowLayout {
            visible: root.quick
            spacing: 12
            Layout.fillWidth: true
            BdxButton {
                text: Security.biometricBusy ? "Waiting for " + Security.biometricName.toLowerCase() + "…" : "Use " + Security.biometricName
                variant: "accent"
                enabled: !root.committing && !Security.biometricBusy && !Security.checking
                onClicked: { root.approvalError = ""; root.bioMessage = ""; Security.approveWithBiometric() }
            }
            Mono {
                text: Security.biometricBusy ? Security.biometricPrompt + ", or type your password" : root.bioMessage
                color: Theme.textDim
                font.pixelSize: 11
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
        }
    }

    footer: [
        Mono {
            text: WalletManager.wallet && WalletManager.wallet.busy ? WalletManager.wallet.busyText : ""
            color: Theme.textDim
            font.pixelSize: 11
            Layout.fillWidth: true
        },
        BdxButton { text: "Cancel"; onClicked: root.close(); enabled: !root.committing },
        BdxButton {
            // Name the action being confirmed, not always "Send".
            text: !root.tx ? "Send" : ({
                "sweep": "Sweep", "stake": "Stake", "unlock": "Request unlock", "bns-buy": "Buy name",
                "bns-renew": "Renew", "bns-update": "Update", "token-register": "Register",
                "token-mint": "Mint", "token-burn": "Burn", "token-update": "Update"
            }[root.tx.kind] || "Send")
            variant: "primary"
            // With a typed password Send works while the fingerprint check waits; without one it starts that check.
            enabled: !root.committing && !Security.checking
                     && (!root.needsApproval || approvePw.text.length > 0 || (root.quick && !Security.biometricBusy))
            onClicked: root.confirm()
        }
    ]

    Connections {
        target: Security
        function onApprovalGranted() { if (root.opened && root.tx && !root.committing) root.commit() }
        function onApprovalFailed(message) { if (root.opened) root.approvalError = message }
        function onBiometricFailed(message) { if (root.opened) root.bioMessage = message + " · try again or use the password" }
    }

    Connections {
        target: WalletManager.wallet
        function onTransactionApprovalMissing() {
            if (!root.opened) return
            root.committing = false
            root.approvalError = "The approval lapsed. Approve again."
        }
        function onTransactionCommitted(success, message, txids) {
            if (!root.opened)
                return
            root.close()
        }
    }
}

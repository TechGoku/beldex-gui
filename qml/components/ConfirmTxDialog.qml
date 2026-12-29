import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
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
    readonly property bool viewOnly: WalletManager.wallet !== null && WalletManager.wallet.watchOnly   // it is saved, not sent
    readonly property bool needsApproval: Security.txApproval && !viewOnly
    // Fingerprint / Windows Hello / Touch ID by default (Settings › Security), the password always.
    readonly property bool quick: Security.biometricConfirm
    property string approvalError: ""
    property string bioMessage: ""

    // Send: approve first when asked to (WalletManager refuses to broadcast without an approval in that case).
    function confirm() {
        if (!tx || committing) return
        if (viewOnly) { unsignedDialog.currentFile = "file:///unsigned_beldex_tx"; unsignedDialog.open(); return }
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
            approvalError = qsTr("Enter the wallet password")
        }
    }
    function commit() {
        committing = true
        WalletManager.wallet.commitTransaction(tx)
    }

    title: !tx ? "" : {
        "transfer": qsTr("Confirm transaction"), "sweep": qsTr("Confirm sweep"), "burn": qsTr("Burn coins for good?"), "stake": qsTr("Confirm stake"), "register": qsTr("Confirm master node registration"),
        "unlock": qsTr("Request stake unlock"), "bns-buy": qsTr("Confirm BNS purchase"),
        "bns-renew": qsTr("Confirm BNS renewal"), "bns-update": qsTr("Confirm BNS update"),
        "token-register": qsTr("Confirm token registration"), "token-mint": qsTr("Confirm mint"),
        "token-burn": qsTr("Confirm burn"), "token-update": qsTr("Confirm token update")
    }[tx.kind] || qsTr("Confirm")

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
        key: !root.tx ? "" : root.tx.kind === "stake" || root.tx.kind === "register" ? qsTr("Stake amount") : root.tx.kind === "token-register" ? qsTr("Initial supply")
           : root.tx.kind === "token-mint" ? qsTr("Mint", "label of the amount created")
           : root.tx.kind === "token-burn" || root.tx.kind === "burn" ? qsTr("Burn", "label of the amount destroyed") : qsTr("Amount")
        value: !root.tx ? "" : root.bdx ? root.tx.amount + " BDX" : root.tx.amount + (root.tx.unit ? " " + root.tx.unit : "")
        valueColor: root.tx && root.tx.kind === "burn" ? Theme.red : root.bdx ? Theme.text : Theme.green
        visible: root.tx && root.tx.kind !== "unlock" && !root.tx.kind.startsWith("bns-") && root.tx.kind !== "token-update"
    }
    KeyValue { // names and token actions pay their price through the fee
        key: root.tx && (root.tx.kind === "bns-buy" || root.tx.kind === "bns-renew" || root.tx.kind === "token-register" || root.tx.kind === "token-mint" || root.tx.kind === "token-update")
             ? qsTr("Cost incl. fee") : qsTr("Network fee"); value: root.tx ? root.tx.fee + " BDX" : "" }
    KeyValue {
        key: qsTr("Total")
        value: root.tx ? root.tx.total + " BDX" : ""
        valueColor: Theme.green
        visible: root.tx && root.bdx && root.tx.kind !== "unlock" && !root.tx.kind.startsWith("bns-")
    }
    KeyValue {
        key: root.tx && root.tx.kind.indexOf("bns") === 0 ? qsTr("Name")
           : root.tx && (root.tx.kind === "stake" || root.tx.kind === "register" || root.tx.kind === "unlock") ? qsTr("Master node")
           : root.tx && root.tx.kind === "token-update" ? qsTr("New owner") : /*: Label of the receiving address */ qsTr("To")
        value: root.tx ? root.tx.destinations.join("\n") : ""
        valueColor: Theme.green
        visible: root.tx && root.tx.destinations.length > 0
    }
    KeyValue {
        key: qsTr("Locked until")
        visible: root.tx !== null && root.tx.unlockHeight > 0
        //: %1 is a block height
        value: !visible ? "" : qsTr("block %1").arg(App.fmtHeight(root.tx.unlockHeight)) + "  ·  "
                 + WalletManager.wallet.blocksAsTime(Math.max(1, root.tx.unlockHeight - WalletManager.wallet.daemonHeight))
        valueColor: Theme.amber
    }
    //: FLASH is the name of Beldex's instant transactions
    KeyValue { key: qsTr("Speed"); value: qsTr("FLASH · confirmed in seconds"); valueColor: Theme.amber; visible: root.tx && root.tx.flash }
    KeyValue { key: qsTr("Transactions"); value: root.tx ? String(root.tx.txCount) : ""; visible: root.tx && root.tx.txCount > 1 }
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
            //: %1 is the system's check, e.g. "fingerprint", "Windows Hello" or "Touch ID"
            label: root.quick ? qsTr("Approve with your password or %1").arg(App.biometricWord) : qsTr("Approve with your wallet password")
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
                //: %1 is the system's check, e.g. "fingerprint", "Windows Hello" or "Touch ID"
                text: Security.biometricBusy ? qsTr("Waiting for %1…").arg(App.biometricWord)
                    /*: Button. %1 is the system's check, e.g. "Fingerprint", "Windows Hello" or "Touch ID" */
                    : qsTr("Use %1").arg(App.biometricLabel)
                variant: "accent"
                enabled: !root.committing && !Security.biometricBusy && !Security.checking
                onClicked: { root.approvalError = ""; root.bioMessage = ""; Security.approveWithBiometric() }
            }
            Mono {
                //: %1 is what to do for the system's check, e.g. "Touch the fingerprint reader"
                text: Security.biometricBusy ? qsTr("%1, or type your password").arg(Security.biometricPrompt) : root.bioMessage
                color: Theme.textDim
                font.pixelSize: 11
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
        }
    }

    // Stakes, names and tokens carry data made for the wallet that prepared them; signing them elsewhere would lose it.
    readonly property bool savable: tx !== null && tx.unit === "BDX" && (tx.kind === "transfer" || tx.kind === "sweep")
    Mono {
        visible: root.viewOnly
        text: root.savable ? qsTr("This wallet can only watch. Save the payment to a file, sign it with the full wallet (Tools › Key images & offline), then submit it here.")
                           : qsTr("This wallet can only watch, and this can't be signed from a file. Use the full wallet.")
        color: Theme.amber
        font.pixelSize: 11
        wrapMode: Text.WordWrap
        Layout.fillWidth: true
    }
    FileDialog {
        id: unsignedDialog
        title: qsTr("Save the unsigned transaction")
        fileMode: FileDialog.SaveFile
        onAccepted: {
            const t = root.tx
            root.committing = true   // closing the dialog must not discard it while it is written
            WalletManager.wallet.saveUnsignedTransaction(t, selectedFile)
            root.close()
        }
    }
    footer: [
        Mono {
            text: WalletManager.wallet && WalletManager.wallet.busy ? WalletManager.wallet.busyText : ""
            color: Theme.textDim
            font.pixelSize: 11
            Layout.fillWidth: true
        },
        BdxButton { text: qsTr("Cancel"); onClicked: root.close(); enabled: !root.committing },
        BdxButton {
            // Name the action being confirmed, not always "Send".
            //: Buttons that confirm the action (verbs)
            text: !root.tx ? qsTr("Send") : root.viewOnly ? qsTr("Save unsigned…") : ({
                "sweep": qsTr("Sweep"), "burn": qsTr("Burn for good"), "stake": qsTr("Stake"), "register": qsTr("Register node"), "unlock": qsTr("Request unlock"), "bns-buy": qsTr("Buy name"),
                "bns-renew": qsTr("Renew"), "bns-update": qsTr("Update"), "token-register": qsTr("Register"),
                "token-mint": qsTr("Mint"), "token-burn": qsTr("Burn"), "token-update": qsTr("Update")
            }[root.tx.kind] || qsTr("Send"))
            variant: "primary"
            // With a typed password Send works while the fingerprint check waits; without one it starts that check.
            enabled: !root.committing && !Security.checking && (!root.viewOnly || root.savable)
                     && (!root.needsApproval || approvePw.text.length > 0 || (root.quick && !Security.biometricBusy))
            onClicked: root.confirm()
        }
    ]

    Connections {
        target: Security
        function onApprovalGranted() { if (root.opened && root.tx && !root.committing) root.commit() }
        function onApprovalFailed(message) { if (root.opened) root.approvalError = message }
        function onBiometricFailed(message) { if (root.opened) root.bioMessage = message + " · " + qsTr("try again or use the password") }
    }

    Connections {
        target: WalletManager.wallet
        function onTransactionApprovalMissing() {
            if (!root.opened) return
            root.committing = false
            root.approvalError = qsTr("The approval lapsed. Approve again.")
        }
        function onTransactionCommitted(success, message, txids) {
            if (!root.opened)
                return
            root.close()
        }
    }
}

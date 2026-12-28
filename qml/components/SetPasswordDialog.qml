import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import BeldexGui

// A wallet without a password (made by an older version or another app) must get one before it can be used:
// without it, anyone with access to this computer or its backups could open the wallet file.
BdxDialog {
    id: root
    title: "Set a wallet password"
    dialogWidth: 540
    closePolicy: Popup.NoAutoClose

    onOpened: { pass.clear(); pass.focusFirst() }
    onClosed: pass.clear()

    Mono {
        text: "This wallet has no password, so anyone with access to this computer, or to a backup of its files, could open "
            + "it and spend your funds. Choose a password to keep using it."
        color: Theme.textDim
        wrapMode: Text.WordWrap
        Layout.fillWidth: true
    }
    NewPasswordFields { id: pass; onAccepted: if (setBtn.enabled) setBtn.clicked() }

    Connections {
        target: WalletManager.wallet
        ignoreUnknownSignals: true
        function onPasswordChangeDone(ok) {
            if (!root.opened) return
            if (ok) {
                root.close()
                App.toast("Wallet password set", "ok")
            }
        }
    }
    Connections {
        target: WalletManager
        function onWalletClosed() { root.close() }
    }

    footer: [
        BdxButton { text: "Close wallet"; variant: "danger"; onClicked: { root.close(); WalletManager.closeWallet() } },
        Item { Layout.fillWidth: true },
        BdxButton {
            id: setBtn
            text: "Set password"
            variant: "primary"
            enabled: pass.valid && WalletManager.wallet && !WalletManager.wallet.busy
            onClicked: WalletManager.wallet.requestChangePassword("", pass.password)
        }
    ]
}

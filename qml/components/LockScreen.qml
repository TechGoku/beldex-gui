import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import BeldexGui

// Covers the whole window while the wallet is locked (idle, screen lock, sleep or "Lock now"). Nothing of the wallet
// stays visible behind it. Unlock with the wallet password or, by default, with the OS (fingerprint / Windows Hello /
// Touch ID), which starts by itself when the lock screen appears. The wallet keeps syncing underneath.
Popup {
    id: root
    readonly property var w: WalletManager.wallet
    readonly property bool bio: Security.biometricConfirm
    property bool bioError: false   // the message is a fingerprint hint, not a wrong password

    // On the overlay above every other dialog, so nothing opened before (or during) the lock shows through.
    parent: Overlay.overlay
    x: 0
    y: 0
    width: parent ? parent.width : 0
    height: parent ? parent.height : 0
    z: 1000
    modal: true
    dim: false
    focus: true
    padding: 0
    closePolicy: Popup.NoAutoClose
    visible: Security.locked && WalletManager.walletOpen
    onOpened: {
        pw.text = ""
        message.text = ""
        pw.field.forceActiveFocus()
        if (bio && !Security.biometricModal) Security.unlockWithBiometric()   // Windows Hello waits for the button
    }
    onClosed: { pw.text = ""; message.text = ""; Security.cancelBiometric() }

    background: Rectangle {
        color: Theme.bg
        DotBackground { anchors.fill: parent }
    }

    function submit() {
        if (Security.checking) return   // an empty password is right for a wallet that has none yet
        message.text = ""
        Security.cancelBiometric()   // the password was typed instead
        const p = pw.text
        pw.text = ""
        Security.unlockWithPassword(p)
        gc()
    }

    Connections {
        target: Security
        function onUnlockFailed(m) { root.bioError = false; message.text = m; pw.field.forceActiveFocus() }
        function onBiometricFailed(m) { if (root.visible) { root.bioError = true; message.text = m + " · " + qsTr("use the password or try again") } }
        function onBiometricStateChanged() {
            if (root.visible && Security.biometricBusy && Security.biometricPrompt.length) {
                root.bioError = true
                //: %1 is the system's own prompt, for example "Touch the fingerprint reader"
                message.text = qsTr("%1, or type your password").arg(Security.biometricPrompt)
            }
        }
    }

    // The cover is there at once (nothing of the wallet may show while it locks); only the card animates in. Unlocking
    // fades the whole cover away.
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.durMed; easing.type: Theme.easeOut } }
    enter: Transition { NumberAnimation { property: "opacity"; from: 1; to: 1; duration: 0 } }
    onAboutToShow: { lockCard.opacity = 0; lockCard.scale = 0.96; cardIn.restart() }

    contentItem: Item {
    ParallelAnimation {
        id: cardIn
        NumberAnimation { target: lockCard; property: "opacity"; to: 1; duration: Theme.durSlow; easing.type: Theme.easeOut }
        NumberAnimation { target: lockCard; property: "scale"; to: 1; duration: Theme.durSlow; easing.type: Theme.easeOut }
    }
    Rectangle {
        id: lockCard
        anchors.centerIn: parent
        width: Math.min(440, parent.width - 48)
        height: card.implicitHeight + 56
        color: Theme.panel
        border.color: Theme.borderStrong
        FloatShadow { anchors.fill: parent; z: -1; depth: 0.8 }
        Rectangle { width: parent.width; height: 2; color: Theme.green }

        ColumnLayout {
            id: card
            anchors.fill: parent
            anchors.margins: 28
            spacing: 16

            Image {
                source: "qrc:/qt/qml/BeldexGui/images/logo-icon.png"
                sourceSize.height: 44
                Layout.alignment: Qt.AlignHCenter
            }
            Text {
                text: qsTr("Wallet locked")
                color: Theme.text
                font.family: Theme.display
                font.pixelSize: 15
                font.letterSpacing: Theme.headingSpacing
                font.capitalization: Font.AllUppercase
                renderType: Text.NativeRendering
                Layout.alignment: Qt.AlignHCenter
            }
            Mono {
                text: root.w ? root.w.name + " · " + root.w.netName.toLowerCase() : ""
                color: Theme.textDim
                font.pixelSize: 12
                Layout.alignment: Qt.AlignHCenter
            }
            BdxTextField {
                id: pw
                label: qsTr("Password")
                echoMode: TextInput.Password
                enabled: !Security.checking
                onAccepted: root.submit()
            }
            BdxButton {
                text: Security.checking ? qsTr("Checking…") : /*: button: unlocks the wallet */ qsTr("Unlock")
                variant: "primary"
                enabled: !Security.checking
                Layout.fillWidth: true
                onClicked: root.submit()
            }
            BdxButton {
                visible: root.bio
                //: %1 is the way to unlock: fingerprint, Windows Hello or Touch ID
                text: Security.biometricBusy ? qsTr("Waiting for %1…").arg(App.biometricWord)
                                             : /*: button; %1 is the way to unlock: Fingerprint, Windows Hello or Touch ID */ qsTr("Unlock with %1").arg(App.biometricLabel)
                variant: "accent"
                enabled: !Security.biometricBusy && !Security.checking
                Layout.fillWidth: true
                onClicked: { message.text = ""; Security.unlockWithBiometric() }
            }
            Mono {
                id: message
                text: ""
                visible: text.length > 0
                color: Security.biometricBusy || root.bioError ? Theme.textDim : Theme.red
                font.pixelSize: 12
                wrapMode: Text.WordWrap
                horizontalAlignment: Text.AlignHCenter
                Layout.fillWidth: true
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border }
            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                spacing: 10
                BdxButton {
                    text: qsTr("Forgot password?")
                    compact: true
                    onClicked: { Security.cancelBiometric(); App.recoverPath = root.w.path; WalletManager.closeWallet() }
                }
                BdxButton {
                    text: qsTr("Close wallet")
                    compact: true
                    onClicked: { Security.cancelBiometric(); WalletManager.closeWallet() }
                }
            }
        }
    }
    }
}

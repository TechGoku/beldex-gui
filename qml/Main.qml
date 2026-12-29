import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import BeldexGui

ApplicationWindow {
    id: window
    width: 1320
    height: 880
    minimumWidth: 1040
    minimumHeight: 700
    visible: true
    color: Theme.bg
    //: The name of this app, in the window title
    title: qsTr("Beldex Wallet") + (WalletManager.walletOpen ? " — " + WalletManager.wallet.name : "")

    // Switching wallets shows "Opening …" between the two, never the start screen.
    readonly property bool switching: WalletManager.switchingTo.length > 0 && !WalletManager.walletOpen
    readonly property bool showWizard: (!WalletManager.walletOpen && !switching) || App.wizardHold

    DotBackground { anchors.fill: parent }
    Component.onCompleted: {
        App.backdropSource = window.contentItem   // frosted backdrop behind dialogs
        Qt.callLater(() => Security.setTitleBarDark(!Theme.light))
    }
    // The title bar follows the theme where the system allows it (GNOME on X11, Windows).
    Connections {
        target: Theme
        function onLightChanged() { Security.setTitleBarDark(!Theme.light) }
    }

    // Theme change: snapshot the window, switch the colours underneath, fade the snapshot out.
    function crossfade(change) {
        if (Theme.reduceMotion || !window.visible) { change(); return }
        const ok = window.contentItem.grabToImage(r => {
            themeSnap.source = r.url
            themeSnap.opacity = 1
            change()
            themeFade.restart()
        })
        if (!ok) change()
    }
    Connections {
        target: App
        function onThemeChangeRequested(mode) { window.crossfade(() => App.settings.theme = mode) }
    }
    Image {
        id: themeSnap
        anchors.fill: parent
        z: 9999
        opacity: 0
        visible: opacity > 0
        cache: false
        smooth: false
        NumberAnimation {
            id: themeFade
            target: themeSnap
            property: "opacity"
            from: 1
            to: 0
            duration: Theme.durSlow
            easing.type: Theme.easeOut
            onFinished: themeSnap.source = ""   // give the snapshot's memory back
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Demo builds must never be mistaken for a real wallet.
        Rectangle {
            visible: WalletManager.isDemo
            Layout.fillWidth: true
            implicitHeight: 28
            color: Theme.demoBanner
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.amber }
            Mono {
                anchors.centerIn: parent
                text: qsTr("DEMO BUILD · simulated wallet, no connection to the Beldex network · do not use real seeds")
                color: Theme.amber
                font.pixelSize: 11
            }
        }

        Loader {
            Layout.fillWidth: true
            Layout.fillHeight: true
            sourceComponent: window.switching ? switchingComponent : window.showWizard ? wizardComponent : shellComponent
        }
    }

    Component { id: wizardComponent; Wizard {} }
    Component { id: shellComponent; WalletShell {} }
    Component {
        id: switchingComponent
        Item {
            Column {
                anchors.centerIn: parent
                spacing: 14
                Image {
                    anchors.horizontalCenter: parent.horizontalCenter
                    source: "qrc:/qt/qml/BeldexGui/images/logo-icon.png"
                    sourceSize.height: 48
                    RotationAnimator on rotation { running: true; from: 0; to: 360; duration: 2400; loops: Animation.Infinite }
                }
                Mono {
                    anchors.horizontalCenter: parent.horizontalCenter
                    //: %1 is a wallet's name
                    text: qsTr("Opening %1…").arg(WalletManager.switchingTo)
                    color: Theme.green
                    font.pixelSize: 14
                }
                Mono {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: WalletManager.closing ? qsTr("Saving the previous wallet") : " "
                    color: Theme.textFaint
                    font.pixelSize: 11
                }
            }
        }
    }

    // --- global services ---------------------------------------------------------------------
    Toasts { id: toasts; anchors.fill: parent; z: 100 }
    ConfirmTxDialog { id: confirmDialog; objectName: "confirmDialog" }
    PasswordDialog { id: passwordDialog }
    TxDetailsDialog { id: txDetails }
    NetworkSwitchDialog { id: networkDialog }
    SetPasswordDialog { id: setPasswordDialog }
    LockScreen { id: lockScreen }

    Connections {
        target: Security
        // Locking drops anything in progress that shows wallet data or could spend: a pending transaction is discarded.
        function onLockedChanged() {
            if (!Security.locked) {
                Security.checkPasswordMissing()
                return
            }
            confirmDialog.close()
            passwordDialog.close()
            txDetails.close()
            networkDialog.close()
            setPasswordDialog.close()
        }
        function onQuickUnlockRemembered(ok, message) {
            //: %1 is the unlock method, e.g. fingerprint
            toasts.show(ok ? qsTr("Next time, open this wallet with your %1").arg(App.biometricWord)
                           /*: %1 is the unlock method, e.g. fingerprint; %2 is the reason */
                           : qsTr("Opening with %1 was not set up: %2").arg(App.biometricWord).arg(message), ok ? "ok" : "info")
        }
        function onPasswordMissing() { if (!Security.locked) setPasswordDialog.open() }
        function onApprovalFailed(message) { if (!confirmDialog.opened) toasts.show(message, "error") }
    }

    Connections {
        target: App
        function onToastRequested(text, tone) { toasts.show(text, tone) }
        function onPasswordRequested(message, callback) { passwordDialog.ask(message, callback) }
        function onTxDetailsRequested(tx) { txDetails.show(tx) }
        function onNetworkSwitchRequested() { networkDialog.show() }
    }

    Connections {
        target: WalletManager
        function onWalletError(message) { toasts.show(message, "error") }
        function onWalletNotice(message, tone) { toasts.show(message, tone) }
        // Dialogs may hold objects owned by the wallet that was just closed.
        function onWalletClosed() {
            App.nodeState = ""
            confirmDialog.tx = null
            confirmDialog.close()
            txDetails.close()
            passwordDialog.close()
            networkDialog.close()
            setPasswordDialog.close()
        }
        function onWalletOpened() {
            if (window.quitting) return   // quitWatch closes it again
            App.settings.lastWalletPath = WalletManager.wallet.path
            App.rememberWallet(WalletManager.wallet.path)
            App.page = "overview"
            App.connectWallet()
            Security.resetIdle()
            Security.checkPasswordMissing()
        }
    }

    Connections {
        target: WalletManager.wallet
        ignoreUnknownSignals: true
        function onError(message) { toasts.show(message, "error") }
        function onInfo(message) { toasts.show(message, "info") }
        function onTransactionCreated(tx) {
            // Prepared before the lock, or while another one is being confirmed: neither may replace what is on screen.
            if (Security.locked || confirmDialog.visible || window.quitting) {
                WalletManager.wallet.discardTransaction(tx)
                if (!Security.locked) toasts.show(qsTr("Finish the open transaction first, then try again"), "info")
                return
            }
            confirmDialog.show(tx)
        }
        function onTransactionCommitted(success, message, txids) {
            toasts.show(success ? message + (txids.length ? " · " + txids[0].slice(0, 12) + "…" : "") : message,
                        success ? "ok" : "error")
        }
        function onMoneyReceived(txid, amount, unit) {
            //: %1 is an amount, %2 its unit (BDX or a token's name)
            if (!Security.locked) toasts.show(amount.length ? qsTr("Received %1 %2").arg(App.money(amount)).arg(unit) : qsTr("Received a token payment"), "ok")
        }
    }

    // Quitting saves the wallet and stops a local node we started. Both take seconds, so do them in the
    // background behind a "shutting down" screen instead of freezing the window, then quit.
    property bool quitting: false
    onClosing: close => {
        if (quitting)
            return                      // second close request: let it go
        if (!WalletManager.walletOpen && !WalletManager.closing && !WalletManager.busy && !DaemonManager.ownsProcess)
            return
        close.accepted = false
        quitting = true
        WalletManager.closeWallet()
        if (DaemonManager.ownsProcess)
            DaemonManager.stop()
        quitWatch.start()
    }
    Timer {
        id: quitWatch
        interval: 150
        repeat: true
        onTriggered: {
            // A wallet that was still opening (or being restored) when the window closed: let it finish, then close it.
            if (WalletManager.walletOpen) WalletManager.closeWallet()
            else if (!WalletManager.closing && !WalletManager.busy && !DaemonManager.ownsProcess) Qt.quit()
        }
    }
    Rectangle {
        anchors.fill: parent
        visible: window.quitting
        z: 200
        color: Qt.rgba(Theme.bg.r, Theme.bg.g, Theme.bg.b, 0.94)
        MouseArea { anchors.fill: parent }   // swallow input while shutting down
        Column {
            anchors.centerIn: parent
            spacing: 14
            Image {
                anchors.horizontalCenter: parent.horizontalCenter
                source: "qrc:/qt/qml/BeldexGui/images/logo-icon.png"
                sourceSize.height: 56
                RotationAnimator on rotation { running: window.quitting; from: 0; to: 360; duration: 2400; loops: Animation.Infinite }
            }
            Mono {
                anchors.horizontalCenter: parent.horizontalCenter
                text: WalletManager.closing || WalletManager.walletOpen ? qsTr("Saving wallet…")
                    : WalletManager.busy ? WalletManager.busyText
                    : DaemonManager.ownsProcess ? qsTr("Stopping local node…") : /*: The app is closing */ qsTr("Closing…")
                color: Theme.green
                font.pixelSize: 14
            }
        }
    }
}

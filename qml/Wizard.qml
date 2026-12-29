import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import BeldexGui

// First-run / no-wallet flow: create, restore (seed or keys), open. After "create" it keeps
// the wallet behind the seed backup + verification steps before showing the wallet.
Item {
    id: wiz
    objectName: "wizard"  // the screenshot tour opens its steps
    property string step: App.wizardHold && WalletManager.newWalletSeed.length > 0 ? "seed" : "home"
    // Mainnet only unless test networks are enabled (WalletManager.showTestNetworks).
    property int net: WalletManager.showTestNetworks ? App.settings.netType : 0
    property var wallets: listWallets()
    property string openPath: ""
    property var verifyIdx: []
    // Recovery of a wallet whose password is lost ({path, dir, name, address, inPlace}), or null. In place, the
    // restore takes the old wallet's name and folder, and the old files go to the trash once it opens.
    property var recover: null

    readonly property var seedWords: WalletManager.newWalletSeed.split(" ").filter(s => s.length > 0)

    opacity: 0   // fades in (set to 1 in Component.onCompleted below)
    Behavior on opacity { NumberAnimation { duration: Theme.durSlow; easing.type: Theme.easeOut } }

    // Recent wallets (wherever they live) first, then the wallets folder's.
    function listWallets() {
        const last = App.settings.lastWalletPath
        return App.knownWallets().map(w => ({ name: w.name, path: w.path, net: w.net,
                                              modified: w.path === last ? "last used" : w.modified }))
    }
    function refreshWallets() { wallets = listWallets() }
    function pickVerifyWords() {
        if (seedWords.length < 3) return
        const idx = []
        while (idx.length < 3) {
            const i = Math.floor(Math.random() * seedWords.length)
            if (idx.indexOf(i) < 0) idx.push(i)
        }
        verifyIdx = idx.sort((a, b) => a - b)
    }
    function finish() {
        WalletManager.clearNewWalletSeed()
        App.wizardHold = false
        gc()   // the seed words were in this view's strings
    }
    function nameError(name) {
        if (name.length === 0) return ""
        if (!/^[A-Za-z0-9 _.-]+$/.test(name)) return "Use letters, numbers, space, dot, dash or underscore"
        if (name[0] === "." && !(recover && recover.inPlace && name === recover.name)) return "The name can't start with a dot"
        if (recover && recover.inPlace && name === recover.name) return ""
        if (WalletManager.walletExists(WalletManager.walletPath(App.walletDir, name))) return "A wallet with this name already exists"
        return ""
    }

    // A typed date fills in its block; one without an answer says so and leaves the block alone.
    function dateToHeight(date, height) {
        date.error = ""
        if (!/^\d{4}-\d{2}-\d{2}$/.test(date.text)) return
        const h = WalletManager.estimateHeightForDate(net, date.text)
        if (h >= 0) height.text = String(h)
        else date.error = "Enter a date in the past"
    }

    function startRecovery(path, toStep) {
        const t = WalletManager.recoveryTarget(path)
        recover = { path: path, dir: t.dir, name: t.name, address: t.address, inPlace: t.inPlace }
        // The wallet's own network, from its address, whatever the network chips say.
        for (let n = 0; n < 3; ++n)
            if (t.address.length > 0 && WalletManager.addressValid(t.address, n)) { net = n; break }
        let name = t.name
        if (!t.inPlace || !/^[A-Za-z0-9 _.-]+$/.test(name)) {
            name = name.replace(/[^A-Za-z0-9 _.-]/g, "_")
            const base = name
            for (let i = 2; nameError(name) !== ""; ++i) name = base + "-" + i
        }
        rName.text = name
        kName.text = name
        kAddr.text = t.address
        step = toStep
    }
    // Before a restore: in-place recovery moves the old files aside (WalletManager puts them back if it fails).
    function restoreDir() {
        if (recover && recover.inPlace) {
            const e = WalletManager.setAsideWallet(recover.path)
            if (e.length > 0) { App.toast(e, "error"); return "" }
            return recover.dir
        }
        return App.walletDir
    }

    // The seed must not end up in a screenshot, a screen recording or a shared screen (Windows honours this).
    function updateCaptureBlock() { Security.setScreenCaptureBlocked(step === "seed" || step === "verify" || step === "restoreSeed" || step === "restoreKeys") }
    onNetChanged: netChips.current = net   // a click on the chips replaces their binding
    onStepChanged: {
        updateCaptureBlock()
        if (step === "home") {
            recover = null
            net = WalletManager.showTestNetworks ? App.settings.netType : 0   // a recovery may have changed it
        }
        stepEnter.restart()
        wizFlick.contentY = 0   // a new step starts at its top
    }
    // Each step fades in while settling upwards, like the pages of the wallet.
    ParallelAnimation {
        id: stepEnter
        NumberAnimation { target: col; property: "opacity"; from: 0; to: 1; duration: Theme.durMed; easing.type: Theme.easeOut }
        NumberAnimation { target: col; property: "y"; from: 66; to: 56; duration: Theme.durMed; easing.type: Theme.easeOut }
    }
    Component.onCompleted: {
        opacity = 1
        updateCaptureBlock()
        if (App.recoverPath.length > 0) {   // "Forgot password?" on the lock screen
            const p = App.recoverPath
            App.recoverPath = ""
            Qt.callLater(() => recoverDialog.openFor(p))
        }
        if (App.deletePath.length > 0) {
            const d = App.deletePath
            App.deletePath = ""
            Qt.callLater(() => deleteDialog.openFor(d))
        }
    }
    Component.onDestruction: Security.setScreenCaptureBlocked(false)

    Connections {
        target: WalletManager
        function onWalletError(message) { App.wizardHold = false }
        function onWalletOpened() { if (App.wizardHold) wiz.step = "seed" }
        // Closed from the lock screen while the new seed was on screen: back to the start, not an empty seed page.
        function onWalletChanged() {
            if (WalletManager.walletOpen || (wiz.step !== "seed" && wiz.step !== "verify")) return
            App.wizardHold = false
            wiz.step = "home"
            wiz.refreshWallets()
            if (App.recoverPath.length > 0) {
                const p = App.recoverPath
                App.recoverPath = ""
                Qt.callLater(() => recoverDialog.openFor(p))
            }
        }
    }
    Connections {
        target: Security
        function onLockedChanged() { if (!Security.locked) wiz.updateCaptureBlock() }   // locking lifted it
    }

    Flickable {
        id: wizFlick
        anchors.fill: parent
        contentHeight: col.implicitHeight + 120
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: BdxScrollBar {}
        SmoothScroll { flickable: wizFlick }

        ColumnLayout {
            id: col
            width: Math.min(parent.width - Theme.gutter * 2, 1040)
            x: (parent.width - width) / 2
            y: 56
            spacing: 26

            RowLayout {
                Layout.fillWidth: true
                Image {
                    source: "qrc:/qt/qml/BeldexGui/images/logo-wordmark.png"
                    sourceSize.height: 30
                    Layout.preferredHeight: 30
                    fillMode: Image.PreserveAspectFit
                    mipmap: true
                }
                Item { Layout.fillWidth: true }
                ChipGroup {
                    id: netChips
                    visible: wiz.step === "home" && WalletManager.showTestNetworks
                    current: wiz.net
                    model: [{ value: 0, label: "Mainnet" }, { value: 1, label: "Testnet" }, { value: 2, label: "Devnet" }]
                    onPicked: v => { wiz.net = v; App.settings.netType = v }
                }
            }

            PageTitle {
                Layout.fillWidth: true
                title: ({ home: "Beldex wallet", create: "Create wallet", seed: "Your recovery seed",
                          verify: "Verify your seed", restoreSeed: "Restore from seed",
                          restoreKeys: "Restore from keys" })[wiz.step] || ""
                subtitle: wiz.step === "home"
                          ? "Private, untraceable BDX. Wallets are stored in " + WalletManager.prettyPath(App.walletDir)
                          : (WalletManager.walletOpen ? WalletManager.wallet.netName : App.netNames[wiz.net]) + " · " + WalletManager.prettyPath(App.walletDir)
            }

            // ---------------------------------------------------------------- home
            ColumnLayout {
                visible: wiz.step === "home"
                spacing: 26
                Layout.fillWidth: true

                StatGrid {
                    Layout.fillWidth: true
                    columns: 3
                    Repeater {
                        model: [
                            { step: "create", label: "New", title: "Create wallet", text: "Generate a new wallet and a 25-word recovery seed." },
                            { step: "restoreSeed", label: "Restore", title: "From seed", text: "Recover a wallet from its 25-word mnemonic seed." },
                            { step: "restoreKeys", label: "Restore", title: "From keys", text: "Recover from address + private keys, or make a view-only wallet." }
                        ]
                        delegate: Rectangle {
                            required property var modelData
                            Layout.fillWidth: true
                            Layout.preferredWidth: 100
                            implicitHeight: 150
                            color: optMouse.containsMouse ? Theme.rowHover : Theme.panel   // (was a fixed near-black, wrong in light)
                            Behavior on color { ColorAnimation { duration: Theme.durFast } }
                            Rectangle {
                                width: parent.width
                                height: 2
                                color: Theme.green
                                opacity: optMouse.containsMouse ? 1 : 0
                                Behavior on opacity { NumberAnimation { duration: Theme.durMed; easing.type: Theme.easeOut } }
                            }
                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: 20
                                spacing: 10
                                Caption { text: modelData.label }
                                Text {
                                    text: modelData.title
                                    color: optMouse.containsMouse ? Theme.green : Theme.text
                                    Behavior on color { ColorAnimation { duration: Theme.durMed } }
                                    font.family: Theme.display
                                    font.pixelSize: 16
                                    font.letterSpacing: 1.2
                                    font.capitalization: Font.AllUppercase
                                    renderType: Text.NativeRendering
                                }
                                Mono { text: modelData.text; color: Theme.textDim; wrapMode: Text.WordWrap; Layout.fillWidth: true; font.pixelSize: 11 }
                                Item { Layout.fillHeight: true }
                            }
                            MouseArea {
                                id: optMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: wiz.step = modelData.step
                            }
                        }
                    }
                }

                Panel {
                    title: "Open a wallet"
                    note: wiz.wallets.length + " found"
                    contentPadding: 0
                    spacing: 0
                    Layout.fillWidth: true
                    headerExtra: [
                        BdxButton { compact: true; text: "Browse…"; onClicked: fileDialog.open() },
                        BdxButton { compact: true; text: "Folder…"; onClicked: folderDialog.open() }
                    ]

                    Repeater {
                        model: wiz.wallets
                        delegate: Rectangle {
                            id: wrow
                            required property var modelData
                            Layout.fillWidth: true
                            implicitHeight: 52
                            color: rowMouse.containsMouse ? Theme.rowHover : "transparent"
                            Behavior on color { ColorAnimation { duration: Theme.durFast } }
                            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
                            MouseArea {
                                id: rowMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: { wiz.openPath = wrow.modelData.path; openDialog.open() }
                            }
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: Theme.pad
                                anchors.rightMargin: Theme.pad
                                spacing: 14
                                Mono { text: wrow.modelData.name; color: Theme.green; font.bold: true; Layout.preferredWidth: 220; elide: Text.ElideRight }
                                Mono { text: WalletManager.prettyPath(wrow.modelData.path); color: Theme.textFaint; elide: Text.ElideMiddle; Layout.fillWidth: true; font.pixelSize: 11 }
                                Mono { text: wrow.modelData.modified; color: Theme.textDim; font.pixelSize: 11 }
                                BdxButton { compact: true; text: "Delete"; variant: "danger"; onClicked: deleteDialog.openFor(wrow.modelData.path) }
                                BdxButton { compact: true; text: "Open"; variant: "accent"; onClicked: { wiz.openPath = wrow.modelData.path; openDialog.open() } }
                            }
                        }
                    }
                    Mono {
                        visible: wiz.wallets.length === 0
                        text: "No wallets in this folder yet."
                        color: Theme.textFaint
                        font.italic: true
                        Layout.margins: Theme.pad
                    }
                }
            }

            // ---------------------------------------------------------------- create
            Panel {
                visible: wiz.step === "create"
                title: "Name & password"
                Layout.fillWidth: true
                Layout.maximumWidth: 620

                BdxTextField { id: cName; label: "Wallet name"; placeholderText: "my-beldex-wallet"; error: wiz.nameError(text) }
                NewPasswordFields { id: cPass; onAccepted: if (createBtn.enabled) createBtn.clicked() }
                Mono {
                    text: "The password encrypts this wallet on this computer and is asked for when you open it or unlock "
                        + "the app. Nobody can recover it for you, but your 25-word seed can always restore the wallet."
                    color: Theme.textFaint
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                RowLayout {
                    BdxButton { text: "Back"; onClicked: wiz.step = "home" }
                    Item { Layout.fillWidth: true }
                    BdxButton {
                        id: createBtn
                        text: WalletManager.busy ? WalletManager.busyText : "Create wallet"
                        variant: "primary"
                        enabled: cName.text.length > 0 && wiz.nameError(cName.text) === "" && cPass.valid && !WalletManager.busy
                        onClicked: {
                            App.wizardHold = true
                            WalletManager.createWallet(App.walletDir, cName.text.trim(), cPass.password, wiz.net)
                            cPass.clear()
                        }
                    }
                }
            }

            // ---------------------------------------------------------------- seed
            Panel {
                visible: wiz.step === "seed"
                title: "Write these 25 words down, in order"
                note: "offline · on paper"
                Layout.fillWidth: true

                Mono {
                    text: "Anyone with this seed can spend your BDX. Never type it into a website or share it — Beldex support will never ask for it."
                    color: Theme.amber
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                GridLayout {
                    columns: 5
                    columnSpacing: 1
                    rowSpacing: 1
                    Layout.fillWidth: true
                    Repeater {
                        model: wiz.seedWords
                        delegate: Rectangle {
                            required property string modelData
                            required property int index
                            Layout.fillWidth: true
                            implicitHeight: 44
                            color: Theme.fieldBg
                            border.color: Theme.border
                            Row {
                                anchors.verticalCenter: parent.verticalCenter
                                x: 14
                                spacing: 10
                                Mono { text: String(index + 1).padStart(2, "0"); color: Theme.textFaint }
                                Mono { text: modelData; color: Theme.text; font.bold: true; font.pixelSize: 13 }
                            }
                        }
                    }
                }
                RowLayout {
                    BdxButton { text: "Copy seed"; onClicked: { WalletManager.copySecretToClipboard(WalletManager.newWalletSeed); App.toast("Seed copied. The clipboard is cleared in 1 minute.", "info") } }
                    Item { Layout.fillWidth: true }
                    BdxButton {
                        text: "I've written it down"
                        variant: "primary"
                        onClicked: { wiz.pickVerifyWords(); v0.text = ""; v1.text = ""; v2.text = ""; wiz.step = "verify" }
                    }
                }
            }

            // ---------------------------------------------------------------- verify
            Panel {
                id: verifyPanel
                visible: wiz.step === "verify"
                title: "Enter the requested words"
                Layout.fillWidth: true
                Layout.maximumWidth: 620

                readonly property bool allOk: wiz.verifyIdx.length === 3
                    && v0.text.trim().toLowerCase() === wiz.seedWords[wiz.verifyIdx[0]]
                    && v1.text.trim().toLowerCase() === wiz.seedWords[wiz.verifyIdx[1]]
                    && v2.text.trim().toLowerCase() === wiz.seedWords[wiz.verifyIdx[2]]

                BdxTextField { id: v0; label: "Word #" + (wiz.verifyIdx[0] + 1) }
                BdxTextField { id: v1; label: "Word #" + (wiz.verifyIdx[1] + 1) }
                BdxTextField { id: v2; label: "Word #" + (wiz.verifyIdx[2] + 1) }
                RowLayout {
                    BdxButton { text: "Show seed again"; onClicked: wiz.step = "seed" }
                    Item { Layout.fillWidth: true }
                    BdxButton { text: "Open wallet"; variant: "primary"; enabled: verifyPanel.allOk; onClicked: wiz.finish() }
                }
            }

            // ---------------------------------------------------------------- restore from seed
            Panel {
                visible: wiz.step === "restoreSeed"
                title: "Seed & restore height"
                Layout.fillWidth: true
                Layout.maximumWidth: 760
                Mono {
                    visible: wiz.recover !== null
                    text: !wiz.recover ? "" : wiz.recover.inPlace
                          ? "Recovering \"" + wiz.recover.name + "\" with a new password. Its old file is set aside, and moved to the trash once the restored wallet opens with the same address."
                          : "Recovering " + WalletManager.prettyPath(wiz.recover.path) + " into the wallets folder with a new password. The old file stays where it is; delete it from the wallet list when you are done."
                    color: Theme.amber
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }

                BdxTextArea {
                    id: rSeed
                    label: "25-word mnemonic seed"
                    placeholderText: "word1 word2 word3 …"
                    readonly property int words: text.trim().split(/\s+/).filter(s => s.length).length
                    help: words + " / 25 words"
                    error: words > 25 ? "Too many words" : ""
                }
                BdxTextField { id: rOffset; label: "Seed offset passphrase (optional)"; echoMode: TextInput.Password; help: "Only if you created the wallet with a seed offset." }
                RowLayout {
                    spacing: 12
                    BdxTextField {
                        id: rHeight
                        label: "Restore height"
                        placeholderText: "0"
                        validator: IntValidator { bottom: 0 }
                        help: Number(text || 0) > 0 ? "Block height or date of your first transaction. Speeds up sync a lot."
                              : "Empty scans the whole chain, which can take an hour or more on mainnet. A date before your first transaction is much faster."
                        Layout.fillWidth: true
                    }
                    BdxTextField {
                        id: rDate
                        visible: wiz.net === 0   // dates can only be turned into blocks on mainnet
                        label: "Or date"
                        placeholderText: "YYYY-MM-DD"
                        Layout.preferredWidth: 230
                        Layout.alignment: Qt.AlignTop
                        field.onTextEdited: {
                            wiz.dateToHeight(rDate, rHeight)
                        }
                    }
                }
                BdxTextField { id: rName; label: "Wallet name"; error: wiz.nameError(text); readOnly: wiz.recover !== null && wiz.recover.inPlace }
                NewPasswordFields { id: rPass; label: "New password"; sideBySide: true }
                RowLayout {
                    BdxButton { text: "Back"; onClicked: wiz.step = "home" }
                    Item { Layout.fillWidth: true }
                    BdxButton {
                        text: WalletManager.busy ? WalletManager.busyText : "Restore wallet"
                        variant: "primary"
                        enabled: rSeed.words === 25 && rName.text.length > 0 && wiz.nameError(rName.text) === "" && rPass.valid && !WalletManager.busy
                        onClicked: {
                            const dir = wiz.restoreDir()
                            if (dir.length === 0) return
                            WalletManager.restoreFromSeed(dir, rName.text.trim(), rPass.password, rSeed.text.trim().toLowerCase(),
                                                          wiz.net, Number(rHeight.text || 0), rOffset.text)
                            // The seed and offset have been handed over: don't leave them in the form.
                            rSeed.text = ""
                            rOffset.text = ""
                            rPass.clear()
                        }
                    }
                }
            }

            // ---------------------------------------------------------------- restore from keys
            Panel {
                visible: wiz.step === "restoreKeys"
                title: "Address & keys"
                Layout.fillWidth: true
                Layout.maximumWidth: 760
                Mono {
                    visible: wiz.recover !== null
                    text: !wiz.recover ? "" : wiz.recover.inPlace
                          ? "Recovering \"" + wiz.recover.name + "\" with a new password. Its old file is set aside, and moved to the trash once the restored wallet opens with the same address."
                          : "Recovering " + WalletManager.prettyPath(wiz.recover.path) + " into the wallets folder with a new password. The old file stays where it is; delete it from the wallet list when you are done."
                    color: Theme.amber
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }

                BdxTextField {
                    id: kAddr
                    label: "Primary address"
                    monoSmall: true
                    error: text.length > 0 && !WalletManager.addressValid(text, wiz.net) ? "Not a valid " + App.netNames[wiz.net].toLowerCase() + " address"
                           : wiz.recover && wiz.recover.inPlace && wiz.recover.address.length > 0 && text.trim() !== wiz.recover.address
                             ? "This is not the address of \"" + wiz.recover.name + "\"" : ""
                }
                BdxTextField { id: kView; label: "Secret view key"; monoSmall: true; error: text.length > 0 && !/^[0-9a-fA-F]{64}$/.test(text) ? "64 hex characters" : "" }
                BdxTextField {
                    id: kSpend
                    label: "Secret spend key (leave empty for a view-only wallet)"
                    monoSmall: true
                    error: text.length > 0 && !/^[0-9a-fA-F]{64}$/.test(text) ? "64 hex characters" : ""
                }
                RowLayout {
                    spacing: 12
                    BdxTextField {
                        id: kHeight
                        label: "Restore height"
                        placeholderText: "0"
                        validator: IntValidator { bottom: 0 }
                        help: Number(text || 0) > 0 ? "Block height or date of your first transaction. Speeds up sync a lot."
                              : "Empty scans the whole chain, which can take an hour or more on mainnet. A date before your first transaction is much faster."
                        Layout.fillWidth: true
                    }
                    BdxTextField {
                        id: kDate
                        visible: wiz.net === 0
                        label: "Or date"
                        placeholderText: "YYYY-MM-DD"
                        Layout.preferredWidth: 230
                        Layout.alignment: Qt.AlignTop
                        field.onTextEdited: {
                            wiz.dateToHeight(kDate, kHeight)
                        }
                    }
                }
                BdxTextField { id: kName; label: "Wallet name"; error: wiz.nameError(text); readOnly: wiz.recover !== null && wiz.recover.inPlace }
                NewPasswordFields { id: kPass; label: "New password"; sideBySide: true }
                RowLayout {
                    BdxButton { text: "Back"; onClicked: wiz.step = "home" }
                    Item { Layout.fillWidth: true }
                    BdxButton {
                        text: WalletManager.busy ? WalletManager.busyText : (kSpend.text.length ? "Restore wallet" : "Create view-only wallet")
                        variant: "primary"
                        enabled: WalletManager.addressValid(kAddr.text, wiz.net) && /^[0-9a-fA-F]{64}$/.test(kView.text)
                                 && (kSpend.text.length === 0 || /^[0-9a-fA-F]{64}$/.test(kSpend.text))
                                 && kName.text.length > 0 && wiz.nameError(kName.text) === "" && kPass.valid && !WalletManager.busy
                                 && kAddr.error === ""
                        onClicked: {
                            const dir = wiz.restoreDir()
                            if (dir.length === 0) return
                            WalletManager.restoreFromKeys(dir, kName.text.trim(), kPass.password, wiz.net, Number(kHeight.text || 0),
                                                          kAddr.text, kView.text, kSpend.text)
                            kSpend.text = ""
                            kView.text = ""
                            kPass.clear()
                        }
                    }
                }
            }
        }
    }

    // ------------------------------------------------------------------- open dialog
    BdxDialog {
        id: openDialog
        objectName: "openDialog"
        title: "Open wallet"
        dialogWidth: 480
        property int quickRev: 0   // re-evaluates quickUnlockEnabled() after it changes
        readonly property bool quick: Security.biometricAvailable && quickRev >= 0 && Security.quickUnlockEnabled(wiz.openPath)
        // On by default: the first password opening sets it up for the next ones, unless this is unticked.
        readonly property bool offer: Security.biometricAvailable && !quick
        function openWith(p) {
            if (offer && remember.checked && p.length > 0) Security.openAndRemember(wiz.openPath, p, wiz.net)
            else WalletManager.openWallet(wiz.openPath, p, wiz.net)
            close()
        }
        function askFinger() { quickMsg.text = ""; Security.quickUnlock(wiz.openPath, "open", wiz.net) }
        onOpened: {
            openPw.text = ""; openPw.error = ""; quickMsg.text = ""
            remember.checked = !Security.quickUnlockDeclined(wiz.openPath)
            openPw.field.forceActiveFocus()
            if (quick && !Security.biometricModal) askFinger()   // starts by itself, like on the lock screen
        }
        onClosed: { openPw.text = ""; Security.cancelBiometric() }
        Mono { text: WalletManager.prettyPath(wiz.openPath); color: Theme.green; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
        BdxTextField {
            id: openPw
            label: openDialog.quick ? "Password, or " + Security.biometricName.toLowerCase() : "Password"
            echoMode: TextInput.Password
            onAccepted: openBtn.clicked()
        }
        RowLayout {
            visible: openDialog.quick
            spacing: 12
            Layout.fillWidth: true
            BdxButton {
                text: Security.biometricBusy ? "Waiting for " + Security.biometricName.toLowerCase() + "…" : "Use " + Security.biometricName
                variant: "accent"
                enabled: !Security.biometricBusy && !WalletManager.busy
                onClicked: openDialog.askFinger()
            }
            Mono {
                id: quickMsg
                text: ""
                color: Theme.textDim
                font.pixelSize: 11
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
        }
        BdxSwitch {
            id: remember
            visible: openDialog.offer
            text: "Use " + Security.biometricName.toLowerCase() + " next time"
            description: "Opens this wallet with " + Security.biometricName.toLowerCase() + " instead of the password, which is then kept in the system keyring. You can turn this off in Settings."
            Layout.fillWidth: true
            onToggled: Security.setQuickUnlockDeclined(wiz.openPath, !checked)
        }
        Mono {
            visible: Security.capabilitiesKnown && Security.biometricPresent && !Security.secureStoreAvailable
            text: "Opening with " + Security.biometricName.toLowerCase() + " needs a system keyring, and none was found."
            color: Theme.textFaint
            font.pixelSize: 11
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        Connections {
            target: Security
            function onBiometricStateChanged() { if (Security.biometricBusy && Security.biometricPrompt.length) quickMsg.text = Security.biometricPrompt }
            function onQuickUnlockFailed(message) { if (openDialog.opened) quickMsg.text = message }
            function onQuickUnlockChanged() { openDialog.quickRev++ }
        }
        Connections {
            target: WalletManager
            function onBusyChanged() { if (WalletManager.busy && openDialog.opened) openDialog.close() }
        }
        footer: [
            BdxButton { text: "Forgot password?"; compact: true; onClicked: { openDialog.close(); recoverDialog.openFor(wiz.openPath) } },
            Item { Layout.fillWidth: true },
            BdxButton { text: "Cancel"; onClicked: openDialog.close() },
            BdxButton {
                id: openBtn
                text: WalletManager.busy ? "Opening…" : "Open"
                variant: "primary"
                enabled: !WalletManager.busy
                onClicked: { const p = openPw.text; openPw.text = ""; openDialog.openWith(p) }
            }
        ]
    }

    // ------------------------------------------------------------------- forgot password
    BdxDialog {
        id: recoverDialog
        objectName: "recoverDialog"
        title: "Forgot password"
        dialogWidth: 560
        property string path: ""
        function openFor(p) { path = p; open() }
        Mono { text: WalletManager.prettyPath(recoverDialog.path); color: Theme.green; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
        Mono {
            text: "Nobody can recover a wallet password, not even Beldex. Your funds are safe if you have the wallet's 25-word "
                  + "seed or its private keys: restore the wallet with them and choose a new password. Your balance and history "
                  + "come back from the blockchain after a sync.\n\nIf you have neither, the funds in this wallet cannot be recovered. "
                  + "You can still delete it from this computer."
            color: Theme.textDim
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        footer: [
            BdxButton { text: "Delete wallet…"; variant: "danger"; compact: true; onClicked: { recoverDialog.close(); deleteDialog.openFor(recoverDialog.path) } },
            Item { Layout.fillWidth: true },
            BdxButton { text: "Cancel"; onClicked: recoverDialog.close() },
            BdxButton { text: "From keys"; variant: "accent"; onClicked: { recoverDialog.close(); wiz.startRecovery(recoverDialog.path, "restoreKeys") } },
            BdxButton { text: "From seed"; variant: "primary"; onClicked: { recoverDialog.close(); wiz.startRecovery(recoverDialog.path, "restoreSeed") } }
        ]
    }

    // ------------------------------------------------------------------- delete
    BdxDialog {
        id: deleteDialog
        objectName: "deleteDialog"
        title: "Delete wallet"
        dialogWidth: 520
        property string path: ""
        property string name: ""
        property string error: ""
        property bool trashFailed: false
        function openFor(p) {
            path = p
            name = WalletManager.recoveryTarget(p).name
            error = ""
            trashFailed = false
            confirmName.text = ""
            open()
        }
        function run(permanent) {
            const e = WalletManager.deleteWallet(path, permanent)
            if (e.length > 0) { error = e; trashFailed = !permanent; return }
            Security.disableQuickUnlock(path)
            Security.setQuickUnlockDeclined(path, false)   // a new wallet of this name starts afresh
            if (App.settings.lastWalletPath === path) App.settings.lastWalletPath = ""
            App.toast(permanent ? "Deleted " + name : "Moved " + name + " to the trash", "ok")
            close()
            wiz.refreshWallets()
        }
        onOpened: confirmName.field.forceActiveFocus()
        Mono { text: WalletManager.prettyPath(deleteDialog.path); color: Theme.green; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
        Mono {
            text: "This removes the wallet's files from this computer (to the trash, so you can still undo it there). "
                  + "Funds stay on the blockchain: only the 25-word seed or the private keys can bring them back. "
                  + "Make sure you have them before you delete a wallet that holds BDX."
            color: Theme.textDim
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        BdxTextField {
            id: confirmName
            label: "Type \"" + deleteDialog.name + "\" to confirm"
            error: deleteDialog.error
            onAccepted: if (text === deleteDialog.name && !WalletManager.closing) deleteDialog.run(false)
        }
        footer: [
            Item { Layout.fillWidth: true },
            BdxButton { text: "Cancel"; onClicked: deleteDialog.close() },
            BdxButton {
                visible: deleteDialog.trashFailed
                text: "Delete permanently"
                variant: "danger"
                enabled: confirmName.text === deleteDialog.name && !WalletManager.closing
                onClicked: deleteDialog.run(true)
            },
            BdxButton {
                text: "Move to trash"
                variant: "danger"
                enabled: confirmName.text === deleteDialog.name && !WalletManager.closing
                onClicked: deleteDialog.run(false)
            }
        ]
    }

    FileDialog {
        id: fileDialog
        title: "Choose a Beldex wallet"
        nameFilters: ["Wallet keys (*.keys)", "All files (*)"]
        currentFolder: WalletManager.localFileToUrl(App.walletDir)
        onAccepted: { wiz.openPath = WalletManager.urlToLocalFile(selectedFile).replace(/\.keys$/, ""); openDialog.open() }
    }
    FolderDialog {
        id: folderDialog
        title: "Wallet folder"
        currentFolder: WalletManager.localFileToUrl(App.walletDir)
        onAccepted: { App.settings.walletDir = WalletManager.urlToLocalFile(selectedFolder); wiz.refreshWallets() }
    }

    Rectangle {
        anchors.fill: parent
        visible: WalletManager.busy
        color: Theme.light ? Qt.rgba(0.1, 0.12, 0.11, 0.3) : Qt.rgba(0, 0, 0, 0.6)
        MouseArea { anchors.fill: parent }
        Mono { anchors.centerIn: parent; text: WalletManager.busyText; color: Theme.green; font.pixelSize: 14 }
    }
}

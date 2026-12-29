import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import BeldexGui

// Open-wallet layout: status strip, header with logo + nav, sync bar, page stack.
ColumnLayout {
    id: shell
    objectName: "walletShell"   // the screenshot tour opens the wallet menu
    spacing: 0
    readonly property var wallet: WalletManager.wallet
    // The wallet fades in when it opens (after the start screen or a switch).
    opacity: 0
    Component.onCompleted: opacity = 1
    Behavior on opacity { NumberAnimation { duration: Theme.durSlow; easing.type: Theme.easeOut } }

    // Same order as the StackLayout below. Tokens exist on testnet only, so mainnet never shows that tab.
    readonly property var allPages: [
        { id: "overview", title: qsTr("Overview") },
        //: Tab: the page for sending coins
        { id: "send", title: qsTr("Send") },
        //: Tab: the page for receiving coins
        { id: "receive", title: qsTr("Receive") },
        { id: "history", title: qsTr("History") },
        { id: "staking", title: qsTr("Master Nodes") },
        { id: "bns", title: "BNS" },
        { id: "tokens", title: qsTr("Tokens") },
        { id: "contacts", title: qsTr("Contacts") },
        { id: "tools", title: qsTr("Tools") },
        { id: "settings", title: qsTr("Settings") }
    ]
    readonly property var pages: allPages.filter(p => p.id !== "tokens" || (wallet && wallet.tokensEnabled))

    // --- status strip (explorer: "BDX Price … Height … ◈ MAINNET") ----------------------------
    Rectangle {
        Layout.fillWidth: true
        implicitHeight: 34
        color: Theme.header
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: Theme.gutter
            anchors.rightMargin: Theme.gutter
            spacing: 22
            Row {
                spacing: 8
                Mono { text: qsTr("Balance:"); color: Theme.textDim; font.pixelSize: 11 }
                Mono { text: shell.wallet.balanceKnown ? App.money(shell.wallet.balance) + " BDX" : "—"; color: shell.wallet.synchronized ? Theme.green : Theme.textDim; font.bold: true; font.pixelSize: 11 }
            }
            Row {
                spacing: 8
                //: Block height of the network
                Mono { text: qsTr("Height:"); color: Theme.textDim; font.pixelSize: 11 }
                Mono { text: shell.wallet.daemonHeight > 0 ? App.fmtHeight(shell.wallet.daemonHeight) : "—"; color: Theme.green; font.bold: true; font.pixelSize: 11 }
            }
            // Gives way when the window is narrow, so the wallet and network buttons stay on screen.
            RowLayout {
                spacing: 8
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Rectangle {
                    implicitWidth: 7; implicitHeight: 7; radius: 3.5
                    color: App.usingLocalNode && !DaemonManager.synchronized ? Theme.amber
                         : shell.wallet.connected ? (shell.wallet.synchronized ? Theme.green : Theme.amber) : App.connecting ? Theme.amber : Theme.red
                }
                Mono {
                    objectName: "statusText"
                    color: Theme.textDim
                    font.pixelSize: 11
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                    text: App.nodeState === "probing" ? qsTr("Finding a node…")
                        : App.usingLocalNode && !DaemonManager.synchronized ? DaemonManager.statusText
                        : shell.wallet.connectionStatus === 2 ? qsTr("Node version mismatch")
                        : !shell.wallet.connected && (App.nodeModeFor(shell.wallet.netType) === "local" || App.nodeModeFor(shell.wallet.netType) === "hybrid") && DaemonManager.lastError.length > 0
                          ? /*: %1 is an error message */ qsTr("Local node: %1").arg(DaemonManager.lastError)
                        : !shell.wallet.connected ? (shell.wallet.busy ? shell.wallet.busyText
                                                   : qsTr("Disconnected") + (App.usingLocalNode ? " · " + /*: Stands alone after a "·", where a node's address could be */ qsTr("local node") : shell.wallet.daemonAddress.length ? " · " + shell.wallet.daemonAddress : ""))
                        : shell.wallet.synchronized ? qsTr("Synced") + " · " + (App.usingLocalNode ? /*: Stands alone after a "·", where a node's address could be */ qsTr("local node") : shell.wallet.daemonAddress)
                          + (App.nodeModeFor(shell.wallet.netType) === "hybrid" && !App.usingLocalNode && DaemonManager.running
                             ? " · " + /*: %1 is how far the local node has synced, in percent */ qsTr("local node %1%").arg(DaemonManager.synchronized ? "100" : App.percent(DaemonManager.targetHeight > 0 ? DaemonManager.syncProgress : -1, 0)) : "")
                        : shell.wallet.restoreBeyondChain ? /*: %1 is a block height */ qsTr("Start block %1 doesn't exist yet · rescan from an earlier one in Settings").arg(App.fmtHeight(shell.wallet.restoreHeight))
                        : shell.wallet.syncProgress < 0
                          ? (shell.wallet.daemonHeight > 0 && shell.wallet.blockHeight > shell.wallet.daemonHeight + 10
                             ? qsTr("The node is behind this wallet") + " · " + App.fmtHeight(shell.wallet.daemonHeight)
                             : shell.wallet.blockHeight > 1 ? /*: %1 is a block height */ qsTr("Checking for new blocks · %1…").arg(App.fmtHeight(shell.wallet.blockHeight))
                             : qsTr("Checking for new blocks…"))
                        // Up to its starting block the wallet only downloads the block list; the scan comes after that.
                        : shell.wallet.blockHeight < shell.wallet.restoreHeight
                          ? (shell.wallet.blockHeight > 1 ? qsTr("Reading the block list") + " · " + App.fmtHeight(shell.wallet.blockHeight) + " / " + App.fmtHeight(shell.wallet.restoreHeight)
                             : qsTr("Reading the block list…"))
                        : /*: %1 is a percentage */ qsTr("Syncing %1%").arg(App.percent(shell.wallet.syncProgress, 1)) + (shell.wallet.blockHeight > 1 ? " · " + App.fmtHeight(shell.wallet.blockHeight) + " / " + App.fmtHeight(shell.wallet.daemonHeight) : "")
                          + (shell.wallet.syncSecondsLeft >= 0 ? " · " + App.fmtTimeLeft(shell.wallet.syncSecondsLeft) : "")
                }
            }
            // Wallet switcher: the other wallets, a password (or fingerprint / Windows Hello) away.
            Rectangle {
                id: walletChip
                objectName: "walletChip"
                implicitHeight: 24
                implicitWidth: Math.min(220, walletChipText.implicitWidth + 22)
                color: walletChipMouse.containsMouse ? Theme.hover : "transparent"
                border.color: Theme.borderStrong
                Accessible.role: Accessible.ButtonMenu
                Accessible.name: qsTr("Switch wallet")
                ToolTip.visible: walletChipMouse.containsMouse
                ToolTip.delay: 700
                ToolTip.text: qsTr("Switch wallet") + " · Ctrl+O"
                MouseArea {
                    id: walletChipMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: shell.openWalletMenu()
                }
                Text {
                    id: walletChipText
                    anchors.centerIn: parent
                    width: Math.min(implicitWidth, 198)
                    elide: Text.ElideMiddle
                    text: shell.wallet.name + "  ▾"
                    color: Theme.text
                    font.family: Theme.mono
                    font.pixelSize: 11
                    renderType: Text.NativeRendering
                }
            }
            // Network badge; click to switch this wallet to another network.
            Rectangle {
                implicitHeight: 24
                implicitWidth: netText.implicitWidth + 22
                color: netMouse.containsMouse ? Theme.hover : "transparent"
                border.color: shell.wallet.netType === 0 ? Theme.green : Theme.amber
                MouseArea {
                    id: netMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: App.switchNetwork()
                }
                Text {
                    id: netText
                    anchors.centerIn: parent
                    text: "◈ " + shell.wallet.netName + "  ▾"
                    color: shell.wallet.netType === 0 ? Theme.green : Theme.amber
                    font.family: Theme.display
                    font.pixelSize: 9
                    font.letterSpacing: 1.8
                    renderType: Text.NativeRendering
                }
            }
        }
    }

    // --- header: logo + nav -------------------------------------------------------------------
    // The nav always fits: it tightens (padding, letter spacing, icon instead of wordmark) as the window narrows,
    // and when even that is not enough the last tabs move into a "More" menu.
    readonly property var navLevels: [
        { pad: 28, ls: 1.9, icon: false },
        { pad: 16, ls: 1.4, icon: false },
        { pad: 12, ls: 1.0, icon: true }
    ]
    readonly property int navSpacing: 4
    function navTabWidth(i, lv) {
        const m = navMeasure.itemAt(i)
        return m ? Math.ceil(m.implicitWidth + lv.ls * pages[i].title.length + lv.pad) : 0
    }
    function navNeed(lv, count, withMore) {
        let w = 0
        for (let i = 0; i < count; ++i) w += navTabWidth(i, lv) + navSpacing
        return w + (withMore ? moreMeasure.implicitWidth + lv.ls * moreMeasure.text.length + lv.pad + 18 : 0)
    }
    function navRoom(lv) {
        return headerBar.width - Theme.gutter * 2 - (lv.icon ? logoIcon.implicitWidth : logoWordmark.implicitWidth)
               - lockButton.implicitWidth - 12 * 3 - (walletName.visible ? walletName.implicitWidth + 12 : 0)
    }
    // {level, shown}: the roomiest level where every tab fits, else the tightest one with as many tabs as fit.
    readonly property var navLayout: {
        const n = navMeasure.count === pages.length ? pages.length : 0
        if (n === 0 || headerBar.width <= 0) return { level: 0, shown: pages.length }
        for (let l = 0; l < navLevels.length; ++l)
            if (navNeed(navLevels[l], n, false) <= navRoom(navLevels[l])) return { level: l, shown: n }
        const lv = navLevels[navLevels.length - 1]
        let k = n - 1
        while (k > 1 && navNeed(lv, k, true) > navRoom(lv)) --k
        return { level: navLevels.length - 1, shown: k }
    }
    readonly property var navLevel: navLevels[navLayout.level]
    readonly property var overflowPages: pages.slice(navLayout.shown)
    readonly property bool overflowActive: overflowPages.some(p => p.id === App.page)

    // Hidden: tab titles at no letter spacing, for the width sums above.
    Repeater {
        id: navMeasure
        model: shell.pages
        delegate: Text {
            required property var modelData
            visible: false
            text: modelData.title
            font.family: Theme.display
            font.pixelSize: 10
            font.weight: Font.DemiBold
            font.capitalization: Font.AllUppercase
        }
    }
    Text {
        id: moreMeasure
        visible: false
        //: Tab that opens a menu with the remaining pages
        text: qsTr("More") + " ▾"
        font.family: Theme.display
        font.pixelSize: 10
        font.weight: Font.DemiBold
        font.capitalization: Font.AllUppercase
    }

    Rectangle {
        id: headerBar
        Layout.fillWidth: true
        implicitHeight: 68
        color: Qt.rgba(Theme.header.r, Theme.header.g, Theme.header.b, 0.92)
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: Theme.gutter
            anchors.rightMargin: Theme.gutter
            spacing: 12

            Item {
                implicitWidth: shell.navLevel.icon ? logoIcon.implicitWidth : logoWordmark.implicitWidth
                implicitHeight: 26
                Image {
                    id: logoWordmark
                    visible: !shell.navLevel.icon
                    source: "qrc:/qt/qml/BeldexGui/images/logo-wordmark.png"
                    sourceSize.height: 26
                    height: 26
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    mipmap: true
                }
                Image {
                    id: logoIcon
                    visible: shell.navLevel.icon
                    source: "qrc:/qt/qml/BeldexGui/images/logo-icon.png"
                    sourceSize.height: 28
                    height: 28
                    anchors.verticalCenter: parent.verticalCenter
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    mipmap: true
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    Accessible.role: Accessible.Button
                    Accessible.name: qsTr("Overview")
                    onClicked: App.go("overview")
                }
            }
            Mono {
                id: walletName
                text: shell.wallet.name
                color: Theme.textFaint
                font.pixelSize: 11
                elide: Text.ElideRight
                Layout.maximumWidth: 160
                visible: shell.width > 1450
            }
            Item { Layout.fillWidth: true }

            // One indicator glides to the tab that is open (it does not jump, and it does not slide in on first show).
            Item {
                id: navBox
                implicitWidth: navRow.implicitWidth
                implicitHeight: navRow.implicitHeight
                Layout.alignment: Qt.AlignVCenter
                readonly property Item activeTab: {
                    if (shell.overflowActive) return moreTab
                    const i = shell.pages.slice(0, shell.navLayout.shown).findIndex(p => p.id === App.page)
                    return i >= 0 && navTabs.count > i ? navTabs.itemAt(i) : null
                }
                property bool ready: false
                Timer { interval: 120; running: true; onTriggered: navBox.ready = true }
                Rectangle {
                    visible: navBox.activeTab !== null
                    x: navBox.activeTab ? navBox.activeTab.x : 0
                    width: navBox.activeTab ? navBox.activeTab.width : 0
                    height: navRow.height
                    color: Theme.greenDim
                    border.width: 1
                    border.color: Theme.borderStrong
                    Behavior on x { enabled: navBox.ready; NumberAnimation { duration: Theme.durSlow; easing.type: Theme.easeOut } }
                    Behavior on width { enabled: navBox.ready; NumberAnimation { duration: Theme.durSlow; easing.type: Theme.easeOut } }
                }
                Row {
                    id: navRow
                    spacing: shell.navSpacing
                    Repeater {
                        id: navTabs
                        model: shell.pages.slice(0, shell.navLayout.shown)
                        delegate: NavTab {
                            required property var modelData
                            required property int index
                            title: modelData.title
                            shortcutHint: "Ctrl+" + (index + 1)
                            active: App.page === modelData.id
                            onClicked: App.go(modelData.id)
                        }
                    }
                    NavTab {
                        id: moreTab
                        objectName: "moreTab"
                        visible: shell.overflowPages.length > 0
                        // Shows the current page's name when it is one of the overflow tabs.
                        title: (shell.overflowActive ? shell.overflowPages.find(p => p.id === App.page).title : qsTr("More")) + " ▾"
                        active: shell.overflowActive
                        onClicked: moreMenu.popup(moreTab, 0, moreTab.height + 6)
                        BdxMenu {
                            id: moreMenu
                            Instantiator {
                                model: shell.overflowPages
                                delegate: BdxMenuItem {
                                    required property var modelData
                                    text: modelData.title
                                    mono: false
                                    active: App.page === modelData.id
                                    onTriggered: App.go(modelData.id)
                                }
                                onObjectAdded: (index, object) => moreMenu.insertItem(index, object)
                                onObjectRemoved: (index, object) => moreMenu.removeItem(object)
                            }
                        }
                    }
                }
            }
            BdxButton {
                id: lockButton
                compact: true
                //: Button (verb): locks the wallet
                text: qsTr("Lock")
                Accessible.name: qsTr("Lock the wallet")
                ToolTip.visible: hovered
                ToolTip.delay: 600
                //: %1 is a number of minutes
                ToolTip.text: (Security.autoLockMinutes > 0 ? qsTr("Lock now (locks by itself after %1 min idle)").arg(Security.autoLockMinutes) : qsTr("Lock now")) + " · Ctrl+L"
                onClicked: Security.lock()
            }
        }
    }

    // Keyboard: Ctrl+L locks, Ctrl+O switches wallet, Ctrl+1 … Ctrl+9 open the tabs in order.
    Shortcut { sequence: "Ctrl+L"; onActivated: Security.lock() }
    Shortcut { sequence: "Ctrl+O"; enabled: !Security.locked; onActivated: shell.openWalletMenu() }

    // --- switching wallets ----------------------------------------------------------------------------------------
    property var otherWallets: []
    function openWalletMenu() {
        const all = App.knownWallets()
        const names = all.map(w => w.name)
        otherWallets = all.filter(w => w.path !== shell.wallet.path).map(w => Object.assign({}, w, {
            label: w.name + (w.net === 1 ? "  ·  testnet" : w.net === 2 ? "  ·  devnet" : "")
                   + (names.filter(n => n === w.name).length > 1 ? "  ·  " + w.folder : "")
        }))
        walletMenu.popup(walletChip, 0, walletChip.height + 4)
    }
    BdxMenu {
        id: walletMenu
        objectName: "walletMenu"
        Instantiator {
            model: shell.otherWallets
            delegate: BdxMenuItem {
                required property var modelData
                text: modelData.label
                onTriggered: switchDialog.openFor(modelData)
            }
            onObjectAdded: (index, object) => walletMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => walletMenu.removeItem(object)
        }
        BdxMenuItem {
            text: qsTr("No other wallets yet")
            enabled: false
            visible: shell.otherWallets.length === 0
            height: visible ? implicitHeight : 0
        }
        MenuSeparator {
            contentItem: Rectangle { implicitHeight: 1; color: Theme.border }
        }
        BdxMenuItem {
            text: qsTr("Add, create or restore a wallet…")
            onTriggered: WalletManager.closeWallet()   // the start screen has all of it
        }
    }

    BdxDialog {
        id: switchDialog
        objectName: "switchDialog"
        property var target: ({})
        property string error: ""
        property bool checking: false
        property int quickRev: 0
        readonly property bool quick: Security.biometricAvailable && quickRev >= 0 && !!target.path && Security.quickUnlockEnabled(target.path)
        //: %1 is a wallet's name
        title: qsTr("Switch to %1").arg(target.name || "")
        dialogWidth: 480
        function openFor(t) { target = t; error = ""; checking = false; switchPw.text = ""; rememberSwitch.checked = !Security.quickUnlockDeclined(t.path); open() }
        function submit() {
            if (checking) return
            if (switchPw.text.length === 0) {
                if (quick) { error = ""; Security.quickUnlock(target.path, "open", target.net >= 0 ? target.net : shell.wallet.netType) }
                return
            }
            Security.cancelBiometric()
            error = ""
            checking = true
            const p = switchPw.text
            switchPw.text = ""
            const net = target.net >= 0 ? target.net : shell.wallet.netType
            if (Security.biometricAvailable && !quick && rememberSwitch.checked) Security.openAndRemember(target.path, p, net)
            else WalletManager.switchWallet(target.path, p, net)
        }
        onOpened: {
            switchPw.field.forceActiveFocus()
            if (quick && !Security.biometricModal)
                Security.quickUnlock(target.path, "open", target.net >= 0 ? target.net : shell.wallet.netType)
        }
        onClosed: { switchPw.text = ""; Security.cancelBiometric() }

        Mono { text: WalletManager.prettyPath(switchDialog.target.path || ""); color: Theme.green; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
        Mono {
            //: %1 is the name of the wallet that is open now
            text: qsTr("%1 is saved and closed first.").arg(shell.wallet.name)
            color: Theme.textFaint
            font.pixelSize: 11
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        BdxTextField {
            id: switchPw
            //: %1 is the unlock method, e.g. fingerprint
            label: switchDialog.quick ? qsTr("Password, or %1").arg(App.biometricWord) : qsTr("Password")
            echoMode: TextInput.Password
            enabled: !switchDialog.checking
            error: switchDialog.error
            onAccepted: switchDialog.submit()
        }
        RowLayout {
            visible: switchDialog.quick
            spacing: 12
            Layout.fillWidth: true
            BdxButton {
                //: %1 is the unlock method, e.g. fingerprint
                text: Security.biometricBusy ? qsTr("Waiting for %1…").arg(App.biometricWord)
                                             /*: Button; %1 is the unlock method, e.g. Fingerprint */
                                             : qsTr("Use %1").arg(App.biometricLabel)
                variant: "accent"
                enabled: !Security.biometricBusy && !switchDialog.checking
                onClicked: { switchDialog.error = ""; Security.quickUnlock(switchDialog.target.path, "open", switchDialog.target.net >= 0 ? switchDialog.target.net : shell.wallet.netType) }
            }
            Mono {
                text: Security.biometricBusy ? Security.biometricPrompt : ""
                color: Theme.textDim
                font.pixelSize: 11
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
        }
        BdxSwitch {
            id: rememberSwitch
            visible: Security.biometricAvailable && !switchDialog.quick
            //: %1 is the unlock method, e.g. fingerprint
            text: qsTr("Use %1 next time").arg(App.biometricWord)
            //: %1 is the unlock method, e.g. fingerprint
            description: qsTr("Keeps this wallet's password in the system keyring and asks for %1 instead.").arg(App.biometricWord)
            Layout.fillWidth: true
            onToggled: Security.setQuickUnlockDeclined(switchDialog.target.path, !checked)
        }
        Connections {
            target: WalletManager
            function onSwitchFailed(message) { switchDialog.checking = false; switchDialog.error = message; switchPw.field.forceActiveFocus() }
        }
        Connections {
            target: Security
            function onQuickUnlockFailed(message) { if (switchDialog.opened) switchDialog.error = message }
            function onQuickUnlockChanged() { switchDialog.quickRev++ }
        }
        footer: [
            Item { Layout.fillWidth: true },
            BdxButton { text: qsTr("Cancel"); onClicked: switchDialog.close() },
            BdxButton {
                text: switchDialog.checking ? qsTr("Checking…") : /*: Button (verb): opens the other wallet */ qsTr("Switch")
                variant: "primary"
                enabled: !switchDialog.checking && (switchPw.text.length > 0 || (switchDialog.quick && !Security.biometricBusy))
                onClicked: switchDialog.submit()
            }
        ]
    }
    Instantiator {
        model: Math.min(9, shell.pages.length)
        delegate: Shortcut {
            required property int index
            sequence: "Ctrl+" + (index + 1)
            enabled: !Security.locked
            onActivated: App.go(shell.pages[index].id)
        }
    }

    component NavTab: Rectangle {
        id: tab
        property string title
        property bool active: false
        property string shortcutHint: ""
        signal clicked()
        implicitHeight: 34
        ToolTip.visible: shortcutHint.length > 0 && tabMouse.containsMouse
        ToolTip.delay: 900
        ToolTip.text: shortcutHint
        implicitWidth: tabText.implicitWidth + shell.navLevel.pad
        color: !active && tabMouse.containsMouse ? Theme.hover : "transparent"   // the selection is navBox's indicator
        Behavior on color { ColorAnimation { duration: Theme.durFast } }
        Accessible.role: Accessible.PageTab
        Accessible.name: title
        Text {
            id: tabText
            anchors.centerIn: parent
            text: tab.title
            color: tab.active ? Theme.greenNav : tabMouse.containsMouse ? Theme.text : Theme.textDim
            Behavior on color { ColorAnimation { duration: Theme.durMed } }
            font.family: Theme.display
            font.pixelSize: 10
            font.weight: Font.DemiBold
            font.letterSpacing: shell.navLevel.ls
            font.capitalization: Font.AllUppercase
            renderType: Text.NativeRendering
        }
        MouseArea {
            id: tabMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: tab.clicked()
        }
    }

    // --- sync progress ------------------------------------------------------------------------
    Rectangle {
        Layout.fillWidth: true
        implicitHeight: 2
        color: "transparent"
        visible: shell.wallet.connected && !shell.wallet.synchronized
        Rectangle {
            height: parent.height
            width: parent.width * Math.max(0, shell.wallet.syncProgress)
            color: Theme.green
            Behavior on width { NumberAnimation { duration: 400 } }
        }
    }

    // --- pages --------------------------------------------------------------------------------
    StackLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        currentIndex: Math.max(0, shell.pages.findIndex(p => p.id === App.page) < 0 ? 0
                                  : shell.allPages.findIndex(p => p.id === App.page))

        // Each page is built on its first visit and then kept (forms keep what was typed). Building all nine at
        // start cost memory and start-up time for pages most sessions never open.
        LazyPage { pageId: "overview"; sourceComponent: Component { OverviewPage {} } }
        LazyPage { pageId: "send"; sourceComponent: Component { SendPage {} } }
        LazyPage { pageId: "receive"; sourceComponent: Component { ReceivePage {} } }
        LazyPage { pageId: "history"; sourceComponent: Component { HistoryPage {} } }
        LazyPage { pageId: "staking"; sourceComponent: Component { StakingPage {} } }
        LazyPage { pageId: "bns"; sourceComponent: Component { BnsPage {} } }
        LazyPage { pageId: "tokens"; allowed: shell.wallet && shell.wallet.tokensEnabled; sourceComponent: Component { TokensPage {} } }
        LazyPage { pageId: "contacts"; sourceComponent: Component { ContactsPage {} } }
        LazyPage { pageId: "tools"; sourceComponent: Component { ToolsPage {} } }
        LazyPage { pageId: "settings"; sourceComponent: Component { SettingsPage {} } }
    }

    component LazyPage: Loader {
        id: lazy
        property string pageId
        property bool allowed: true
        property bool seen: false                 // set once, on the first visit; never goes back
        active: allowed && seen
        // The page you go to fades in while settling 10 px upwards.
        transform: Translate { id: pageShift }
        onVisibleChanged: if (visible) pageEnter.restart()
        ParallelAnimation {
            id: pageEnter
            NumberAnimation { target: lazy; property: "opacity"; from: 0; to: 1; duration: Theme.durMed; easing.type: Theme.easeOut }
            NumberAnimation { target: pageShift; property: "y"; from: 10; to: 0; duration: Theme.durMed; easing.type: Theme.easeOut }
        }
        Component.onCompleted: if (App.page === pageId) seen = true
        Connections {
            target: App
            function onPageChanged() { if (App.page === lazy.pageId) lazy.seen = true }
        }
    }
}

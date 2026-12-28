import QtQuick
import QtQuick.Layouts
import BeldexGui

BdxPage {
    id: page
    readonly property var w: WalletManager.wallet

    readonly property string waiting: w && w.connected ? "nothing found yet, still syncing" : App.connecting ? "connecting…" : "needs a node"
    readonly property string asOf: w && w.connected ? "so far, still syncing" : App.connecting ? "last known, connecting" : "last known, offline"

    title: "Wallet overview"
    subtitle: w ? "Account #" + w.accountIndex + " · " + w.address : ""

    headerRight: [
        BdxButton { text: App.settings.hideBalance ? "Show balance" : "Hide balance"; onClicked: App.settings.hideBalance = !App.settings.hideBalance },
        BdxButton { text: "Send"; variant: "accent"; onClicked: App.go("send") },
        BdxButton { text: "Receive"; variant: "primary"; onClicked: App.go("receive") }
    ]

    StatGrid {
        Layout.fillWidth: true
        columns: 4
        // "—" is a figure that has not been read yet; a figure that is known stays, with a word on how current it is.
        StatTile { label: "Balance"; loading: !page.w.balanceKnown; value: App.money(page.w.balance); unit: loading ? "" : "BDX"; valueColor: Theme.green; accent: Theme.green
                   sub: loading ? page.waiting : page.w.synchronized ? "total in this account" : page.asOf }
        StatTile { label: "Unlocked"; loading: !page.w.balanceKnown; value: App.money(page.w.unlockedBalance); unit: loading ? "" : "BDX"; accent: Theme.text
                   sub: loading ? page.waiting : page.w.synchronized ? "available to spend now" : page.asOf }
        StatTile { label: "Locked"; loading: !page.w.balanceKnown; value: App.money(page.w.lockedBalance); unit: loading ? "" : "BDX"; valueColor: Theme.amber; accent: Theme.amber
                   sub: loading ? page.waiting : page.w.synchronized ? "staked or awaiting unlock" : page.asOf }
        StatTile { label: "Staked"; loading: !page.w.stakesLoaded; value: App.money(page.w.stakedBalance); unit: loading ? "" : "BDX"; valueColor: Theme.blue; accent: Theme.blue
                   sub: loading ? "known once synced" : page.w.stakes.length + " master node stake" + (page.w.stakes.length === 1 ? "" : "s") }
        StatTile { label: "Wallet height"; loading: page.w.blockHeight <= 1; value: App.fmtHeight(page.w.blockHeight); sub: loading ? "nothing scanned yet" : "" }
        StatTile {
            label: "Network height"
            loading: page.w.daemonHeight <= 0
            value: App.fmtHeight(page.w.daemonHeight)
            sub: page.w.connected ? page.w.daemonAddress : App.connecting ? "connecting…" : "not connected"
        }
        StatTile {
            id: syncTile
            label: "Sync"
            readonly property bool nodeBehind: page.w.connected && !App.nodeReady   // the local node is still catching up itself
            readonly property bool unknown: page.w.syncProgress < 0
            value: !page.w.connected ? (App.connecting ? "—" : "offline") : nodeBehind || page.w.restoreBeyondChain ? "—"
                   : page.w.synchronized ? "100" : App.percent(page.w.syncProgress, 1)
            unit: page.w.connected && value !== "—" ? "%" : ""
            valueColor: page.w.connected ? (page.w.synchronized && !nodeBehind ? Theme.green : Theme.amber) : App.connecting ? Theme.amber : Theme.red
            accent: valueColor
            sub: !page.w.connected ? (App.connecting ? "connecting…" : "check Settings › Node")
                 : nodeBehind ? "waiting for the local node" : page.w.synchronized ? "up to date"
                 : page.w.restoreBeyondChain ? "start block is beyond the chain: rescan"
                 : unknown ? "checking for new blocks…"
                 : page.w.syncSecondsLeft >= 0 ? App.fmtTimeLeft(page.w.syncSecondsLeft) : page.w.blockHeight < page.w.restoreHeight ? "reading the block list…" : "scanning blocks…"
        }
        StatTile {
            label: "Hard fork"
            value: page.w.hardFork > 0 ? "v" + page.w.hardFork : "—"
            unit: page.w.netName.toLowerCase()
        }
    }

    // Testnet: privacy token balances of this account.
    Panel {
        title: "Privacy tokens"
        note: page.w.tokens.length === 0 && !page.w.synchronized ? "—" : page.w.tokens.length + " held"
        visible: page.w.tokensEnabled
        Layout.fillWidth: true
        headerExtra: BdxButton { compact: true; text: "Manage"; onClicked: App.go("tokens") }
        Flow {
            Layout.fillWidth: true
            Layout.preferredWidth: 1   // wraps to the width it gets instead of asking for one long row
            spacing: 28
            Repeater {
                model: page.w.tokens
                delegate: Row {
                    required property var modelData
                    spacing: 8
                    Mono { text: App.money(modelData.balance); color: Theme.green; font.bold: true; font.pixelSize: 15 }
                    Mono { text: modelData.ticker; color: Theme.textDim; font.pixelSize: 15 }
                }
            }
            Mono {
                visible: page.w.tokens.length === 0
                text: page.w.synchronized && page.w.tokensLoaded ? "No tokens in this account yet — create one or receive some at your address."
                                              : "Token balances appear once the wallet has synced."
                color: Theme.textFaint
                font.italic: true
            }
        }
    }

    GridLayout {
        Layout.fillWidth: true
        columns: page.wide ? 2 : 1   // one column in narrow windows
        columnSpacing: 22
        rowSpacing: 22

        Panel {
            title: "Recent transactions"
            note: page.w.synchronized ? page.w.history.totalCount + " total" : page.w.history.totalCount > 0 ? page.w.history.totalCount + " so far" : "—"
            contentPadding: 0
            spacing: 0
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop
            headerExtra: BdxButton { compact: true; text: "All"; onClicked: App.go("history") }
            TxTable {
                Layout.fillWidth: true
                model: page.w.recentTransactions
                showUnits: page.w.tokensEnabled
                scrollable: false
                emptyText: page.w.synchronized ? "No transactions yet — share your address to receive BDX" : "Transactions appear as the wallet syncs"
                onActivated: tx => App.showTx(tx)
            }
        }

        Panel {
            title: "Your address"
            Layout.preferredWidth: page.wide ? 330 : -1
            Layout.fillWidth: !page.wide
            Layout.alignment: Qt.AlignTop
            Rectangle {
                Layout.alignment: Qt.AlignHCenter
                implicitWidth: 220
                implicitHeight: 220
                color: "white"
                Image {
                    anchors.fill: parent
                    anchors.margins: 6
                    source: page.w ? "image://qrcode/" + encodeURIComponent("beldex:" + page.w.address) : ""
                    sourceSize: Qt.size(420, 420)
                    smooth: false
                }
            }
            CopyField { value: page.w.address }
            Mono {
                text: "Use a fresh subaddress for each payer — see Receive."
                color: Theme.textFaint
                font.pixelSize: 11
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
        }
    }
}

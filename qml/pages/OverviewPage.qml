import QtQuick
import QtQuick.Layouts
import BeldexGui

BdxPage {
    id: page
    readonly property var w: WalletManager.wallet

    readonly property string waiting: w && w.connected ? qsTr("nothing found yet, still syncing") : App.connecting ? qsTr("connecting…") : /*: shown instead of a balance: the wallet has no node to connect to */ qsTr("needs a node")
    //: these three stand under a balance and say how current it is
    readonly property string asOf: w && w.connected ? qsTr("so far, still syncing") : App.connecting ? qsTr("last known, connecting") : qsTr("last known, offline")

    title: qsTr("Wallet overview")
    subtitle: w ? (w.description ? (w.description.length > 40 ? w.description.slice(0, 39) + "…" : w.description) + " · " : "") + /*: %1 is the number of the account */ qsTr("Account #%1").arg(w.accountIndex) + " · " + w.address : ""

    headerRight: [
        BdxButton { text: App.settings.hideBalance ? qsTr("Show balance") : qsTr("Hide balance"); onClicked: App.settings.hideBalance = !App.settings.hideBalance },
        //: button: opens the page for sending coins
        BdxButton { text: qsTr("Send"); variant: "accent"; onClicked: App.go("send") },
        //: button: opens the page with the address to receive coins
        BdxButton { text: qsTr("Receive"); variant: "primary"; onClicked: App.go("receive") }
    ]

    StatGrid {
        Layout.fillWidth: true
        columns: 4
        // "—" is a figure that has not been read yet; a figure that is known stays, with a word on how current it is.
        StatTile { label: qsTr("Balance"); loading: !page.w.balanceKnown; value: App.money(page.w.balance); unit: loading ? "" : "BDX"; valueColor: Theme.green; accent: Theme.green
                   sub: loading ? page.waiting : page.w.synchronized ? qsTr("total in this account") : page.asOf }
        //: the part of the balance that can be spent now
        StatTile { label: qsTr("Unlocked"); loading: !page.w.balanceKnown; value: App.money(page.w.unlockedBalance); unit: loading ? "" : "BDX"; accent: Theme.text
                   sub: loading ? page.waiting : page.w.synchronized ? qsTr("available to spend now") : page.asOf }
        //: the part of the balance that can't be spent yet
        StatTile { label: qsTr("Locked"); loading: !page.w.balanceKnown; value: App.money(page.w.lockedBalance); unit: loading ? "" : "BDX"; valueColor: Theme.amber; accent: Theme.amber
                   sub: loading ? page.waiting : page.w.synchronized ? qsTr("staked or awaiting unlock") : page.asOf }
        //: the part of the balance that is staked to master nodes
        StatTile { label: qsTr("Staked"); loading: !page.w.stakesLoaded; value: App.money(page.w.stakedBalance); unit: loading ? "" : "BDX"; valueColor: Theme.blue; accent: Theme.blue
                   sub: loading ? /*: shown under a missing figure: it is known once the wallet has synced */ qsTr("known once synced") : qsTr("%n master node stake(s)", "", page.w.stakes.length) }
        //: number of the last block the wallet has read
        StatTile { label: qsTr("Wallet height"); loading: page.w.blockHeight <= 1; value: App.fmtHeight(page.w.blockHeight); sub: loading ? qsTr("nothing scanned yet") : "" }
        StatTile {
            //: number of the newest block of the network
            label: qsTr("Network height")
            loading: page.w.daemonHeight <= 0
            value: App.fmtHeight(page.w.daemonHeight)
            sub: page.w.connected ? page.w.daemonAddress : App.connecting ? qsTr("connecting…") : qsTr("not connected")
        }
        StatTile {
            id: syncTile
            //: heading of the tile showing how far the wallet has synced, in percent
            label: qsTr("Sync")
            readonly property bool nodeBehind: page.w.connected && !App.nodeReady   // the local node is still catching up itself
            readonly property bool unknown: page.w.syncProgress < 0
            value: !page.w.connected ? (App.connecting ? "—" : qsTr("offline")) : nodeBehind || page.w.restoreBeyondChain ? "—"
                   : page.w.synchronized ? "100" : App.percent(page.w.syncProgress, 1)
            unit: page.w.connected && value !== "—" ? "%" : ""
            valueColor: page.w.connected ? (page.w.synchronized && !nodeBehind ? Theme.green : Theme.amber) : App.connecting ? Theme.amber : Theme.red
            accent: valueColor
            sub: !page.w.connected ? (App.connecting ? qsTr("connecting…") : /*: Settings › Node is a page of this app */ qsTr("check Settings › Node"))
                 : nodeBehind ? qsTr("waiting for the local node") : page.w.synchronized ? qsTr("up to date")
                 : page.w.restoreBeyondChain ? /*: the block to scan from is higher than the newest block; the user has to rescan */ qsTr("start block is beyond the chain: rescan")
                 : unknown ? qsTr("checking for new blocks…")
                 : page.w.syncSecondsLeft >= 0 ? App.fmtTimeLeft(page.w.syncSecondsLeft) : page.w.blockHeight < page.w.restoreHeight ? qsTr("reading the block list…") : qsTr("scanning blocks…")
        }
        StatTile {
            label: qsTr("Hard fork")
            value: page.w.hardFork > 0 ? "v" + page.w.hardFork : "—"
            unit: page.w.netName.toLowerCase()
        }
    }

    // Testnet: privacy token balances of this account.
    Panel {
        title: qsTr("Privacy tokens")
        //: %n is the number of different tokens this account holds
        note: page.w.tokens.length === 0 && !page.w.synchronized ? "—" : qsTr("%n held", "", page.w.tokens.length)
        visible: page.w.tokensEnabled
        Layout.fillWidth: true
        headerExtra: BdxButton { compact: true; text: /*: button: opens the page for managing tokens */ qsTr("Manage"); onClicked: App.go("tokens") }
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
                text: page.w.synchronized && page.w.tokensLoaded ? qsTr("No tokens in this account yet — create one or receive some at your address.")
                                              : qsTr("Token balances appear once the wallet has synced.")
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
            title: qsTr("Recent transactions")
            note: page.w.synchronized ? /*: %n is a number of transactions */ qsTr("%n total", "", page.w.history.totalCount) : page.w.history.totalCount > 0 ? /*: %n is the number of transactions found while still syncing */ qsTr("%n so far", "", page.w.history.totalCount) : "—"
            contentPadding: 0
            spacing: 0
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop
            headerExtra: BdxButton { compact: true; text: /*: button: shows all transactions */ qsTr("All"); onClicked: App.go("history") }
            TxTable {
                Layout.fillWidth: true
                model: page.w.recentTransactions
                showUnits: page.w.tokensEnabled
                scrollable: false
                emptyText: page.w.synchronized ? qsTr("No transactions yet — share your address to receive BDX") : qsTr("Transactions appear as the wallet syncs")
                onActivated: tx => App.showTx(tx)
            }
        }

        Panel {
            title: qsTr("Your address")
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
                //: Receive is the name of a page of this app
                text: qsTr("Use a fresh subaddress for each payer — see Receive.")
                color: Theme.textFaint
                font.pixelSize: 11
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
        }
    }
}

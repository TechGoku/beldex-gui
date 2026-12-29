import QtQuick
import QtQuick.Layouts
import BeldexGui

BdxPage {
    id: page
    readonly property real unlockWidth: Math.max(120, unlockSize.implicitWidth)   // the button column fits its word
    BdxButton { id: unlockSize; visible: false; compact: true; text: qsTr("Unlock") }
    wideAt: 1060   // two columns need this much room
    readonly property var w: WalletManager.wallet
    // Core always stakes from account #0, whichever account is selected. "" = not known yet.
    readonly property string available: w && w.balanceKnown && w.accounts.length ? w.accounts[0].unlocked : ""
    readonly property int activeStakes: w ? w.stakes.filter(s => s.state === "active").length : 0

    title: qsTr("Master nodes")
    subtitle: qsTr("Stake BDX to a master node to earn a share of its block rewards. Your BDX never leave your wallet.")

    // The state is a key compared in code; this is its name on screen.
    function stateText(state) {
        switch (state) {
        //: state of a stake: the master node is running and earning
        case "active": return qsTr("active")
        //: state of a stake: an unlock was requested and the unlock period is running
        case "unlocking": return qsTr("unlocking")
        //: state of a stake: the master node is still waiting for contributions
        case "awaiting": return qsTr("awaiting")
        //: state of a stake: the network has taken the master node out of service
        case "decommissioned": return qsTr("decommissioned")
        }
        return state
    }

    StatGrid {
        Layout.fillWidth: true
        columns: 4
        StatTile { label: qsTr("Staked by you"); loading: !page.w.stakesLoaded; value: App.money(page.w.stakedBalance); unit: loading ? "" : "BDX"; valueColor: Theme.green; sub: loading ? /*: shown under a missing figure: it is known once the wallet has synced */ qsTr("known once synced") : "" }
        StatTile { label: qsTr("Your stakes"); loading: !page.w.stakesLoaded; value: String(page.w.stakes.length); sub: loading ? qsTr("known once synced") : /*: %n is a number of stakes */ qsTr("%n active", "", page.activeStakes) }
        StatTile { label: qsTr("Staking requirement"); value: "10,000"; unit: "BDX"; sub: qsTr("full master node (operators can share it)") }
        StatTile { label: qsTr("Available to stake"); loading: page.available === ""; value: App.money(page.available); unit: loading ? "" : "BDX"; sub: page.w.accounts.length > 1 ? qsTr("unlocked in account #0") : qsTr("unlocked balance") }
    }

    GridLayout {
        Layout.fillWidth: true
        columns: page.wide ? 2 : 1   // one column in narrow windows
        columnSpacing: 22
        rowSpacing: 22

        Panel {
            title: qsTr("Your stakes")
            contentPadding: 0
            spacing: 0
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop

            Rectangle {
                Layout.fillWidth: true
                implicitHeight: 38
                color: Theme.row
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: Theme.pad
                    anchors.rightMargin: Theme.pad
                    spacing: 12
                    Mono { text: qsTr("Master node"); Layout.fillWidth: true; elide: Text.ElideRight }
                    Mono { text: qsTr("Stake (BDX)"); Layout.preferredWidth: 120; horizontalAlignment: Text.AlignRight }
                    Mono { text: qsTr("Status"); Layout.preferredWidth: 130 }
                    Item { Layout.preferredWidth: page.unlockWidth }
                }
            }
            Repeater {
                model: page.w.stakes
                delegate: Rectangle {
                    id: st
                    required property var modelData
                    Layout.fillWidth: true
                    implicitHeight: 52
                    color: "transparent"
                    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: Theme.pad
                        anchors.rightMargin: Theme.pad
                        spacing: 12
                        Mono {
                            text: st.modelData.masterNodeKey
                            color: Theme.green
                            elide: Text.ElideMiddle
                            Layout.fillWidth: true
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: App.openMasterNode(st.modelData.masterNodeKey) }
                        }
                        Mono { text: App.money(st.modelData.amount); font.bold: true; Layout.preferredWidth: 120; horizontalAlignment: Text.AlignRight }
                        ColumnLayout {
                            Layout.preferredWidth: 130
                            spacing: 2
                            Mono {
                                text: page.stateText(st.modelData.state)
                                color: st.modelData.state === "active" ? Theme.green
                                     : st.modelData.state === "decommissioned" ? Theme.red : Theme.amber
                                font.capitalization: Font.AllUppercase
                                font.pixelSize: 11
                            }
                            Mono {
                                visible: st.modelData.unlockHeight > 0
                                readonly property string day: App.heightToDate(st.modelData.unlockHeight)
                                text: day ? /*: %1 is an approximate date */ qsTr("unlocks ≈ %1").arg(day) : /*: %1 is a block number */ qsTr("unlocks at block %1").arg(App.fmtHeight(st.modelData.unlockHeight))
                                color: Theme.textFaint
                                font.pixelSize: 10
                            }
                        }
                        BdxButton {
                            compact: true
                            //: button: asks for the stake to be unlocked
                            text: qsTr("Unlock")
                            variant: "danger"
                            enabled: st.modelData.unlockHeight === 0 && !page.w.busy
                            Layout.preferredWidth: page.unlockWidth
                            onClicked: page.w.requestStakeUnlock(st.modelData.masterNodeKey)
                        }
                    }
                }
            }
            Mono {
                visible: page.w.stakes.length === 0
                text: page.w.stakesLoaded ? qsTr("You are not staking to any master node.") : page.w.synchronized ? qsTr("Reading your stakes…") : qsTr("Stakes appear after the wallet has synced.")
                color: Theme.textFaint
                font.italic: true
                Layout.margins: Theme.pad
            }
        }

        ColumnLayout {
            Layout.preferredWidth: page.wide ? 420 : -1
            Layout.fillWidth: !page.wide
            Layout.alignment: Qt.AlignTop
            spacing: 22

            Panel {
                title: qsTr("Stake to a master node")
                Layout.fillWidth: true

                BdxTextField {
                    id: mnKey
                    label: qsTr("Master node public key")
                    placeholderText: qsTr("64 hex characters")
                    monoSmall: true
                    error: text.length > 0 && !WalletManager.masterNodeKeyValid(text) ? qsTr("Must be 64 hexadecimal characters") : ""
                    help: qsTr("Find nodes that are open for contributions on explorer.beldex.io › Master nodes.")
                }
                BdxTextField {
                    id: stakeAmount
                    label: qsTr("Amount")
                    placeholderText: "0.00"
                    suffix: "BDX"
                    validator: RegularExpressionValidator { regularExpression: /^\d{0,10}(\.\d{0,9})?$/ }
                    help: page.available === "" ? ""
                          : page.w.accounts.length > 1 ? /*: %1 is an amount */ qsTr("Available: %1 BDX (stakes are paid from account #0)").arg(App.money(page.available))
                                                       : /*: %1 is an amount */ qsTr("Available: %1 BDX").arg(App.money(page.available))
                    trailing: BdxButton {
                        compact: true
                        //: button: fills in the largest possible amount
                        text: qsTr("Max")
                        enabled: page.available !== ""
                        onClicked: stakeAmount.text = page.available.replace(/,/g, "")
                    }
                }
                BdxButton {
                    text: qsTr("Review stake")
                    variant: "primary"
                    Layout.fillWidth: true
                    enabled: WalletManager.masterNodeKeyValid(mnKey.text) && WalletManager.amountValid(stakeAmount.text)
                             && page.w.connected && page.w.synchronized && App.nodeReady && !page.w.busy && !page.w.watchOnly
                    onClicked: page.w.stake(mnKey.text, stakeAmount.text)
                }
                Mono {
                    text: qsTr("The node operator sets the minimum contribution and fee. Staked BDX stay locked until you request an unlock and the unlock period has passed.")
                    color: Theme.textFaint
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
            }

            // A new node of your own. The command comes from the node itself and is signed by it; core checks that again.
            Panel {
                title: qsTr("Register your own node")
                id: regPanel
                Layout.fillWidth: true
                readonly property var reg: page.w.parseRegistration(regCommand.text)
                readonly property bool ready: !!reg.command

                Mono {
                    //: prepare_registration is a command and beldexd a program: keep both as they are
                    text: qsTr("On the server that runs your node, type prepare_registration in beldexd. Answer its questions using the address below, then paste the command it prints here.")
                    color: Theme.textDim
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                CopyField { label: qsTr("Your operator address"); value: page.w.primaryAddress }
                BdxTextArea {
                    id: regCommand
                    objectName: "regCommand"
                    label: qsTr("Registration command")
                    placeholderText: "register_master_node …"
                    minHeight: 90
                    error: regPanel.reg.error || ""
                }
                ColumnLayout {
                    visible: regPanel.ready
                    spacing: 8
                    Layout.fillWidth: true
                    KeyValue { key: qsTr("Master node"); keyWidth: 130; value: regPanel.reg.key || ""; valueColor: Theme.green }
                    KeyValue { key: qsTr("You stake"); keyWidth: 130; value: App.money(regPanel.reg.stake || "") + " BDX" }
                    KeyValue { key: qsTr("Operator fee"); keyWidth: 130; value: (regPanel.reg.cut || "") + " %" }
                    Repeater {
                        model: (regPanel.reg.reserved || []).slice(1)
                        KeyValue {
                            required property var modelData
                            //: part of a new master node that is set aside for one person
                            key: qsTr("Reserved")
                            keyWidth: 130
                            //: %1 is an amount, %2 the address it is reserved for
                            value: qsTr("%1 BDX for %2").arg(modelData.amount).arg(WalletManager.shortAddress(modelData.address, 8))
                        }
                    }
                    //: amount that other people can still stake to the node
                    KeyValue { key: qsTr("Open to others"); keyWidth: 130; value: (regPanel.reg.open || "") + " BDX"; visible: !!regPanel.reg.open }
                    //: followed by the date the registration command expires
                    KeyValue { key: qsTr("Valid until"); keyWidth: 130; value: regPanel.reg.expires || "" }
                }
                BdxButton {
                    text: page.w.busy ? page.w.busyText : qsTr("Review registration")
                    variant: "primary"
                    Layout.fillWidth: true
                    enabled: regPanel.ready && page.w.connected && page.w.synchronized && App.nodeReady && !page.w.busy && !page.w.watchOnly
                    onClicked: page.w.registerMasterNode(regCommand.text)
                }
                Mono {
                    text: qsTr("Only paste a command from your own node: your stake is locked to the node named in it.")
                    color: Theme.amber
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
            }
        }
    }

    Connections {
        target: page.w
        function onTransactionCommitted(success) { if (success) { mnKey.text = ""; stakeAmount.text = ""; regCommand.text = "" } }
    }
}

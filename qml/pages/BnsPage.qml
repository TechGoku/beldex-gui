import QtQuick
import QtQuick.Layouts
import BeldexGui

BdxPage {
    id: page
    wideAt: 1060   // two columns need this much room
    readonly property var w: WalletManager.wallet
    property string years: "1y"
    property var editing: null       // record being updated, or null for a new purchase

    title: qsTr("Beldex Name Service")
    subtitle: qsTr("Human-readable .bdx names for your wallet, BChat ID and BelNet address.")

    // The names are read from the node only while this page is open (see Wallet.bnsWanted).
    Binding { target: page.w; property: "bnsWanted"; value: page.visible && !Security.locked; when: page.w !== null }

    function startUpdate(rec) {
        editing = rec
        nameField.text = rec.name
        bchat.text = rec.bchat
        walletAddr.text = rec.wallet
        belnet.text = rec.belnet
        eth.text = rec.eth
        owner.text = ""
        backup.text = rec.backupOwner
    }
    function clearForm() {
        editing = null
        for (const f of [nameField, bchat, walletAddr, belnet, eth, owner, backup]) f.text = ""
    }
    function fields() {
        const all = { name: nameField.text, years: page.years, owner: owner.text, backupOwner: backup.text,
                 bchat: bchat.text, wallet: walletAddr.text, belnet: belnet.text, eth: eth.text }
        // An update sends only what changed: the chain refuses a field set to the value it already has.
        if (editing)
            for (const k of ["backupOwner", "bchat", "wallet", "belnet", "eth"])
                if (all[k].trim() === (editing[k] || "")) all[k] = ""
        return all
    }

    GridLayout {
        Layout.fillWidth: true
        columns: page.wide ? 2 : 1   // one column in narrow windows
        columnSpacing: 22
        rowSpacing: 22

        Panel {
            title: qsTr("Your names")
            note: !page.w.bnsLoaded ? "—" : /*: number of BNS names this wallet owns */ qsTr("%n record(s)", "", page.w.bnsRecords.length)
            contentPadding: 0
            spacing: 0
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop

            Repeater {
                model: page.w.bnsRecords
                delegate: Rectangle {
                    id: rec
                    required property var modelData
                    Layout.fillWidth: true
                    implicitHeight: recCol.implicitHeight + 28
                    color: "transparent"
                    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
                    ColumnLayout {
                        id: recCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.leftMargin: Theme.pad
                        anchors.rightMargin: Theme.pad
                        spacing: 8
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 12
                            Mono {
                                text: rec.modelData.name || qsTr("(name not known to this wallet)")
                                color: Theme.green
                                font.pixelSize: 16
                                font.bold: true
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                            BdxButton { compact: true; text: /*: verb, button: change what this name points to */ qsTr("Update"); enabled: rec.modelData.name.length > 0 && !page.w.busy; onClicked: page.startUpdate(rec.modelData) }
                            BdxButton { compact: true; text: /*: verb, button: extend the name by one year; keep it short */ qsTr("Renew 1y"); variant: "accent"; enabled: rec.modelData.name.length > 0 && !page.w.busy; onClicked: page.w.renewBns(rec.modelData.name, "1y") }
                        }
                        Mono {
                            readonly property string day: App.heightToDate(rec.modelData.expirationHeight)
                            text: day ? /*: %1 = approximate date, %2 = block height */ qsTr("Expires ≈ %1  ·  block %2").arg(day).arg(App.fmtHeight(rec.modelData.expirationHeight))
                                      : /*: %1 = block height */ qsTr("Expires at block %1").arg(App.fmtHeight(rec.modelData.expirationHeight))
                            color: Theme.textDim
                            font.pixelSize: 11
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                        }
                        KeyValue { key: "BChat ID"; keyWidth: 110; value: rec.modelData.bchat; visible: rec.modelData.bchat.length > 0 }
                        KeyValue { key: qsTr("Wallet"); keyWidth: 110; value: rec.modelData.wallet; visible: rec.modelData.wallet.length > 0 }
                        KeyValue { key: "BelNet"; keyWidth: 110; value: rec.modelData.belnet; visible: rec.modelData.belnet.length > 0 }
                        KeyValue { key: "ETH"; keyWidth: 110; value: rec.modelData.eth; visible: rec.modelData.eth.length > 0 }
                    }
                }
            }
            Mono {
                visible: page.w.bnsRecords.length === 0
                text: !page.w.bnsLoaded ? (page.w.bnsFailed ? qsTr("The node did not return your names. Trying again…") : page.w.synchronized ? qsTr("Reading your names…") : qsTr("Names appear after the wallet has synced."))
                    : qsTr("You don't own any BNS names yet. A new name appears here once its purchase is in a block.")
                color: Theme.textFaint
                font.italic: true
                Layout.margins: Theme.pad
            }
            Mono {
                visible: !App.usingLocalNode
                text: qsTr("This page asks your node which names belong to the addresses of your first account, so a public node can tell that they belong together. With your own node this stays private.")
                color: Theme.textFaint
                font.pixelSize: 11
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
                Layout.margins: Theme.pad
            }
        }

        Panel {
            title: page.editing ? /*: verb, panel title; %1 = the BNS name being changed */ qsTr("Update %1").arg(page.editing.name) : qsTr("Register a name")
            Layout.preferredWidth: page.wide ? 440 : -1
            Layout.fillWidth: !page.wide
            Layout.alignment: Qt.AlignTop
            headerExtra: BdxButton { compact: true; text: qsTr("Cancel"); visible: page.editing !== null; onClicked: page.clearForm() }

            BdxTextField {
                id: nameField
                label: qsTr("Name")
                placeholderText: "yourname"
                suffix: text.endsWith(".bdx") ? "" : ".bdx"
                readOnly: page.editing !== null
                validator: RegularExpressionValidator { regularExpression: /^[a-zA-Z0-9-]{0,63}(\.bdx)?$/ }
            }
            ColumnLayout {
                visible: page.editing === null
                spacing: 8
                Caption { text: qsTr("Duration") }
                ChipGroup {
                    current: page.years
                    model: [{ value: "1y", label: /*: 1 year, short */ qsTr("1 yr") }, { value: "2y", label: /*: 2 years, short */ qsTr("2 yrs") },
                            { value: "5y", label: /*: 5 years, short */ qsTr("5 yrs") }, { value: "10y", label: /*: 10 years, short */ qsTr("10 yrs") }]
                    onPicked: v => page.years = v
                }
            }
            BdxTextField { id: bchat; label: "BChat ID"; placeholderText: "bd…"; monoSmall: true }
            BdxTextField { id: walletAddr; label: qsTr("Wallet address"); placeholderText: "bx…"; monoSmall: true
                trailing: BdxButton { compact: true; text: /*: button: fill in this wallet's own address */ qsTr("Mine"); onClicked: walletAddr.text = page.w.primaryAddress } }
            BdxTextField { id: belnet; label: qsTr("BelNet address"); placeholderText: "….bdx"; monoSmall: true }
            BdxTextField { id: eth; label: qsTr("ETH address"); placeholderText: "0x…"; monoSmall: true }
            BdxTextField { id: owner; label: qsTr("Owner (optional)"); placeholderText: qsTr("defaults to this wallet"); monoSmall: true }
            BdxTextField { id: backup; label: qsTr("Backup owner (optional)"); placeholderText: qsTr("another wallet that can update the record"); monoSmall: true }

            BdxButton {
                text: page.editing ? qsTr("Review update") : qsTr("Review purchase")
                variant: "primary"
                Layout.fillWidth: true
                enabled: nameField.text.length > 0 && page.w.synchronized && !page.w.busy
                onClicked: page.editing ? page.w.updateBns(page.fields()) : page.w.buyBns(page.fields())
            }
            Mono {
                text: qsTr("The registration fee is burned and shown before you confirm. Values are encrypted with the name, so only people who know the name can look them up.")
                color: Theme.textFaint
                font.pixelSize: 11
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
        }
    }

    Connections {
        target: page.w
        function onTransactionCommitted(success) { if (success) page.clearForm() }
    }
}

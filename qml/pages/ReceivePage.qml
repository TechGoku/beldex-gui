import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import BeldexGui

BdxPage {
    id: page
    readonly property var w: WalletManager.wallet
    property int selected: 0
    readonly property var current: w && w.subaddresses.length > selected ? w.subaddresses[selected] : ({ address: "", label: "", index: 0 })
    // Its own property: the wallet's signal also fires when only a balance changed, and the shown address must stay then.
    readonly property int account: w ? w.accountIndex : 0
    onAccountChanged: { wanted = 0; selected = 0 }
    property int wanted: 0   // a new subaddress was asked for: select it once the list has grown to this many
    Connections {
        target: page.w
        function onSubaddressesChanged() {
            if (page.wanted > 0 && page.w.subaddresses.length >= page.wanted) { page.selected = page.w.subaddresses.length - 1; page.wanted = 0 }
        }
        function onError() { page.wanted = 0 }
    }
    readonly property string uri: w && current.address.length > 0 ? w.makePaymentUri(current.address, amount.text, memo.text) : ""

    title: qsTr("Receive BDX")
    subtitle: qsTr("Every subaddress points to this wallet. Use a new one per payer so payments can't be linked.")

    headerRight: [
        ComboBox {
            id: accountBox
            visible: page.w && page.w.accounts.length > 1
            model: page.w ? page.w.accounts.map(a => "#" + a.index + "  " + (a.label || /*: an account of the wallet that has no name */ qsTr("Account"))) : []
            currentIndex: page.w ? page.w.accountIndex : 0
            onActivated: i => { page.w.accountIndex = i; page.selected = 0 }
            implicitWidth: 220
        },
        BdxButton {
            //: button: adds an account to the wallet
            text: "+ " + qsTr("Account", "button, add")
            //: name given to a new account; %1 is its number
            onClicked: { page.w.addAccount(qsTr("Account %1").arg(page.w.accounts.length)) }
        }
    ]

    GridLayout {
        Layout.fillWidth: true
        columns: page.wide ? 2 : 1   // one column in narrow windows
        columnSpacing: 22
        rowSpacing: 22

        Panel {
            title: page.current.address.length === 0 ? qsTr("Loading address…") : page.current.index === 0 ? qsTr("Primary address") : /*: %1 is the number of the subaddress */ qsTr("Subaddress #%1").arg(page.current.index)
            note: page.current.label
            Layout.preferredWidth: page.wide ? 420 : -1
            Layout.fillWidth: !page.wide
            Layout.alignment: Qt.AlignTop

            Rectangle {
                Layout.alignment: Qt.AlignHCenter
                implicitWidth: 260
                implicitHeight: 260
                color: "white"
                Image {
                    anchors.fill: parent
                    anchors.margins: 8
                    source: page.uri.length ? "image://qrcode/" + encodeURIComponent(page.uri) : ""
                    sourceSize: Qt.size(520, 520)
                    smooth: false
                }
            }
            CopyField { label: qsTr("Address"); value: page.current.address }
            RowLayout {
                spacing: 12
                Layout.fillWidth: true
                BdxTextField {
                    id: amount
                    label: qsTr("Amount (optional)")
                    placeholderText: "0.00"
                    suffix: "BDX"
                    validator: RegularExpressionValidator { regularExpression: /^\d{0,10}(\.\d{0,9})?$/ }
                    Layout.preferredWidth: 170
                }
                BdxTextField { id: memo; label: qsTr("Description"); placeholderText: /*: example of a payment description */ qsTr("Invoice #42"); Layout.fillWidth: true }
            }
            CopyField {
                label: qsTr("Payment link")
                value: page.uri
                visible: page.uri.length > 0 && (amount.text.length > 0 || memo.text.length > 0)
                valueColor: Theme.textDim
            }
        }

        Panel {
            title: qsTr("Subaddresses")
            //: %n is a number of subaddresses
            note: page.w ? qsTr("%n in this account", "", page.w.subaddresses.length) : ""
            contentPadding: 0
            spacing: 0
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop
            headerExtra: BdxButton {
                compact: true
                variant: "accent"
                text: "+ " + qsTr("New subaddress")
                enabled: page.w && page.w.subaddressesLoaded
                onClicked: {
                    page.wanted = page.w.subaddresses.length + 1
                    page.w.addSubaddress("")
                }
            }

            Rectangle {
                Layout.fillWidth: true
                implicitHeight: 38
                color: Theme.row
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: Theme.pad
                    anchors.rightMargin: Theme.pad
                    spacing: 12
                    Mono { text: "#"; Layout.preferredWidth: 34 }
                    //: column heading: the name the user gave a subaddress
                    Mono { text: qsTr("Label"); Layout.preferredWidth: 170 }
                    Mono { text: qsTr("Address"); Layout.fillWidth: true }
                }
            }
            Repeater {
                model: page.w ? page.w.subaddresses : []
                delegate: Rectangle {
                    id: subRow
                    required property var modelData
                    required property int index
                    Layout.fillWidth: true
                    implicitHeight: 46
                    color: page.selected === index ? Theme.greenDim : subMouse.containsMouse ? Theme.rowHover : "transparent"
                    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
                    MouseArea {
                        id: subMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: page.selected = subRow.index
                    }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: Theme.pad
                        anchors.rightMargin: Theme.pad
                        spacing: 12
                        Mono { text: subRow.modelData.index; color: Theme.textDim; Layout.preferredWidth: 34 }
                        TextInput {
                            text: subRow.modelData.label
                            color: Theme.text
                            font.family: Theme.mono
                            font.pixelSize: 12
                            Layout.preferredWidth: 170
                            clip: true
                            selectByMouse: true
                            selectionColor: Theme.green
                            Mono {
                                visible: parent.text.length === 0 && !parent.activeFocus
                                text: qsTr("add label…")
                                color: Theme.textFaint
                                font.italic: true
                            }
                            onEditingFinished: if (text !== subRow.modelData.label) page.w.setSubaddressLabel(subRow.modelData.index, text)
                        }
                        Mono {
                            text: subRow.modelData.address
                            color: Theme.green
                            elide: Text.ElideMiddle
                            Layout.fillWidth: true
                        }
                        BdxButton {
                            compact: true
                            //: button: copies the address
                            text: qsTr("Copy")
                            onClicked: { WalletManager.copyToClipboard(subRow.modelData.address); App.toast(qsTr("Address copied"), "ok") }
                        }
                    }
                }
            }
        }
    }
}

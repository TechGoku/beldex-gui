import QtQuick
import QtQuick.Layouts
import BeldexGui

BdxPage {
    id: page
    readonly property var w: WalletManager.wallet

    property bool adding: false   // the form empties once the contact is really saved
    Connections {
        target: page.w
        function onAddressBookChanged() { if (page.adding) { page.adding = false; name.text = ""; addr.text = "" } }
        function onError() { page.adding = false }
    }

    title: qsTr("Contacts")
    subtitle: qsTr("Saved addresses. Stored encrypted inside this wallet file.")

    GridLayout {
        Layout.fillWidth: true
        columns: page.wide ? 2 : 1   // one column in narrow windows
        columnSpacing: 22
        rowSpacing: 22

        Panel {
            title: qsTr("Address book")
            //: %n is the number of saved contacts
            note: qsTr("%n saved", "", page.w.addressBook.length)
            contentPadding: 0
            spacing: 0
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop

            Repeater {
                model: page.w.addressBook
                delegate: Rectangle {
                    id: c
                    required property var modelData
                    Layout.fillWidth: true
                    implicitHeight: 56
                    color: cm.containsMouse ? Theme.rowHover : "transparent"
                    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
                    MouseArea { id: cm; anchors.fill: parent; hoverEnabled: true }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: Theme.pad
                        anchors.rightMargin: Theme.pad
                        spacing: 14
                        Mono { text: c.modelData.description || "—"; font.bold: true; Layout.preferredWidth: 180; elide: Text.ElideRight }
                        Mono { text: c.modelData.address; color: Theme.green; elide: Text.ElideMiddle; Layout.fillWidth: true }
                        BdxButton { compact: true; text: /*: Button: send coins to this contact */ qsTr("Send"); variant: "accent"; onClicked: App.go("send", { address: c.modelData.address }) }
                        BdxButton { compact: true; text: /*: Button: copy the address */ qsTr("Copy"); onClicked: { WalletManager.copyToClipboard(c.modelData.address); App.toast(qsTr("Address copied"), "ok") } }
                        BdxButton { compact: true; text: /*: Button: delete this contact */ qsTr("Delete"); variant: "danger"; onClicked: page.w.deleteAddressBookEntry(c.modelData.rowId) }
                    }
                }
            }
            Mono {
                visible: page.w.addressBook.length === 0
                text: qsTr("No contacts yet.")
                color: Theme.textFaint
                font.italic: true
                Layout.margins: Theme.pad
            }
        }

        Panel {
            title: qsTr("Add contact")
            Layout.preferredWidth: page.wide ? 400 : -1
            Layout.fillWidth: !page.wide
            Layout.alignment: Qt.AlignTop
            BdxTextField { id: name; label: /*: The contact's name */ qsTr("Name"); placeholderText: "Alice" }
            BdxTextField {
                id: addr
                label: qsTr("Address")
                placeholderText: "bx…"
                monoSmall: true
                //: %1 is a network name in lower case, e.g. mainnet
                error: text.length > 0 && !WalletManager.addressValid(text, page.w.netType) ? qsTr("Not a valid %1 address").arg(page.w.netName.toLowerCase()) : ""
            }
            BdxButton {
                text: qsTr("Save contact")
                variant: "primary"
                Layout.fillWidth: true
                enabled: name.text.length > 0 && WalletManager.addressValid(addr.text, page.w.netType)
                onClicked: {
                    page.adding = page.w.addAddressBookEntry(addr.text, name.text)
                }
            }
        }
    }
}

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import BeldexGui

// Explorer-style transaction table. `model` is TransactionHistoryModel or a JS array of maps.
ColumnLayout {
    id: root
    property var model
    property bool scrollable: true
    property string emptyText: qsTr("No transactions yet")
    property int listHeight: 300
    property bool showUnits: false   // testnet: rows may be privacy tokens, so every amount names its unit
    signal activated(var tx)
    spacing: 0

    // Narrow tables drop the hash (it is in the details a click away), then the height, instead of squeezing.
    readonly property int amountWidth: root.showUnits ? 230 : 170
    readonly property bool showHash: width >= 150 + 120 + amountWidth + 110 + 4 * 12 + 2 * Theme.pad + 160
    readonly property bool showHeight: width >= 150 + 120 + amountWidth + 110 + 3 * 12 + 2 * Theme.pad
    readonly property var cols: [
        { key: "date", title: qsTr("Date"), w: 150 },
        { key: "type", title: qsTr("Type"), w: 120 },
        showHash ? { key: "hash", title: qsTr("Transaction hash"), w: -1 } : { key: "spacer", title: "", w: -1 },
        { key: "amount", title: root.showUnits ? qsTr("Amount") : qsTr("Amount (BDX)"), w: amountWidth },
        { key: "conf", title: /*: Block height */ qsTr("Height"), w: 110 }
    ].filter(c => c.key !== "conf" || showHeight)

    // header row (#242424 like the explorer)
    Rectangle {
        Layout.fillWidth: true
        implicitHeight: 38
        color: Theme.row
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: Theme.pad
            anchors.rightMargin: Theme.pad
            spacing: 12
            Repeater {
                model: root.cols
                Mono {
                    required property var modelData
                    text: modelData.title
                    color: Theme.text
                    Layout.preferredWidth: modelData.w > 0 ? modelData.w : -1
                    Layout.fillWidth: modelData.w < 0
                    horizontalAlignment: modelData.key === "amount" ? Text.AlignRight : Text.AlignLeft
                }
            }
        }
    }

    ListView {
        id: list
        Layout.fillWidth: true
        Layout.fillHeight: root.scrollable
        implicitHeight: root.scrollable ? root.listHeight : contentHeight
        interactive: root.scrollable
        clip: true
        model: root.model
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: BdxScrollBar { visible: root.scrollable }
        SmoothScroll { flickable: list }

        delegate: Rectangle {
            id: rowItem
            // Works for both a QAbstractItemModel (roles) and a JS array (modelData).
            // JS/QVariantList models expose rows as modelData; TransactionHistoryModel exposes roles.
            readonly property bool fromList: model.hash === undefined
            readonly property var tx: fromList ? modelData : model
            width: ListView.view.width
            height: 44
            color: hover.containsMouse ? Theme.rowHover : "transparent"
            Behavior on color { ColorAnimation { duration: Theme.durFast } }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.pad
                anchors.rightMargin: Theme.pad
                spacing: 12
                Mono { text: rowItem.tx.dateText; color: Theme.textDim; Layout.preferredWidth: 150 }
                Item {
                    Layout.preferredWidth: 120
                    implicitHeight: 20
                    KindBadge { kind: rowItem.tx.kind; pending: rowItem.tx.pending; failed: rowItem.tx.failed; anchors.verticalCenter: parent.verticalCenter }
                }
                Mono {
                    visible: root.showHash
                    text: rowItem.tx.hash
                    color: Theme.green
                    elide: Text.ElideMiddle
                    Layout.fillWidth: true
                }
                Item { visible: !root.showHash; Layout.fillWidth: true }
                Mono {
                    readonly property bool zero: /^[0.]*$/.test(rowItem.tx.amount)
                    readonly property string unitText: root.showUnits && rowItem.tx.unit ? " " + rowItem.tx.unit : ""
                    readonly property string sign: rowItem.tx.kind === "token-register" || rowItem.tx.kind === "token-mint" ? "+"
                                                 : rowItem.tx.incoming ? "+" : "−"
                    text: zero ? "—" : sign + App.money(rowItem.tx.amount) + unitText
                    elide: Text.ElideLeft
                    color: zero ? Theme.textFaint : rowItem.tx.incoming ? Theme.green : Theme.text
                    font.bold: true
                    horizontalAlignment: Text.AlignRight
                    Layout.preferredWidth: root.amountWidth
                }
                Mono {
                    visible: root.showHeight
                    text: rowItem.tx.failed ? "—" : rowItem.tx.pending ? /*: In place of the block height: the transaction waits to be put in a block */ qsTr("mempool") : Number(rowItem.tx.height).toFixed(0)
                    color: rowItem.tx.pending ? Theme.amber : Theme.textDim
                    Layout.preferredWidth: 110
                }
            }
            MouseArea {
                id: hover
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.activated(rowItem.fromList ? rowItem.tx : root.model.get(index))
            }
        }

        Mono {
            anchors.centerIn: parent
            visible: root.scrollable && list.count === 0
            text: root.emptyText
            color: Theme.textFaint
            font.italic: true
        }
    }
    // Non-scrolling tables collapse to zero rows, so show the empty message below the header instead.
    Item {
        visible: !root.scrollable && list.count === 0
        implicitHeight: 64
        Layout.fillWidth: true
        Mono { anchors.centerIn: parent; text: root.emptyText; color: Theme.textFaint; font.italic: true }
    }
}

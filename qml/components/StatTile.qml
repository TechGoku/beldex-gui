import QtQuick
import QtQuick.Layouts
import BeldexGui

// One stat card: LABEL / big bold value + unit / optional sub-line. A coloured bar on the left (accent)
// tells the cards apart at a glance; without an accent the card is neutral.
Rectangle {
    id: root
    property string label
    property string value
    property string unit
    property string sub
    property color valueColor: Theme.text
    property color accent: "transparent"
    property bool loading: false

    color: Theme.tile
    border.width: 1
    border.color: Theme.border
    radius: 2
    Layout.fillWidth: true
    Layout.fillHeight: true
    Layout.preferredWidth: 100
    implicitHeight: col.implicitHeight + 40

    Rectangle {
        visible: root.accent.a > 0
        width: 3
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.margins: 1
        color: root.accent
    }

    ColumnLayout {
        id: col
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: 18
        anchors.rightMargin: 16
        anchors.topMargin: 18
        spacing: 8

        // One line in every tile, shrinking a little in narrow tiles, so the values of a row stay level.
        Caption {
            text: root.label
            color: Theme.textDim
            font.pixelSize: 11
            font.bold: true
            wrapMode: Text.NoWrap
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 8
            elide: Text.ElideRight
            Layout.fillWidth: true
        }
        RowLayout {
            spacing: 6
            Layout.fillWidth: true
            Mono {
                text: root.loading ? "—" : root.value
                color: root.valueColor
                // An amount is never cut off: in a narrow tile it gets smaller instead.
                readonly property real room: col.width - (unitText.visible ? unitText.width + 6 : 0)
                font.pixelSize: Math.max(11, Math.min(24, Math.floor(24 * room / Math.max(1, valueSize.advanceWidth))))
                font.bold: true
                elide: Text.ElideRight
                Layout.maximumWidth: room
                TextMetrics { id: valueSize; font.family: Theme.mono; font.pixelSize: 24; font.bold: true; text: root.loading ? "—" : root.value }
            }
            Mono {
                id: unitText
                text: root.unit
                visible: text.length > 0
                color: Theme.textDim
                font.pixelSize: 12
                font.bold: true
                Layout.alignment: Qt.AlignBaseline
            }
        }
        Mono {
            text: root.sub
            visible: text.length > 0
            color: Theme.textFaint
            font.pixelSize: 11
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
        }
    }
}

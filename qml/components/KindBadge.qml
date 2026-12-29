import QtQuick
import BeldexGui

// Small outlined tag for a transaction type.
Rectangle {
    property string kind: "in"
    property bool pending: false
    property bool failed: false     // dropped by the network: it will never confirm
    readonly property color tone: failed ? Theme.red : pending ? Theme.amber : Theme.kindColor(kind)
    implicitWidth: t.implicitWidth + 14
    implicitHeight: 20
    color: "transparent"
    border.color: Qt.rgba(tone.r, tone.g, tone.b, 0.45)
    Text {
        textFormat: Text.PlainText  // chain/node data must never render as markup
        id: t
        anchors.centerIn: parent
        //: Small tag on a transaction, in capitals
        text: parent.failed ? qsTr("FAILED") : parent.pending ? qsTr("PENDING") : Theme.kindLabel(parent.kind)
        color: parent.tone
        font.family: Theme.display
        font.pixelSize: 8
        font.letterSpacing: 1.4
        renderType: Text.NativeRendering
    }
}

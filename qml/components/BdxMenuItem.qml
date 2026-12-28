import QtQuick
import QtQuick.Controls.Basic
import BeldexGui

// One entry of a BdxMenu. `active` marks the current choice.
MenuItem {
    id: root
    property bool active: false
    property bool mono: true
    implicitHeight: 38
    leftPadding: 16
    rightPadding: 16
    contentItem: Text {
        text: root.text
        color: !root.enabled ? Theme.textFaint : root.active ? Theme.green : root.highlighted ? Theme.text : Theme.textDim
        font.family: root.mono ? Theme.mono : Theme.display
        font.pixelSize: root.mono ? 12 : 10
        font.letterSpacing: root.mono ? 0 : 1.8
        font.capitalization: root.mono ? Font.MixedCase : Font.AllUppercase
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
        renderType: Text.NativeRendering
    }
    background: Rectangle {
        color: root.highlighted ? Theme.hover : "transparent"
        Behavior on color { ColorAnimation { duration: Theme.durFast } }
        Rectangle { width: 2; height: parent.height; color: Theme.green; visible: root.active }
    }
}

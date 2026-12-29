import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import BeldexGui

// Square toggle with Michroma caption + mono description.
AbstractButton {
    id: control
    property string description: ""
    checkable: true
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    implicitHeight: row.implicitHeight
    implicitWidth: row.implicitWidth

    contentItem: RowLayout {
        id: row
        spacing: 14
        Rectangle {
            implicitWidth: 38
            implicitHeight: 20
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: 1
            color: control.checked ? Theme.greenDim : control.hovered ? Theme.hover : "transparent"
            border.color: control.visualFocus ? Theme.green : control.checked ? Theme.green : Theme.borderStrong
            border.width: control.visualFocus ? 2 : 1
            Behavior on color { ColorAnimation { duration: Theme.durMed } }
            Behavior on border.color { ColorAnimation { duration: Theme.durMed } }
            // The knob stretches while pressed and slides across on a decelerating curve.
            Rectangle {
                width: control.pressed ? 16 : 12
                height: 12
                y: 4
                x: control.checked ? parent.width - width - 4 : 4
                color: control.checked ? Theme.green : Theme.textFaint
                Behavior on x { NumberAnimation { duration: Theme.durMed; easing.type: Theme.easeOut } }
                Behavior on width { NumberAnimation { duration: Theme.durFast; easing.type: Theme.easeOut } }
                Behavior on color { ColorAnimation { duration: Theme.durMed } }
            }
        }
        ColumnLayout {
            spacing: 4
            Layout.fillWidth: true
            Text {
                text: control.text
                color: control.checked ? Theme.text : Theme.textDim
                Behavior on color { ColorAnimation { duration: Theme.durMed } }
                font.family: Theme.display
                font.pixelSize: 10
                font.letterSpacing: 1.8
                font.capitalization: Font.AllUppercase
                renderType: Text.NativeRendering
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            Mono {
                text: control.description
                visible: text.length > 0
                color: Theme.textFaint
                font.pixelSize: 11
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
        }
    }
    background: null
}

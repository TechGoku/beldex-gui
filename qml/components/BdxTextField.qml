import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import BeldexGui

// Caption + field + error/help line. `trailing` holds small inline buttons (PASTE, MAX, …).
ColumnLayout {
    id: root
    property alias label: cap.text
    property alias text: field.text
    property alias placeholderText: field.placeholderText
    property alias echoMode: field.echoMode
    property alias validator: field.validator
    property alias inputMethodHints: field.inputMethodHints
    property alias readOnly: field.readOnly
    property alias field: field
    property alias trailing: trailingRow.data
    property string error: ""
    property string help: ""
    property string suffix: ""
    property bool monoSmall: false
    // Password fields get a SHOW/HIDE toggle and are kept out of input-method prediction and history.
    readonly property bool isPassword: _password
    property bool _password: false
    property bool _revealed: false
    signal accepted()

    Component.onCompleted: if (field.echoMode === TextInput.Password) _password = true

    spacing: 8
    Layout.fillWidth: true
    Layout.alignment: Qt.AlignTop   // side by side with a field that has help text, the boxes still line up

    Caption { id: cap; visible: text.length > 0; Layout.fillWidth: true }

    Rectangle {
        Layout.fillWidth: true
        implicitHeight: Theme.controlHeight
        color: Theme.fieldBg
        border.width: 1
        border.color: root.error.length > 0 ? Theme.red : field.activeFocus ? Theme.green : Theme.borderStrong
        Behavior on border.color { ColorAnimation { duration: Theme.durMed } }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 14
            anchors.rightMargin: 6
            spacing: 6
            TextField {
                id: field
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: Theme.text
                placeholderTextColor: Theme.textFaint
                selectionColor: Theme.light ? Qt.rgba(0, 0.53, 0.23, 0.22) : Qt.rgba(0, 0.85, 0.35, 0.30)
                selectedTextColor: Theme.text
                font.family: Theme.mono
                font.pixelSize: root.monoSmall ? 12 : 13
                leftPadding: 0
                rightPadding: 0
                verticalAlignment: TextInput.AlignVCenter
                background: null
                selectByMouse: true
                inputMethodHints: root._password ? (Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase) : Qt.ImhNone
                onAccepted: root.accepted()
                // Never leave a typed secret revealed once the field is emptied or left.
                onTextChanged: if (text.length === 0) root._hide()
                onActiveFocusChanged: if (!activeFocus) root._hide()
            }
            Mono {
                text: root.suffix
                visible: text.length > 0
                color: Theme.textDim
                font.pixelSize: 12
                Layout.rightMargin: 8
            }
            BdxButton {
                compact: true
                visible: root._password
                //: Button that hides or shows the typed password
                text: root._revealed ? qsTr("Hide") : qsTr("Show")
                focusPolicy: Qt.NoFocus
                Accessible.name: root._revealed ? qsTr("Hide password") : qsTr("Show password")
                onClicked: {
                    root._revealed = !root._revealed
                    field.echoMode = root._revealed ? TextInput.Normal : TextInput.Password
                }
            }
            RowLayout { id: trailingRow; spacing: 4; Layout.fillWidth: false }
        }
    }

    Mono {
        text: root.error.length > 0 ? root.error : root.help
        visible: text.length > 0
        color: root.error.length > 0 ? Theme.red : Theme.textFaint
        font.pixelSize: 11
        wrapMode: Text.WordWrap
        Layout.fillWidth: true
    }

    function _hide() {
        if (_password && _revealed) {
            _revealed = false
            field.echoMode = TextInput.Password
        }
    }
}

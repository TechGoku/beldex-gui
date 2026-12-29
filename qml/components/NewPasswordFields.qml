import QtQuick
import QtQuick.Layouts
import BeldexGui

// A new wallet password: entry, repeat, strength meter. `valid` once it meets the policy (Security.passwordStrength)
// and both entries match. Every place that sets a wallet password uses this, so the rules are the same everywhere.
ColumnLayout {
    id: root
    property string label: qsTr("Password")
    // Set it together with a label of your own: the default puts the label into a sentence, which suits few languages.
    //: %1 is the label of the field above in small letters, for example "new password"
    property string repeatLabel: qsTr("Repeat password")
    property bool sideBySide: false
    property alias password: pw.text
    readonly property var strength: Security.passwordStrength(pw.text)
    readonly property bool matches: pw.text === pw2.text
    readonly property bool valid: strength.acceptable && matches && pw2.text.length > 0
    readonly property color meterColor: strength.score <= 1 ? Theme.red : strength.score === 2 ? Theme.amber : Theme.green
    signal accepted()

    function clear() { pw.text = ""; pw2.text = "" }
    function focusFirst() { pw.field.forceActiveFocus() }

    spacing: 10
    Layout.fillWidth: true

    GridLayout {
        columns: root.sideBySide ? 2 : 1
        columnSpacing: 12
        rowSpacing: 12
        Layout.fillWidth: true
        BdxTextField {
            id: pw
            label: root.label
            echoMode: TextInput.Password
            Layout.fillWidth: true
            onAccepted: pw2.field.forceActiveFocus()
        }
        BdxTextField {
            id: pw2
            label: root.repeatLabel
            echoMode: TextInput.Password
            Layout.fillWidth: true
            error: text.length > 0 && !root.matches ? qsTr("Passwords don't match") : ""
            onAccepted: if (root.valid) root.accepted()
        }
    }

    RowLayout {
        spacing: 4
        Layout.fillWidth: true
        Repeater {
            model: 4
            Rectangle {
                required property int index
                Layout.fillWidth: true
                implicitHeight: 4
                color: pw.text.length > 0 && index < Math.max(1, root.strength.score) ? root.meterColor : Theme.borderStrong
                Behavior on color { ColorAnimation { duration: 120 } }
            }
        }
        Mono {
            text: root.strength.label
            color: root.meterColor
            font.pixelSize: 11
            horizontalAlignment: Text.AlignRight
            Layout.preferredWidth: 96
        }
    }
    Mono {
        text: root.strength.hint
        visible: text.length > 0
        color: root.strength.acceptable ? Theme.textFaint : (pw.text.length > 0 ? Theme.amber : Theme.textFaint)
        font.pixelSize: 11
        wrapMode: Text.WordWrap
        Layout.fillWidth: true
    }
}

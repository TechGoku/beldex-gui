import QtQuick
import QtQuick.Layouts
import BeldexGui

// Big Michroma page heading + mono subtitle ("BLOCKCHAIN EXPLORER" / "Server time: …")
ColumnLayout {
    property alias title: t.text
    property alias subtitle: s.text
    spacing: 10

    Text {

        textFormat: Text.PlainText  // chain/node data must never render as markup
        id: t
        color: Theme.text
        font.family: Theme.display
        font.pixelSize: Theme.fontTitle
        fontSizeMode: Text.HorizontalFit   // a long title shrinks beside its buttons before it is cut
        minimumPixelSize: 18
        font.letterSpacing: 1.6
        font.capitalization: Font.AllUppercase
        renderType: Text.NativeRendering
        Layout.fillWidth: true
        elide: Text.ElideRight
    }
    Mono {
        id: s
        color: Theme.textDim
        font.pixelSize: 11
        visible: text.length > 0
        Layout.fillWidth: true
        // A sentence goes on in a second line; an address or a path is shortened in its middle.
        readonly property bool longWord: /\S{40,}/.test(text)
        wrapMode: longWord ? Text.NoWrap : Text.WordWrap
        elide: longWord ? Text.ElideMiddle : Text.ElideNone
    }
}

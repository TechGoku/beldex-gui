import QtQuick
import BeldexGui

// Body text: Space Mono, like every value on the explorer.
Text {
    textFormat: Text.PlainText  // chain/node data must never render as markup
    color: Theme.text
    font.family: Theme.mono
    font.pixelSize: Theme.fontSmall
    renderType: Text.NativeRendering
}

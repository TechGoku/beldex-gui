import QtQuick
import QtQuick.Controls.Basic
import BeldexGui

// Drop-down menu in the app's style (the Basic style's menu is light grey in both themes). Use BdxMenuItem inside.
Menu {
    id: root
    padding: 1
    margins: 12
    // As wide as the longest entry (within 220–460), so entries are not cut short.
    implicitWidth: {
        let widest = 0
        for (let i = 0; i < count; ++i) {
            const it = itemAt(i)
            if (it && it.visible && it.contentItem)
                widest = Math.max(widest, it.contentItem.implicitWidth + it.leftPadding + it.rightPadding)
        }
        return Math.min(460, Math.max(220, widest + 2))
    }
    // Drops in a few pixels while it fades in, like a macOS menu; closes with a quick fade.
    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.durFast; easing.type: Theme.easeOut }
            NumberAnimation { property: "scale"; from: 0.97; to: 1; duration: Theme.durMed; easing.type: Theme.easeOut }
        }
    }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.durFast; easing.type: Theme.easeIn } }
    transformOrigin: Item.Top
    background: Item {
        FloatShadow { anchors.fill: parent; depth: 0.5 }
        Rectangle {
            anchors.fill: parent
            color: Theme.panel
            border.color: Theme.borderStrong
            Rectangle { width: parent.width; height: 2; color: Theme.green }
        }
    }
    delegate: BdxMenuItem {}
}

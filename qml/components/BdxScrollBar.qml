import QtQuick
import QtQuick.Controls.Basic
import BeldexGui

// Overlay scrollbar, as on macOS: a thin rounded thumb that appears while scrolling or under the pointer, widens when
// hovered, and fades out when idle. It takes no room from the content.
ScrollBar {
    id: bar
    property bool alwaysShown: false
    readonly property bool needed: size < 1.0
    // SmoothScroll moves the content itself, which doesn't make the bar "active": show it while the position changes.
    property bool recent: false
    onPositionChanged: { recent = true; recentTimer.restart() }
    readonly property Timer recentTimer: Timer { interval: 800; onTriggered: bar.recent = false }
    readonly property bool shown: needed && (alwaysShown || active || recent || hovered || pressed)

    policy: needed ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
    padding: 2
    minimumSize: 0.06
    hoverEnabled: true
    implicitWidth: hovered || pressed ? 11 : 8
    Behavior on implicitWidth { NumberAnimation { duration: Theme.durFast; easing.type: Theme.easeOut } }

    contentItem: Rectangle {
        implicitWidth: 4
        radius: width / 2
        color: bar.pressed ? Theme.textDim : bar.hovered ? Theme.textFaint : Theme.borderStrong
        opacity: bar.shown ? 1 : 0
        Behavior on opacity {
            // appears at once, leaves after a moment
            NumberAnimation { duration: bar.shown ? Theme.durFast : Theme.durSlow * 2; easing.type: Theme.easeOut }
        }
        Behavior on color { ColorAnimation { duration: Theme.durFast } }
    }
    background: Rectangle {
        color: Theme.light ? Qt.rgba(0, 0, 0, 0.04) : Qt.rgba(1, 1, 1, 0.04)
        radius: width / 2
        opacity: bar.hovered || bar.pressed ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: Theme.durMed } }
    }
}

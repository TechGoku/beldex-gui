import QtQuick
import QtQuick.Layouts
import BeldexGui

// Row of mutually exclusive chips: model = [{value, label}] or ["A", "B"]. The selection is one highlight that slides
// to the chip picked, like a segmented control, instead of jumping.
Item {
    id: root
    property var model: []
    property var current
    signal picked(var value)

    // One line at its natural width; given less room, the chips wrap onto more lines.
    implicitWidth: { let w = 1; for (let i = 0; i < chips.count; ++i) { const c = chips.itemAt(i); if (c) w += c.width - 1 } return w }
    implicitHeight: row.implicitHeight
    Accessible.role: Accessible.PageTabList

    readonly property int activeIndex: {
        const m = root.model || []
        for (let i = 0; i < m.length; ++i) {
            const v = typeof m[i] === "object" ? m[i].value : m[i]
            if (v === root.current) return i
        }
        return -1
    }
    readonly property Item activeItem: chips.count > 0 && activeIndex >= 0 ? chips.itemAt(activeIndex) : null

    // The highlight only animates once the row has been laid out, so it doesn't slide in on first show.
    property bool ready: false
    Timer { interval: 80; running: true; onTriggered: root.ready = true }

    Flow {
        id: row
        width: Math.max(root.width, 1)
        spacing: -1   // neighbours share a border
        Repeater {
            id: chips
            model: root.model
            delegate: Rectangle {
                required property var modelData
                required property int index
                readonly property var value: typeof modelData === "object" ? modelData.value : modelData
                readonly property string label: typeof modelData === "object" ? modelData.label : String(modelData)
                readonly property bool active: root.current === value
                implicitHeight: 32
                implicitWidth: txt.implicitWidth + 28
                color: !active && ma.containsMouse ? Theme.hover : "transparent"
                border.width: 1
                border.color: Theme.borderStrong
                Behavior on color { ColorAnimation { duration: Theme.durFast } }
                Accessible.role: Accessible.PageTab
                Accessible.name: label
                Accessible.selected: active
                Text {
                    id: txt
                    anchors.centerIn: parent
                    text: parent.label
                    color: parent.active ? Theme.green : ma.containsMouse ? Theme.text : Theme.textDim
                    font.family: Theme.display
                    font.pixelSize: 10
                    font.letterSpacing: 1.8
                    font.capitalization: Font.AllUppercase
                    renderType: Text.NativeRendering
                    Behavior on color { ColorAnimation { duration: Theme.durMed } }
                }
                MouseArea {
                    id: ma
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: { root.current = parent.value; root.picked(parent.value) }
                }
            }
        }
    }

    Rectangle {
        id: highlight
        visible: root.activeItem !== null
        x: root.activeItem ? root.activeItem.x : 0
        y: root.activeItem ? root.activeItem.y : 0
        width: root.activeItem ? root.activeItem.width : 0
        height: root.activeItem ? root.activeItem.height : 0
        color: Theme.greenDim
        border.width: 1
        border.color: Theme.green
        Behavior on x { enabled: root.ready; NumberAnimation { duration: Theme.durSlow; easing.type: Theme.easeOut } }
        Behavior on width { enabled: root.ready; NumberAnimation { duration: Theme.durSlow; easing.type: Theme.easeOut } }
    }
}

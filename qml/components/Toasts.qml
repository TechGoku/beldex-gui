import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import BeldexGui

// Bottom-right stack of short notifications. Call show(text, tone) with tone "ok" | "error" | "info".
// They live in a popup layer above dialogs (a "Wrong password" error is not hidden behind the dimmed dialog) and
// below the lock screen (nothing about the wallet shows while it is locked).
Item {
    id: root
    readonly property int maxToasts: 4

    function show(text, tone) {
        if (!text || text.length === 0) return
        // The same message again (a retry, a repeated error) refreshes the one on screen instead of stacking.
        for (let i = 0; i < toastModel.count; ++i)
            if (toastModel.get(i).text === text) { toastModel.remove(i); break }
        toastModel.insert(0, { text: text, tone: tone || "info", serial: ++serial })
        while (toastModel.count > maxToasts) toastModel.remove(toastModel.count - 1)
    }
    property int serial: 0

    ListModel { id: toastModel }

    Popup {
        id: layer
        parent: Overlay.overlay
        visible: toastModel.count > 0
        z: 900                       // dialogs are 0, the lock screen 1000
        modal: false
        focus: false
        closePolicy: Popup.NoAutoClose
        padding: 0
        margins: 0
        background: null
        x: parent ? parent.width - width - 24 : 0
        y: parent ? parent.height - height - 24 : 0
        width: stack.implicitWidth
        height: stack.implicitHeight

        contentItem: Column {
            id: stack
            spacing: 8
            // The others glide to their new places when one arrives or leaves.
            move: Transition { NumberAnimation { properties: "y"; duration: Theme.durMed; easing.type: Theme.easeOut } }
            Repeater {
                model: toastModel
                delegate: Item {
                    id: slot
                    required property string text
                    required property string tone
                    required property int index
                    readonly property color accent: tone === "error" ? Theme.red : tone === "ok" ? Theme.green : Theme.textDim
                    property bool leaving: false
                    anchors.right: parent ? parent.right : undefined
                    width: Math.min(440, msg.implicitWidth + 58)
                    height: Math.max(44, msg.implicitHeight + 26)
                    Accessible.role: Accessible.AlertMessage
                    Accessible.name: text

                    // Slides out to the right and fades, then leaves the model.
                    function dismiss() {
                        if (leaving) return
                        leaving = true
                        out.start()
                    }
                    SequentialAnimation {
                        id: out
                        ParallelAnimation {
                            NumberAnimation { target: card; property: "x"; to: 32; duration: Theme.durMed; easing.type: Theme.easeIn }
                            NumberAnimation { target: card; property: "opacity"; to: 0; duration: Theme.durMed; easing.type: Theme.easeIn }
                        }
                        ScriptAction { script: toastModel.remove(slot.index) }
                    }

                    Item {
                        id: card
                        width: parent.width
                        height: parent.height
                        x: 32
                        opacity: 0
                        Component.onCompleted: { x = 0; opacity = 1 }
                        Behavior on x { enabled: !slot.leaving; NumberAnimation { duration: Theme.durSlow; easing.type: Theme.easeOut } }
                        Behavior on opacity { enabled: !slot.leaving; NumberAnimation { duration: Theme.durMed; easing.type: Theme.easeOut } }

                        FloatShadow { anchors.fill: parent; depth: 0.45 }
                        Rectangle {
                            anchors.fill: parent
                            color: Theme.panel
                            border.color: Qt.rgba(slot.accent.r, slot.accent.g, slot.accent.b, 0.6)
                            Rectangle { width: 3; height: parent.height; color: slot.accent }
                        }
                        Mono {
                            id: msg
                            anchors.verticalCenter: parent.verticalCenter
                            x: 20
                            width: Math.min(382, implicitWidth)
                            text: slot.text
                            wrapMode: Text.Wrap
                            color: Theme.text
                        }
                        Text {
                            anchors.right: parent.right
                            anchors.rightMargin: 12
                            anchors.verticalCenter: parent.verticalCenter
                            text: "×"
                            color: closeMouse.containsMouse ? Theme.text : Theme.textFaint
                            font.pixelSize: 16
                            Behavior on color { ColorAnimation { duration: Theme.durFast } }
                        }
                        MouseArea {
                            id: closeMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: slot.dismiss()
                        }
                    }
                    // Errors stay longer; hovering keeps a toast until the pointer leaves.
                    Timer {
                        running: !closeMouse.containsMouse && !slot.leaving
                        interval: slot.tone === "error" ? 7000 : 4000
                        onTriggered: slot.dismiss()
                    }
                }
            }
        }
    }
}

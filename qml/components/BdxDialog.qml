import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Effects
import QtQuick.Layouts
import BeldexGui

// Modal panel: heading, body (default children), footer buttons.
Popup {
    id: root
    property string title
    default property alias body: content.data
    property alias footer: footerRow.data
    property int dialogWidth: 560

    parent: Overlay.overlay
    anchors.centerIn: parent
    // At least as wide as its buttons, so a long footer never sticks out of the dialog.
    width: Math.min(Math.max(dialogWidth, footerRow.implicitWidth + 44), (parent ? parent.width : dialogWidth) - 48)
    modal: true
    focus: true
    padding: 0
    closePolicy: Popup.CloseOnEscape

    // Frosted backdrop: a still snapshot of the window, blurred and tinted, as behind a macOS sheet. With the software
    // renderer (no shaders) it is a plain tint. The snapshot is taken once, when the dialog opens.
    Overlay.modal: Item {
        readonly property bool gpu: GraphicsInfo.api !== GraphicsInfo.Software && GraphicsInfo.api !== GraphicsInfo.Unknown
        ShaderEffectSource {
            id: snap
            anchors.fill: parent
            sourceItem: parent.gpu ? App.backdropSource : null
            live: false
            hideSource: false
            visible: false
        }
        MultiEffect {
            anchors.fill: parent
            source: snap
            visible: parent.gpu && App.backdropSource !== null
            blurEnabled: true
            blur: 0.85
            blurMax: 56
            saturation: -0.15
        }
        Rectangle {
            anchors.fill: parent
            color: Theme.light ? Qt.rgba(0.1, 0.12, 0.11, parent.gpu ? 0.18 : 0.35) : Qt.rgba(0, 0, 0, parent.gpu ? 0.5 : 0.72)
        }
    }

    // Arrives slightly small and settles to full size while it fades in; leaves quicker than it came.
    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.durMed; easing.type: Theme.easeOut }
            NumberAnimation { property: "scale"; from: 0.96; to: 1; duration: Theme.durMed; easing.type: Theme.easeOut }
        }
    }
    exit: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.durFast; easing.type: Theme.easeIn }
            NumberAnimation { property: "scale"; from: 1; to: 0.98; duration: Theme.durFast; easing.type: Theme.easeIn }
        }
    }

    background: Item {
        FloatShadow { anchors.fill: parent }
        Rectangle {
            anchors.fill: parent
            color: Theme.panel
            border.color: Theme.borderStrong
            Rectangle { width: parent.width; height: 2; color: Theme.green }
        }
    }

    // Never taller than the window: the body scrolls when it does not fit (small windows, long confirmations).
    readonly property real maxHeight: (parent ? parent.height : 800) - 48

    contentItem: ColumnLayout {
        spacing: 0
        Text {
            id: heading
            text: root.title
            color: Theme.text
            font.family: Theme.display
            font.pixelSize: 13
            font.letterSpacing: Theme.headingSpacing
            font.capitalization: Font.AllUppercase
            renderType: Text.NativeRendering
            Layout.fillWidth: true
            Layout.margins: 22
            Layout.bottomMargin: 16
            wrapMode: Text.WordWrap
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border }
        Flickable {
            id: bodyFlick
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(content.implicitHeight + 44,
                                             root.maxHeight - heading.implicitHeight - 38 - (footerRow.visible ? footerRow.implicitHeight + 34 : 0) - 2)
            contentWidth: width
            contentHeight: content.implicitHeight + 44
            readonly property bool overflows: contentHeight > height + 1
            clip: overflows
            interactive: overflows
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: BdxScrollBar { alwaysShown: bodyFlick.overflows }
            SmoothScroll { flickable: bodyFlick }
            ColumnLayout {
                id: content
                x: 22
                y: 22
                width: bodyFlick.width - 44
                spacing: 14
            }
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border; visible: footerRow.children.length > 0 }
        RowLayout {
            id: footerRow
            Layout.fillWidth: true
            Layout.margins: 16
            Layout.leftMargin: 22
            Layout.rightMargin: 22
            spacing: 10
            visible: children.length > 0
        }
    }
}

import QtQuick
import QtQuick.Effects
import BeldexGui

// Soft shadow for floating layers (dialogs, menus, toasts): put it first inside the layer's background, filling it.
// A hidden solid shape of the same size feeds the blur; the layer's own surface is drawn over it, so only the shadow
// shows. Without GPU rendering (software scene graph) it draws nothing and the layer simply has no shadow.
Item {
    id: root
    property real radius: 0
    property real depth: 1.0          // 0.5 for small things (toasts, menus), 1 for dialogs
    readonly property bool gpu: GraphicsInfo.api !== GraphicsInfo.Software && GraphicsInfo.api !== GraphicsInfo.Unknown

    Rectangle {
        id: shape
        anchors.fill: parent
        radius: root.radius
        color: "black"
        visible: false
    }
    MultiEffect {
        visible: root.gpu
        anchors.fill: shape
        source: shape
        autoPaddingEnabled: true
        shadowEnabled: true
        shadowColor: Theme.shadow
        shadowBlur: 1.0
        blurMax: Math.round(48 * root.depth)
        shadowVerticalOffset: Math.round(14 * root.depth)
        shadowScale: 1.0
    }
}

import QtQuick
import BeldexGui

// Smooth mouse-wheel scrolling for a Flickable: each notch glides about 110 px on a decelerating curve, and notches in
// quick succession add up instead of restarting. Touchpads already scroll pixel by pixel and are left to the Flickable.
// At either end the wheel is passed on, so an outer page keeps scrolling past an inner list.
WheelHandler {
    id: h
    required property Flickable flickable
    property real notch: 110
    property real goal: 0
    acceptedDevices: PointerDevice.Mouse
    enabled: flickable.interactive

    function bounds() {
        const lo = flickable.originY - flickable.topMargin
        const hi = flickable.originY + flickable.contentHeight + flickable.bottomMargin - flickable.height
        return [lo, Math.max(lo, hi)]
    }
    onWheel: event => {
        const dy = event.angleDelta.y
        const b = bounds()
        if (dy === 0 || b[1] <= b[0]) { event.accepted = false; return }
        const from = h.glide.running ? h.goal : flickable.contentY
        const to = Math.min(b[1], Math.max(b[0], from - dy / 120 * notch))
        if (Math.abs(to - flickable.contentY) < 0.5 && !h.glide.running) { event.accepted = false; return }
        h.goal = to
        h.glide.stop()
        if (Theme.reduceMotion) { flickable.contentY = to; return }
        h.glide.from = flickable.contentY
        h.glide.to = to
        h.glide.start()
    }
    // (a handler takes no children: the animation and the connection are held in properties)
    property NumberAnimation glide: NumberAnimation { target: h.flickable; property: "contentY"; duration: 280; easing.type: Easing.OutCubic }
    // A drag or flick takes over from a glide in progress.
    property Connections _drag: Connections {
        target: h.flickable
        function onMovementStarted() { h.glide.stop() }
    }
}

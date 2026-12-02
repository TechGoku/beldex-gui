import QtQuick
import QtQuick.Layouts
import BeldexGui

// Grid of StatTiles, as separate cards with a small gap between them.
Rectangle {
    id: root
    property int columns: 4
    default property alias tiles: grid.data
    color: "transparent"
    implicitHeight: grid.implicitHeight
    implicitWidth: grid.implicitWidth

    GridLayout {
        id: grid
        anchors.fill: parent
        columns: root.columns
        columnSpacing: 12
        rowSpacing: 12
    }
}

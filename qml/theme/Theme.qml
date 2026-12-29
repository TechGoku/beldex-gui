pragma Singleton
import QtQuick

// Design tokens taken from explorer.beldex.io (static/style.css :root).
QtObject {
    // Colour scheme: "dark" (default), "light", or "system" (follows the OS). The app sets `mode` from
    // Settings › Appearance; --theme=dark|light on the command line overrides it (screenshot tours).
    property string mode: "dark"
    readonly property string forced: {
        for (const a of Qt.application.arguments)
            if (a.startsWith("--theme="))
                return a.slice(8)
        return ""
    }
    readonly property bool light: {
        const m = forced.length ? forced : mode
        return m === "light" || (m === "system" && Qt.styleHints.colorScheme === Qt.ColorScheme.Light)
    }
    function pick(dark, lightValue) { return light ? lightValue : dark }

    // surfaces
    readonly property color bg: pick("#0a0a0a", "#f4f6f5")
    readonly property color panel: pick("#121212", "#ffffff")
    readonly property color header: pick("#050505", "#ffffff")
    readonly property color row: pick("#1d1d1d", "#eef1ef")          // table header row
    readonly property color rowHover: pick("#1a1a1a", "#f1f6f2")
    readonly property color border: pick("#2a2a2a", "#dde2df")
    readonly property color borderStrong: pick("#3c3c3c", "#c3cbc6")
    readonly property color fieldBg: pick("#070707", "#ffffff")       // inputs, seed words
    readonly property color hover: pick("#1a1a1a", "#eaf0ec")         // ghost button / nav hover
    readonly property color tile: pick("#151515", "#ffffff")          // stat cards
    readonly property real dotOpacity: light ? 0.0 : 0.8               // explorer dot grid

    // text
    readonly property color text: pick("#f5f5f5", "#111513")
    readonly property color textDim: pick("#b4b4b4", "#4a524e")
    readonly property color textFaint: pick("#8a8a8a", "#6b746f")

    // accents
    readonly property color green: pick("#00d959", "#00873a")
    readonly property color greenNav: pick("#00c853", "#007a35")
    readonly property color greenDim: light ? Qt.rgba(0, 135 / 255, 58 / 255, 0.10) : Qt.rgba(0, 217 / 255, 89 / 255, 0.12)
    readonly property color red: pick("#ff5c69", "#c9283a")
    readonly property color amber: pick("#ffb84a", "#a86100")
    readonly property color blue: pick("#5b9bff", "#1f5fd1")
    readonly property color controlBg: pick("#ffffff", "#111513")      // primary button
    readonly property color controlFg: pick("#000000", "#ffffff")
    readonly property color controlHover: pick("#ececec", "#2a302d")
    readonly property color controlDown: pick("#d9d9d9", "#3a413d")
    readonly property color demoBanner: pick("#1d1400", "#fff3d6")

    // type
    readonly property string display: "Michroma"
    readonly property string mono: "Space Mono"

    readonly property int fontTiny: 10
    readonly property int fontSmall: 12
    readonly property int fontBody: 13
    readonly property int fontValue: 21
    readonly property int fontTitle: 30

    readonly property real labelSpacing: 2.4   // letter-spacing of Michroma labels
    readonly property real headingSpacing: 2.6

    // motion: one set of timings and curves for the whole app, so everything moves alike. Decelerating curves only (things
    // arrive quickly and settle), nothing linear, nothing longer than a third of a second. reduceMotion (Settings ›
    // Appearance) turns every animation into an instant change.
    property bool reduceMotion: false
    readonly property int durFast: reduceMotion ? 0 : 120      // hover, press, colour
    readonly property int durMed: reduceMotion ? 0 : 220       // dialogs, menus, pages, switches
    readonly property int durSlow: reduceMotion ? 0 : 320      // larger moves: indicators, theme change
    readonly property int easeOut: Easing.OutCubic
    readonly property int easeIn: Easing.InCubic
    // soft shadow under floating layers (dialogs, menus, toasts)
    readonly property color shadow: light ? Qt.rgba(0.06, 0.09, 0.07, 0.18) : Qt.rgba(0, 0, 0, 0.55)

    // layout
    readonly property int gutter: 24
    readonly property int pad: 18
    readonly property int controlHeight: 40
    readonly property int maxContentWidth: 1240

    function kindColor(kind) {
        switch (kind) {
        case "in": case "reward": case "miner": return green
        case "out": return text
        case "stake": return blue
        case "bns": return amber
        case "token-register": case "token-mint": return green
        case "burn": case "token-burn": return red
        case "token-update": return blue
        }
        return textDim
    }
    function kindLabel(kind) {
        switch (kind) {
        //: Badge on a transaction, in capitals: money that came in
        case "in": return qsTr("RECEIVED")
        //: Badge on a transaction, in capitals: money that went out
        case "out": return qsTr("SENT")
        //: Badge on a transaction, in capitals. MN = master node
        case "reward": return qsTr("MN REWARD")
        //: Badge on a transaction, in capitals
        case "miner": return qsTr("MINER REWARD")
        //: Badge on a transaction, in capitals: coins staked to a master node
        case "stake": return qsTr("STAKE")
        case "bns": return "BNS"
        //: Badge on a transaction, in capitals: a token was created
        case "token-register": return qsTr("NEW TOKEN")
        //: Badge on a transaction, in capitals: new units of a token were made
        case "token-mint": return qsTr("MINTED")
        //: Badge on a transaction, in capitals: coins or tokens were destroyed for good
        case "burn": case "token-burn": return qsTr("BURNED")
        //: Badge on a transaction, in capitals: a token's details were changed
        case "token-update": return qsTr("UPDATED")
        }
        return kind.toUpperCase()
    }
}

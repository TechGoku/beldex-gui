import QtQuick
import QtQuick.Layouts
import BeldexGui

// Moves the open wallet to another network. A wallet file belongs to one network, so the same seed is kept as
// a separate wallet per network, next to the original (WalletManager.networkSibling); switching saves and
// closes this one and opens (or first creates) that one.
BdxDialog {
    id: root
    title: qsTr("Switch network")
    dialogWidth: 560

    property int target: -1
    property var sibling: ({})
    property string probeAddress: ""
    property var probeList: []
    property double nodeHeight: 0
    readonly property var w: WalletManager.wallet
    readonly property int current: w ? w.netType : -1
    readonly property string currentName: current >= 0 ? App.netNames[current] : ""
    readonly property string targetName: target >= 0 ? App.netNames[target] : ""
    readonly property bool isNew: target !== current && sibling.exists === false

    function show() {
        if (!w)
            return
        pw.text = ""
        pick(current === 0 ? 1 : 0)
        open()
        pw.field.forceActiveFocus()
    }

    function pick(net) {
        target = net
        netChips.current = net   // the chips' own click handler replaces any binding, so set it here
        sibling = WalletManager.networkSibling(net)
        pw.error = ""
        heightField.error = ""
        heightField.text = ""
        nodeHeight = 0
        probeAddress = ""
        scan.current = "new"
        if (!isNew)
            return
        // "New on this network" starts at the current block: ask that network's node how far it is.
        const custom = App.nodeFor(net)
        const list = custom.length ? [custom] : App.publicNodesFor(net)
        if (list.length > 0 && App.nodeModeFor(net) !== "local") {
            probeAddress = list[0]
            probeList = list.slice(1)
            DaemonManager.probe(probeAddress, net)
        } else {
            scan.current = "full"
        }
    }

    function submit() {
        if (!w || target === current || WalletManager.busy)
            return
        let height = 0
        if (isNew) {
            if (scan.current === "new") {
                if (nodeHeight <= 0) {
                    pw.error = probeAddress.length > 0
                        //: %1 is a network name: mainnet, testnet or devnet
                        ? qsTr("Still asking the %1 node for its height. Try again, or pick another start.").arg(targetName.toLowerCase())
                        //: %1 is a network name: mainnet, testnet or devnet
                        : qsTr("No %1 node answered. Pick Full history or a block.").arg(targetName.toLowerCase())
                    return
                }
                height = Math.max(0, nodeHeight - 20)   // a little margin for blocks mined meanwhile
            } else if (scan.current === "block") {
                height = parseInt(heightField.text, 10)
                if (isNaN(height) || height < 0) {
                    heightField.error = qsTr("Enter a block number")
                    return
                }
                if (nodeHeight > 0 && height > nodeHeight) {
                    //: %1 is a number of blocks, already formatted
                    heightField.error = qsTr("The chain has only %1 blocks").arg(App.fmtHeight(nodeHeight))
                    return
                }
            }
        }
        const err = WalletManager.switchNetwork(target, pw.text, height)
        if (err.length > 0) {
            pw.error = err
            return
        }
        pw.text = ""
        close()
    }

    Connections {
        target: DaemonManager
        function onProbed(address, ok, height, message) {
            if (!root.visible || address !== root.probeAddress)
                return
            root.probeAddress = ""
            if (ok && height > 0) {
                root.nodeHeight = height
            } else if (root.probeList.length > 0) {   // that one is down: ask the next
                root.probeAddress = root.probeList[0]
                root.probeList = root.probeList.slice(1)
                DaemonManager.probe(root.probeAddress, root.target)
            } else if (scan.current === "new") {
                scan.current = "full"
            }
        }
    }

    ChipGroup {
        id: netChips
        model: WalletManager.showTestNetworks
               ? [{ value: 0, label: qsTr("Mainnet") }, { value: 1, label: qsTr("Testnet") }, { value: 2, label: qsTr("Devnet") }]
               : [{ value: 0, label: qsTr("Mainnet") }]
        onPicked: v => root.pick(v)
    }

    Mono {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: Theme.textDim
        lineHeight: 1.3
        text: root.target === root.current
              //: %1 is a network name: MAINNET, TESTNET or DEVNET
              ? qsTr("This wallet is open on %1.").arg(root.currentName)
              : root.isNew
                //: %1 is the network of the new copy, %2 the network of the open wallet (MAINNET, TESTNET or DEVNET), %3 the name of the copy
                ? qsTr("Creates a %1 copy of this wallet from its seed (the same keys, with %1 addresses), saved next to it as “%3”. Your %2 wallet isn't changed: switch back here any time.")
                      .arg(root.targetName).arg(root.currentName).arg(root.sibling.name)
                  //: %1 is a network name: testnet or devnet
                  + (root.target !== 0 ? " " + qsTr("The first sync downloads the %1 block list, which takes several minutes; later switches open quickly.").arg(root.targetName.toLowerCase()) : "")
                //: %1 is the network of the copy, %2 the network of the open wallet (MAINNET, TESTNET or DEVNET), %3 the name of the copy
                : qsTr("Opens “%3”, this wallet's %1 copy. Your %2 wallet is saved and closed first.")
                      .arg(root.targetName).arg(root.currentName).arg(root.sibling.name)
    }

    ColumnLayout {
        visible: root.isNew
        spacing: 8
        Layout.fillWidth: true
        //: Heading above the choices "Now (new account)", "Full history" and "Block…"; %1 is a network name: mainnet, testnet or devnet
        Caption { text: qsTr("Scan %1 history from").arg(root.targetName.toLowerCase()) }
        ChipGroup {
            id: scan
            model: [{ value: "new", label: qsTr("Now (new account)") }, { value: "full", label: qsTr("Full history") }, { value: "block", label: /*: choice: scan from a block number that is entered next */ qsTr("Block…") }]
            current: "new"
        }
        Mono {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.textFaint
            font.pixelSize: 11
            text: scan.current === "new"
                  //: %1 is a block number, %2 a network name: mainnet, testnet or devnet
                  ? (root.nodeHeight > 0 ? qsTr("Starts at block %1. Pick Full history if this seed was already used on %2.").arg(App.fmtHeight(root.nodeHeight)).arg(root.targetName.toLowerCase())
                     //: %1 is the address of a node
                     : root.probeAddress.length > 0 ? qsTr("Asking %1 for the current block…").arg(root.probeAddress)
                     //: %1 is a network name: mainnet, testnet or devnet
                     : qsTr("No %1 node answered; pick Full history or a block.").arg(root.targetName.toLowerCase()))
                  //: %1 is a network name: mainnet, testnet or devnet
                  : scan.current === "full" ? qsTr("Scans every block from the start. Slower, but finds any earlier %1 transactions.").arg(root.targetName.toLowerCase())
                  : qsTr("Scans from the block you enter.")
        }
        BdxTextField {
            id: heightField
            visible: scan.current === "block"
            label: qsTr("Block height")
            placeholderText: "0"
            inputMethodHints: Qt.ImhDigitsOnly
            onAccepted: root.submit()
        }
    }

    BdxTextField {
        id: pw
        visible: root.target !== root.current
        label: root.isNew || root.sibling.exists !== true ? qsTr("Wallet password") : /*: %1 is the name of a wallet */ qsTr("Password of %1").arg(root.sibling.name)
        help: root.isNew ? qsTr("The copy gets the same password.") : ""
        echoMode: TextInput.Password
        onAccepted: root.submit()
    }

    footer: [
        Item { Layout.fillWidth: true },
        BdxButton { text: qsTr("Cancel"); onClicked: root.close() },
        BdxButton {
            text: WalletManager.busy ? WalletManager.busyText : root.isNew ? qsTr("Create & switch") : /*: button: switches to the chosen network */ qsTr("Switch")
            variant: "primary"
            enabled: root.target !== root.current && !WalletManager.busy
            onClicked: root.submit()
        }
    ]
}

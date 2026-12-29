import QtQuick
import QtQuick.Dialogs
import QtQuick.Layouts
import BeldexGui

BdxPage {
    id: page
    readonly property var w: WalletManager.wallet
    readonly property var h: w ? w.history : null

    title: qsTr("Transaction history")
    subtitle: !h ? "" : h.totalCount === 0 && !w.synchronized ? qsTr("Not read yet")
              /*: %1 is how many transactions match the filter, %n how many there are in all */
              : qsTr("%1 of %n transactions", "", h.totalCount).arg(h.count) + (w.synchronized ? "" : " · " + qsTr("still syncing"))

    headerRight: [
        BdxButton { text: qsTr("Export CSV"); enabled: page.h && page.h.totalCount > 0; onClicked: csvDialog.open() }
    ]

    // Filters and search on one line when they fit, the search under the filters when not.
    GridLayout {
        id: filterRow
        Layout.fillWidth: true
        readonly property bool oneLine: width >= chips.implicitWidth + 360 + 32
        columns: oneLine ? 3 : 1
        columnSpacing: 16
        rowSpacing: 12
        ChipGroup {
            id: chips
            current: page.h ? page.h.filter : "all"
            model: [
                { value: "all", label: /*: Filter: every transaction */ qsTr("All") }, { value: "in", label: /*: Filter: incoming transactions */ qsTr("In") }, { value: "out", label: /*: Filter: outgoing transactions */ qsTr("Out") },
                { value: "reward", label: qsTr("Rewards") }, { value: "stake", label: qsTr("Stakes") },
                { value: "bns", label: "BNS" }
            ].concat(page.w && page.w.tokensEnabled ? [{ value: "token", label: qsTr("Tokens") }] : [])
             .concat([{ value: "pending", label: /*: Filter: transactions not confirmed yet */ qsTr("Pending") }])
            onPicked: v => page.h.filter = v
        }
        Item { Layout.fillWidth: true; visible: filterRow.oneLine }
        BdxTextField {
            placeholderText: page.w && page.w.tokensEnabled ? qsTr("Search tx id, note, address, height or ticker") : qsTr("Search tx id, note, address or height")
            Layout.preferredWidth: filterRow.oneLine ? 380 : -1
            Layout.fillWidth: !filterRow.oneLine
            field.onTextChanged: page.h.search = field.text
        }
    }

    Panel {
        Layout.fillWidth: true
        contentPadding: 0
        spacing: 0
        TxTable {
            Layout.fillWidth: true
            listHeight: Math.max(440, page.height - 340)
            model: page.h
            showUnits: page.w && page.w.tokensEnabled
            emptyText: page.h && page.h.totalCount > 0 ? qsTr("Nothing matches this filter") : page.w && page.w.synchronized ? qsTr("No transactions yet") : qsTr("Transactions appear as the wallet syncs")
            onActivated: tx => App.showTx(tx)
        }
    }

    FileDialog {
        id: csvDialog
        title: qsTr("Export transaction history")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "csv"
        nameFilters: [qsTr("CSV files") + " (*.csv)"]
        currentFile: "file:///" + (page.w ? page.w.name : "wallet") + "-history.csv"
        onAccepted: {
            const ok = WalletManager.saveTextFile(selectedFile, page.h.exportCsv())
            App.toast(ok ? (page.w.synchronized ? qsTr("History exported") : qsTr("Exported what is known so far: the wallet is still syncing")) : qsTr("Could not write file"), ok ? "ok" : "error")
        }
    }
}

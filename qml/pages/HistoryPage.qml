import QtQuick
import QtQuick.Dialogs
import QtQuick.Layouts
import BeldexGui

BdxPage {
    id: page
    readonly property var w: WalletManager.wallet
    readonly property var h: w ? w.history : null

    title: "Transaction history"
    subtitle: !h ? "" : h.totalCount === 0 && !w.synchronized ? "Not read yet" : h.count + " of " + h.totalCount + " transactions" + (w.synchronized ? "" : " · still syncing")

    headerRight: [
        BdxButton { text: "Export CSV"; enabled: page.h && page.h.totalCount > 0; onClicked: csvDialog.open() }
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
                { value: "all", label: "All" }, { value: "in", label: "In" }, { value: "out", label: "Out" },
                { value: "reward", label: "Rewards" }, { value: "stake", label: "Stakes" },
                { value: "bns", label: "BNS" }
            ].concat(page.w && page.w.tokensEnabled ? [{ value: "token", label: "Tokens" }] : [])
             .concat([{ value: "pending", label: "Pending" }])
            onPicked: v => page.h.filter = v
        }
        Item { Layout.fillWidth: true; visible: filterRow.oneLine }
        BdxTextField {
            placeholderText: page.w && page.w.tokensEnabled ? "Search tx id, note, address, height or ticker" : "Search tx id, note, address or height"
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
            emptyText: page.h && page.h.totalCount > 0 ? "Nothing matches this filter" : page.w && page.w.synchronized ? "No transactions yet" : "Transactions appear as the wallet syncs"
            onActivated: tx => App.showTx(tx)
        }
    }

    FileDialog {
        id: csvDialog
        title: "Export transaction history"
        fileMode: FileDialog.SaveFile
        defaultSuffix: "csv"
        nameFilters: ["CSV files (*.csv)"]
        currentFile: "file:///" + (page.w ? page.w.name : "wallet") + "-history.csv"
        onAccepted: {
            const ok = WalletManager.saveTextFile(selectedFile, page.h.exportCsv())
            App.toast(ok ? (page.w.synchronized ? "History exported" : "Exported what is known so far: the wallet is still syncing") : "Could not write file", ok ? "ok" : "error")
        }
    }
}

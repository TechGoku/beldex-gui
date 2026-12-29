import QtQuick
import QtQuick.Layouts
import BeldexGui

// Privacy tokens (Beldex hard fork 22, testnet only): everything the CLI's token commands do —
// balance, transfer and sweep a token, register_privacy_token, mint_token, burn_token, update_token,
// tokens_by_owner — plus a searchable copy of the chain's token registry.
BdxPage {
    id: page
    // The balances' button column is as wide as its buttons.
    readonly property real actionWidth: Math.max(160, sendSize.implicitWidth + burnSize.implicitWidth + 6)
    BdxButton { id: sendSize; visible: false; compact: true; text: qsTr("Send") }
    BdxButton { id: burnSize; visible: false; compact: true; text: qsTr("Burn") }
    wideAt: 1060   // two columns need this much room
    readonly property var w: WalletManager.wallet
    readonly property var reg: w ? w.tokenRegistry : null

    property string search: ""
    property string ownerFilter: ""
    readonly property string ownerKey: ownerFilter.trim().length > 0 && w ? w.ownerKeyOf(ownerFilter) : ""
    readonly property bool ownerBad: ownerFilter.trim().length > 0 && ownerKey.length === 0
    property int regRev: 0
    readonly property var results: {
        regRev
        if (!reg || ownerBad) return []
        return reg.search(search, ownerKey, 100)
    }
    property string sweepWhat: "bdx"
    readonly property bool registryRead: reg !== null && reg.updated.length > 0
    readonly property bool heldKnown: w !== null && (w.tokens.length > 0 || (w.synchronized && w.tokensLoaded))

    title: qsTr("Privacy tokens")
    subtitle: qsTr("Testnet · create, hold and send privacy tokens. Amounts are private like BDX; network fees are paid in BDX.")

    headerRight: [
        BdxButton {
            text: page.reg && page.reg.loading ? (page.reg.total > 0 ? /*: %1 = entries read so far, %2 = entries in all */ qsTr("Reading registry %1 / %2").arg(page.reg.loaded).arg(page.reg.total) : qsTr("Reading registry…")) : qsTr("Refresh tokens")
            enabled: page.reg && !page.reg.loading && page.w.connected
            onClicked: page.w.refreshTokens()
        }
    ]

    Connections {
        target: page.reg
        function onChanged() { page.regRev++ }
    }
    Connections {
        target: page.w
        function onTransactionCommitted(success) {
            if (!success) return
            if (actionDialog.opened) actionDialog.close()
            createForm.clear()
        }
    }

    function shortKey(k) { return k.length > 20 ? k.substring(0, 8) + "…" + k.substring(k.length - 8) : k }
    function isMine(owner) { return page.w && owner.toLowerCase() === page.w.spendPublicKey }

    StatGrid {
        Layout.fillWidth: true
        columns: 4
        StatTile { label: qsTr("Tokens held"); loading: !page.heldKnown; value: String(page.w.tokens.length); sub: /*: %1 = account number */ qsTr("account #%1").arg(page.w.accountIndex) }
        StatTile { label: qsTr("Created by you"); loading: !page.registryRead && page.w.ownedTokens.length === 0; value: String(page.w.ownedTokens.length); sub: qsTr("you can mint and update these") }
        StatTile {
            label: qsTr("Registered on testnet")
            value: page.registryRead ? String(page.reg.count) : "—"
            sub: page.reg && page.reg.loading ? (page.reg.total > 0 ? /*: %1 = entries read so far, %2 = entries in all */ qsTr("reading %1 / %2").arg(page.reg.loaded).arg(page.reg.total) : qsTr("reading…"))
                 : page.reg && page.reg.error.length > 0 ? page.reg.error
                 : page.reg && page.reg.updated.length > 0 ? /*: %1 = time the registry was last read */ qsTr("as of %1").arg(page.reg.updated) : qsTr("not read yet")
        }
        StatTile { label: qsTr("BDX for fees"); loading: !page.w.balanceKnown; value: App.money(page.w.unlockedBalance); unit: loading ? "" : "BDX"; sub: qsTr("unlocked") }
    }

    GridLayout {
        Layout.fillWidth: true
        columns: page.wide ? 2 : 1   // one column in narrow windows
        columnSpacing: 22
        rowSpacing: 22

        ColumnLayout {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop
            spacing: 22

            // --- balances --------------------------------------------------------------------
            Panel {
                title: qsTr("Balances")
                //: %1 = account number
                note: qsTr("account #%1").arg(page.w.accountIndex)
                contentPadding: 0
                spacing: 0
                Layout.fillWidth: true

                TableHeader { cols: [[qsTr("Token"), -1], [qsTr("Balance"), 140], [qsTr("Unlocked"), 140], ["", page.actionWidth]] }
                Repeater {
                    model: page.w.tokens
                    delegate: TableRow {
                        id: bal
                        required property var modelData
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 10
                            Mono { text: bal.modelData.ticker; color: Theme.green; font.bold: true }
                            Mono { text: bal.modelData.fullName; color: Theme.textDim; elide: Text.ElideRight; Layout.fillWidth: true }
                            Mono { text: /*: small tag on a token this wallet created */ qsTr("yours"); color: Theme.blue; font.pixelSize: 10; visible: bal.modelData.mine }
                        }
                        Mono { text: App.money(bal.modelData.balance); horizontalAlignment: Text.AlignRight; Layout.preferredWidth: 140; elide: Text.ElideLeft; font.bold: true }
                        Mono {
                            text: App.money(bal.modelData.unlocked)
                            color: bal.modelData.locked ? Theme.amber : Theme.text
                            horizontalAlignment: Text.AlignRight
                            elide: Text.ElideLeft
                            Layout.preferredWidth: 140
                        }
                        RowLayout {
                            Layout.preferredWidth: page.actionWidth
                            Layout.fillWidth: false   // nested layouts fill by default, which shifts the columns
                            spacing: 6
                            Item { Layout.fillWidth: true }
                            BdxButton { compact: true; text: /*: verb, button: send this token */ qsTr("Send"); variant: "accent"; onClicked: App.go("send", { token: bal.modelData.tokenId }) }
                            BdxButton { compact: true; text: /*: verb, button: destroy some of this token for good */ qsTr("Burn"); onClicked: actionDialog.show("burn", bal.modelData.tokenId) }
                        }
                    }
                }
                Mono {
                    visible: page.w.tokens.length === 0
                    text: page.w.synchronized && page.w.tokensLoaded ? qsTr("No tokens in this account. Tokens sent to your address show up here.")
                                              : qsTr("Token balances appear once the wallet has synced.")
                    color: Theme.textFaint
                    font.italic: true
                    Layout.margins: Theme.pad
                }
            }

            // --- tokens this wallet owns ------------------------------------------------------
            Panel {
                title: qsTr("Your tokens")
                note: !page.registryRead && !(page.reg && page.reg.loading) ? qsTr("registry not read yet") : qsTr("registered by this wallet")
                contentPadding: 0
                spacing: 0
                Layout.fillWidth: true

                Repeater {
                    model: page.w.ownedTokens
                    delegate: Rectangle {
                        id: own
                        required property var modelData
                        Layout.fillWidth: true
                        implicitHeight: ownCol.implicitHeight + 28
                        color: "transparent"
                        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
                        ColumnLayout {
                            id: ownCol
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.leftMargin: Theme.pad
                            anchors.rightMargin: Theme.pad
                            spacing: 8
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 12
                                Mono { text: own.modelData.ticker; color: Theme.green; font.pixelSize: 16; font.bold: true }
                                Mono { text: own.modelData.fullName; color: Theme.textDim; elide: Text.ElideRight; Layout.fillWidth: true }
                                BdxButton { compact: true; text: /*: verb, button: create more of this token */ qsTr("Mint"); variant: "accent"; onClicked: actionDialog.show("mint", own.modelData.tokenId) }
                                BdxButton { compact: true; text: /*: verb, button: change the token's metadata or owner */ qsTr("Update"); onClicked: actionDialog.show("update", own.modelData.tokenId) }
                                BdxButton { compact: true; text: /*: verb, button: destroy some of this token for good */ qsTr("Burn"); onClicked: actionDialog.show("burn", own.modelData.tokenId) }
                            }
                            KeyValue { key: qsTr("Supply"); keyWidth: 110; value: /*: %1 = current supply, %2 = maximum supply, %3 = token ticker */ qsTr("%1 of %2 %3").arg(own.modelData.supply).arg(own.modelData.maxSupply).arg(own.modelData.ticker) }
                            KeyValue { key: qsTr("You hold"); keyWidth: 110; value: (own.modelData.held === "—" ? "—" : App.money(own.modelData.held)) + " " + own.modelData.ticker }
                            KeyValue { key: qsTr("Decimals"); keyWidth: 110; value: String(own.modelData.decimals) }
                            KeyValue { key: qsTr("Metadata"); keyWidth: 110; value: own.modelData.metaInfo; visible: own.modelData.metaInfo.length > 0 }
                            CopyField { label: qsTr("Token ID"); value: own.modelData.tokenId }
                        }
                    }
                }
                Mono {
                    visible: page.w.ownedTokens.length === 0
                    text: page.reg && page.reg.loading ? qsTr("Reading the token registry…")
                        : !page.registryRead ? qsTr("Known once the token registry has been read.")
                        : qsTr("You haven't registered a token. Create one on the right.")
                    color: Theme.textFaint
                    font.italic: true
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                    Layout.margins: Theme.pad
                }
            }
        }

        ColumnLayout {
            Layout.preferredWidth: page.wide ? 440 : -1
            Layout.fillWidth: !page.wide
            Layout.maximumWidth: page.wide ? 440 : Infinity
            Layout.alignment: Qt.AlignTop
            spacing: 22

            // --- register_privacy_token -------------------------------------------------------
            Panel {
                id: createForm
                title: qsTr("Create a token")
                Layout.fillWidth: true
                function clear() { for (const f of [ticker, fullName, maxSupply, supply, meta]) f.text = ""; decimals.text = "8" }

                BdxTextField {
                    id: ticker
                    label: qsTr("Ticker")
                    placeholderText: qsTr("e.g. BLINK")
                    help: qsTr("1–14 letters or digits")
                    validator: RegularExpressionValidator { regularExpression: /^[A-Za-z0-9]{0,14}$/ }
                }
                BdxTextField {
                    id: fullName
                    label: qsTr("Name")
                    placeholderText: qsTr("e.g. Blink Rewards")
                    validator: RegularExpressionValidator { regularExpression: /^[A-Za-z0-9 _.\-]{0,64}$/ }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12
                    BdxTextField {
                        id: decimals
                        label: qsTr("Decimals")
                        text: "8"
                        Layout.preferredWidth: 110
                        Layout.fillWidth: false
                        validator: IntValidator { bottom: 0; top: 18 }
                    }
                    BdxTextField {
                        id: maxSupply
                        label: qsTr("Maximum supply")
                        placeholderText: "1000000"
                        suffix: ticker.text
                        Layout.fillWidth: true
                        validator: RegularExpressionValidator { regularExpression: /^\d{0,20}(\.\d{0,18})?$/ }
                    }
                }
                BdxTextField {
                    id: supply
                    label: qsTr("Initial supply (sent to you)")
                    placeholderText: qsTr("0 — mint later")
                    suffix: ticker.text
                    validator: RegularExpressionValidator { regularExpression: /^\d{0,20}(\.\d{0,18})?$/ }
                }
                BdxTextArea {
                    id: meta
                    label: qsTr("Metadata (optional)")
                    placeholderText: qsTr("website, description or JSON — up to 4096 characters, public")
                    minHeight: 70
                }
                BdxButton {
                    text: page.w.busy ? page.w.busyText : qsTr("Review registration")
                    variant: "primary"
                    Layout.fillWidth: true
                    enabled: ticker.text.length > 0 && fullName.text.length > 0 && maxSupply.text.length > 0
                             && page.w.synchronized && page.w.connected && !page.w.busy && !page.w.watchOnly
                    onClicked: page.w.registerToken({ ticker: ticker.text, fullName: fullName.text, decimals: decimals.text,
                                                      maxSupply: maxSupply.text, supply: supply.text, metaInfo: meta.text })
                }
                Mono {
                    text: qsTr("Costs 100 BDX on testnet (50 burned, 50 to governance) plus the network fee, and locks another 100 BDX as collateral for about 6 months (518,400 blocks), so 200+ unlocked BDX are needed. Minting burns 5 BDX, updating 1 BDX, burning is free. The ticker, name, decimals and maximum supply are fixed once registered; this wallet becomes the owner and alone can mint more or change the metadata.")
                    color: Theme.textFaint
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
            }

            // --- sweep_all bdx:/token:/address ---------------------------------------------------
            Panel {
                //: noun, panel title: send everything there is to one address
                title: qsTr("Sweep")
                Layout.fillWidth: true
                Caption { text: /*: label above the choice of what to sweep */ qsTr("What") }
                ChipGroup {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1   // wraps to the width it gets instead of asking for one long row
                    current: page.sweepWhat
                    model: [{ value: "bdx", label: qsTr("BDX only") }, { value: "all", label: qsTr("BDX + all tokens") }]
                           .concat(page.w.tokens.map(t => ({ value: t.tokenId, label: t.ticker })))
                    onPicked: v => page.sweepWhat = v
                }
                BdxTextField {
                    id: sweepTo
                    label: qsTr("To address")
                    placeholderText: qsTr("empty = this account (consolidates outputs)")
                    monoSmall: true
                    error: text.trim().length === 0 || WalletManager.addressValid(text.trim(), page.w.netType) ? "" : qsTr("Not a valid testnet address")
                }
                BdxButton {
                    text: qsTr("Review sweep")
                    variant: "primary"
                    Layout.fillWidth: true
                    enabled: page.w.synchronized && page.w.connected && App.nodeReady && !page.w.busy && sweepTo.error.length === 0
                    onClicked: page.w.sweep(page.sweepWhat, sweepTo.text.trim(), false)
                }
            }
        }
    }

    // --- tokens_by_owner and the whole registry ---------------------------------------------------
    Panel {
        title: qsTr("Token registry")
        note: !page.registryRead && page.results.length === 0 ? "—" : page.results.length >= 100 ? qsTr("first 100 matches") : /*: number of tokens found by the search */ qsTr("%n match(es)", "", page.results.length)
        Layout.fillWidth: true
        contentPadding: 0
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: Theme.pad
            spacing: 12
            BdxTextField {
                label: qsTr("Search")
                placeholderText: qsTr("ticker, name or token id")
                Layout.fillWidth: true
                field.onTextChanged: page.search = field.text
            }
            BdxTextField {
                id: ownerField
                label: qsTr("Owner")
                placeholderText: qsTr("address or spend public key (blank = anyone)")
                monoSmall: true
                Layout.fillWidth: true
                error: page.ownerBad ? qsTr("Not a testnet address or 64-hex key") : ""
                field.onTextChanged: page.ownerFilter = field.text
                trailing: BdxButton { compact: true; text: /*: button: fill in this wallet's own address as the owner */ qsTr("Me"); onClicked: ownerField.text = page.w.primaryAddress }
            }
        }
        TableHeader { cols: [[qsTr("Token"), -1], [qsTr("Supply"), 220], [qsTr("Max supply"), 220], [qsTr("Owner"), 170]] }
        Repeater {
            model: page.results
            delegate: TableRow {
                id: hit
                required property var modelData
                clickable: true
                onClicked: infoDialog.show(hit.modelData)
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    Mono { text: hit.modelData.ticker; color: Theme.green; font.bold: true }
                    Mono { text: hit.modelData.fullName; color: Theme.textDim; elide: Text.ElideRight; Layout.fillWidth: true }
                }
                Mono { text: hit.modelData.supply; horizontalAlignment: Text.AlignRight; elide: Text.ElideLeft; Layout.preferredWidth: 220 }
                Mono { text: hit.modelData.maxSupply; color: Theme.textDim; horizontalAlignment: Text.AlignRight; elide: Text.ElideLeft; Layout.preferredWidth: 220 }
                Mono {
                    text: page.isMine(hit.modelData.owner) ? /*: the token's owner is the user */ qsTr("you") : page.shortKey(hit.modelData.owner)
                    color: page.isMine(hit.modelData.owner) ? Theme.blue : Theme.textDim
                    Layout.preferredWidth: 170
                }
            }
        }
        Mono {
            visible: page.results.length === 0
            text: page.reg && page.reg.loading ? (page.reg.total > 0 ? /*: %1 = entries read so far, %2 = entries in all */ qsTr("Reading the token registry from the node (%1 / %2)…").arg(page.reg.loaded).arg(page.reg.total) : qsTr("Reading the token registry from the node…"))
                : !page.registryRead ? qsTr("The registry hasn't been read yet. It loads after the wallet syncs, or press Refresh tokens.")
                : qsTr("No token matches.")
            color: Theme.textFaint
            font.italic: true
            Layout.margins: Theme.pad
        }
    }

    // --- mint / burn / update -----------------------------------------------------------------------
    BdxDialog {
        id: actionDialog
        objectName: "actionDialog"
        property string mode: "mint"
        property var tok: ({})
        title: mode === "mint" ? /*: verb, dialog title; %1 = token ticker */ qsTr("Mint %1").arg(tok.ticker || "")
             : mode === "burn" ? /*: verb, dialog title; %1 = token ticker */ qsTr("Burn %1").arg(tok.ticker || "") : /*: verb, dialog title; %1 = token ticker */ qsTr("Update %1").arg(tok.ticker || "")
        function show(m, id) {
            mode = m
            const r = page.reg.get(id)
            tok = Object.assign({}, page.w.tokenMeta(id), r)
            amount.text = ""
            metaEdit.text = r.metaInfo || ""
            newOwner.text = ""
            open()
        }

        KeyValue { key: qsTr("Token"); keyWidth: 110; value: (actionDialog.tok.fullName || "") + "  ·  " + actionDialog.tok.tokenId; }
        KeyValue {
            key: qsTr("Supply"); keyWidth: 110
            value: /*: %1 = current supply, %2 = maximum supply */ qsTr("%1 of %2").arg(actionDialog.tok.supply || "?").arg(actionDialog.tok.maxSupply || "?")
            visible: actionDialog.mode === "mint"
        }
        BdxTextField {
            id: amount
            visible: actionDialog.mode !== "update"
            label: actionDialog.mode === "mint" ? /*: %1 = largest amount that can still be minted */ qsTr("Amount to mint (up to %1)").arg(actionDialog.tok.mintable || "?") : qsTr("Amount to burn")
            suffix: actionDialog.tok.ticker || ""
            validator: RegularExpressionValidator { regularExpression: /^\d{0,20}(\.\d{0,18})?$/ }
        }
        BdxTextArea {
            id: metaEdit
            visible: actionDialog.mode === "update"
            label: qsTr("Metadata")
            minHeight: 80
        }
        BdxTextField {
            id: newOwner
            visible: actionDialog.mode === "update"
            label: qsTr("Transfer ownership to (optional)")
            placeholderText: qsTr("testnet address of the new owner")
            monoSmall: true
            error: text.trim().length === 0 || WalletManager.addressValid(text.trim(), page.w.netType) ? "" : qsTr("Not a valid testnet address")
        }
        Mono {
            text: actionDialog.mode === "burn" ? qsTr("Burning removes tokens from circulation for good.")
                : actionDialog.mode === "update" ? qsTr("Handing over ownership is final: the new owner alone can then mint or update.")
                : qsTr("Minted tokens are sent to this wallet.")
            color: actionDialog.mode === "mint" ? Theme.textFaint : Theme.amber
            font.pixelSize: 11
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        footer: [
            Item { Layout.fillWidth: true },
            BdxButton { text: qsTr("Cancel"); onClicked: actionDialog.close() },
            BdxButton {
                text: page.w.busy ? page.w.busyText : /*: verb, button: check the transaction before sending it */ qsTr("Review")
                variant: "primary"
                enabled: !page.w.busy && page.w.synchronized
                         && (actionDialog.mode === "update" ? newOwner.error.length === 0 : amount.text.length > 0)
                onClicked: {
                    const id = actionDialog.tok.tokenId
                    if (actionDialog.mode === "mint") page.w.mintToken(id, amount.text)
                    else if (actionDialog.mode === "burn") page.w.burnToken(id, amount.text)
                    else page.w.updateToken(id, metaEdit.text, newOwner.text.trim())
                    actionDialog.close()
                }
            }
        ]
    }

    // --- registry entry -----------------------------------------------------------------------------
    BdxDialog {
        id: infoDialog
        objectName: "infoDialog"
        property var tok: ({})
        title: (tok.ticker || "") + " · " + (tok.fullName || "")
        function show(t) { tok = t; open() }
        KeyValue { key: qsTr("Supply"); keyWidth: 110; value: (infoDialog.tok.supply || "") + " " + (infoDialog.tok.ticker || "") }
        KeyValue { key: qsTr("Max supply"); keyWidth: 110; value: (infoDialog.tok.maxSupply || "") + " " + (infoDialog.tok.ticker || "") }
        KeyValue { key: qsTr("Decimals"); keyWidth: 110; value: String(infoDialog.tok.decimals) }
        KeyValue { key: qsTr("Metadata"); keyWidth: 110; value: infoDialog.tok.metaInfo || ""; visible: !!infoDialog.tok.metaInfo }
        CopyField { label: qsTr("Token ID"); value: infoDialog.tok.tokenId || "" }
        CopyField { label: qsTr("Owner (spend public key)") + (page.isMine(infoDialog.tok.owner || "") ? " · " + /*: the token's owner is the user */ qsTr("you") : ""); value: infoDialog.tok.owner || "" }
        footer: [
            Item { Layout.fillWidth: true },
            BdxButton { text: qsTr("Close"); onClicked: infoDialog.close() }
        ]
    }
}

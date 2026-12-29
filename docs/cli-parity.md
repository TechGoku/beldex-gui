# What the command line wallet can do, and where it is in the GUI

Goal: everything useful in `beldex-wallet-cli` is available in Beldex GUI. The list follows `help` of the CLI wallet
(`external/beldex/src/simplewallet/simplewallet.cpp`).

## In the GUI

| CLI command | Where |
|---|---|
| `balance`, `account`, `address`, `bc_height`, `status`, `wallet_info`, `refresh`, `restore_height` | Overview, Receive, status strip, Settings › Wallet |
| `transfer` (several recipients, `flash` / `unimportant`), `sweep_all`, `sweep_account`, `fee` | Send |
| `incoming_transfers`, `payments`, `show_transfers`, `show_transfer`, `export_transfers`, `set_tx_note`, `get_tx_note` | History and the transaction's details |
| **`locked_transfer`**, **`locked_sweep_all`** | Send › Time lock (BDX only; the CLI can also lock privacy tokens) |
| `address_book` | Contacts |
| `stake`, `request_stake_unlock`, `print_locked_stakes`, **`register_master_node`** | Master Nodes |
| `bns_buy_mapping`, `bns_renew_mapping`, `bns_update_mapping`, `bns_by_owner` | BNS |
| `register_privacy_token`, `mint_token`, `burn_token`, `update_token`, `tokens_by_owner` | Tokens (testnet) |
| `get_tx_key` | The transaction's details |
| **`check_tx_key`**, **`get_tx_proof`**, **`check_tx_proof`**, **`get_spend_proof`**, **`check_spend_proof`**, **`get_reserve_proof`**, **`check_reserve_proof`** | Tools › Proofs |
| **`export_key_images`**, **`import_key_images`**, **`export_outputs`**, **`import_outputs`**, **`rescan_spent`** | Tools › Key images & offline |
| **`sign_transfer`**, **`submit_transfer`**, **`save_watch_only`** | Tools › Key images & offline; a view-only wallet saves the unsigned file from Send |
| **`unspent_outputs`**, **`freeze`**, **`thaw`**, **`frozen`**, **`sweep_single`**, **`sweep_below`** | Tools › Coins |
| **`bns_lookup`**, **`integrated_address`**, **`encrypted_seed`**, **`set_tx_key`**, **`sweep_unmixable`**, **`print_ring`** | Tools › More |
| **`sign`**, **`verify`** (whole files, up to 1 GB) | Tools › Sign files; signatures work in both programs |
| `sign_value`, `verify_value` (**also as a subaddress**) | Settings › Sign / verify, Tools › More |
| **`coin_burn`** (an amount, or the coins of a transaction) | Tools › Coins › Burn coins |
| **`get_description`**, **`set_description`** | Settings › Wallet, shown on the Overview; the CLI reads and writes the same text |
| `seed`, `viewkey`, `spendkey`, `password`, `rescan_bc`, `set_daemon`, `lock` | Settings, Lock |
| `save`, `help`, `version`, `welcome` | Automatic, or not needed in a window |

**Bold** = added with this change.

## Not in the GUI yet

Each needs its own work, and most need more functions in the wallet library.

| CLI command | What it needs | Suggested order |
|---|---|---|
| `start_mining`, `stop_mining`, `net_stats`, `save_bc` | Requests to the local node; Settings › Node | 2 |
| `bns_encrypt`, `bns_make_update_mapping_signature` | Library functions, for updating a name that another wallet owns | 2 |
| `rescan_bc hard` | A library function; it also deletes notes and transaction keys | 2 |
| `set_ring`, `unset_ring`, `save_known_rings`, `mark_output_spent`, `mark_output_unspent`, `is_output_spent` | In the library; only useful around a chain split | 3 |
| `prepare_multisig`, `make_multisig`, `finalize_multisig`, `exchange_multisig_keys`, `export_multisig_info`, `import_multisig_info`, `sign_multisig`, `submit_multisig`, `export_raw_multisig_tx`, `mms` | A guided flow of its own, and careful testing: a mistake can lock funds for good | 4 |
| `hw_key_images_sync`, `hw_reconnect` | Hardware wallet support in the build, and a device to test with | 4 |
| `set` (options of the CLI itself), `set_log` | Those that matter in a window are already in Settings | — |

## How it is built

- `scripts/patches/0013-wallet-api-cli-features.patch` adds what the wallet library lacked.
- `IWallet::tool(op, args)` (`src/engine/WalletEngine.h`) is one entry point for these operations; `BeldexEngine.cpp` maps each to
  the library. `Wallet::runTool` runs them off the window's thread and asks for the password where the CLI does.
- `BELDEX_GUI_TOUR=cli` and `=locks` test them with real transactions on a private chain; `=files` tests signing files.

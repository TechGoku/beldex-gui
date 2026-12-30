Native desktop wallet for **Beldex (BDX)**, built with Qt 6 / QML and Beldex core's wallet library linked in-process (no wallet-rpc, no Electron).

### Downloads

| System | File |
|--------|------|
| Windows 10/11 (64-bit) | `beldex-wallet-*-windows-x86_64.exe` (installer) or `.zip` (portable) |
| macOS Apple Silicon (M1+) | `beldex-wallet-*-darwin-arm64.dmg` |
| macOS Intel | `beldex-wallet-*-darwin-x86_64.dmg` |
| Linux x86_64, any distro | `beldex-wallet-*-linux-x86_64.AppImage` (`chmod +x`, then run) |
| Debian / Ubuntu | `beldex-wallet_*_amd64.deb` / `_arm64.deb` |
| Fedora / openSUSE | `beldex-wallet-*.x86_64.rpm` / `.aarch64.rpm` |
| Linux ARM64 | `beldex-wallet-*-linux-arm64.AppImage` |

Each package includes the wallet and `beldexd`, which the wallet can run as a local node. Verify your download against `SHA256SUMS.txt`.

### New in 0.1.6

- **Important fix: "Send all" sent only part of the balance** when the coins were on several addresses: it used one of them, picked at random. No coins were lost. It now takes all of them, and sends to the address you typed (before, BDX always went back to this wallet)
- **Fixed: the wallet could stop reacting during a long first sync** until the sync had finished
- **Six languages:** English, German, Spanish, French, Brazilian Portuguese and Russian, in Settings › Appearance and on the start screen
- **Register your own master node** with the command from your node's `prepare_registration`
- **New Tools page:** proofs of payment, sender and balance; key images; view-only copies and signing payments on an offline computer; freezing or sending single coins; BNS lookup; encrypted seed and more
- **Time-locked payments** (Send › Time lock): nobody can spend the coins before the block you choose. This can't be undone
- **Sign files and check signed files**, compatible with Beldex's command line wallet
- Burn coins (Tools › Coins), and a description for each wallet (Settings)
- **Cheaper normal payments:** a payment that isn't Flash now costs about a third of the Flash fee
- **Faster sync, most of all from distant or slow nodes:** the connections used to download blocks in parallel are kept open instead of being made anew for every batch
- **More private:** the wallet no longer asks the node for your .bdx names after every sync and payment. That sent all addresses of your first account together. It now asks only while the BNS page is open
- Sending no longer downloads the same large list from the node several times
- Fixed: a view-only wallet refused its right password on the lock screen; a view-only copy could not be made of a wallet with transactions

### Earlier: 0.1.5

- **Important fix for rescans:** closing the app during a rescan could make the wallet skip blocks, so payments in them didn't show (the coins themselves were safe). If a balance looks too low after you closed the app during a rescan, run Settings › Rescan… again
- Rescans asked for while the node is still syncing now wait for it, also after closing the app; a finished rescan's starting block is kept; a starting block beyond the end of the chain is refused
- **Open your wallet with your fingerprint:** offered when you open a wallet with its password, and on unless you switch it off. The password is then kept in the system keyring
- Fixed: the wallet could leave the fingerprint reader busy for every program until it was restarted (Linux)
- **Only true values on screen:** what hasn't been read yet shows "—" instead of 0, an unreachable node shows as disconnected instead of "Syncing 100%", and known balances, stakes and names stay visible while offline
- Fixed: a stake unlock was sent before you confirmed it
- Fixed: "Received" appeared for your own change, and counted tokens as BDX; payments the network dropped stayed "Pending"
- Fixed: switching accounts during a sync kept showing the other account's balance and address
- The wallet is saved when you log out or shut down (Linux and macOS), and Local + remote goes back to a remote node if the local one stops

### Earlier: 0.1.4

- **Approve every transaction** with your wallet password or fingerprint (Windows Hello on Windows); on by default, in Settings › Security
- **Lock screen**: locks when idle, when the screen locks or the computer sleeps, and with Ctrl+L
- **Forgot your password?** Restore the wallet from its seed or keys with a new password, in place. The old files are kept unless the restored wallet is confirmed to be the same full wallet
- **Switch wallets** from the wallet menu (Ctrl+O), and **delete a wallet** (to the trash) from the wallet list or Settings
- New passwords must be reasonably strong, and the node's RPC password moves from the settings file to the system keyring
- Smoother, more compact interface that fits small windows; amounts are never cut off
- Fixed: closing the app while a transaction was being sent could cancel it without telling you
- Fixed: sweeping to "this account" from account 1 or higher sent the coins to account 0 of the same wallet
- Fixed: a crash when a wallet closed with a transaction waiting; long waits for "Show seed & keys" on a new wallet
- Fixed: the local node after switching networks or turning it off and on; your own node with a login in Auto mode; BNS updates, and names bought from other accounts

### Earlier: 0.1.3

- **Dark and light themes**: a more readable dark theme (clearer secondary text, visible borders) and a new light theme; Settings › Appearance switches Dark / Light / System
- **Clearer Overview**: balance, unlocked, locked, staked and sync are separate cards with bold values and a colour bar each
- **Local + remote node mode**: runs your own node and uses a remote node while it syncs, then switches to the local node by itself
- **The local node no longer keeps running after the app closes**, even after a crash or forced close; leaving Local mode stops it, and picking a node mode applies it at once. Auto never starts a local node on its own
- **No more freezes or long waits**: showing the seed and keys, changing the password and signing messages no longer freeze the window, and closing the wallet or switching nodes during a sync takes seconds instead of minutes
- The Windows installer is back (0.1.2 shipped only the portable .zip)

### Earlier: 0.1.2


- **About twice as fast to sync** from a remote node: the wallet downloads the next blocks in parallel (a 100,000-block mainnet restore went from 113 s to 81 s), and shows the time left while it syncs
- **Privacy tokens tested on a private testnet** with real transactions: register, mint, send, burn, update, sweep and hand over ownership
- Fixed a core wallet deadlock that could stop syncing right after sending a transaction
- Security: token data from a node is checked against the chain's rules (a bad node could crash the app); your node login and "trusted" setting are never sent to a public fallback node; text from the chain is never shown as formatted text; copied seeds and keys stay out of clipboard history and are cleared after a minute; `https://` node addresses work
- Windows: application manifest (runs without admin rights) and a DPI-aware installer; signing is ready for a certificate
- Clearer confirm buttons (Register, Mint, Burn, Stake …), a date field when restoring from keys, a warning when restoring from block 0, and layout fixes

### What's in it

- Create, restore (seed or keys) and open wallets on mainnet, testnet and devnet
- Send (several recipients, Flash), receive (accounts, subaddresses, QR codes), history with CSV export, contacts
- Master node staking and unlocking; Beldex Name Service: register, renew, update
- Nodes: Auto (a public node, otherwise a local beldexd), Remote, or Local. Public nodes for mainnet and testnet
- Switch a wallet between mainnet and testnet from the network badge: the same seed, kept as a separate wallet per network
- Testnet privacy tokens: balances, send and sweep tokens, create a token, mint, burn, update or hand over ownership, and search the token registry by name or owner (not on mainnet)
- Live sync progress; the app stays usable and closes quickly during long scans

### Please note

- **Not yet tried on a real Windows PC:** opening and approving with Windows Hello, and locking together with the Windows session. The wallet password always works instead. Touch ID isn't available on macOS yet.
- **Pre-release.** Sending, staking and BNS haven't been tested with real funds yet. Try them with small amounts or on testnet first.
- **Unsigned builds.** On Windows, SmartScreen asks you to confirm ("More info" → "Run anyway"), and some antivirus programs may flag `beldexd.exe` because it contains Beldex's built-in miner. On macOS, right-click the app → Open the first time.
- Built on Beldex core's `feature-privacy-token` branch, which is what the testnet (v22) runs; it isn't a Beldex core release yet. The first switch of a wallet to testnet downloads the testnet block list, which takes several minutes. Devnet can't start in current core.

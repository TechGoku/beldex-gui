# beldex-gui

A native desktop wallet for **Beldex (BDX)**, built with **Qt 6 / QML and C++**. The architecture follows
[monero-gui](https://github.com/monero-project/monero-gui) and the visual design follows
[explorer.beldex.io](https://explorer.beldex.io).

![Overview](docs/screenshots/03-overview.png)

## Why Qt and not Electron

Like monero-gui, beldex-gui **compiles Beldex core's wallet library into the app** and calls it directly.
There is no `beldex-wallet-rpc` process, no localhost RPC port, no Node.js and no Chromium.

|                       | beldex-gui (Qt/QML)                        | Electron + wallet-rpc                    |
|-----------------------|--------------------------------------------|------------------------------------------|
| Path from UI to wallet| In-process C++ calls                       | JSON-RPC over localhost                  |
| Keys live in          | The C++ wallet library                     | wallet-rpc, plus anything the JS can read|
| Dependencies          | Qt + Beldex core (git submodule)           | Hundreds of npm packages                 |
| Size / RAM            | Tens of MB                                 | 150 MB+ for Chromium alone               |

## Features

| Screen       | What it does |
|--------------|--------------|
| Wizard       | Create a wallet (25-word seed backup plus a 3-word check), restore from seed (with restore height or date, optional seed offset), restore from keys / view-only, open from a folder or file. Mainnet, testnet or devnet. |
| Overview     | Explorer-style stat grid (balance, unlocked, locked, staked, wallet and network height, sync % with time left, hard fork), recent transactions, address QR code. |
| Send         | Several recipients, `beldex:` URI paste, address book picker, **Flash** transactions, fee estimate, send all, time-locked payments, confirmation dialog. |
| Receive      | Accounts, subaddresses with editable labels, QR codes, payment links with amount and description. |
| History      | Filters (in, out, rewards, stakes, BNS, pending), search, details dialog (note, tx key, explorer link), CSV export. |
| Master Nodes | Your stakes with their status, stake to a master node, register your own node with the command from its `prepare_registration`, request stake unlock. |
| BNS          | Your `.bdx` names (BChat, wallet, BelNet, ETH values), register for 1/2/5/10 years, renew, update. |
| Tokens       | **Testnet only.** Privacy-token balances, send and sweep a token, create (register) a token, mint, burn, update metadata or hand over ownership, and a searchable copy of the chain's token registry (by ticker, name, id or owner). |
| Contacts     | Address book stored inside the wallet file. |
| Tools        | Proofs of payment, sender and balance; key images, outputs, view-only copies and offline signing; single coins (freeze, send, burn); sign and check files; BNS lookup, integrated address, encrypted seed and more. `docs/cli-parity.md` compares it with the command line wallet. |
| Settings     | Node choice (public remote nodes or your own beldexd, RPC login, trusted flag), seed and keys behind a password, change password, rescan, sign/verify messages, language (English, German, Spanish, French, Portuguese, Russian; see `docs/languages.md`), about. |

## Architecture

```
qml/ (UI) ── Theme / App singletons, components/, pages/, Wizard.qml, WalletShell.qml
   │   binds to Q_PROPERTYs, calls Q_INVOKABLEs
src/libwalletqt/   WalletManager (QML singleton) · Wallet · PendingTransaction
src/model/         TransactionHistoryModel (filter + search + CSV)
   │   every wallet call runs on a per-wallet single-thread pool → the UI never blocks
src/engine/WalletEngine.h   bdx::IEngine / bdx::IWallet  (Qt types only)
   ├── BeldexEngine.cpp     → Beldex core  src/wallet/api/wallet2_api.h  (production)
   └── MockEngine.cpp       → simulated wallet for UI work, screenshots and CI (no network)
```

How it maps to monero-gui:

| monero-gui                         | beldex-gui |
|------------------------------------|------------|
| `monero/` submodule + `wallet_api` | `external/beldex/` submodule, `libwallet_merged.a` |
| `src/libwalletqt/Wallet*.{h,cpp}`  | `src/libwalletqt/` (wraps `bdx::IWallet`, not the core header directly) |
| `src/model/TransactionHistory*`    | `src/model/TransactionHistoryModel` |
| `QRCodeImageProvider`              | `src/qt/QRCodeImageProvider` (nayuki qrcodegen, MIT) |
| `main.qml`, `LeftPanel`, `pages/`, `wizard/` | `qml/Main.qml`, `WalletShell.qml` (top nav, like the explorer), `qml/pages/`, `qml/Wizard.qml` |
| *(none)*                           | Master node staking, BNS and Flash, which are Beldex-only |

The `bdx::IWallet` layer exists so the whole UI builds and runs **without** compiling Beldex core
(`-DBELDEX_GUI_MOCK=ON`), and so any change in Beldex's API touches one file.

## Design

Tokens come from the explorer's `style.css` `:root` and live in [`qml/theme/Theme.qml`](qml/theme/Theme.qml):
background `#0a0a0a` with a 30 px dot grid, panels `#0d0d0d`, borders `#1e1e1e` / `#2c2c2c`,
accent green `#00d959`. Headings use **Michroma** and values use **Space Mono**; both are OFL and bundled in `fonts/`. Cyrillic letters come from **DejaVu Sans Mono**.
Corners are square, the primary button is the explorer's white SEARCH block, and outlined chips mark navigation and network.

| Wizard | Send | Master nodes |
|---|---|---|
| ![](docs/screenshots/01-wizard.png) | ![](docs/screenshots/04-send.png) | ![](docs/screenshots/07-staking.png) |
| **BNS** | **History** | **Confirm** |
| ![](docs/screenshots/08-bns.png) | ![](docs/screenshots/06-history.png) | ![](docs/screenshots/11-confirm-send.png) |
| **Seed backup** | **Receive** | **Settings** |
| ![](docs/screenshots/13-new-wallet-seed.png) | ![](docs/screenshots/05-receive.png) | ![](docs/screenshots/10-settings.png) |

## Nodes: auto, remote, local, local + remote

Settings › Node sets one mode per network. Picking a mode applies it at once.

| Mode   | What it does |
|--------|--------------|
| Auto   | Tries the configured node, then the public list. The first one that answers **on the right network** is used. Never starts anything on this computer. Default for every network. |
| Remote | Uses only the given node (with optional RPC login, and `https://host:port` for a node that serves TLS). |
| Local  | Runs `beldexd` on this computer (built by `scripts/build-beldex-core.sh`), shows its sync progress and connects the wallet to `127.0.0.1:19091 / 29091 / 39091` once it is up. Best privacy; the first sync takes hours. |
| Local + remote | Runs `beldexd` as in Local, but uses a remote node (as in Auto) while it syncs, then moves the wallet to the local node by itself once that has caught up. |

**The app's local node never outlives it.** Switching to Auto or Remote stops it, and quitting stops it cleanly (stop RPC,
then SIGTERM, then kill). If the app dies instead (crash, forced close), Linux sends `beldexd` SIGTERM (`PR_SET_PDEATHSIG`)
and Windows ends it through a job object. The app also writes `beldexd-<network>.pid` in its data folder: a node it
started that is still running at the next launch (macOS after a crash, or an older version) is recognised and stopped
on quit like its own. A `beldexd` you started yourself on that port is used as-is and left running.

Wallets always open on their own network: if the selector says mainnet but the file is a testnet wallet, the app retries
on the right network. Sending waits until a local node has caught up with the network. The node's log goes to
`~/.local/share/Beldex/beldex-gui/beldexd-<network>.log`.

The wizard offers mainnet, testnet and devnet. Every network defaults to Auto: the configured node, then the public
ones. `BELDEX_GUI_MAINNET_ONLY=1` hides testnet and devnet.

| Network | Public node(s) |
|---------|----------------|
| Mainnet | `publicnode1`–`publicnode5.rpcnode.stream:29095` |
| Testnet | `209.126.86.93:29091` (testnet, hard fork v22) |
| Devnet  | none: use Local node |

**One wallet on several networks.** Click the network badge (◈ MAINNET ▾) in the status bar, or Settings › Wallet ›
Switch network. A wallet file belongs to one network, so the app keeps the same seed as a separate wallet next to the
original (`<name>-testnet`, `<name>-devnet`; a testnet-born wallet's mainnet copy is `<name>-mainnet`). The first
switch creates that copy from the seed and asks where to start scanning: now (a new account on that network), the full
history, or a block. Later switches just save one and open the other. A testnet copy's first sync downloads the whole
testnet block list (core has no testnet checkpoints to skip it), which takes several minutes.

**Testnet status (checked 2026-11-25).** Testnet is on hard fork **v22**, whose blocks carry privacy-token
transactions. Released Beldex core can't read those, so `external/beldex` tracks core's `feature-privacy-token` branch
(what the public testnet node runs). Mainnet behaves as before on it. A local testnet node built from this core also needs
a reachable peer under Settings › Node › Testnet peers.

**Privacy tokens (testnet only).** Testnet wallets get a Tokens tab and an asset picker on Send; mainnet wallets show
neither, because mainnet has no tokens yet. It covers what the CLI's token commands do: `balance` (token balances per
account), `transfer <token_id:address>`, `sweep_all bdx:/token_id:/address`, `register_privacy_token`, `mint_token`,
`burn_token`, `update_token` (metadata and owner) and `tokens_by_owner`. Token amounts use each token's own decimals; the
network fee is always BDX, and core adds protocol fees on testnet: registering costs 100 BDX (50 burned, 50 to
governance) and locks another 100 BDX of the wallet as collateral for 518,400 blocks (about 6 months), minting burns 5 BDX, updating 1 BDX, burning is free. History shows token transfers in their own units with the token id in the details. Core's
`TokensByOwner` asks the node about every token one at a time (about 4 minutes for the ~670 testnet tokens, with the
wallet blocked), so the app reads the registry itself, six requests at a time (about a minute), keeps a copy in the app
data folder, re-reads it once a day, and filters it by owner locally.

## Building

You need Qt **6.8+** (Core, Gui, Qml, Quick, QuickControls2, Concurrent, Svg), CMake 3.21+ and a C++17 compiler.
To install Qt without root:

```bash
pip install aqtinstall && aqt install-qt linux desktop 6.8.3 linux_gcc_64 --outputdir ~/Qt
```

### 1. Demo build (UI only, simulated wallet)

```bash
cmake -S . -B build-demo -G Ninja -DBELDEX_GUI_MOCK=ON -DCMAKE_PREFIX_PATH=$HOME/Qt/6.8.3/gcc_64
cmake --build build-demo
./build-demo/beldex-wallet-gui
```

A demo build shows an amber **DEMO BUILD** banner and never touches the network. It still compiles
`BeldexEngine.cpp` against Beldex's real `wallet2_api.h`, so API drift is caught.

### 2. Real build (Beldex core)

```bash
sudo apt install build-essential cmake git autoconf automake libtool pkg-config gperf   # Linux host tools
# builds libwallet_merged.a (linked into the GUI) and bin/beldexd (the local node)
git submodule update --init --recursive
./scripts/build-beldex-core.sh            # builds external/beldex → libwallet_merged.a
# BELDEX_GUI_DAEMON_HINT_FROM_BUILD lets this build find the beldexd made above (packages carry their own)
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=$HOME/Qt/6.8.3/gcc_64 -DBELDEX_GUI_DAEMON_HINT_FROM_BUILD=ON
cmake --build build
```

### Packages for Linux, Windows and macOS

```bash
./scripts/build-beldex-core.sh                         # once per machine: wallet library + beldexd
QT_DIR=~/Qt/6.8.3/gcc_64 ./scripts/package.sh          # → dist/
```

| OS | Packages | Notes |
|----|----------|-------|
| Linux x86_64 / arm64 | `.AppImage` (any distro), `.deb`, `.rpm`, `.tar.gz` | Self-contained, with Qt and beldexd bundled. `.deb`/`.rpm` install to `/opt/beldex-wallet` and link the launcher, desktop entry and icons into `/usr`. |
| Windows x64 | installer `.exe` (NSIS), portable `.zip` | Build in an MSYS2 **MINGW64** shell (Beldex core's Windows toolchain). Start menu and desktop shortcuts, uninstaller. |
| macOS arm64 / x86_64 | `.dmg` with `Beldex Wallet.app` | beldexd sits inside the bundle. Not signed or notarized yet. |

App icons for every platform are in `packaging/icons/`: PNG 16–1024, `.ico` and `.icns`. Linux gets a `.desktop`
entry (with the `beldex:` link type) and AppStream metadata. Windows gets icon and version resources. macOS gets an
`Info.plist` that registers `beldex:` links.

`.github/workflows/build.yml` builds, tests and packages all of these on GitHub Actions. Linux builds on Ubuntu 22.04
(glibc 2.35), so the packages run on most current distributions. Pushing a `v*` tag publishes a release with every package.

#### Windows: SmartScreen and Defender

Windows trusts a program by its **Authenticode signature**. An unsigned installer gets the blue "Windows protected your
PC" screen no matter what it contains, so the one real fix is a code-signing certificate. The build is ready for one:

- **Signing:** set the repository secrets `WIN_SIGN_PFX_BASE64` (the PKCS#12 certificate, base64) and `WIN_SIGN_PASSWORD`.
  CI then signs every `.exe` and `.dll` in the package (the wallet, `beldexd.exe`, Qt) and the installer itself, with SHA-256
  and an RFC 3161 timestamp, and checks the signatures (`.github/sign-windows.sh`, `packaging/windows/sign.cmake`). Locally,
  `BELDEX_WIN_SIGN=<program>` makes CPack call `<program> <file>` for each file. Certificates for new keys now live in
  hardware or a cloud HSM (Azure Trusted Signing, SSL.com eSigner, DigiCert KeyLocker); point `BELDEX_WIN_SIGN` at that
  provider's signing tool (for example `jsign`) instead of a `.pfx`.
- **Reputation:** an OV certificate still shows the warning until downloads build reputation. EV certificates and Azure
  Trusted Signing are trusted much sooner.
- **Without a certificate**, the build still does what lowers heuristic scores: version information and the app icon on
  the program, an application manifest (`asInvoker`, Windows 10/11, no elevation), no packers or
  obfuscation, and a pinned, reproducible toolchain.
- **Defender false positives:** `beldexd.exe` contains Beldex's built-in miner, which some antivirus engines flag as
  "CoinMiner" (Monero's daemon gets the same treatment). If that happens, submit the file as a false positive at
  https://www.microsoft.com/wdsi/filesubmission. Signed files are cleared faster.

### Engine smoke test

Runs against whichever engine is linked: create, reopen, wrong password, restore from seed, plus an optional node check.

```bash
cmake --build build --target engine_smoke && ./build/engine_smoke publicnode1.rpcnode.stream:29095
```

### Screenshot tour / end-to-end test

This renders every screen offscreen and exits. In a demo build it uses the simulated wallet. In a real build
it creates a fresh mainnet wallet through the GUI layer, connects to the configured node, waits for sync,
then checks the address, connection, height and subaddresses. It exits non-zero if any check fails.

```bash
QT_QPA_PLATFORM=offscreen BELDEX_GUI_SHOTS=shots ./build-demo/beldex-wallet-gui   # demo
QT_QPA_PLATFORM=offscreen BELDEX_GUI_SHOTS=shots ./build/beldex-wallet-gui        # real Beldex core
```

Local node checks: `BELDEX_GUI_TOUR=testnet-local`, `devnet-local` and `mainnet-local` start beldexd in a throwaway
folder, connect a new wallet to it, and check that quitting stops it.

Privacy tokens: `BELDEX_GUI_TOUR=tokens` in a demo build runs every token action (balances, send, sweep, register, mint,
burn, update, owner lookup, history units) and checks a mainnet wallet shows none; CI runs it. `BELDEX_GUI_TOUR=tokens-real`
in a real build syncs a new testnet wallet, reads the live registry and calls core's token functions up to (not
including) broadcasting. `BELDEX_GUI_TOUR=tokens-chain` makes real, funded token transactions on a private testnet:
wallet A (`BELDEX_GUI_TOUR_SEED_A`, 250+ unlocked BDX) registers a token, mints, sends some to wallet B
(`BELDEX_GUI_TOUR_SEED_B`), burns, updates the metadata, sweeps the rest to B and hands B ownership; then B must hold the
tokens and be able to mint. Point it at the node with `BELDEX_GUI_TOUR_NODE` (default `127.0.0.1:28081`; something must be
mining) and set `XDG_CONFIG_HOME`/`XDG_DATA_HOME` to a scratch folder, since it changes the testnet node setting.

Other real-build checks: `BELDEX_GUI_TOUR=midscan` (seed, subaddress and close during a scan, then resume),
`BELDEX_GUI_TOUR=resume` (restored wallet closed before its first scan; rescan from height),
`BELDEX_GUI_TOUR=security` (password policy, lock screen, private files, quick unlock) and `BELDEX_GUI_TOUR=recover`
("forgot password" recovery and wallet delete). Set `XDG_CONFIG_HOME`/`XDG_DATA_HOME` to a scratch folder for these.

Layout review: in a demo build, `BELDEX_GUI_TOUR=ui` captures every screen and dialog, each page scrolled from top to
bottom. Run it at the minimum window size and at larger ones, in both themes, for example
`BELDEX_GUI_TOUR_SIZE=1040x700 … --theme=light`. Offscreen rendering uses Qt's software renderer, which has no blur or
shadows (the app falls back to a plain tint). Add `QT_QUICK_BACKEND=rhi QSG_RHI_BACKEND=opengl` to render with the GPU
and see the frosted backdrops and shadows. The tour also measures the mouse-wheel glide and logs any UI stall over 300 ms.

`BELDEX_GUI_TRACE_JOBS=1` logs every wallet job that holds the wallet's worker thread for more than half a second, and
`=2` also logs each job as it starts. Use it when the UI waits on the wallet.

To watch a full restore sync (restore from seed at height 0, poll until Synced), run
`BELDEX_GUI_TOUR=restore BELDEX_GUI_TOUR_MINUTES=60` with the real build. Set `BELDEX_GUI_LOG_LEVEL=1` (0–4) for more core logging.

On a GNOME Wayland session the app runs on X11 (XWayland), so GNOME draws its normal title bar with your button layout,
snapping and window menu; GNOME gives native Wayland apps no title bar. Set `BELDEX_GUI_WAYLAND=1` (or
`QT_QPA_PLATFORM`) to run on Wayland anyway (a build using your own Qt only: the packages bundle just the X11 plugin). The title bar follows the app's light or dark theme on GNOME and on Windows.

Beldex core writes its log to `~/.local/share/Beldex/beldex-gui/beldex-wallet-gui.log` (shown under Settings › About),
not to the terminal.

## Notes for Beldex core

beldex-gui carries a few small patches to Beldex core in `scripts/patches/`. `build-beldex-core.sh` applies them
automatically, and they should go upstream:

- **`0005`: wallet_api history doesn't say which token moved.** `TransactionInfo` has no token id, so a token transfer
  looked like a BDX amount. The patch adds `tokenId()` and `payType()` (and a token id per transfer), filled from
  `wallet2::make_transfer_view` exactly as the CLI's `show_transfers` does.

- **`0006`: history refresh and the scan could deadlock.** `WalletImpl::doRefresh` holds the wallet (refresh) lock and
  then reads the history size (history lock); `TransactionHistoryImpl::refresh()` took the history lock first and then the
  wallet lock. A history reload from another thread that raced a scan froze both for good (the wallet stopped syncing).
  On a busy chain it happened right after sending a transaction. The patch takes the wallet lock first in `refresh()`.

- **`0007`: syncing waited on one node request at a time.** `wallet2::refresh` keeps a single 1000-block
  `getblocks.bin` request in flight, so a remote node's round trip (about 1 s per batch on a public node) capped the scan
  at roughly 1,200 blocks/s. While the wallet is more than a few batches behind, the patch requests the next 3 batches at
  once by start height, each on its own connection with the same node, login and proxy. A prefetched batch is used only
  if its first block is the wallet's last block (the overlap the normal request returns) and every block links to the
  previous one; anything else is dropped and fetched the normal way. The last stretch near the tip is unchanged. A
  100,000-block mainnet restore against `publicnode1` went from 113 s to 81 s (scan rate 1,230 → 1,960 blocks/s).
  `BELDEX_WALLET_BLOCK_PREFETCH=<n>` sets the depth (0 turns it off).

- **`0008`: a stopped scan kept waiting on the node.** `wallet2::stop()` only set a flag that the scan checks between
  node requests, so closing the wallet, or reconnecting it to another node, waited for the request in flight (up to the
  30 s RPC timeout). Worse, a scan that was just starting set that flag back, so a stop could be lost and a restore kept
  downloading block hashes for minutes. The patch makes `stop()` cancel the request in flight, fixes
  `http_client::cancel()` (it left the 1 ms timeout in place for every later request on that client), and doesn't report
  a scan stopped on purpose as a wallet error. The app also repeats the stop until the scan has really ended.

- **`0009`: every transaction downloaded the whole decoy distribution, several times.** `wallet2::get_outs` asked the
  node for the rct output distribution from block 0 (with per-output indices for the native and token buckets) on every
  construction attempt, and one send makes several (fee passes). On testnet that answer is 26 MB: 0.4 s from a local
  node, but 7-30 s from the public node, sometimes past the 30 s RPC timeout, after which decoys were picked without it.
  A send took up to a minute. The patch keeps the distribution in the wallet and on disk (`.output-distribution-<net>.cache`
  next to the wallet, about 14 MB, shared by the wallets of that network), and later asks only for the newest blocks,
  re-reading the last 100 and checking them against what it kept (a mismatch, e.g. after a reorg, means a full download).
  The file is used only with the node it came from, so one node's answer can't go on choosing decoys after a change.
  Once the wallet is synced the API's refresh thread tops it up in the background on its own connection. A node that
  answers without the native/token buckets (older nodes, e.g. the mainnet public nodes today) is not asked again: core
  can't use that answer, and downloading it cost about 10 s per send. Measured on testnet against the public node:
  building a self-transfer took 35 s before, now 1.6-2.9 s right after opening the wallet (the rest is ordinary node
  round trips). `BELDEX_WALLET_DECOY_PREFETCH=0` turns the background download off.

- **`0010`: extra node connections didn't log in.** `http_client::copy_params_from` copied the login but not the flag that
  applies it, so requests on a copied client (such as the parallel block download of `0007`)
  went out without it and a node with `--rpc-login` refused them.

- **`0013`: what the wallet library lacked for the Tools page.** Registering a master node, single coins, time locks, burning, the
  encrypted seed, setting a transaction key, signing as a subaddress and BNS lookup existed only in the command line and RPC wallets.
  It also fixes: a view-only copy failing for wallets with transactions; importing outputs dropping newer coins; key image totals
  counting tokens as BDX; and offline signing, which now shows every recipient that is really signed for.

- **`WalletImpl::stop()` couldn't stop a scan.** It took the refresh lock that the scan holds for its whole duration,
  then set `wallet2`'s atomic stop flag, so it only returned once the scan had finished. The patch sets the flag without
  the lock (in `stop()` and `LOCK_REFRESH`). With it, closing a wallet mid-scan takes under a second and keeps the
  progress so far, and the GUI can pause a scan for seed display, labels, contacts and similar actions, then resume it.
- **wallet_api calls block during a scan.** While the refresh thread syncs, calls that need the node (`connected()`,
  `daemonBlockChainHeight()`, fee estimates, `listCurrentStakes()` …) wait on wallet2's RPC lock until the scan ends,
  which can take many minutes on a restore. `blockChainHeight()` is also cached and doesn't move until then. beldex-gui
  works around this: it reads node state before starting the refresh, uses `isRefreshing()` to skip node calls while
  scanning, and takes live progress from `WalletListener::newBlock(height)`.
- **A restored wallet closed before its first scan loses its restore height.** `WalletImpl::isNewWallet()` treats any
  never-scanned wallet as new unless `m_recoveringFromSeed` is set, and that flag is never saved to disk. On reopen,
  `doInit` fast-forwards it to the current block and skips its whole history. beldex-gui stores the restore height
  as a cache attribute and resumes the restore on reopen (`BELDEX_GUI_TOUR=resume` tests it). Settings › Rescan…
  repairs wallets that were already affected.
- **Devnet can't start.** Its genesis block is version 1, but `devnet_hard_forks` begins with v7 at height 0, so
  `beldexd --devnet` fails with "Failed to add genesis block to blockchain". The app shows that reason in the status bar.
  The fix belongs upstream (begin the devnet table with `hf1` at height 1, like mainnet and testnet).
- **Some wallet_api methods let exceptions escape**, for example `tools::error::no_connection_to_daemon` from
  `estimateTransactionFee`, `hardForkVersion` and `listCurrentStakes`. beldex-gui catches them around every call.

- `Wallet::StakeUnlockResult` in `wallet2_api.h` has **no virtual destructor**, but `canRequestStakeUnlock` /
  `requestStakeUnlock` return heap objects through the base pointer. Deleting them is undefined behaviour, so
  `BeldexEngine` leaks them on purpose. Fix upstream: `virtual ~StakeUnlockResult() = default;`.
- Remote nodes come from the Beldex Electron wallet. `publicnode1-5.rpcnode.stream:29095` answer RPC and are the defaults;
  `mainnet.beldex.io:29095` did not respond when tested (2026-11-24) and is listed last.

## Not done yet

- A code-signing certificate. Windows signing is wired into CI and waits for the certificate secrets (see
  "Windows: SmartScreen and Defender"); macOS signing and notarization aren't set up yet.
- Remote-node TLS is used only when the address starts with `https://`; the public nodes only serve plain HTTP.
- Showing the seed, changing the password and signing a message wait on the wallet's worker thread from the GUI
  thread; on a node that hangs mid-request they can freeze the window for a few seconds.
- Opening `beldex:` links from the browser into the Send page. The link type is registered on Linux and macOS, but the
  app doesn't read the link yet.

- Ledger / hardware wallets, multisig, QR scanning from the camera, offline (cold) signing UI
- Translations, packaging (AppImage/DMG/MSI), reproducible Docker/Guix builds, signed update checks

## License

BSD-3-Clause. Michroma and Space Mono are under the SIL Open Font License, DejaVu Sans Mono under the Bitstream Vera licence (see `fonts/`).

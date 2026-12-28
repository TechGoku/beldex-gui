# beldex-gui security model

What the desktop app protects, how it protects it, and where the limits are. The transaction cryptography (ring
signatures, stealth addresses, key-file encryption) lives in Beldex core and is out of scope here.

## What the app does

| Area | Protection | Where |
|------|------------|-------|
| Wallet password | Required for every new, restored or changed wallet: at least 8 characters, a strength estimate of "Fair" or better, and not a well-known password. A wallet opened without a password (older versions allowed it) must get one before it can be used. | `Security::passwordStrength`, `NewPasswordFields.qml`, `SetPasswordDialog.qml` |
| Lock screen | Locks after 1, 5 (default), 15 or 30 minutes idle, or never. Also locks when the screen locks or the computer sleeps (Linux: freedesktop/GNOME ScreenSaver, logind), and on "Lock now". It covers every dialog, discards a pending transaction, hides seeds, and suppresses "received" toasts. The wallet keeps syncing behind it. | `Security`, `LockScreen.qml` |
| Fingerprint / Windows Hello / Touch ID | On by default wherever the OS has it (Linux: a finger enrolled in fprintd). The lock screen and transaction approvals accept it as well as the password, and it starts by itself, so the user can touch the reader or type the password. For a wallet that is already open this is only a check that the right person is there: nothing is stored. It is never started while the OS lock screen is up, so the OS can use the reader to unlock the session. Turning it off needs nothing; turning it back on takes the password. **Opening** a closed wallet with it is opt-in per wallet ("Open this wallet with …"): the wallet password is then kept in the OS credential store and handed out only after the check, read, used and wiped in C++, never in QML. That option turns itself off if the password changes. | `Security::confirmPresence`, `Security::quickUnlock`, `Biometric.*`, `SecureStore.*` |
| Transaction approval | On by default: every send, sweep, stake, BNS and token action needs the user's approval in the confirmation dialog, by fingerprint (or Windows Hello / Touch ID) or by the wallet password. The approval is enforced in `Wallet::commitTransaction` itself, not only in the dialog. It is single-use, for that wallet and the transaction on screen only (a check still running when the dialog closes grants nothing), and lapses after 2 minutes, on lock and when the wallet closes. Turning approval off takes the password. | `Security::approveWithPassword`, `Security::approveWithBiometric`, `Security::consumeApproval`, `ConfirmTxDialog.qml` |
| Node RPC password | In the OS credential store, not in the settings file. Passwords that 0.1.x stored in plain text are moved there at start. Without a keyring it is kept in memory for the session only. | `Security::setNodePassword`, `App.qml` |
| Files | umask 077, so everything the process creates (wallet, keys, cache, logs, settings) is private to the user. Existing wallet files, the wallet's own folder (`<name>/<name>`; never a general one such as `~/Documents`), the log and the settings file are reset to 0600/0700 when opened. | `Hardening.cpp`, `main.cpp`, `WalletManager::runOpen` |
| Process | No core dumps. Linux: not dumpable, so other processes of the same user can't attach a debugger or read `/proc/<pid>/mem` or `environ`. Windows: DLLs load only from System32 and the app folder, and the heap terminates on corruption. | `hardening::hardenProcess` |
| Seeds and keys on screen | Hidden after 60 s, when the page is left, or when the app locks. Kept out of screenshots, recording and screen sharing while shown (Windows 10 2004+). Copied secrets are kept out of clipboard history and sync, and cleared after 60 s (existing). | `SettingsPage.qml`, `Wizard.qml`, `Hardening::setCaptureExcluded` |
| Memory | Passwords and seeds handled in C++ are overwritten before release (`secure::wipe`). QML forces a collection pass after dropping secrets. | `SecureStore.cpp`, QML `gc()` calls |
| Forgotten password | "Forgot password?" on the open dialog and the lock screen. Nobody can recover a password, so the app restores the wallet from its seed or keys with a new password, under the same name and folder. The old files are renamed aside first. If the restore fails they are put back. If it opens as a full wallet with the old address (from `.address.txt`) they go to the trash. If the address differs or isn't known, or only a view key was given (the old file may hold the only spend key), they are kept and the user is told. A recovery cut off by a crash is undone the next time the wallets are listed. | `WalletManager::setAsideWallet`, `Wizard.qml` |
| Switching wallets | From the wallet menu at the top (Ctrl+O). The other wallet's password, or fingerprint / Windows Hello where "Open this wallet with …" is on, is checked before the current wallet is touched, so a wrong one changes nothing. Only then is the current wallet saved and closed and the other opened. Approvals and the lock belong to the wallet they were given for and are cleared on a switch. | `WalletManager::switchWallet`, `WalletShell.qml` |
| Deleting a wallet | From the wallet list, the "Forgot password" dialog, or Settings. The user must type the wallet's name. Files go to the system trash, with a permanent delete offered only if there is no trash. Only that wallet's files are touched: network siblings and other wallets in the folder stay. The quick-unlock entry is removed from the keyring. Refused while the wallet is open or still saving. | `WalletManager::deleteWallet`, `Wizard.qml` |
| Binary planting | Release builds no longer contain the build machine's path to `beldexd`. `BELDEX_GUI_DAEMON_HINT_FROM_BUILD=ON` re-enables it for development builds only. | `CMakeLists.txt` |
| Network | Only JSON-RPC to the node the user picks (or the public node list), plus explorer links opened only on click. No telemetry, analytics or update pings. Login and "trusted" go only to the user's own node. | `DaemonManager`, `TokenRegistry`, `App.qml` |

## Limits

- **Malware running as the same user.** On every desktop OS it can read the keyring, log keystrokes and take
  screenshots. The lock screen and the keyring protect against other people at the machine, other accounts, a lost
  disk and backups, not against that.
- **Fingerprint confirms who is there, not what they know.** For unlock and approval it stands in for the password as a
  check that the owner is at the machine. Anyone whose finger is enrolled on the computer can pass it, so a shared
  computer should turn it off in Settings › Security.
- **"Open this wallet with fingerprint" on Linux is a convenience, not a security boundary.** Any process of the same
  user can ask the Secret Service for the stored password; fprintd only gates the app's own request. Windows Hello (TPM) and Touch ID (Secure
  Enclave) can bind the secret to hardware. Future work: wrap the password with a key from `KeyCredentialManager` or a
  `kSecAccessControlBiometryCurrentSet` item.
- **QML strings can't be wiped.** Text typed into fields lives in the JS heap until collected. Secrets are kept out of
  QML where possible.
- **Key-file encryption and its KDF belong to core.** Core uses ChaCha20 with a `cn_slow_hash` KDF and one round by
  default. A memory-hard KDF (Argon2id) with a per-file salt would make offline guessing much more expensive, but it
  needs a core change and a new file format version.

## Post-quantum status

- **At rest:** symmetric encryption is used throughout: ChaCha20 for wallet files (core), AES-256 for DPAPI and the macOS
  Keychain. A quantum computer halves the effective strength of symmetric keys (Grover), so 256-bit keys remain strong.
  GNOME Keyring encrypts its file with AES-128, which is the weakest link on Linux.
- **The app adds no public-key cryptography of its own,** so nothing app-level needs a post-quantum replacement.
- **In transit:** connections to a remote node are plain HTTP unless the node serves HTTPS. Hybrid post-quantum TLS
  (X25519MLKEM768) needs OpenSSL 3.5+ on both ends: the app's own probes (Qt) would get it by shipping OpenSSL 3.5, and
  wallet traffic would need core's curl/OpenSSL updated.
- **On chain:** ring signatures and stealth addresses are elliptic-curve cryptography. Making them post-quantum is a
  protocol and hard-fork change.

## Platform back ends

| | Linux | Windows | macOS |
|---|---|---|---|
| Credential store | Secret Service (D-Bus). Built and tested. | Credential Manager. **On by default.** Compiles and links with the MinGW toolchain CI uses; not yet run on Windows. | Keychain. `-DBELDEX_GUI_NATIVE_STORE=ON`; **not yet built or tested** |
| Biometric | fprintd. Built and tested, including the finger touch. Starts by itself. | Windows Hello (fingerprint, face, PIN). **On by default.** Compiles and links with the MinGW toolchain; not yet run on Windows. Its prompt is attached to the wallet window, and it starts only when asked (Send, the button), never by itself. | Touch ID. `-DBELDEX_GUI_TOUCH_ID=ON`; **not yet built or tested** |
| Lock with the session | Screen lock (freedesktop / GNOME ScreenSaver) and suspend (logind) | Session lock (`WTSRegisterSessionNotification`) and sleep (`WM_POWERBROADCAST`); compiles, not yet run | Not yet |
| Capture exclusion | n/a | Built in (small Win32 call); test on Windows | n/a |

MinGW has no `windows.security.credentials.ui.h`, so `Biometric.cpp` declares the few WinRT interfaces it uses. Their
IIDs come from the Windows SDK. The two `IAsyncOperation<enum>` IIDs are derived from their WinRT signatures with the
SDK's UUIDv5 algorithm, which was checked against a published one (`IAsyncOperation<bool>`). Before a release, run the
Windows build on a PC with Windows Hello set up: unlock, approve a transaction, open a wallet with Windows Hello, and
lock the Windows session. macOS still needs building and testing on a Mac before its options are turned on.

## Tests

- `BELDEX_GUI_TOUR=security` (offscreen, real engine, throwaway testnet wallet) checks:
  - the password policy;
  - that a missing password is detected and set;
  - 0600/0700 file permissions;
  - lock, wrong-password and right-password unlock;
  - the quick-unlock keyring round trip.
- `BELDEX_GUI_TOUR=tokens` (demo build) checks that a commit without an approval is refused, that a wrong password
  grants no approval, and that each token action goes through only after a password approval.
- `BELDEX_GUI_TOUR=recover` (set `XDG_DATA_HOME` to a scratch folder so that test files don't go to your own trash) covers:
  - recovery over the old wallet from its seed: same path and address, the old password no longer works, the old copy is trashed;
  - a failed restore: the old wallet is put back intact;
  - another wallet's seed: the old files are kept and the user is warned;
  - delete: refused while open or closing, the files are trashed, and an empty folder is removed.
- `BELDEX_GUI_TOUR=ram` prints resident memory with only Overview built, and after every page has been opened.
- Leak check: configure with `-DCMAKE_CXX_FLAGS="-fsanitize=address -fno-omit-frame-pointer"`, then run the tours with
  `ASAN_OPTIONS=detect_leaks=1`.

// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QByteArray>
#include <QString>

#include <optional>

// Small secrets kept in the operating system's credential store, never in the settings file:
//   Linux   - Secret Service over D-Bus (GNOME Keyring, KWallet 5.97+, KeePassXC), encrypted with the login keyring
//   Windows - Credential Manager (DPAPI, tied to the Windows account)       [BELDEX_GUI_NATIVE_STORE]
//   macOS   - the login Keychain                                             [BELDEX_GUI_NATIVE_STORE]
//
// The calls block (D-Bus round trips, or the keyring's unlock prompt when it is locked): use them off the GUI thread.
// What it protects against: other users of the machine, the disk read offline, backups and synced settings folders.
// What it can't: malware running as this user, which can ask the same store (that is true of every desktop keyring).
namespace bdx::secure {

bool available();
bool write(const QString &key, const QByteArray &secret, const QString &label);
// `denied`: there may be a secret, but the store stayed locked (the user dismissed its prompt).
std::optional<QByteArray> read(const QString &key, bool *denied = nullptr);
bool remove(const QString &key);   // true when nothing is stored under `key` any more

// Overwrites the bytes before they are released (QByteArray has no secure destructor).
void wipe(QByteArray &b);
void wipe(QString &s);

}  // namespace bdx::secure

// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QString>

class QWindow;

namespace bdx::hardening {

// First thing in main(), before any file is written or library loaded:
//  - POSIX: files this process creates (wallets, keys, cache, logs, settings) are private: umask 077
//  - POSIX: no core dumps (a crash dump would hold decrypted keys)
//  - Linux: not dumpable, so other processes of this user can't attach a debugger or read /proc/<pid>/mem
//  - Windows: DLLs load only from System32 and the app folder (no DLL planting through the current directory/PATH),
//    and the heap terminates on corruption
void hardenProcess();

// Makes an existing file (0600) or folder (0700) private to this user. POSIX only; on Windows the profile folders
// are already private through their ACLs. Returns true if it is private afterwards (or nothing had to change).
bool restrictToOwner(const QString &path);
// The wallet's files: <path>, <path>.keys, <path>.address.txt, and the folder holding them.
void restrictWalletFiles(const QString &walletPath);

// Windows 10 2004+: leaves the window out of screenshots, screen recording and screen sharing while seeds or keys
// are shown. No effect elsewhere.
void setCaptureExcluded(QWindow *window, bool excluded);

}  // namespace bdx::hardening

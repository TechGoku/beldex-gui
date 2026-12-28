// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#include "Hardening.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QWindow>

#if defined(Q_OS_UNIX)
#include <sys/resource.h>
#include <sys/stat.h>
#endif
#if defined(Q_OS_LINUX)
#include <sys/prctl.h>
#endif
#if defined(Q_OS_WIN)
#include <windows.h>
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif
#ifndef LOAD_LIBRARY_SEARCH_DEFAULT_DIRS
#define LOAD_LIBRARY_SEARCH_DEFAULT_DIRS 0x00001000
#endif
#endif

namespace bdx::hardening {

void hardenProcess()
{
#if defined(Q_OS_UNIX)
    umask(077);
    struct rlimit none{0, 0};
    setrlimit(RLIMIT_CORE, &none);
#endif
#if defined(Q_OS_LINUX) && !defined(__SANITIZE_ADDRESS__)  // LeakSanitizer stops the process with ptrace
    // Also blocks ptrace from same-user processes (unless root) and makes /proc/<pid>/{mem,environ,maps} root-only.
    prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);
#endif
#if defined(Q_OS_WIN)
    SetDllDirectoryW(L"");  // drop the current directory from the DLL search path
    using SetDefaultDllDirectoriesFn = BOOL(WINAPI *)(DWORD);
    if (auto *k32 = GetModuleHandleW(L"kernel32.dll"))
        if (auto fn = reinterpret_cast<SetDefaultDllDirectoriesFn>(reinterpret_cast<void *>(GetProcAddress(k32, "SetDefaultDllDirectories"))))
            fn(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    HeapSetInformation(nullptr, HeapEnableTerminationOnCorruption, nullptr, 0);
#endif
}

bool restrictToOwner(const QString &path)
{
#if defined(Q_OS_UNIX)
    const QFileInfo fi(path);
    if (!fi.exists() || fi.isSymLink())
        return !fi.exists();  // don't follow links: they could point anywhere
    const QFileDevice::Permissions want = fi.isDir()
        ? (QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner | QFileDevice::ReadUser | QFileDevice::WriteUser | QFileDevice::ExeUser)
        : (QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadUser | QFileDevice::WriteUser);
    const auto groupOther = QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup | QFileDevice::ReadOther
                            | QFileDevice::WriteOther | QFileDevice::ExeOther;
    if (!(fi.permissions() & groupOther))
        return true;
    return QFile::setPermissions(path, want);
#else
    Q_UNUSED(path);
    return true;
#endif
}

void restrictWalletFiles(const QString &walletPath)
{
    for (const QString &suffix : {QString(), QStringLiteral(".keys"), QStringLiteral(".address.txt")})
        restrictToOwner(walletPath + suffix);
    // The folder too, but only the wallet's own (<name>/<name>): a wallet file may also sit in ~/Documents or in a
    // folder shared with others, whose permissions are not ours to change.
    const QFileInfo fi(walletPath);
    const QString dir = fi.absolutePath();
    if (QFileInfo(dir).fileName() == fi.fileName() && dir != QDir::homePath())
        restrictToOwner(dir);
}

void setCaptureExcluded(QWindow *window, bool excluded)
{
#if defined(Q_OS_WIN)
    if (window)
        SetWindowDisplayAffinity(reinterpret_cast<HWND>(window->winId()), excluded ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);
#else
    Q_UNUSED(window);
    Q_UNUSED(excluded);
#endif
}

}  // namespace bdx::hardening

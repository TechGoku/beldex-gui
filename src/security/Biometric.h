// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QObject>
#include <QString>

// "Is it really the owner at the keyboard?" through the operating system:
//   Linux   - fprintd (fingerprint), system D-Bus; the reader must have a finger enrolled for this user
//   Windows - Windows Hello (fingerprint, face, PIN)           [BELDEX_GUI_WINDOWS_HELLO]
//   macOS   - Touch ID / the account password                  [BELDEX_GUI_TOUCH_ID]
// For an open wallet it confirms the user for the lock screen and transaction approvals; for opening a closed wallet it
// gates the wallet's password in the credential store (see SecureStore.h).
class BiometricAuth : public QObject {
    Q_OBJECT
public:
    explicit BiometricAuth(QObject *parent = nullptr);
    ~BiometricAuth() override;

    // Blocking (D-Bus / OS calls): ask from a worker thread. `name` gets "Fingerprint", "Windows Hello", …
    static bool available(QString *name = nullptr);
    // The OS shows its own modal prompt (Windows Hello, Touch ID): start it on request, not uninvited.
    // fprintd has no prompt of its own, so the app can start it by itself and show the hints.
    static bool showsOwnDialog();

    // One verification at a time; ends with finished(). Call on the GUI thread.
    void verify(const QString &reason);
    void cancel();
    bool running() const { return m_running; }

signals:
    void prompt(const QString &message);  // "Touch the fingerprint reader", "Try again"…
    void finished(bool ok, const QString &message);

private:
    void finish(bool ok, const QString &message);
    bool m_running = false;
    struct Impl;
    Impl *d = nullptr;
};

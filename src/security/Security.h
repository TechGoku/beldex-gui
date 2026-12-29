// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QDeadlineTimer>
#include <functional>
#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QThreadPool>
#include <QTimer>

class BiometricAuth;

// App security for QML: password policy, the lock screen, auto-lock, quick unlock with the OS (fingerprint /
// Windows Hello / Touch ID), and secrets that belong in the OS credential store rather than the settings file.
//
// Quick unlock keeps the wallet password in the credential store (SecureStore.h) and hands it out only after the
// OS has confirmed the user (BiometricAuth.h). The password never goes through QML: C++ reads it, uses it and wipes it.
class Security : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool secureStoreAvailable READ secureStoreAvailable NOTIFY capabilitiesChanged)
    // biometricAvailable: OS check AND a credential store, which opening a wallet without its password needs.
    // biometricPresent: the OS check alone (fingerprint enrolled, Windows Hello, Touch ID), enough to confirm the user
    // for the lock screen and transaction approval of a wallet that is already open.
    Q_PROPERTY(bool biometricAvailable READ biometricAvailable NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool biometricPresent READ biometricPresent NOTIFY capabilitiesChanged)
    // Settings › Security › "Use fingerprint to unlock and approve" (on by default). biometricConfirm = present && on.
    Q_PROPERTY(bool useBiometric READ useBiometric NOTIFY useBiometricChanged)
    Q_PROPERTY(bool biometricConfirm READ biometricConfirm NOTIFY useBiometricChanged)
    // Windows Hello and Touch ID show their own modal prompt: the app starts them when asked, never uninvited.
    Q_PROPERTY(bool biometricModal READ biometricModal CONSTANT)
    Q_PROPERTY(QString biometricName READ biometricName NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool biometricBusy READ biometricBusy NOTIFY biometricStateChanged)
    Q_PROPERTY(QString biometricPrompt READ biometricPrompt NOTIFY biometricStateChanged)

    Q_PROPERTY(bool locked READ locked NOTIFY lockedChanged)
    Q_PROPERTY(bool checking READ checking NOTIFY checkingChanged)   // a password check is running
    Q_PROPERTY(int autoLockMinutes READ autoLockMinutes WRITE setAutoLockMinutes NOTIFY autoLockMinutesChanged)
    // Every transaction (send, sweep, stake, BNS, tokens) needs the wallet password, or the OS check (fingerprint /
    // Windows Hello / Touch ID) where quick unlock is on for the wallet. On by default; turning it off takes the password.
    Q_PROPERTY(bool txApproval READ txApproval NOTIFY txApprovalChanged)

    // RPC password of the user's own node: kept in the credential store (or, without one, in memory for this run).
    Q_PROPERTY(QString nodePassword READ nodePassword NOTIFY nodePasswordChanged)
    Q_PROPERTY(bool capabilitiesKnown READ capabilitiesKnown NOTIFY capabilitiesChanged)   // false while still looking
    Q_PROPERTY(bool nodePasswordPersistent READ nodePasswordPersistent NOTIFY capabilitiesChanged)

public:
    explicit Security(QObject *parent);
    ~Security() override;
    static Security *create(QQmlEngine *, QJSEngine *);
    static Security *instance();

    static constexpr int kMinPasswordLength = 8;

    bool secureStoreAvailable() const { return m_storeAvailable; }
    bool biometricAvailable() const { return m_bioAvailable; }
    bool biometricPresent() const { return m_bioPresent; }
    bool useBiometric() const { return m_useBiometric; }
    bool biometricConfirm() const { return m_bioPresent && m_useBiometric; }
    bool biometricModal() const;
    QString biometricName() const { return m_bioName; }
    bool biometricBusy() const;
    QString biometricPrompt() const { return m_bioPrompt; }
    bool locked() const { return m_locked; }
    bool checking() const { return m_checking > 0; }
    int autoLockMinutes() const { return m_autoLockMinutes; }
    bool txApproval() const { return m_txApproval; }
    void setAutoLockMinutes(int minutes);
    QString nodePassword() const { return m_nodePassword; }
    bool capabilitiesKnown() const { return m_capsKnown; }
    bool nodePasswordPersistent() const { return m_storeAvailable; }

    // {score 0-4, label, acceptable, hint}. acceptable = at least kMinPasswordLength characters, score >= 2 and
    // not a well-known password. Used for every new password (create, restore, change, add a missing one).
    Q_INVOKABLE QVariantMap passwordStrength(const QString &password) const;

    // --- lock screen ----------------------------------------------------------------------------------------------
    Q_INVOKABLE void lock();                                             // no-op without an open wallet
    Q_INVOKABLE void unlockWithPassword(const QString &password);       // -> unlockFailed(message) or locked=false
    Q_INVOKABLE void unlockWithBiometric();                              // -> locked=false or biometricFailed(message)
    Q_INVOKABLE void resetIdle();
    // A wallet without a password: asks once after it opened -> passwordMissing()
    Q_INVOKABLE void checkPasswordMissing();

    // --- quick unlock ---------------------------------------------------------------------------------------------
    Q_INVOKABLE bool quickUnlockEnabled(const QString &walletPath) const;
    Q_INVOKABLE void enableQuickUnlock(const QString &walletPath, const QString &password, bool background = false);  // -> quickUnlockChanged
    Q_INVOKABLE void disableQuickUnlock(const QString &walletPath);                            // -> quickUnlockChanged
    // On by default where the computer can do it: opening a wallet with its password offers to set it up for next time,
    // already ticked, unless the user has said no for this wallet.
    Q_INVOKABLE bool quickUnlockDeclined(const QString &walletPath) const;
    Q_INVOKABLE void setQuickUnlockDeclined(const QString &walletPath, bool declined);
    // Opens the wallet (or switches to it) and, once it has opened with this password, sets quick unlock up.
    Q_INVOKABLE void openAndRemember(const QString &walletPath, const QString &password, int netType);
    // Confirms the user with the OS, then unlocks the lock screen ("unlock") or opens the wallet ("open").
    Q_INVOKABLE void quickUnlock(const QString &walletPath, const QString &purpose, int netType);
    Q_INVOKABLE void cancelBiometric();

    // --- transaction approval -------------------------------------------------------------------------------------
    // Approves the next transaction of the open wallet: -> approvalGranted() or approvalFailed(message). An approval
    // is used once, by Wallet::commitTransaction, and lapses after kApprovalSeconds, on lock and when the wallet closes.
    Q_INVOKABLE void approveWithPassword(const QString &password);
    Q_INVOKABLE void approveWithBiometric();   // -> approvalGranted() or biometricFailed(message)
    // Off needs nothing; on again needs the wallet password -> useBiometricChanged or approvalFailed.
    Q_INVOKABLE void setUseBiometric(bool on, const QString &password = QString());
    Q_INVOKABLE void clearApproval();
    Q_INVOKABLE void enableTxApproval();
    Q_INVOKABLE void disableTxApproval(const QString &password);   // -> txApprovalChanged or approvalFailed
    // C++ only (Wallet::commitTransaction): true, and the approval is spent, when one is pending for `walletPath`.
    bool consumeApproval(const QString &walletPath);
    bool hasApproval(const QString &walletPath) const   // without spending it
    {
        return !m_locked && !m_approvedPath.isEmpty() && m_approvedPath == walletPath && !m_approvalDeadline.hasExpired();
    }
    static constexpr int kApprovalSeconds = 120;

    // --- other secrets ----------------------------------------------------------------------------------------------
    Q_INVOKABLE void setNodePassword(const QString &password);
    // Hides the window from screenshots / screen sharing while seeds or keys are on screen (Windows).
    Q_INVOKABLE void setScreenCaptureBlocked(bool blocked);
    // The window's title bar in the app's colours where the system allows it (GNOME on X11, Windows). Main.qml calls it
    // whenever the theme changes. (Window integration lives here with the capture setting above.)
    Q_INVOKABLE void setTitleBarDark(bool dark);

signals:
    void capabilitiesChanged();
    void biometricStateChanged();
    void lockedChanged();
    void checkingChanged();
    void autoLockMinutesChanged();
    void nodePasswordChanged();
    void nodePasswordLoaded();               // read from the credential store at start (it may take a while)
    void nodePasswordStored(bool ok);        // setNodePassword reached the credential store, or not
    void unlockFailed(const QString &message);
    void passwordMissing();
    void quickUnlockChanged(const QString &walletPath, bool enabled, const QString &message);
    void quickUnlockFailed(const QString &message);
    void quickUnlockRemembered(bool ok, const QString &message);   // after openAndRemember
    void txApprovalChanged();
    void approvalGranted();
    void approvalFailed(const QString &message);
    void useBiometricChanged();
    void biometricFailed(const QString &message);   // an OS check for unlock or approval did not confirm (not on cancel)

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    // Linux session events: lock with the screen and before suspend.
    void onScreenSaverActive(bool active);
    void onPrepareForSleep(bool sleeping);

private:
    void setLocked(bool locked);
    void beginCheck();
    void endCheck();
    QString openWalletPath() const;
    void watchSession();
    static QString walletKey(const QString &walletPath);
    void grantApproval(const QString &walletPath);
    void confirmPresence(const QString &reason, std::function<void()> confirmed);

    QThreadPool m_pool;          // credential store: one call at a time, off the GUI thread
    // Password checks, apart from the store: a slow keyring, or its unlock prompt (up to two minutes), must not hold up
    // unlocking, approving a transaction or asking for a missing password.
    QThreadPool m_checkPool;
    quint64 m_quickGeneration = 0;      // cancelled after the finger matched: the wallet is not opened any more
    quint64 m_approvalGeneration = 0;   // a check started for an earlier request grants nothing
    bool m_lockWhenOpened = false;      // the computer went to sleep while a wallet was opening
    QTimer m_idle;
    int m_autoLockMinutes = 5;
    bool m_txApproval = true;
    QString m_approvedPath;              // the wallet the pending approval is for (empty: none)
    QDeadlineTimer m_approvalDeadline{0};   // expired until an approval is granted
    bool m_locked = false;
    int m_checking = 0;
    bool m_capsKnown = false;
    bool m_storeAvailable = false;
    bool m_bioAvailable = false;
    bool m_bioPresent = false;
    bool m_useBiometric = true;
    bool m_bioCancelling = false;
    bool m_screenSaverActive = false;   // the OS lock screen may need the fingerprint reader: leave it alone
    QString m_bioName;
    QString m_bioPrompt;
    QString m_nodePassword;
    BiometricAuth *m_bio = nullptr;
};

// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
// Touch ID (or the account password as fallback) through LocalAuthentication. Built with BELDEX_GUI_TOUCH_ID.
// NOTE: written for release review; build and test on macOS before enabling.
#include "Biometric.h"

#include <QCoreApplication>
#include <QMetaObject>
#include <QPointer>

#import <LocalAuthentication/LocalAuthentication.h>

struct BiometricAuth::Impl {
    LAContext *ctx = nil;
};

bool BiometricAuth::showsOwnDialog() { return true; }   // Touch ID shows its own sheet

bool BiometricAuth::available(QString *name)
{
    if (name)
        *name = QObject::tr("Touch ID");
    @autoreleasepool {
        LAContext *c = [[LAContext alloc] init];
        NSError *err = nil;
        const bool ok = [c canEvaluatePolicy:LAPolicyDeviceOwnerAuthenticationWithBiometrics error:&err];
        [c release];
        return ok;
    }
}

BiometricAuth::BiometricAuth(QObject *parent) : QObject(parent), d(new Impl) {}

BiometricAuth::~BiometricAuth()
{
    cancel();
    delete d;
}

void BiometricAuth::verify(const QString &reason)
{
    if (m_running)
        return;
    m_running = true;
    emit prompt(tr("Confirm with Touch ID"));
    d->ctx = [[LAContext alloc] init];
    QPointer<BiometricAuth> self(this);
    [d->ctx evaluatePolicy:LAPolicyDeviceOwnerAuthenticationWithBiometrics
           localizedReason:reason.toNSString()
                     reply:^(BOOL success, NSError *error) {
                         const QString msg = success ? QString() : QString::fromNSString(error.localizedDescription);
                         QMetaObject::invokeMethod(qApp, [self, success, msg] {
                             if (self)
                                 self->finish(success, msg);
                         }, Qt::QueuedConnection);
                     }];
}

void BiometricAuth::cancel()
{
    if (m_running && d->ctx)
        [d->ctx invalidate];
}

void BiometricAuth::finish(bool ok, const QString &message)
{
    if (!m_running)
        return;
    m_running = false;
    if (d->ctx) {
        [d->ctx release];
        d->ctx = nil;
    }
    emit finished(ok, message);
}

// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QObject>
#include <QString>

// Receives fprintd's VerifyStatus(result, done) signal (Linux only; see Biometric.cpp).
class FprintListener : public QObject {
    Q_OBJECT
signals:
    void status(const QString &result, bool done);
public slots:
    void onVerifyStatus(const QString &result, bool done) { emit status(result, done); }
};

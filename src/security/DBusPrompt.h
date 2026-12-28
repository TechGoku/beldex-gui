// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QDBusVariant>
#include <QEventLoop>
#include <QObject>

// Receives org.freedesktop.Secret.Prompt.Completed (Linux only; see SecureStore.cpp).
class DBusPromptWaiter : public QObject {
    Q_OBJECT
public:
    QEventLoop loop;
    bool dismissed = true;
public slots:
    void completed(bool d, const QDBusVariant &) { dismissed = d; loop.quit(); }
};

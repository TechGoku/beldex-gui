// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QCoreApplication>
#include <QRegularExpression>
#include <QString>

// Beldex core and the engine answer in English. The messages a user is likely to meet are listed here, so that they can be
// translated; one that isn't listed, or has no translation, is shown as it came.
namespace bdx {

inline QString coreText(const QString &raw)
{
    [[maybe_unused]] static const char *const known[] = {
        // money
        QT_TRANSLATE_NOOP("Core", "Not enough money"),
        QT_TRANSLATE_NOOP("Core", "Not enough unlocked money"),
        QT_TRANSLATE_NOOP("Core", "No unlocked balance in the entire wallet"),
        QT_TRANSLATE_NOOP("Core", "No unlocked balance in the specified subaddress(es)"),
        QT_TRANSLATE_NOOP("Core", "The smallest amount found is not below the specified threshold"),
        QT_TRANSLATE_NOOP("Core", "No outputs found, or the wallet is not ready"),
        QT_TRANSLATE_NOOP("Core", "one of destinations is zero"),
        QT_TRANSLATE_NOOP("Core", "Destination amount is zero"),
        QT_TRANSLATE_NOOP("Core", "failed to get outputs to mix"),
        QT_TRANSLATE_NOOP("Core", "Not enough outputs to use"),
        QT_TRANSLATE_NOOP("Core", "failed to find a suitable way to split transactions"),
        QT_TRANSLATE_NOOP("Core", "transaction was not constructed"),
        QT_TRANSLATE_NOOP("Core", "Transaction was not constructed"),
        QT_TRANSLATE_NOOP("Core", "Transaction is too big"),
        QT_TRANSLATE_NOOP("Core", "a single transaction cannot use more than one payment id"),
        QT_TRANSLATE_NOOP("Core", "Destinations and amounts are unequal"),
        QT_TRANSLATE_NOOP("Core", "This needs more than one transaction. Burn a smaller amount, or combine your coins first by sending them to yourself"),
        QT_TRANSLATE_NOOP("Core", "Its coins are spent, frozen or still locked"),
        QT_TRANSLATE_NOOP("Core", "This wallet received no BDX in that transaction"),
        QT_TRANSLATE_NOOP("Core", "The transaction would not burn what was asked for"),
        QT_TRANSLATE_NOOP("Core", "The payment could not be locked"),
        QT_TRANSLATE_NOOP("Core", "Lock for 1 to 1,000,000 blocks"),
        QT_TRANSLATE_NOOP("Core", "A view-only wallet can't do this"),
        QT_TRANSLATE_NOOP("Core", "not enough money to transfer, available only %1, sent amount %2"),
        QT_TRANSLATE_NOOP("Core", "not enough money to transfer, overall balance only %1, sent amount %2"),
        // opening and restoring
        QT_TRANSLATE_NOOP("Core", "Invalid password"),
        QT_TRANSLATE_NOOP("Core", "invalid password"),
        QT_TRANSLATE_NOOP("Core", "Electrum seed is empty"),
        QT_TRANSLATE_NOOP("Core", "Electrum-style word list failed verification"),
        QT_TRANSLATE_NOOP("Core", "failed to parse address"),
        QT_TRANSLATE_NOOP("Core", "failed to parse secret spend key"),
        QT_TRANSLATE_NOOP("Core", "failed to parse secret view key"),
        QT_TRANSLATE_NOOP("Core", "failed to verify secret spend key"),
        QT_TRANSLATE_NOOP("Core", "failed to verify secret view key"),
        QT_TRANSLATE_NOOP("Core", "spend key does not match address"),
        QT_TRANSLATE_NOOP("Core", "view key does not match address"),
        QT_TRANSLATE_NOOP("Core", "Neither view key nor spend key supplied, cancelled"),
        QT_TRANSLATE_NOOP("Core", "unknown error"),
        // addresses, transactions, tools
        QT_TRANSLATE_NOOP("Core", "Invalid destination address"),
        QT_TRANSLATE_NOOP("Core", "Failed to parse address"),
        QT_TRANSLATE_NOOP("Core", "Failed to parse txid"),
        QT_TRANSLATE_NOOP("Core", "Failed to parse tx key"),
        QT_TRANSLATE_NOOP("Core", "That is not a transaction ID"),
        QT_TRANSLATE_NOOP("Core", "no tx keys found for this txid"),
        QT_TRANSLATE_NOOP("Core", "Wallet is view only"),
        QT_TRANSLATE_NOOP("Core", "This wallet has no seed to encrypt"),
        QT_TRANSLATE_NOOP("Core", "Key images can only be imported with a trusted daemon"),
        QT_TRANSLATE_NOOP("Core", "Rescan spent can only be used with a trusted daemon"),
        QT_TRANSLATE_NOOP("Core", "Failed to load unsigned transactions"),
        QT_TRANSLATE_NOOP("Core", "Failed to load transaction from file"),
        QT_TRANSLATE_NOOP("Core", "Only ordinary payments can be signed from a file"),
        QT_TRANSLATE_NOOP("Core", "This file locks the payment for some time, which can't be reviewed here"),
        QT_TRANSLATE_NOOP("Core", "Token payments can't be reviewed from a file yet"),
        QT_TRANSLATE_NOOP("Core", "Failed to import key images: "),
        QT_TRANSLATE_NOOP("Core", "Failed to import outputs: "),
        QT_TRANSLATE_NOOP("Core", "Error exporting outputs: "),
        QT_TRANSLATE_NOOP("Core", "Failed to save file: "),
        QT_TRANSLATE_NOOP("Core", "Failed to read file: "),
        QT_TRANSLATE_NOOP("Core", "unknown transfer error: "),
        QT_TRANSLATE_NOOP("Core", "unexpected error: "),
        QT_TRANSLATE_NOOP("Core", "internal error: "),
        // the engine (BeldexEngine.cpp)
        QT_TRANSLATE_NOOP("Core", "The wallet could not do this"),
        QT_TRANSLATE_NOOP("Core", "Enter a valid amount"),
        QT_TRANSLATE_NOOP("Core", "Import outputs into the wallet that has the spend key"),
        QT_TRANSLATE_NOOP("Core", "Could not read the file"),
        QT_TRANSLATE_NOOP("Core", "A payment ID is 16 hexadecimal characters"),
        QT_TRANSLATE_NOOP("Core", "This account has no such address"),
        QT_TRANSLATE_NOOP("Core", "This wallet can't sign files"),
        QT_TRANSLATE_NOOP("Core", "The file is larger than 1 GB. Sign a text file with its checksum instead"),
        QT_TRANSLATE_NOOP("Core", "The file changed while it was read. Try again"),
        QT_TRANSLATE_NOOP("Core", "Could not save the note"),
        QT_TRANSLATE_NOOP("Core", "Could not save the description"),
    };
    auto translated = [](const QString &s) { return QCoreApplication::translate("Core", s.toUtf8().constData()); };
    static const QRegularExpression money(QStringLiteral("^(not enough money to transfer, (?:available|overall balance) only )([\\d.]+)(, sent amount )([\\d.]+)$"));
    if (const auto m = money.match(raw); m.hasMatch())
        return translated(m.captured(1) + QStringLiteral("%1") + m.captured(3) + QStringLiteral("%2")).arg(m.captured(2), m.captured(4));
    // "What failed: why"
    if (const auto colon = raw.indexOf(QLatin1String(": ")); colon > 0) {
        const QString what = raw.left(colon + 2), said = translated(what);
        if (said != what)
            return said + coreText(raw.mid(colon + 2));
    }
    return translated(raw);
}

}  // namespace bdx

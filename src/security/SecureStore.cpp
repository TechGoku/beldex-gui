// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#include "SecureStore.h"

#include <QtGlobal>

#include <cstring>

namespace bdx::secure {

void wipe(QByteArray &b)
{
    if (!b.isEmpty()) {
        volatile char *p = b.data();  // data() detaches: this clears our copy, not a shared one we can't reach
        for (qsizetype i = 0; i < b.size(); ++i)
            p[i] = 0;
    }
    b.clear();
}

void wipe(QString &s)
{
    if (!s.isEmpty()) {
        volatile char16_t *p = reinterpret_cast<volatile char16_t *>(s.data());
        for (qsizetype i = 0; i < s.size(); ++i)
            p[i] = 0;
    }
    s.clear();
}

}  // namespace bdx::secure

// =====================================================================================================================
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD)
// Secret Service API (freedesktop.org), spoken directly over D-Bus so no libsecret build dependency is needed.
// Session algorithm "plain": the secret crosses the local session bus unencrypted, as libsecret's own fallback does.
// Anything able to watch this user's session bus could also just ask the keyring, so "dh" would add little here.

#include "DBusPrompt.h"

#include <QDBusArgument>
#include <QDBusConnectionInterface>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QEventLoop>
#include <QMap>
#include <QObject>
#include <QTimer>

namespace {

constexpr auto kService = "org.freedesktop.secrets";
constexpr auto kServicePath = "/org/freedesktop/secrets";
constexpr auto kServiceIface = "org.freedesktop.Secret.Service";
constexpr auto kItemIface = "org.freedesktop.Secret.Item";
constexpr auto kCollectionIface = "org.freedesktop.Secret.Collection";
constexpr auto kPromptIface = "org.freedesktop.Secret.Prompt";
constexpr auto kApp = "io.beldex.WalletGui";
constexpr int kCallTimeoutMs = 5000;
constexpr int kPromptTimeoutMs = 120000;  // the user may need a while to type the keyring password

struct Secret {
    QDBusObjectPath session;
    QByteArray parameters;
    QByteArray value;
    QString contentType;
};

QDBusArgument &operator<<(QDBusArgument &a, const Secret &s)
{
    a.beginStructure();
    a << s.session << s.parameters << s.value << s.contentType;
    a.endStructure();
    return a;
}
const QDBusArgument &operator>>(const QDBusArgument &a, Secret &s)
{
    a.beginStructure();
    a >> s.session >> s.parameters >> s.value >> s.contentType;
    a.endStructure();
    return a;
}

using StringMap = QMap<QString, QString>;
using SecretMap = QMap<QDBusObjectPath, Secret>;

}  // namespace

Q_DECLARE_METATYPE(Secret)
Q_DECLARE_METATYPE(SecretMap)

namespace {

void registerTypes()
{
    static const bool done = [] {
        qDBusRegisterMetaType<Secret>();
        qDBusRegisterMetaType<StringMap>();
        qDBusRegisterMetaType<SecretMap>();
        qDBusRegisterMetaType<QList<QDBusObjectPath>>();
        return true;
    }();
    Q_UNUSED(done);
}

QDBusMessage call(const QString &path, const char *iface, const char *method, const QVariantList &args = {})
{
    QDBusMessage m = QDBusMessage::createMethodCall(QString::fromLatin1(kService), path, QString::fromLatin1(iface),
                                                    QString::fromLatin1(method));
    m.setArguments(args);
    return QDBusConnection::sessionBus().call(m, QDBus::Block, kCallTimeoutMs);
}

bool ok(const QDBusMessage &r) { return r.type() == QDBusMessage::ReplyMessage; }

// A locked keyring answers with a prompt: show it (the keyring's own password dialog) and wait for the user.
bool runPrompt(const QDBusObjectPath &prompt)
{
    if (prompt.path() == QLatin1String("/"))
        return true;
    DBusPromptWaiter rx;
    QDBusConnection bus = QDBusConnection::sessionBus();
    const QString service = QString::fromLatin1(kService), iface = QString::fromLatin1(kPromptIface);
    if (!bus.connect(service, prompt.path(), iface, QStringLiteral("Completed"), &rx, SLOT(completed(bool, QDBusVariant))))
        return false;
    if (!ok(call(prompt.path(), kPromptIface, "Prompt", {QString()}))) {
        bus.disconnect(service, prompt.path(), iface, QStringLiteral("Completed"), &rx, SLOT(completed(bool, QDBusVariant)));
        return false;
    }
    QTimer::singleShot(kPromptTimeoutMs, &rx.loop, &QEventLoop::quit);
    rx.loop.exec();
    bus.disconnect(service, prompt.path(), iface, QStringLiteral("Completed"), &rx, SLOT(completed(bool, QDBusVariant)));
    return !rx.dismissed;
}

std::optional<QDBusObjectPath> openSession()
{
    const QDBusMessage r = call(QString::fromLatin1(kServicePath), kServiceIface, "OpenSession",
                                {QStringLiteral("plain"), QVariant::fromValue(QDBusVariant(QString()))});
    if (!ok(r) || r.arguments().size() < 2)
        return std::nullopt;
    return qvariant_cast<QDBusObjectPath>(r.arguments().at(1));
}

void closeSession(const QDBusObjectPath &s) { call(s.path(), "org.freedesktop.Secret.Session", "Close"); }

bool unlock(const QList<QDBusObjectPath> &objects)
{
    if (objects.isEmpty())
        return true;
    const QDBusMessage r = call(QString::fromLatin1(kServicePath), kServiceIface, "Unlock", {QVariant::fromValue(objects)});
    if (!ok(r) || r.arguments().size() < 2)
        return false;
    return runPrompt(qvariant_cast<QDBusObjectPath>(r.arguments().at(1)));
}

std::optional<QDBusObjectPath> defaultCollection()
{
    const QDBusMessage r = call(QString::fromLatin1(kServicePath), kServiceIface, "ReadAlias", {QStringLiteral("default")});
    if (!ok(r) || r.arguments().isEmpty())
        return std::nullopt;
    const auto c = qvariant_cast<QDBusObjectPath>(r.arguments().at(0));
    if (c.path() == QLatin1String("/"))
        return std::nullopt;
    return c;
}

StringMap attributes(const QString &key)
{
    return StringMap{{QStringLiteral("application"), QString::fromLatin1(kApp)}, {QStringLiteral("key"), key}};
}

// Items with our attributes, unlocked first if needed.
QList<QDBusObjectPath> find(const QString &key, bool *denied)
{
    *denied = false;
    const QDBusMessage r = call(QString::fromLatin1(kServicePath), kServiceIface, "SearchItems",
                                {QVariant::fromValue(attributes(key))});
    if (!ok(r) || r.arguments().size() < 2) {
        *denied = true;
        return {};
    }
    auto unlocked = qdbus_cast<QList<QDBusObjectPath>>(r.arguments().at(0));
    const auto locked = qdbus_cast<QList<QDBusObjectPath>>(r.arguments().at(1));
    if (!locked.isEmpty()) {
        if (unlock(locked))
            unlocked += locked;
        else
            *denied = true;
    }
    return unlocked;
}

}  // namespace

namespace bdx::secure {

bool available()
{
    registerTypes();
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    // Only a running (or activatable) keyring with a default collection can hold our items.
    auto *iface = bus.interface();
    if (!iface)
        return false;
    const auto reg = iface->isServiceRegistered(QString::fromLatin1(kService));
    if (!reg.isValid() || !reg.value()) {
        const auto act = iface->activatableServiceNames();
        if (!act.isValid() || !act.value().contains(QString::fromLatin1(kService)))
            return false;
    }
    return defaultCollection().has_value();
}

bool write(const QString &key, const QByteArray &secret, const QString &label)
{
    registerTypes();
    const auto coll = defaultCollection();
    if (!coll || !unlock({*coll}))
        return false;
    const auto session = openSession();
    if (!session)
        return false;
    Secret s{*session, {}, secret, QStringLiteral("application/octet-stream")};
    QVariantMap props{{QStringLiteral("org.freedesktop.Secret.Item.Label"), label},
                      {QStringLiteral("org.freedesktop.Secret.Item.Attributes"), QVariant::fromValue(attributes(key))}};
    const QDBusMessage r = call(coll->path(), kCollectionIface, "CreateItem",
                                {props, QVariant::fromValue(s), true /* replace */});
    wipe(s.value);
    closeSession(*session);
    if (!ok(r) || r.arguments().size() < 2)
        return false;
    const auto prompt = qvariant_cast<QDBusObjectPath>(r.arguments().at(1));
    return prompt.path() == QLatin1String("/") || runPrompt(prompt);
}

std::optional<QByteArray> read(const QString &key, bool *denied)
{
    registerTypes();
    bool locked = false;
    const auto items = find(key, &locked);
    if (denied)
        *denied = locked;
    if (items.isEmpty())
        return std::nullopt;
    const auto session = openSession();
    if (!session)
        return std::nullopt;
    const QDBusMessage r = call(items.first().path(), kItemIface, "GetSecret", {QVariant::fromValue(*session)});
    closeSession(*session);
    if (!ok(r) || r.arguments().isEmpty())
        return std::nullopt;
    Secret s = qdbus_cast<Secret>(r.arguments().at(0));
    return s.value;
}

bool remove(const QString &key)
{
    registerTypes();
    bool locked = false;
    const auto items = find(key, &locked);
    bool all = !locked;
    for (const auto &item : items) {
        const QDBusMessage r = call(item.path(), kItemIface, "Delete");
        if (!ok(r)) {
            all = false;
            continue;
        }
        if (!r.arguments().isEmpty())
            all = runPrompt(qvariant_cast<QDBusObjectPath>(r.arguments().at(0))) && all;
    }
    return all;
}

}  // namespace bdx::secure

// =====================================================================================================================
#elif defined(Q_OS_WIN) && defined(BELDEX_GUI_NATIVE_STORE)
// Credential Manager: generic credentials, encrypted by Windows with the user's account (DPAPI) and not roaming.
#include <windows.h>
#include <wincred.h>

namespace {
std::wstring target(const QString &key) { return (QStringLiteral("io.beldex.WalletGui/") + key).toStdWString(); }
}

namespace bdx::secure {

bool available() { return true; }

bool write(const QString &key, const QByteArray &secret, const QString &label)
{
    std::wstring t = target(key), comment = label.toStdWString();
    CREDENTIALW c{};
    c.Type = CRED_TYPE_GENERIC;
    c.TargetName = t.data();
    c.Comment = comment.data();
    c.CredentialBlobSize = DWORD(secret.size());
    c.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char *>(secret.constData()));
    c.Persist = CRED_PERSIST_LOCAL_MACHINE;  // this account on this machine only; never roams with the profile
    return CredWriteW(&c, 0) != FALSE;
}

std::optional<QByteArray> read(const QString &key, bool *)
{
    PCREDENTIALW c = nullptr;
    if (!CredReadW(target(key).c_str(), CRED_TYPE_GENERIC, 0, &c) || !c)
        return std::nullopt;
    QByteArray out(reinterpret_cast<const char *>(c->CredentialBlob), int(c->CredentialBlobSize));
    SecureZeroMemory(c->CredentialBlob, c->CredentialBlobSize);
    CredFree(c);
    return out;
}

bool remove(const QString &key)
{
    return CredDeleteW(target(key).c_str(), CRED_TYPE_GENERIC, 0) != FALSE || GetLastError() == ERROR_NOT_FOUND;
}

}  // namespace bdx::secure

// =====================================================================================================================
#elif defined(Q_OS_MACOS) && defined(BELDEX_GUI_NATIVE_STORE)
// Login Keychain, generic passwords, this device only (not synced to iCloud Keychain).
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

namespace {
CFStringRef cf(const QString &s) { return s.toCFString(); }

CFMutableDictionaryRef query(const QString &key)
{
    CFMutableDictionaryRef q = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFStringRef service = cf(QStringLiteral("io.beldex.WalletGui")), account = cf(key);
    CFDictionarySetValue(q, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(q, kSecAttrService, service);
    CFDictionarySetValue(q, kSecAttrAccount, account);
    CFRelease(service);
    CFRelease(account);
    return q;
}
}  // namespace

namespace bdx::secure {

bool available() { return true; }

bool write(const QString &key, const QByteArray &secret, const QString &label)
{
    CFMutableDictionaryRef q = query(key);
    SecItemDelete(q);
    CFDataRef data = CFDataCreate(nullptr, reinterpret_cast<const UInt8 *>(secret.constData()), secret.size());
    CFStringRef lbl = cf(label);
    CFDictionarySetValue(q, kSecValueData, data);
    CFDictionarySetValue(q, kSecAttrLabel, lbl);
    CFDictionarySetValue(q, kSecAttrAccessible, kSecAttrAccessibleWhenUnlockedThisDeviceOnly);
    const OSStatus st = SecItemAdd(q, nullptr);
    CFRelease(data);
    CFRelease(lbl);
    CFRelease(q);
    return st == errSecSuccess;
}

std::optional<QByteArray> read(const QString &key, bool *)
{
    CFMutableDictionaryRef q = query(key);
    CFDictionarySetValue(q, kSecReturnData, kCFBooleanTrue);
    CFDictionarySetValue(q, kSecMatchLimit, kSecMatchLimitOne);
    CFTypeRef out = nullptr;
    const OSStatus st = SecItemCopyMatching(q, &out);
    CFRelease(q);
    if (st != errSecSuccess || !out)
        return std::nullopt;
    QByteArray b(reinterpret_cast<const char *>(CFDataGetBytePtr(CFDataRef(out))), int(CFDataGetLength(CFDataRef(out))));
    CFRelease(out);
    return b;
}

bool remove(const QString &key)
{
    CFMutableDictionaryRef q = query(key);
    const OSStatus st = SecItemDelete(q);
    CFRelease(q);
    return st == errSecSuccess || st == errSecItemNotFound;
}

}  // namespace bdx::secure

// =====================================================================================================================
#else
// No credential store on this build: features that need one are hidden in the UI.
namespace bdx::secure {
bool available() { return false; }
bool write(const QString &, const QByteArray &, const QString &) { return false; }
std::optional<QByteArray> read(const QString &, bool *) { return std::nullopt; }
bool remove(const QString &) { return true; }
}  // namespace bdx::secure
#endif

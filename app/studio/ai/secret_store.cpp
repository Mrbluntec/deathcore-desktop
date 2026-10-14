#include "secret_store.h"
#include <QByteArray>

#if defined(__APPLE__)
#include <Security/Security.h>
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincred.h>
#else
#include <QSettings>
#endif

namespace dcore::studio::secrets {

static const char* kService = "com.deathcore.studio.ai";

#if defined(__APPLE__)
static CFMutableDictionaryRef query(const QString& account) {
    CFMutableDictionaryRef q = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFStringRef svc = CFStringCreateWithCString(nullptr, kService, kCFStringEncodingUTF8);
    const QByteArray acc = account.toUtf8();
    CFStringRef a = CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8*>(acc.constData()), acc.size(), kCFStringEncodingUTF8, false);
    CFDictionarySetValue(q, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(q, kSecAttrService, svc);
    CFDictionarySetValue(q, kSecAttrAccount, a);
    CFRelease(svc); CFRelease(a);
    return q;
}
bool store(const QString& account, const QString& secret) {
    remove(account);
    CFMutableDictionaryRef q = query(account);
    const QByteArray s = secret.toUtf8();
    CFDataRef data = CFDataCreate(nullptr, reinterpret_cast<const UInt8*>(s.constData()), s.size());
    CFDictionarySetValue(q, kSecValueData, data);
    CFDictionarySetValue(q, kSecAttrAccessible, kSecAttrAccessibleAfterFirstUnlock);
    const OSStatus st = SecItemAdd(q, nullptr);
    CFRelease(data); CFRelease(q);
    return st == errSecSuccess;
}
QString load(const QString& account) {
    CFMutableDictionaryRef q = query(account);
    CFDictionarySetValue(q, kSecReturnData, kCFBooleanTrue);
    CFDictionarySetValue(q, kSecMatchLimit, kSecMatchLimitOne);
    CFTypeRef out = nullptr;
    const OSStatus st = SecItemCopyMatching(q, &out);
    CFRelease(q);
    if (st != errSecSuccess || !out) return {};
    CFDataRef d = static_cast<CFDataRef>(out);
    const QString r = QString::fromUtf8(reinterpret_cast<const char*>(CFDataGetBytePtr(d)), int(CFDataGetLength(d)));
    CFRelease(out);
    return r;
}
bool remove(const QString& account) {
    CFMutableDictionaryRef q = query(account);
    const OSStatus st = SecItemDelete(q);
    CFRelease(q);
    return st == errSecSuccess || st == errSecItemNotFound;
}
#elif defined(_WIN32)
static std::wstring target(const QString& account) { return QStringLiteral("%1/%2").arg(QString::fromLatin1(kService), account).toStdWString(); }
bool store(const QString& account, const QString& secret) {
    const std::wstring t = target(account);
    const QByteArray s = secret.toUtf8();
    CREDENTIALW c{};
    c.Type = CRED_TYPE_GENERIC;
    c.TargetName = const_cast<LPWSTR>(t.c_str());
    c.CredentialBlobSize = DWORD(s.size());
    c.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char*>(s.constData()));
    c.Persist = CRED_PERSIST_LOCAL_MACHINE;
    return CredWriteW(&c, 0) == TRUE;
}
QString load(const QString& account) {
    PCREDENTIALW c = nullptr;
    if (!CredReadW(target(account).c_str(), CRED_TYPE_GENERIC, 0, &c)) return {};
    const QString r = QString::fromUtf8(reinterpret_cast<const char*>(c->CredentialBlob), int(c->CredentialBlobSize));
    CredFree(c);
    return r;
}
bool remove(const QString& account) { return CredDeleteW(target(account).c_str(), CRED_TYPE_GENERIC, 0) == TRUE; }
#else
bool store(const QString& account, const QString& secret) { QSettings().setValue(QStringLiteral("ai/keys/") + account, secret); return true; }
QString load(const QString& account) { return QSettings().value(QStringLiteral("ai/keys/") + account).toString(); }
bool remove(const QString& account) { QSettings().remove(QStringLiteral("ai/keys/") + account); return true; }
#endif

} // namespace dcore::studio::secrets

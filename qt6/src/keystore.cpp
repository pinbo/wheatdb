#include "keystore.h"

#include "tablereader.h"

#ifdef Q_OS_MACOS
#include <Security/Security.h>
#else
#include <QHash>
#endif

using namespace Qt::StringLiterals;

#ifdef Q_OS_MACOS

namespace {

struct Query {
    CFMutableDictionaryRef items = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

    explicit Query(const QString &id)
    {
        CFDictionarySetValue(items, kSecClass, kSecClassGenericPassword);
        set(kSecAttrService, u"WheatDB AI"_s);
        set(kSecAttrAccount, id);
    }
    ~Query() { CFRelease(items); }
    Query(const Query &) = delete;
    Query &operator=(const Query &) = delete;

    void set(CFStringRef name, const QString &value)
    {
        CFStringRef text = value.toCFString();
        CFDictionarySetValue(items, name, text);
        CFRelease(text);
    }
};

void check(OSStatus status)
{
    if (status == errSecSuccess || status == errSecItemNotFound)
        return;
    CFStringRef text = SecCopyErrorMessageString(status, nullptr);
    const QString reason = text ? QString::fromCFString(text) : QString::number(status);
    if (text)
        CFRelease(text);
    throw Error(u"The keychain of macOS did not give or keep the API key: "_s + reason);
}

} // namespace

QString storedKey(const QString &id)
{
    Query query(id);
    CFDictionarySetValue(query.items, kSecReturnData, kCFBooleanTrue);
    CFTypeRef found = nullptr;
    check(SecItemCopyMatching(query.items, &found));
    if (!found)
        return {};
    const QString key = QString::fromUtf8(QByteArray::fromCFData(static_cast<CFDataRef>(found)));
    CFRelease(found);
    return key;
}

void storeKey(const QString &id, const QString &key)
{
    const Query old(id);
    check(SecItemDelete(old.items));
    if (key.isEmpty())
        return;
    Query query(id);
    query.set(kSecAttrLabel, u"WheatDB API key"_s);
    CFDataRef data = key.toUtf8().toCFData();
    CFDictionarySetValue(query.items, kSecValueData, data);
    CFRelease(data);
    check(SecItemAdd(query.items, nullptr));
}

#else

static QHash<QString, QString> &keys()
{
    static QHash<QString, QString> keys;
    return keys;
}

QString storedKey(const QString &id)
{
    return keys().value(id);
}

void storeKey(const QString &id, const QString &key)
{
    keys().insert(id, key);
}

#endif

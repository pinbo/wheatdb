#pragma once

#include <QString>

// Keeps API keys in the keychain of macOS or the Credential Manager of Windows. On other systems they are only kept until the program ends.
constexpr bool keysAreKept =
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    true;
#else
    false;
#endif
QString storedKey(const QString &id); // empty if there is none
void storeKey(const QString &id, const QString &key); // an empty key removes it

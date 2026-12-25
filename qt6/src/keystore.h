#pragma once

#include <QString>

// Keeps API keys in the keychain of macOS. On other systems they are only kept until the program ends.
constexpr bool keysAreKept =
#ifdef Q_OS_MACOS
    true;
#else
    false;
#endif
QString storedKey(const QString &id); // empty if there is none
void storeKey(const QString &id, const QString &key); // an empty key removes it

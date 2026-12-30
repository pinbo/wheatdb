#pragma once

#include <QJsonObject>
#include <QSettings>
#include <QStringList>

// Preferences, kept in a small text file next to the default database.
QSettings appSettings();

QStringList recentDatabases();
void rememberDatabase(const QString &path, bool generic = false); // also reopened at the next start

// The standard list in the order the user saved. Items that were added to the program later come after the
// one they follow in the standard list.
QStringList inSavedOrder(const QStringList &standard, const QStringList &saved);

// Named sets of choices, such as import templates and label designs.
QJsonObject savedChoices(const QString &group);
void saveChoices(const QString &group, const QJsonObject &choices);

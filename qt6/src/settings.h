#pragma once

#include <QJsonObject>
#include <QSettings>
#include <QStringList>

// Preferences, kept in a small text file next to the default database.
QSettings appSettings();

QStringList recentDatabases();
void rememberDatabase(const QString &path); // also reopened at the next start

// Named sets of choices, such as import templates and label designs.
QJsonObject savedChoices(const QString &group);
void saveChoices(const QString &group, const QJsonObject &choices);

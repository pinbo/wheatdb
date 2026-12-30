#pragma once

#include "lookup.h"

// Shared by the look-ups for breeding databases and those for generic ones.
namespace lookup {

constexpr qsizetype modelRows = 40; // of a table for the model

// The start of the table. Columns that are blank in these rows are left out.
QString markdown(const LookupTable &table, qsizetype most = modelRows);
QStringList strings(const QJsonValue &value); // also a single value where a list is expected
QString first(const QJsonValue &value);
bool same(const QString &a, const QString &b); // but for upper and lower case

LookupResult query(Database &db, const QJsonObject &arguments, const Database::KeepGoing &keepGoing, const RowSink &all);

QJsonObject parameter(const QString &type, const QString &description);
QJsonObject tool(const QString &name, const QString &description, const QJsonObject &parameters, const QStringList &required = {});

} // namespace lookup

QJsonArray tableTools();
QString tableOverview(Database &db);
LookupResult runTableLookup(Database &db, const QString &tool, const QJsonObject &arguments, const Database::KeepGoing &keepGoing,
                            const RowSink &all);

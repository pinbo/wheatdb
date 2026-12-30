#pragma once

#include "database.h"

#include <QJsonArray>

// What an AI model can look up in the database to answer a question. Nothing here changes data.

struct LookupTable {
    static constexpr qsizetype limit = 5000; // rows kept for the screen
    QString title;
    QStringList columns;
    Rows rows;
    qint64 total = 0; // may be more than are kept
};

struct LookupResult {
    QString title; // for the user, such as "Performance of UC-1"
    QString text;  // what the model gets, as Markdown with at most some dozen rows of a table
    QList<LookupTable> tables;
    bool hasSearch = false;
    Search search; // to repeat it in the Search tab
};

QJsonArray lookupTools(Database::Kind kind = Database::Kind::Breeding); // descriptions for the model
// What is in the database, for the start of a conversation.
QString lookupOverview(Database &db);
// Runs one of the tools. Throws an Error that also tells the model what to do better. With all, every row of
// the first table goes there as well, after the column names.
LookupResult runLookup(Database &db, const QString &tool, const QJsonObject &arguments, const Database::KeepGoing &keepGoing,
                       const RowSink &all = {});

// The column with names of lines, or -1.
int lineColumn(const QStringList &columns);
// The tables of a Markdown text, with the heading above each.
QList<LookupTable> markdownTables(const QString &text);

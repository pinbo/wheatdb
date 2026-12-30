#pragma once

#include "database.h"

// What a report is about. All numbers are calculated here, an AI only writes the text.
struct ReportScope {
    QList<qint64> trials;
    bool subsetOnly = false;
    qint64 orderBy = 0; // trait that ranks the lines, or 0 for the selection index
    int lines = 25;     // the best ones, checks are added
    bool pedigrees = false; // and favorable markers
};

// The results as text with tables (Markdown).
QString reportResults(Database &db, const ReportScope &scope);
// The same for a table of a generic database, with at most this many of the highest groups.
QString tableReport(Database &db, const DataChoice &choice, int most);

struct ReportKind {
    QString name, request;
};
const QList<ReportKind> &reportKinds(Database::Kind kind = Database::Kind::Breeding); // to start from
QString reportInstructions(Database::Kind kind = Database::Kind::Breeding); // for the AI, the same for all reports
QString reportRequest(const QString &request, const QString &results);

// Numbers in the text that are neither in the results nor in the request, even when rounded. Small whole
// numbers and years are not listed.
QStringList unknownNumbers(const QString &text, const QString &results, const QString &request);

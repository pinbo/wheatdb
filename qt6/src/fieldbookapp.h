#pragma once

#include "database.h"

// Files for the Field Book app (PhenoApps) on Android phones and tablets. Plots are found by scanning their
// barcode, and traits have the same codes as here, so that results can be read back without any matching.
struct FieldBookFiles {
    QString field, traits; // paths
};
// Never replaces a file.
FieldBookFiles writeFieldBookFiles(const TrialGrid &grid, const QString &trialCode, const QList<Trait> &traits, const QString &folder);

// Heading and other dates are scored as dates in the app, and kept as the day of the year.
bool isDayOfYear(const Trait &trait);

// An export of the app: one row for each value ("database" format), or for each plot ("table" format).
struct FieldBookResults {
    Table table; // plot_barcode, then trait codes
    QStringList traits;       // found, codes
    QStringList unknownTraits; // columns or names that are not traits here
    int repeated = 0; // plots with several values of a trait
    QStringList problems;     // values left out
};
enum class RepeatedValues { Mean, Latest };
bool isFieldBookExport(const Table &file); // in the database format
FieldBookResults readFieldBookResults(const Table &file, const QList<Trait> &traits, const QSet<QString> &barcodes,
                                      RepeatedValues repeated = RepeatedValues::Mean);

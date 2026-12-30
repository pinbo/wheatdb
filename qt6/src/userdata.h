#pragma once

#include "usertable.h"

// Data that the user chose from a table of a generic database, for charts, analyses, R and the assistant.

struct DataColumn {
    QString name;
    UserColumn::Type type = UserColumn::Text;
    qint64 values = 0; // cells that are not blank, in the chosen rows
    bool isNumber() const { return type == UserColumn::Number || type == UserColumn::Whole; }
};

// Shared by all tabs, so that it is chosen only once.
struct DataChoice {
    QString table;           // or a view made with SQL
    bool chosenRows = false; // only the rows chosen in the Tables tab
    QStringList values;      // columns with numbers
    QString group, second, block; // columns, may be empty
    bool blockWithin = false; // block numbers start again in each second group, such as reps in trials
};

struct UserData {
    QStringList columns;
    QList<qint64> ids; // numbers of the rows; 0 in a view
    Rows rows;
    int column(const QString &name) const { return int(columns.indexOf(name)); }
};

// Result of an analysis.
struct ResultTable {
    QString title;
    QStringList columns;
    Rows rows;
};

struct DataResult {
    QList<ResultTable> tables;
    QStringList notes;
};

// A group column may be empty. The other names must be columns of the data. Cells that are not numbers do not count.
DataResult summarizeData(const UserData &data, const QStringList &values, const QString &group, const QString &second);

// Analysis of variance: value = block + group + second + group x second. The sums of squares of each source are
// adjusted for the others (type II), so unequal numbers of rows are possible.
DataResult compareGroups(const UserData &data, const DataChoice &choice);

DataResult correlateData(const UserData &data, const QStringList &values);

// Least squares of the values on groupings, each with the number of its group per value. Exposed for tests.
struct FactorFit {
    double rss = 0;
    int rank = 0; // number of independent effects, with the mean
    QList<QList<double>> effects;
};
struct Factor {
    QList<int> level;
    int count = 0;
    QStringList names;
};
FactorFit fitFactors(const QList<double> &values, const QList<const Factor *> &factors);

// Letters for means sorted from high to low: groups with a letter in common differ by less than lsd.
QStringList meanLetters(const QList<double> &means, double lsd);

#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <functional>
#include <stdexcept>

// Receives the rows of a long list one at a time, so that they need not all be in memory.
using RowSink = std::function<void(const QList<QVariant> &)>;

// Any failure that should be shown to the user.
class Error : public std::runtime_error {
public:
    explicit Error(const QString &message) : std::runtime_error(message.toStdString()) {}
    QString message() const { return QString::fromUtf8(what()); }
};

// A sheet of a .csv, .xlsx or .xls file. The first filled row holds the column names.
// A missing value is an invalid QVariant; other cells hold QString, qint64, double or bool.
struct Table {
    QStringList columns;
    QList<QList<QVariant>> rows;
    QList<int> fileRows; // row number in the file, for error messages

    QVariant at(qsizetype row, const QString &column) const;
    void requireColumns(const QStringList &names) const;
};

QStringList sheetNames(const QString &path); // empty for .csv
// Reads the first sheet unless one is named. Column names are in the first filled row from headerRow on.
Table readTable(const QString &path, const QString &sheet = {}, int headerRow = 1);

// The row that looks most like column names, for files with a title above them.
int likelyHeaderRow(const QString &path, const QString &sheet = {});

// One line of a .csv file.
QString csvLine(QStringList cells);

// Text of a value. Whole numbers have no decimals.
QString cellText(const QVariant &value);

// Text of a number as Python prints it (62.0, 84.5), which keeps the tables familiar.
QString formatReal(double value);

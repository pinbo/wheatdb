#pragma once

#include <QDateTime>
#include <QHash>
#include <QStringList>
#include <QVariantList>

#include <deque>

// Splits an SQL script into statements, honouring quotes, comments and triggers.
QStringList splitSql(const QString &script);

// The command with its values in place of the question marks, so that it can be run as it is.
QString sqlWithValues(const QString &sql, const QVariantList &values);

// Without the indentation that all lines after the first have in common.
QString tidySql(const QString &sql);

bool isReadingSql(const QString &sql); // by its first word
bool changesRows(const QString &sql);  // unlike BEGIN or CREATE TABLE, for example

// Why a command must not be run by hand, or empty if it may.
QString refusedSql(const QString &sql);

// A command that was run. In a transaction, such as an import, the same command is often run for each row.
// These runs are kept together, with the values of the first.
struct SqlRecord {
    QDateTime when;
    QString sql;
    QVariantList values;
    QString error;
    qint64 times = 1;
    qint64 rows = -1; // read or changed, -1 if not known
    double ms = 0;
    bool byUser = false;
};

// The last commands, in memory only.
class SqlLog {
public:
    static constexpr size_t limit = 5000;

    // Returns a number for finish().
    qint64 add(const QString &sql, const QVariantList &values = {}, bool byUser = false);
    void finish(qint64 number, double ms, qint64 rows = -1, const QString &error = {});
    void setInTransaction(bool on);
    void clear();
    const std::deque<SqlRecord> &records() const { return m_records; }

private:
    std::deque<SqlRecord> m_records;
    qint64 m_first = 0;            // number of the first record
    QHash<QString, qint64> m_same; // numbers by command, in this transaction
    bool m_inTransaction = false;
};

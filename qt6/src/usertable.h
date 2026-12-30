#pragma once

#include "tablereader.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QVariant>

// The tables of a generic database, which the user defines. They are ordinary SQLite tables with the names the user
// gave, so that SQL commands can use them.
struct UserColumn {
    enum Type { Text, Number, Whole, Date };
    QString name;
    Type type = Text;
    bool required = false;
    bool key = false;    // together with the other key columns it is different in every row
    QString before = {}; // when the columns of a table are changed: the name until now, empty for a new column

    static QStringList typeNames(); // in the order of Type
};

struct UserTable {
    QString name;
    QList<UserColumn> columns;
    bool changeable = true; // false if SQL commands made something that the program would lose

    int column(const QString &name) const; // -1 if there is none. Upper and lower case are the same
    QStringList keyColumns() const;
    void check() const;       // throws an Error if it cannot be made
    QString createSql() const;
    QString keySql() const;   // empty without key columns
};

QString quotedName(QString name); // for SQL

// A cell as the value of a column. Invalid if it is blank. If it does not fit, problem says why.
QVariant valueFor(UserColumn::Type type, const QVariant &cell, QString *problem);

// The type that fits the values of a column. A few that do not fit are rather mistakes.
UserColumn::Type likelyType(const Table &table, qsizetype column);

// A name that can be used for a new column, and is not in the list.
QString freeColumnName(const QString &wanted, const QStringList &taken);

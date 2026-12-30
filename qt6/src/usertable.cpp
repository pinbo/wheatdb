#include "usertable.h"

#include "rowreader.h"
#include "trialimport.h"

#include <QRegularExpression>

#include <cmath>

using namespace Qt::StringLiterals;

namespace {

const QStringList sqlTypes{u"TEXT"_s, u"REAL"_s, u"INTEGER"_s, u"DATE"_s};

// These names have a meaning in SQLite.
bool reservedColumn(const QString &name)
{
    static const QStringList names{u"row_id"_s, u"rowid"_s, u"oid"_s, u"_rowid_"_s};
    return names.contains(name, Qt::CaseInsensitive);
}

void checkName(const QString &name, const QString &what)
{
    if (name.trimmed().isEmpty())
        throw Error(what + u" needs a name."_s);
    if (name != name.trimmed())
        throw Error(u"The name \""_s + name + u"\" begins or ends with a space."_s);
    for (const QChar c : name) {
        if (c.category() == QChar::Other_Control)
            throw Error(u"The name \""_s + name.simplified() + u"\" must be on one line."_s);
    }
}

} // namespace

QStringList UserColumn::typeNames()
{
    return {u"Text"_s, u"Number"_s, u"Whole number"_s, u"Date"_s};
}

QString quotedName(QString name)
{
    return u'"' + name.replace(u'"', u"\"\""_s) + u'"';
}

int UserTable::column(const QString &wanted) const
{
    for (int i = 0; i < columns.size(); ++i) {
        if (columns[i].name.compare(wanted, Qt::CaseInsensitive) == 0)
            return i;
    }
    return -1;
}

QStringList UserTable::keyColumns() const
{
    QStringList names;
    for (const UserColumn &c : columns) {
        if (c.key)
            names << c.name;
    }
    return names;
}

void UserTable::check() const
{
    checkName(name, u"The table"_s);
    static const QStringList own{u"change_log"_s, u"import_undo"_s, u"wheatdb_info"_s, u"wheatdb_pictures"_s, u"wheatdb_chosen"_s};
    if (own.contains(name, Qt::CaseInsensitive) || name.startsWith("sqlite_"_L1, Qt::CaseInsensitive))
        throw Error(u"The name \""_s + name + u"\" is used by the program. Choose another."_s);
    if (columns.isEmpty())
        throw Error(u"The table needs at least one column."_s);
    for (int i = 0; i < columns.size(); ++i) {
        checkName(columns[i].name, u"Column %1"_s.arg(i + 1));
        if (reservedColumn(columns[i].name))
            throw Error(u"A column cannot be named \""_s + columns[i].name + u"\". Choose another name."_s);
        if (column(columns[i].name) != i)
            throw Error(u"Two columns are named \""_s + columns[i].name + u"\"."_s);
    }
}

QString UserTable::createSql() const
{
    QStringList parts{u"row_id INTEGER PRIMARY KEY"_s};
    for (const UserColumn &c : columns)
        parts << quotedName(c.name) + u' ' + sqlTypes[c.type] + (c.required || c.key ? u" NOT NULL"_s : QString());
    return u"CREATE TABLE "_s + quotedName(name) + u" ("_s + parts.join(u", "_s) + u')';
}

QString UserTable::keySql() const
{
    QStringList keys;
    for (const QString &k : keyColumns())
        keys << quotedName(k);
    if (keys.isEmpty())
        return {};
    return u"CREATE UNIQUE INDEX "_s + quotedName(u"key of "_s + name) + u" ON "_s + quotedName(name) + u" ("_s + keys.join(u", "_s) + u')';
}

QVariant valueFor(UserColumn::Type type, const QVariant &cell, QString *problem)
{
    const QString text = cellText(cell).trimmed();
    if (type == UserColumn::Text && cell.typeId() == QMetaType::Double && cell.toDouble() == std::floor(cell.toDouble())
        && std::abs(cell.toDouble()) < 9e15)
        return QString::number(qint64(cell.toDouble()));
    if (type == UserColumn::Text)
        return text.isEmpty() ? QVariant() : QVariant(text);
    if (isNoValue(text))
        return {};
    if (type == UserColumn::Date) {
        const QDate date = readDate(text);
        static const QRegularExpression midnight(u"^0{1,2}:00(:00(\\.0+)?)?$"_s);
        const QString time = text.section(u' ', 1).trimmed();
        if (!date.isValid())
            *problem = u"is not a date: \""_s + text + u'"';
        else if (!time.isEmpty() && !midnight.match(time).hasMatch())
            *problem = u"has a time, which only a text column can keep: \""_s + text + u'"';
        else
            return date.toString(Qt::ISODate);
        return {};
    }
    bool ok = false;
    if (type == UserColumn::Whole) {
        if (const qint64 whole = text.toLongLong(&ok); ok)
            return whole;
    }
    const double number = cell.typeId() == QMetaType::QString ? text.toDouble(&ok) : cell.toDouble(&ok);
    if (!ok || !std::isfinite(number)) {
        *problem = u"is not a number: \""_s + text + u'"';
        return {};
    }
    if (type == UserColumn::Number)
        return number;
    if (number != std::floor(number) || std::abs(number) > 9e15) {
        *problem = u"is not a whole number: \""_s + text + u'"';
        return {};
    }
    return qint64(number);
}

UserColumn::Type likelyType(const Table &table, qsizetype column)
{
    static const QRegularExpression leadingZero(u"^[+-]?0\\d"_s); // a code such as 007
    qsizetype values = 0, numbers = 0, whole = 0, dates = 0;
    for (const QList<QVariant> &row : table.rows) {
        const QString text = cellText(row[column]).trimmed();
        if (isNoValue(text))
            continue;
        ++values;
        QString problem;
        if (valueFor(UserColumn::Number, row[column], &problem).isValid()) {
            if (row[column].typeId() == QMetaType::QString && leadingZero.match(text).hasMatch())
                return UserColumn::Text;
            ++numbers;
            whole += valueFor(UserColumn::Whole, row[column], &problem).isValid();
        } else {
            problem.clear();
            dates += valueFor(UserColumn::Date, row[column], &problem).isValid();
        }
    }
    if (values == 0)
        return UserColumn::Text;
    if (numbers * 10 >= values * 9)
        return whole == numbers ? UserColumn::Whole : UserColumn::Number;
    return dates * 10 >= values * 9 ? UserColumn::Date : UserColumn::Text;
}

QString freeColumnName(const QString &wanted, const QStringList &taken)
{
    const QString base = wanted.simplified().isEmpty() ? u"Column"_s : wanted.simplified();
    QString name = base;
    for (int i = 2; reservedColumn(name) || taken.contains(name, Qt::CaseInsensitive); ++i)
        name = base + u" (%1)"_s.arg(i);
    return name;
}

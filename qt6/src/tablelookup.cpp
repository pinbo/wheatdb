// What an AI model can look up in a generic database, and the results for reports about its tables.
#include "lookupparts.h"

#include "report.h"
#include "sql.h"

#include <QDate>

#include <algorithm>

using namespace Qt::StringLiterals;
using namespace lookup;

namespace {

QString nameOfTable(Database &db, const QString &name)
{
    const QStringList tables = db.dataSources();
    for (const QString &t : tables) {
        if (same(t, name))
            return t;
    }
    if (name.isEmpty() && tables.size() == 1)
        return tables[0];
    throw Error(u"There is no table \""_s + name + u"\". The tables are: "_s + tables.join(u", "_s) + u'.');
}

QString nameOfColumn(const QList<DataColumn> &columns, const QString &name)
{
    if (name.isEmpty())
        return {};
    QStringList near, all;
    for (const DataColumn &c : columns) {
        if (same(c.name, name))
            return c.name;
        if (c.name.contains(name, Qt::CaseInsensitive))
            near << c.name;
        all << c.name;
    }
    if (near.isEmpty())
        near = all;
    throw Error(u"There is no column \""_s + name + u"\". Use one of: "_s + near.first(std::min<qsizetype>(40, near.size())).join(u", "_s)
                + (near.size() > 40 ? u" ... Use table_columns to see more."_s : u"."_s));
}

struct Chosen {
    DataChoice choice;
    UserData data;
};

// The columns for an analysis, of the rows that meet the condition.
Chosen load(Database &db, const QJsonObject &a, const Database::KeepGoing &keepGoing)
{
    Chosen c;
    c.choice.table = nameOfTable(db, first(a["table"_L1]));
    const QList<DataColumn> columns = db.dataColumns(c.choice.table, false);
    for (const QString &name : strings(a["columns"_L1])) {
        const QString found = nameOfColumn(columns, name);
        const auto column = std::find_if(columns.cbegin(), columns.cend(), [&](const DataColumn &x) { return x.name == found; });
        if (!column->isNumber())
            throw Error(u"The column \""_s + found + u"\" has no numbers. Use query to count or list its values."_s);
        if (!c.choice.values.contains(found))
            c.choice.values << found;
    }
    if (c.choice.values.isEmpty())
        throw Error(u"Name one or more columns with numbers in columns."_s);
    c.choice.group = nameOfColumn(columns, first(a["group"_L1]));
    c.choice.second = nameOfColumn(columns, first(a["second"_L1]));
    c.choice.block = nameOfColumn(columns, first(a["block"_L1]));
    c.choice.blockWithin = a["block_within_second"_L1].toBool() || same(first(a["block_within_second"_L1]), u"true"_s);

    c.data.columns = c.choice.values;
    for (const QString &name : {c.choice.group, c.choice.second, c.choice.block}) {
        if (!name.isEmpty() && !c.data.columns.contains(name))
            c.data.columns << name;
    }
    QStringList quoted;
    for (const QString &name : std::as_const(c.data.columns))
        quoted << quotedName(name);
    QString sql = u"SELECT "_s + quoted.join(u", "_s) + u" FROM main."_s + quotedName(c.choice.table);
    const QString where = first(a["where"_L1]);
    if (!where.isEmpty())
        sql += u" WHERE ("_s + where + u"\n)"_s;
    if (splitSql(sql).size() != 1 || !isReadingSql(sql))
        throw Error(u"The condition in where cannot be used. Give one such as \"Year\" = 2023 AND \"Site\" = 'Davis'."_s);
    db.readManually(sql, keepGoing, [&](const QVariantList &row) { c.data.rows << row; });
    if (c.data.rows.isEmpty())
        throw Error(u"No row meets the condition. Look at the values with query first."_s);
    return c;
}

LookupTable asLookup(const ResultTable &t)
{
    LookupTable table{t.title, t.columns, t.rows.first(std::min(LookupTable::limit, t.rows.size())), t.rows.size()};
    return table;
}

LookupResult asLookup(const QString &title, const DataResult &result, const RowSink &all)
{
    LookupResult r{title, {}, {}};
    for (const ResultTable &t : result.tables) {
        r.tables << asLookup(t);
        r.text += u"### "_s + t.title + u"\n\n"_s + markdown(r.tables.last(), result.tables.size() > 1 ? 30 : modelRows);
    }
    for (const QString &note : result.notes)
        r.text += u"- "_s + note + u'\n';
    if (all) {
        const ResultTable &t = result.tables[0];
        all(QVariantList(t.columns.cbegin(), t.columns.cend()));
        std::for_each(t.rows.cbegin(), t.rows.cend(), all);
    }
    return r;
}

QString about(const DataChoice &c)
{
    QString text = c.values.size() > 3 ? u"%1 columns"_s.arg(c.values.size()) : c.values.join(u", "_s);
    if (!c.group.isEmpty())
        text += u" by "_s + c.group;
    if (!c.second.isEmpty())
        text += u" and "_s + c.second;
    return text;
}

LookupResult tableColumns(Database &db, const QJsonObject &a, const Database::KeepGoing &keepGoing, const RowSink &all)
{
    const QString table = nameOfTable(db, first(a["table"_L1])), text = first(a["text"_L1]);
    ResultTable t{u"Columns of "_s + table, {u"Column"_s, u"Type"_s, u"Values"_s, u"Different values"_s, u"Lowest or first"_s, u"Highest or last"_s}, {}};
    QList<DataColumn> columns = db.dataColumns(table, false);
    columns.removeIf([&](const DataColumn &c) { return !c.name.contains(text, Qt::CaseInsensitive); });
    if (columns.isEmpty())
        throw Error(u"No column of this table has \""_s + text + u"\" in its name."_s);
    // Looking at each value takes time, so only a manageable list gets the details.
    const bool detailed = columns.size() <= 60;
    for (const DataColumn &c : std::as_const(columns)) {
        QVariantList row{c.name, UserColumn::typeNames()[c.type], c.values, {}, {}, {}};
        if (detailed) {
            const QString name = quotedName(c.name);
            db.readManually(u"SELECT COUNT(DISTINCT "_s + name + u"), MIN("_s + name + u"), MAX("_s + name + u") FROM main."_s + quotedName(table), keepGoing,
                            [&](const QVariantList &found) { std::copy(found.cbegin(), found.cend(), row.begin() + 3); });
        }
        t.rows << row;
    }
    return asLookup(t.title, {{t}, {}}, all);
}

} // namespace

QJsonArray tableTools()
{
    const QJsonObject table = parameter(u"string"_s, u"Name of the table"_s);
    const QJsonObject columns = parameter(u"list"_s, u"Columns with numbers"_s);
    const QJsonObject where = parameter(u"string"_s, u"SQLite condition for the rows, with column names in double quotes, such as \"Year\" = 2023 AND \"Site\" IN "
                                                     u"('Davis', 'Yolo'). Leave out for all rows."_s);
    return {
        tool(u"table_columns"_s, u"Columns of a table with their type, number of values, and lowest and highest value. Use it to find the right names."_s,
             {{u"table"_s, table}, {u"text"_s, parameter(u"string"_s, u"Part of the column name. Leave out for all."_s)}}, {u"table"_s}),
        tool(u"summarize"_s, u"Number of values, mean, SD, CV, median, quartiles, lowest and highest of columns, for all rows or for each group."_s,
             {{u"table"_s, table}, {u"columns"_s, columns}, {u"group"_s, parameter(u"string"_s, u"Column with groups"_s)},
              {u"second"_s, parameter(u"string"_s, u"Second column with groups"_s)}, {u"where"_s, where}}, {u"table"_s, u"columns"_s}),
        tool(u"compare_groups"_s, u"Analysis of variance: do groups differ? Gives F tests, means adjusted for blocks, letters and LSD. Use it to rank or compare "
                                  u"groups such as varieties or treatments."_s,
             {{u"table"_s, table}, {u"columns"_s, columns}, {u"group"_s, parameter(u"string"_s, u"Column whose groups are compared"_s)},
              {u"second"_s, parameter(u"string"_s, u"Second factor, such as site or year. The interaction is tested as well."_s)},
              {u"block"_s, parameter(u"string"_s, u"Column with reps or blocks of the experiment"_s)},
              {u"block_within_second"_s, parameter(u"boolean"_s, u"True if block numbers start again in each group of second, such as reps in sites"_s)},
              {u"where"_s, where}}, {u"table"_s, u"columns"_s, u"group"_s}),
        tool(u"correlate"_s, u"Correlations between all pairs of columns."_s,
             {{u"table"_s, table}, {u"columns"_s, columns}, {u"where"_s, where}}, {u"table"_s, u"columns"_s}),
        tool(u"query"_s, u"Runs one SQLite SELECT on the tables, to find, list, count, join or extract rows. The user gets a table with all rows to save. "
                         u"Put names of tables and columns in double quotes. Dates are texts such as 2023-05-31."_s,
             {{u"sql"_s, parameter(u"string"_s, u"One SELECT command"_s)}, {u"title"_s, parameter(u"string"_s, u"What the result shows, in a few words"_s)}},
             {u"sql"_s})};
}

QString tableOverview(Database &db)
{
    QString text = u"Today is "_s + QDate::currentDate().toString(Qt::ISODate) + u". "_s;
    const QStringList tables = db.dataSources();
    if (tables.isEmpty())
        return text + u"This database has no tables yet.\n"_s;
    text += u"The user made these tables. Names are exact.\n"_s;
    for (const QString &table : tables) {
        if (text.size() > 12000) {
            text += u"More tables: "_s + tables.mid(tables.indexOf(table)).join(u", "_s).left(2000) + u'\n';
            break;
        }
        QStringList names;
        qsizetype count = 0;
        for (const DataColumn &c : db.dataColumns(table, false)) {
            if (c.values == 0)
                continue;
            if (++count <= 60)
                names << u'"' + c.name + u"\" ("_s + UserColumn::typeNames()[c.type].toLower() + u')';
        }
        text += u"- Table \""_s + table + u"\", "_s + QString::number(db.dataRowCount(table, false)) + u" rows. Columns: "_s + names.join(u", "_s)
            + (count > names.size() ? u" and %1 more, see table_columns"_s.arg(count - names.size()) : QString()) + u".\n"_s;
    }
    return text;
}

LookupResult runTableLookup(Database &db, const QString &tool, const QJsonObject &a, const Database::KeepGoing &keepGoing, const RowSink &all)
{
    if (tool == "query"_L1)
        return query(db, a, keepGoing, all);
    if (tool == "table_columns"_L1)
        return tableColumns(db, a, keepGoing, all);
    if (tool != "summarize"_L1 && tool != "compare_groups"_L1 && tool != "correlate"_L1)
        throw Error(u"There is no tool \""_s + tool + u"\"."_s);
    const Chosen c = load(db, a, keepGoing);
    if (tool == "summarize"_L1)
        return asLookup(u"Summary of "_s + about(c.choice), summarizeData(c.data, c.choice.values, c.choice.group, c.choice.second), all);
    if (tool == "correlate"_L1)
        return asLookup(u"Correlations of "_s + about(c.choice), correlateData(c.data, c.choice.values), all);
    return asLookup(u"Comparison of "_s + about(c.choice), compareGroups(c.data, c.choice), all);
}

QString tableReport(Database &db, const DataChoice &choice, int most)
{
    if (choice.table.isEmpty())
        throw Error(u"There are no tables yet."_s);
    if (choice.values.isEmpty())
        throw Error(u"Check one or more columns with numbers on the left."_s);
    if (choice.values.size() > 30)
        throw Error(u"Check at most 30 columns for a report."_s);
    QStringList columns = choice.values;
    for (const QString &c : {choice.group, choice.second, choice.block}) {
        if (!c.isEmpty())
            columns << c;
    }
    const UserData data = db.userData(choice, columns);
    QString text = u"### Data\n\n- Table: "_s + choice.table + (choice.chosenRows ? u", a part of its rows"_s : QString()) + u"\n- Rows: "_s
        + QString::number(data.rows.size()) + u"\n- Columns: "_s + choice.values.join(u", "_s) + u'\n';
    if (!choice.group.isEmpty())
        text += u"- Groups compared: "_s + choice.group + (choice.second.isEmpty() ? QString() : u" and "_s + choice.second) + u'\n';
    if (!choice.block.isEmpty())
        text += u"- Blocks: "_s + choice.block + u'\n';
    text += u'\n';
    const auto add = [&](const DataResult &result) {
        for (const ResultTable &t : result.tables) {
            LookupTable table = asLookup(t);
            if (t.title.startsWith("Means of "_L1) && t.rows.size() > most) {
                // The highest and the lowest of the first column of measurements
                const qsizetype by = t.columns.indexOf(choice.values.size() == 1 ? u"Mean of "_s + choice.values[0] : choice.values[0]);
                Rows sorted = t.rows;
                if (by >= 0) {
                    std::stable_sort(sorted.begin(), sorted.end(), [by](const QVariantList &x, const QVariantList &y) {
                        return !y[by].isValid() ? x[by].isValid() : x[by].isValid() && x[by].toDouble() > y[by].toDouble();
                    });
                }
                const qsizetype low = std::min<qsizetype>(5, t.rows.size() - most);
                table.rows = sorted.first(most) + sorted.last(low);
                table.total = table.rows.size();
                text += u"### "_s + t.title + u"\n\nThe %1 highest and %2 lowest of %3, ordered by "_s.arg(most).arg(low).arg(t.rows.size())
                    + choice.values[0] + u".\n\n"_s;
            } else {
                text += u"### "_s + t.title + u"\n\n"_s;
            }
            text += markdown(table, 250);
        }
        for (const QString &note : result.notes)
            text += u"- "_s + note + u'\n';
        text += u'\n';
    };
    add(summarizeData(data, choice.values, {}, {}));
    if (!choice.group.isEmpty())
        add(compareGroups(data, choice));
    if (choice.values.size() >= 2 && choice.values.size() <= 12)
        add(correlateData(data, choice.values));
    return text;
}

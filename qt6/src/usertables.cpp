// The tables of a generic database.
#include "database.h"

#include <QSet>

#include <algorithm>
#include <limits>

using namespace Qt::StringLiterals;

namespace {

const QChar keySeparator(0x1f);

// The type of a column, also of one made with an SQL command.
UserColumn::Type typeOf(const QString &declared)
{
    const QString type = declared.toUpper();
    if (type.contains("INT"_L1))
        return UserColumn::Whole;
    if (type == "DATE"_L1)
        return UserColumn::Date;
    if (!type.isEmpty() && !type.contains("CHAR"_L1) && !type.contains("CLOB"_L1) && !type.contains("TEXT"_L1) && !type.contains("BLOB"_L1)
        && !type.contains("DATE"_L1) && !type.contains("TIME"_L1))
        return UserColumn::Number;
    return UserColumn::Text;
}

QString shownValue(const QVariant &v)
{
    return v.isValid() ? cellText(v).left(200) : u"(blank)"_s;
}

// Constraint errors in plain words.
[[noreturn]] void explain(const Error &e, const UserTable &table)
{
    if (e.message().contains("UNIQUE constraint"_L1) && !table.keyColumns().isEmpty())
        throw Error(u"Another row has the same "_s + table.keyColumns().join(u" and "_s) + u'.');
    if (e.message().contains("NOT NULL constraint"_L1))
        throw Error(e.message().section(u'.', -1) + u" must be filled."_s);
    throw e;
}

QString quotedText(QString text)
{
    return u'\'' + text.replace(u'\'', u"''"_s) + u'\'';
}

QString nameOfRow(const UserTable &table, const QVariantList &values)
{
    QStringList parts;
    for (int i = 0; i < table.columns.size(); ++i) {
        if (table.columns[i].key)
            parts << cellText(values[i]);
    }
    for (int i = 0; i < table.columns.size() && parts.isEmpty(); ++i) {
        if (values[i].isValid())
            parts << cellText(values[i]);
    }
    return table.name + (parts.isEmpty() ? QString() : u": "_s + parts.join(u", "_s).left(200));
}

} // namespace

void Database::makeGenericSchema()
{
    transaction([&] {
        run(u"CREATE TABLE wheatdb_info (name TEXT PRIMARY KEY, value TEXT)"_s);
        run(u"INSERT INTO wheatdb_info VALUES ('kind', 'generic')"_s);
        run(u"CREATE TABLE change_log (change_id INTEGER PRIMARY KEY, changed_at TEXT NOT NULL, action TEXT NOT NULL, "
            u"item TEXT NOT NULL, details TEXT)"_s);
        run(u"PRAGMA user_version = 1"_s);
    });
}

QStringList Database::userTables()
{
    QStringList names;
    for (const QVariantList &t : select(u"SELECT name FROM pragma_table_list WHERE schema = 'main' AND type = 'table' AND wr = 0 "
                                        u"AND name NOT LIKE 'sqlite\\_%' ESCAPE '\\' "
                                        u"AND name NOT IN ('change_log', 'import_undo', 'wheatdb_info', 'wheatdb_pictures') ORDER BY name COLLATE NOCASE"_s))
        names << t[0].toString();
    return names;
}

qint64 Database::userRowCount(const QString &table)
{
    return scalar(u"SELECT COUNT(*) FROM main."_s + quotedName(table)).toLongLong();
}

UserTable Database::userTable(const QString &name)
{
    UserTable table;
    const Rows found = select(u"SELECT name, sql FROM main.sqlite_master WHERE type = 'table' AND name = ? COLLATE NOCASE"_s, {name});
    if (found.isEmpty())
        throw Error(u"There is no table \""_s + name + u"\"."_s);
    table.name = found[0][0].toString();
    for (const QVariantList &c : select(u"SELECT name, type, \"notnull\", pk FROM pragma_table_info(?)"_s, {table.name})) {
        const QString type = c[1].toString();
        if (c[0].toString() == "row_id"_L1 && c[3].toInt() == 1)
            continue;
        UserColumn column;
        column.name = column.before = c[0].toString();
        column.required = c[2].toBool();
        column.type = typeOf(type);
        table.columns << column;
    }
    for (const QVariantList &k : select(u"SELECT name FROM pragma_index_info(?)"_s, {u"key of "_s + table.name})) {
        if (const int i = table.column(k[0].toString()); i >= 0)
            table.columns[i].key = true;
    }
    // Views, triggers and links made with SQL commands would be lost or broken.
    const bool others = scalar(u"SELECT COUNT(*) FROM main.sqlite_master WHERE sql IS NOT NULL AND instr(lower(sql), lower(?)) > 0 "
                               u"AND name <> ? AND name <> ? AND name NOT IN ('change_log', 'import_undo', 'wheatdb_info', 'wheatdb_pictures') "
                               u"AND (type IN ('view', 'trigger') OR tbl_name = ? OR instr(upper(sql), 'REFERENCES') > 0)"_s,
                               {table.name, table.name, u"key of "_s + table.name, table.name}).toInt() > 0;
    // Required and key columns look the same in the command, so this is exact.
    table.changeable = !others && found[0][1].toString() == table.createSql();
    return table;
}

void Database::forgetImport(const QString &table)
{
    if (!scalar(u"SELECT 1 FROM main.sqlite_master WHERE type = 'table' AND name = 'import_undo'"_s).isValid())
        return;
    if (table.isEmpty() || scalar(u"SELECT 1 FROM import_undo WHERE tbl = ? COLLATE NOCASE LIMIT 1"_s, {table}).isValid())
        run(u"DELETE FROM import_undo"_s);
}

void Database::createUserTable(const UserTable &table)
{
    table.check();
    if (scalar(u"SELECT 1 FROM main.sqlite_master WHERE name = ? COLLATE NOCASE"_s, {table.name}).isValid())
        throw Error(u"There is already a table \""_s + table.name + u"\"."_s);
    transaction([&] {
        run(table.createSql());
        if (const QString key = table.keySql(); !key.isEmpty())
            run(key);
        log(u"New table"_s, table.name, u"%1 columns"_s.arg(table.columns.size()));
    });
}

void Database::changeUserTable(const QString &name, const UserTable &table)
{
    table.check();
    const UserTable old = userTable(name);
    if (!old.changeable)
        throw Error(u"The table \""_s + old.name + u"\" was made or is used by SQL commands. Change it in the SQL tab."_s);
    if (table.name.compare(old.name, Qt::CaseInsensitive) != 0
        && scalar(u"SELECT 1 FROM main.sqlite_master WHERE name = ? COLLATE NOCASE"_s, {table.name}).isValid())
        throw Error(u"There is already a table \""_s + table.name + u"\"."_s);

    QStringList changes;
    if (table.name != old.name)
        changes << u"name: "_s + old.name + u" → "_s + table.name;
    QList<int> source; // of each new column, in the old table
    QSet<int> kept;
    for (const UserColumn &c : table.columns) {
        const int from = c.before.isEmpty() ? -1 : old.column(c.before);
        source << from;
        if (from < 0) {
            changes << u"added "_s + c.name;
            continue;
        }
        kept.insert(from);
        if (c.name != old.columns[from].name)
            changes << old.columns[from].name + u" → "_s + c.name;
        if (c.type != old.columns[from].type)
            changes << c.name + u" is now "_s + UserColumn::typeNames()[c.type].toLower();
    }
    for (int i = 0; i < old.columns.size(); ++i) {
        if (!kept.contains(i))
            changes << u"removed "_s + old.columns[i].name;
    }
    if (table.createSql() == old.createSql() && table.keySql() == old.keySql())
        return;
    if (changes.isEmpty())
        changes << u"order or rules of the columns"_s;

    // Made anew with all rows, because SQLite can only change parts of a table.
    UserTable made = table;
    made.name = u"wheatdb new "_s + table.name;
    transaction([&] {
        forgetImport(old.name); // its record has the old names
        run(made.createSql());
        QStringList marks{u"?"_s};
        marks.resize(table.columns.size() + 1, u"?"_s);
        const QString insert = u"INSERT INTO "_s + quotedName(made.name) + u" VALUES ("_s + marks.join(u", "_s) + u')';
        QList<ImportProblem> problems;
        const auto copy = [&](const QVariantList &row) {
            QVariantList values{row[0]};
            for (int i = 0; i < table.columns.size(); ++i) {
                const UserColumn &c = table.columns[i];
                QVariant value = source[i] < 0 ? QVariant() : row[source[i] + 1];
                QString problem;
                if (source[i] >= 0 && c.type != old.columns[source[i]].type)
                    value = valueFor(c.type, value, &problem);
                if (problem.isEmpty() && !value.isValid() && (c.required || c.key))
                    problem = u"is empty, but must be filled"_s;
                if (!problem.isEmpty() && problems.size() < 1000)
                    problems << ImportProblem{0, {}, c.name, problem};
                values << value;
            }
            if (problems.isEmpty())
                run(insert, values);
        };
        // In parts, because no other command may run while a list is read.
        qint64 last = std::numeric_limits<qint64>::min();
        while (true) {
            const Rows rows = select(u"SELECT * FROM "_s + quotedName(old.name) + u" WHERE row_id > ? ORDER BY row_id LIMIT 5000"_s, {last});
            if (rows.isEmpty())
                break;
            std::for_each(rows.cbegin(), rows.cend(), copy);
            last = rows.last()[0].toLongLong();
        }
        if (!problems.isEmpty()) {
            QStringList lines;
            for (const ImportProblem &p : std::as_const(problems)) {
                if (const QString line = p.text(); !lines.contains(line) && lines.size() < 10)
                    lines << line;
            }
            throw Error(u"The table was not changed, because some of its values do not fit:\n"_s + lines.join(u'\n'));
        }
        run(u"DROP TABLE "_s + quotedName(old.name));
        run(u"ALTER TABLE "_s + quotedName(made.name) + u" RENAME TO "_s + quotedName(table.name));
        if (const QString key = table.keySql(); !key.isEmpty()) {
            try {
                run(key);
            } catch (const Error &e) {
                if (!e.message().contains("UNIQUE"_L1))
                    throw;
                throw Error(u"The table was not changed, because several rows have the same "_s + table.keyColumns().join(u" and "_s) + u'.');
            }
        }
        if (table.name != old.name && hasPictureTable())
            run(u"UPDATE wheatdb_pictures SET table_name = ? WHERE table_name = ? COLLATE NOCASE"_s, {table.name, old.name});
        log(u"Change table"_s, table.name, changes.join(u"; "_s));
    });
    for (QString *used : {&m_chosenTable, &m_choice.table}) {
        if (used->compare(old.name, Qt::CaseInsensitive) == 0)
            *used = table.name;
    }
}

void Database::deleteUserTable(const QString &name)
{
    const qint64 rows = userRowCount(name);
    QStringList files;
    transaction([&] {
        forgetImport(name);
        if (hasPictureTable())
            files = takePictures(u"table_name = ? COLLATE NOCASE"_s, name);
        run(u"DROP TABLE main."_s + quotedName(name));
        log(u"Delete table"_s, name, u"%1 rows"_s.arg(rows));
    });
    putAway(files);
    if (m_chosenTable.compare(name, Qt::CaseInsensitive) == 0)
        chooseRows({}, {});
}

void Database::userRows(const UserTable &table, const RowSink &sink)
{
    QStringList columns{u"rowid"_s};
    for (const UserColumn &c : table.columns)
        columns << quotedName(c.name);
    each(u"SELECT "_s + columns.join(u", "_s) + u" FROM main."_s + quotedName(table.name) + u" ORDER BY rowid"_s, {}, sink);
}

QVariantList Database::userRow(const UserTable &table, qint64 id)
{
    QStringList columns;
    for (const UserColumn &c : table.columns)
        columns << quotedName(c.name);
    const Rows rows = select(u"SELECT "_s + columns.join(u", "_s) + u" FROM main."_s + quotedName(table.name) + u" WHERE rowid = ?"_s, {id});
    if (rows.isEmpty())
        throw Error(u"This row no longer exists."_s);
    return rows[0];
}

qint64 Database::saveUserRow(const UserTable &table, qint64 id, const QVariantList &values)
{
    QVariantList typed;
    for (int i = 0; i < table.columns.size(); ++i) {
        const UserColumn &c = table.columns[i];
        QString problem;
        const QVariant value = valueFor(c.type, values.value(i), &problem);
        if (problem.isEmpty() && !value.isValid() && (c.required || c.key))
            problem = u"must be filled."_s;
        if (!problem.isEmpty())
            throw Error(c.name + u' ' + problem);
        typed << value;
    }
    try {
        transaction([&] {
            QStringList columns, details;
            QVariantList changed;
            const QVariantList old = id ? userRow(table, id) : QVariantList();
            for (int i = 0; i < table.columns.size(); ++i) {
                if (id ? cellText(old[i]) == cellText(typed[i]) : !typed[i].isValid())
                    continue;
                columns << quotedName(table.columns[i].name);
                changed << typed[i];
                if (id)
                    details << table.columns[i].name + u": "_s + shownValue(old[i]) + u" → "_s + shownValue(typed[i]);
            }
            if (columns.isEmpty()) {
                if (!id)
                    throw Error(u"Fill at least one column."_s);
                return;
            }
            const QString target = u"main."_s + quotedName(table.name);
            if (id) {
                run(u"UPDATE "_s + target + u" SET "_s + columns.join(u" = ?, "_s) + u" = ? WHERE rowid = ?"_s, changed + QVariantList{id});
                log(u"Edit"_s, nameOfRow(table, typed), details.join(u"; "_s));
            } else {
                const QStringList marks(columns.size(), u"?"_s);
                id = run(u"INSERT INTO "_s + target + u" ("_s + columns.join(u", "_s) + u") VALUES ("_s + marks.join(u", "_s) + u')', changed)
                         .lastInsertId().toLongLong();
                log(u"Add"_s, nameOfRow(table, typed));
            }
        });
    } catch (const Error &e) {
        explain(e, table);
    }
    return id;
}

void Database::deleteUserRows(const UserTable &table, const QList<qint64> &ids)
{
    QStringList files;
    const bool pictures = hasPictureTable(), chosen = m_chosenTable.compare(table.name, Qt::CaseInsensitive) == 0;
    transaction([&] {
        QStringList names;
        for (const qint64 id : ids) {
            if (names.size() < 20)
                names << nameOfRow(table, userRow(table, id)).mid(table.name.size() + 2);
            run(u"DELETE FROM main."_s + quotedName(table.name) + u" WHERE rowid = ?"_s, {id});
            if (pictures)
                files += takePictures(u"row_id = ? AND table_name = "_s + quotedText(table.name) + u" COLLATE NOCASE"_s, id);
            if (chosen) // a new row may get the same number
                run(u"DELETE FROM temp.wheatdb_chosen WHERE id = ?"_s, {id});
        }
        if (ids.size() > names.size())
            names << u"..."_s;
        log(u"Delete"_s, table.name, u"%1 rows: "_s.arg(ids.size()) + names.join(u"; "_s));
    });
    putAway(files);
}

// ---- Data for charts and analyses ----

QStringList Database::dataSources()
{
    QStringList names = userTables();
    for (const QVariantList &v : select(u"SELECT name FROM main.sqlite_master WHERE type = 'view' ORDER BY name COLLATE NOCASE"_s))
        names << v[0].toString();
    return names;
}

static QString chosenOnly(bool chosenRows)
{
    return chosenRows ? u" WHERE rowid IN (SELECT id FROM temp.wheatdb_chosen)"_s : QString();
}

QList<DataColumn> Database::dataColumns(const QString &table, bool chosenRows)
{
    QList<DataColumn> columns;
    QStringList counts;
    QList<int> untyped; // calculated columns of a view
    for (const QVariantList &c : select(u"SELECT name, type, pk FROM pragma_table_info(?)"_s, {table})) {
        if (c[0].toString() == "row_id"_L1 && c[2].toInt() == 1)
            continue;
        if (c[1].toString().isEmpty())
            untyped << int(columns.size());
        columns << DataColumn{c[0].toString(), typeOf(c[1].toString()), 0};
        counts << u"COUNT("_s + quotedName(c[0].toString()) + u')';
    }
    const QString from = u" FROM main."_s + quotedName(table) + chosenOnly(chosenRows);
    constexpr qsizetype most = 500; // columns of a result
    for (qsizetype i = 0; i < counts.size(); i += most) {
        const QVariantList found = select(u"SELECT "_s + counts.mid(i, most).join(u", "_s) + from).value(0);
        for (qsizetype c = 0; c < found.size(); ++c)
            columns[i + c].values = found[c].toLongLong();
    }
    for (const int c : std::as_const(untyped)) {
        const QString name = quotedName(columns[c].name);
        if (columns[c].values > 0
            && scalar(u"SELECT SUM(typeof("_s + name + u") IN ('integer', 'real'))"_s + from).toLongLong() == columns[c].values)
            columns[c].type = UserColumn::Number;
    }
    return columns;
}

qint64 Database::dataRowCount(const QString &table, bool chosenRows)
{
    return scalar(u"SELECT COUNT(*) FROM main."_s + quotedName(table) + chosenOnly(chosenRows)).toLongLong();
}

UserData Database::userData(const DataChoice &choice, const QStringList &columns)
{
    UserData data{columns, {}, {}};
    data.columns.removeDuplicates();
    const bool view = scalar(u"SELECT type FROM main.sqlite_master WHERE name = ? COLLATE NOCASE AND type IN ('table', 'view')"_s, {choice.table}) == u"view"_s;
    QStringList parts{view ? u"0"_s : u"rowid"_s};
    for (const QString &c : std::as_const(data.columns))
        parts << quotedName(c);
    each(u"SELECT "_s + parts.join(u", "_s) + u" FROM main."_s + quotedName(choice.table) + chosenOnly(choice.chosenRows && !view)
             + (view ? QString() : u" ORDER BY rowid"_s), {}, [&](const QVariantList &row) {
        data.ids << row[0].toLongLong();
        data.rows << row.sliced(1);
    });
    return data;
}

void Database::chooseRows(const QString &table, const QList<qint64> &ids)
{
    transaction([&] {
        run(u"CREATE TEMP TABLE IF NOT EXISTS wheatdb_chosen (id INTEGER PRIMARY KEY)"_s);
        run(u"DELETE FROM temp.wheatdb_chosen"_s);
        for (const qint64 id : ids)
            run(u"INSERT OR IGNORE INTO temp.wheatdb_chosen VALUES (?)"_s, {id});
    });
    m_chosenTable = table;
    if (table.isEmpty())
        m_choice.chosenRows = false;
    else
        m_choice = DataChoice{table, true, m_choice.table == table ? m_choice.values : QStringList(), m_choice.group, m_choice.second, m_choice.block,
                              m_choice.blockWithin};
}

// ---- Importing ----

// What an import does with each row. Problems are listed, and rows without any value are left out.
struct Database::UserImport {
    struct Row {
        qint64 id = 0; // 0 for a new one
        QVariantList values; // one per column of the file
    };
    QList<int> targets; // the column of the table, for each column of the file
    QList<Row> rows;
    QList<ImportProblem> problems;
};

Database::UserImport Database::readUserRows(const Table &file, const UserTable &table)
{
    UserImport result;
    const bool isNew = !userTables().contains(table.name, Qt::CaseInsensitive);
    QSet<int> inFile;
    for (const QString &column : file.columns) {
        const int target = table.column(column);
        if (target < 0)
            throw Error(u"The table has no column \""_s + column + u"\"."_s);
        if (inFile.contains(target))
            throw Error(u"Two columns of the file go into \""_s + column + u"\"."_s);
        inFile.insert(target);
        result.targets << target;
    }
    QList<int> keys; // columns of the file
    for (int i = 0; i < table.columns.size(); ++i) {
        const UserColumn &c = table.columns[i];
        if (c.key && !inFile.contains(i))
            result.problems << ImportProblem{0, {}, {}, u"The file needs a column for "_s + c.name + u", which identifies the rows."_s};
        else if (c.key)
            keys << int(result.targets.indexOf(i));
    }
    if (!result.problems.isEmpty())
        return result;

    // The rows there are, by key
    QHash<QString, qint64> known;
    if (!isNew && !keys.isEmpty()) {
        QStringList columns{u"rowid"_s};
        for (const int k : std::as_const(keys))
            columns << quotedName(table.columns[result.targets[k]].name);
        each(u"SELECT "_s + columns.join(u", "_s) + u" FROM main."_s + quotedName(table.name), {}, [&](const QVariantList &row) {
            QStringList parts;
            for (int i = 1; i < row.size(); ++i)
                parts << cellText(row[i]);
            known.insert(parts.join(keySeparator), row[0].toLongLong());
        });
    }

    QHash<QString, int> rowOf; // of the file
    for (qsizetype r = 0; r < file.rows.size(); ++r) {
        UserImport::Row row;
        const auto add = [&](const QString &column, const QString &problem) {
            result.problems << ImportProblem{file.fileRows[r], {}, column, problem};
        };
        const qsizetype before = result.problems.size();
        QSet<int> wrong;
        bool any = false;
        for (int c = 0; c < file.columns.size(); ++c) {
            QString problem;
            row.values << valueFor(table.columns[result.targets[c]].type, file.rows[r][c], &problem);
            any = any || row.values.last().isValid() || !problem.isEmpty();
            if (!problem.isEmpty()) {
                add(file.nameInFile(file.columns[c]), problem);
                wrong.insert(c);
            }
        }
        if (!any)
            continue;
        if (!keys.isEmpty()) {
            QStringList parts;
            for (const int k : std::as_const(keys)) {
                if (!row.values[k].isValid() && !wrong.contains(k))
                    add(file.nameInFile(file.columns[k]), u"is empty, but identifies the row"_s);
                parts << cellText(row.values[k]);
            }
            if (result.problems.size() == before) {
                const QString key = parts.join(keySeparator);
                if (const int first = rowOf.value(key))
                    add({}, table.keyColumns().join(u" and "_s) + u" are the same as in row %1: "_s.arg(first) + parts.join(u", "_s));
                else
                    rowOf.insert(key, file.fileRows[r]);
                row.id = known.value(key);
            }
        }
        if (row.id == 0) {
            for (int i = 0; i < table.columns.size(); ++i) {
                const UserColumn &c = table.columns[i];
                const int from = int(result.targets.indexOf(i));
                if (c.required && !c.key && (from < 0 || (!row.values[from].isValid() && !wrong.contains(from))))
                    add(from < 0 ? c.name : file.nameInFile(file.columns[from]), u"is empty, but must be filled"_s);
            }
        }
        result.rows << row;
    }
    return result;
}

QList<ImportProblem> Database::checkUserRows(const Table &file, const UserTable &table)
{
    return readUserRows(file, table).problems;
}

Database::UserImportResult Database::importUserRows(const Table &file, const UserTable &table, const QString &source)
{
    table.check();
    UserImport import = readUserRows(file, table);
    if (!import.problems.isEmpty())
        throw ImportError(import.problems);
    if (import.rows.isEmpty())
        throw Error(u"The file has no values for this table."_s);
    const bool isNew = !userTables().contains(table.name, Qt::CaseInsensitive);
    const QString target = u"main."_s + quotedName(table.name);
    UserImportResult result;
    importTransaction([&] {
        if (isNew) {
            createUserTable(table);
            noteStructure(table.name);
        } else {
            const UserTable old = userTable(table.name);
            for (const UserColumn &c : table.columns) {
                if (old.column(c.name) >= 0)
                    continue;
                UserTable one{table.name, {c}};
                one.columns[0].required = one.columns[0].key = false; // the rows there are have no value
                const QString sql = one.createSql();
                run(u"ALTER TABLE "_s + target + u" ADD COLUMN "_s + sql.mid(sql.indexOf(u"PRIMARY KEY, "_s) + 13).chopped(1));
                noteStructure(table.name, c.name);
                result.newColumns << c.name;
            }
        }
        const QStringList marks(import.targets.size(), u"?"_s);
        QStringList columns;
        for (const int t : std::as_const(import.targets))
            columns << quotedName(table.columns[t].name);
        const QString insert = u"INSERT INTO "_s + target + u" ("_s + columns.join(u", "_s) + u") VALUES ("_s + marks.join(u", "_s) + u')';
        const QString read = u"SELECT "_s + columns.join(u", "_s) + u" FROM "_s + target + u" WHERE rowid = ?"_s;
        for (const UserImport::Row &row : std::as_const(import.rows)) {
            if (row.id == 0) {
                run(insert, row.values);
                ++result.added;
                continue;
            }
            const QVariantList old = select(read, {row.id}).value(0);
            QStringList changed;
            QVariantList values;
            for (int c = 0; c < columns.size(); ++c) {
                if (row.values[c].isValid() && cellText(row.values[c]) != cellText(old.value(c))) {
                    changed << columns[c] + u" = ?"_s;
                    values << row.values[c];
                }
            }
            if (changed.isEmpty()) {
                ++result.unchanged;
                continue;
            }
            run(u"UPDATE "_s + target + u" SET "_s + changed.join(u", "_s) + u" WHERE rowid = ?"_s, values + QVariantList{row.id});
            ++result.updated;
        }
        QString details = u"%1 rows added, %2 updated from "_s.arg(result.added).arg(result.updated) + source;
        if (!result.newColumns.isEmpty())
            details += u"; new columns: "_s + result.newColumns.join(u", "_s).left(1000);
        log(u"Import"_s, table.name, details);
    });
    return result;
}

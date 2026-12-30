// Takes back the last import. While an import runs, temporary triggers write down each change in the table
// import_undo. To take it back, the changes are undone from the last to the first. The table is made with the first
// import and only holds the last one.
#include "database.h"

#include <QHash>

using namespace Qt::StringLiterals;

namespace {

QString literal(QString text)
{
    return u'\'' + text.replace(u'\'', u"''"_s) + u'\'';
}

const QString namesOfTables = u"SELECT name FROM main.sqlite_master WHERE type = 'table' AND name NOT LIKE 'sqlite_%' "
                              u"AND name NOT IN ('change_log', 'import_undo') ORDER BY name"_s;

} // namespace

void Database::watchTable(const QString &table)
{
    const QString text = literal(table);
    QStringList changed, deleted;
    for (const QVariantList &c : select(u"SELECT name FROM pragma_table_info(?)"_s, {table})) {
        const QString column = quotedName(c[0].toString()), name = literal(c[0].toString());
        changed << u"SELECT 'U', %1, OLD.rowid, %2, OLD.%3 WHERE OLD.%3 IS NOT NEW.%3"_s.arg(text, name, column);
        deleted << u"SELECT 'D', %1, OLD.rowid, %2, OLD.%3"_s.arg(text, name, column);
    }
    const auto add = [&](const QString &event, const QStringList &rows) {
        const QString name = quotedName(u"undo_%1_%2"_s.arg(event, table).toLower());
        QString commands;
        constexpr qsizetype most = 100; // SQLite joins at most 500, and a table can have more columns
        for (qsizetype i = 0; i < rows.size(); i += most)
            commands += u"INSERT INTO import_undo (op, tbl, id, col, old) "_s + rows.mid(i, most).join(u" UNION ALL "_s) + u"; "_s;
        run(u"DROP TRIGGER IF EXISTS temp."_s + name);
        run(u"CREATE TEMP TRIGGER %1 AFTER %2 ON main.%3 BEGIN %4END"_s.arg(name, event, quotedName(table), commands));
        if (!m_watched.contains(name))
            m_watched << name;
    };
    add(u"INSERT"_s, {u"SELECT 'I', %1, NEW.rowid, NULL, NULL"_s.arg(text)});
    add(u"UPDATE"_s, changed);
    add(u"DELETE"_s, deleted);
}

void Database::noteStructure(const QString &table, const QString &column)
{
    run(u"INSERT INTO import_undo (op, tbl, col) VALUES (?, ?, ?)"_s,
        {column.isEmpty() ? u"T"_s : u"A"_s, table, column.isEmpty() ? QVariant() : QVariant(column)});
    watchTable(table);
}

void Database::importTransaction(const std::function<void()> &body)
{
    transaction([&] {
        // op: I inserted, U one changed column, D one column of a deleted row, L the entry of the import in the log,
        // T a new table, A a new column
        run(u"CREATE TABLE IF NOT EXISTS import_undo (seq INTEGER PRIMARY KEY, op TEXT NOT NULL, tbl TEXT, id INTEGER, col TEXT, old)"_s);
        run(u"DELETE FROM import_undo"_s);
        m_watched.clear();
        for (const QVariantList &t : select(namesOfTables))
            watchTable(t[0].toString());
        body();
        for (const QString &name : std::as_const(m_watched))
            run(u"DROP TRIGGER temp."_s + name);
        run(u"INSERT INTO import_undo (op, id) SELECT 'L', MAX(change_id) FROM change_log"_s);
    });
}

Database::LastImport Database::lastImport()
{
    LastImport last;
    if (!scalar(u"SELECT 1 FROM main.sqlite_master WHERE type = 'table' AND name = 'import_undo'"_s).isValid())
        return last;
    const Rows entry = select(u"SELECT c.change_id, c.changed_at, c.item, c.details FROM import_undo u "
                              u"JOIN change_log c ON c.change_id = u.id WHERE u.op = 'L'"_s);
    if (entry.isEmpty())
        return last;
    last.when = entry[0][1].toString();
    last.what = entry[0][2].toString() + u": "_s + entry[0][3].toString();
    for (const QVariantList &r : select(u"SELECT changed_at, action, item, details FROM change_log WHERE change_id > ? "
                                        u"AND action <> 'Checked' ORDER BY change_id"_s, {entry[0][0]}))
        last.later << u"%1  %2: %3 %4"_s.arg(r[0].toString(), r[1].toString(), r[2].toString(), r[3].toString()).trimmed();
    return last;
}

void Database::undoLastImport()
{
    const LastImport last = lastImport();
    if (last.what.isEmpty())
        throw Error(u"There is no import to undo."_s);
    try {
        transaction([&] {
            QStringList tables;
            for (const QVariantList &t : select(namesOfTables))
                tables << t[0].toString();
            // The changes are read in parts, because an import can have millions.
            if (hasPictureTable() && m_kind == Kind::Generic
                && scalar(u"SELECT COUNT(*) FROM wheatdb_pictures x JOIN import_undo u ON u.op = 'I' AND u.id = x.row_id "
                          u"AND u.tbl = x.table_name COLLATE NOCASE"_s).toInt() > 0)
                throw Error(u"Rows of the import have pictures."_s);
            if (m_kind == Kind::Generic)
                chooseRows({}, {}); // the numbers may be used again
            QStringList columns; // of a deleted row, whose columns follow each other
            QVariantList values;
            QString deletedFrom;
            qint64 deletedId = 0;
            const auto restore = [&] {
                if (columns.isEmpty())
                    return;
                const QStringList marks(columns.size(), u"?"_s);
                run(u"INSERT INTO main.%1 (%2) VALUES (%3)"_s.arg(quotedName(deletedFrom), columns.join(u", "_s), marks.join(u", "_s)), values);
                columns.clear();
                values.clear();
            };
            qint64 next = scalar(u"SELECT MAX(seq) + 1 FROM import_undo"_s).toLongLong();
            while (true) {
                const Rows changes = select(u"SELECT seq, op, tbl, id, col, old FROM import_undo WHERE seq < ? AND op <> 'L' "
                                            u"ORDER BY seq DESC LIMIT 5000"_s, {next});
                if (changes.isEmpty())
                    break;
                for (const QVariantList &c : changes) {
                    const QString op = c[1].toString(), table = c[2].toString(), column = quotedName(c[4].toString());
                    const qint64 id = c[3].toLongLong();
                    if (!tables.contains(table))
                        throw Error(u"The table %1 no longer exists."_s.arg(table));
                    if (op != "D"_L1 || table != deletedFrom || id != deletedId || columns.contains(column))
                        restore();
                    if (op == "T"_L1) {
                        if (scalar(u"SELECT COUNT(*) FROM main."_s + quotedName(table)).toLongLong() > 0)
                            throw Error(u"The table %1 has rows that were added later."_s.arg(table));
                        run(u"DROP TABLE main."_s + quotedName(table));
                        tables.removeOne(table);
                    } else if (op == "A"_L1) {
                        if (scalar(u"SELECT COUNT(%1) FROM main.%2"_s.arg(column, quotedName(table))).toLongLong() > 0)
                            throw Error(u"The column %1 has values that were added later."_s.arg(c[4].toString()));
                        run(u"ALTER TABLE main.%1 DROP COLUMN %2"_s.arg(quotedName(table), column));
                    } else if (op == "D"_L1) {
                        deletedFrom = table;
                        deletedId = id;
                        columns << column;
                        values << c[5];
                    } else if (op == "U"_L1) {
                        run(u"UPDATE main.%1 SET %2 = ? WHERE rowid = ?"_s.arg(quotedName(table), column), {c[5], id});
                    } else {
                        run(u"DELETE FROM main.%1 WHERE rowid = ?"_s.arg(quotedName(table)), {id});
                    }
                }
                next = changes.last()[0].toLongLong();
            }
            restore();
            run(u"DELETE FROM import_undo"_s);
            log(u"Undo import"_s, last.what.section(u": "_s, 0, 0), u"the import of "_s + last.when);
        });
    } catch (const Error &e) {
        if (m_kind == Kind::Generic)
            throw Error(u"The import could not be undone, and nothing was changed. Something added or changed after it probably depends on the "
                        u"imported data. Delete that first, or open an earlier backup.\n\n("_s + e.message() + u')');
        throw Error(u"The import could not be undone, and nothing was changed. Something added or changed after it probably depends on the "
                    u"imported data, such as values or pictures of its plots, or crosses with its lines. Delete that first, or open an "
                    u"earlier backup.\n\n(%1)"_s.arg(e.message()));
    }
}

// Commands typed by the user.
#include "database.h"

#include <QElapsedTimer>
#include <QScopeGuard>
#include <QSqlDriver>
#include <QSqlError>
#include <QSqlRecord>

#ifdef HAVE_SYSTEM_SQLITE
#include <sqlite3.h>
#endif

#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

struct Undone {}; // the user did not keep the changes

} // namespace

QStringList Database::manualStep(const QString &sql, const KeepGoing &keepGoing,
                                 const std::function<bool(const QVariantList &)> &sink,
                                 const std::function<void(const QStringList &)> &columnSink)
{
    // While the window reacts to the user, nothing else may use the database.
    const std::function<bool()> goOn = [&] {
        m_waiting = true;
        const auto done = qScopeGuard([this] { m_waiting = false; });
        return keepGoing();
    };
#ifdef HAVE_SYSTEM_SQLITE
    sqlite3 *handle = nullptr;
    const QVariant v = m_db.driver()->handle();
    if (v.isValid() && qstrcmp(v.typeName(), "sqlite3*") == 0)
        handle = *static_cast<sqlite3 *const *>(v.constData());
    if (handle) {
        sqlite3_progress_handler(handle, 100000, [](void *f) {
            return (*static_cast<const std::function<bool()> *>(f))() ? 0 : 1;
        }, const_cast<std::function<bool()> *>(&goOn));
    }
    const auto noHandler = qScopeGuard([handle] {
        if (handle)
            sqlite3_progress_handler(handle, 0, nullptr, nullptr);
    });
#endif

    QElapsedTimer timer;
    timer.start();
    QSqlQuery query(m_db);
    query.setForwardOnly(true);
    QStringList columns;
    qint64 rows = 0;
    bool stopped = false;
    if (query.exec(sql) && query.isSelect()) {
        const QSqlRecord record = query.record();
        for (int i = 0; i < record.count(); ++i)
            columns << record.fieldName(i);
        if (columnSink)
            columnSink(columns);
        while (query.next() && sink(rowOf(query, int(columns.size())))) {
            if (++rows % 1000 == 0 && !goOn()) {
                stopped = true;
                break;
            }
        }
    }
    QString error = query.lastError().isValid() ? query.lastError().databaseText() : QString();
    if (stopped || error == "interrupted"_L1)
        error = u"Stopped."_s;
    if (error.contains("readonly database"_L1)) // it is run again, in a transaction
        throw Error(error);
    const qint64 number = m_log.add(sql, {}, true);
    if (error.isEmpty() && !query.isSelect())
        rows = changesRows(sql) ? query.numRowsAffected() : -1;
    m_log.finish(number, double(timer.nsecsElapsed()) / 1e6, error.isEmpty() ? rows : -1, error);
    if (!error.isEmpty())
        throw Error(error);
    return columns;
}

QHash<QString, QString> Database::structure()
{
    QHash<QString, QString> objects;
    QSqlQuery query(m_db);
    query.exec(u"SELECT type || ' ' || name, sql FROM sqlite_master WHERE sql IS NOT NULL"_s);
    while (query.next())
        objects.insert(query.value(0).toString(), query.value(1).toString());
    return objects;
}

Rows Database::tableColumns()
{
    return select(uR"(
        SELECT m.name, c.name, c.type FROM sqlite_master m JOIN pragma_table_info(m.name) c
        WHERE m.type IN ('table', 'view') AND m.name NOT LIKE 'sqlite_%' ORDER BY m.name, c.cid
    )"_s);
}

void Database::readManually(const QString &sql, const KeepGoing &keepGoing, const RowSink &sink,
                            const std::function<void(const QStringList &)> &columns)
{
    if (m_waiting || m_inTransaction)
        throw Error(u"Another command is still running."_s);
    QSqlQuery(m_db).exec(u"PRAGMA query_only = ON"_s);
    const auto writable = qScopeGuard([this] { QSqlQuery(m_db).exec(u"PRAGMA query_only = OFF"_s); });
    manualStep(sql, keepGoing, [&sink](const QVariantList &row) {
        sink(row);
        return true;
    }, columns);
}

Database::ManualRun Database::runManually(const QString &script, const KeepGoing &keepGoing,
                                          const std::function<bool(const ManualRun &)> &keep)
{
    if (m_waiting || m_inTransaction)
        throw Error(u"Another command is still running."_s);
    const QStringList statements = splitSql(script);
    if (statements.isEmpty())
        throw Error(u"Type an SQL command first."_s);
    for (const QString &sql : statements) {
        if (const QString reason = refusedSql(sql); !reason.isEmpty())
            throw Error(reason);
    }

    ManualRun result;
    QElapsedTimer timer;
    timer.start();
    const auto step = [&](qsizetype i) {
        Rows rows;
        bool more = false;
        try {
            const QStringList columns = manualStep(statements[i], keepGoing, [&](const QVariantList &row) {
                more = rows.size() >= rowLimit;
                if (!more)
                    rows << row;
                return !more;
            });
            if (!columns.isEmpty()) {
                result.lastQuery = statements[i];
                result.columns = columns;
                result.rows = rows;
                result.moreRows = more;
            }
            ++result.commands;
        } catch (const Error &e) {
            if (statements.size() == 1 || e.message().contains("readonly database"_L1))
                throw;
            throw Error(u"Command %1 of %2: %3"_s.arg(i + 1).arg(statements.size()).arg(e.message()));
        }
    };

    qsizetype next = 0;
    {
        QSqlQuery(m_db).exec(u"PRAGMA query_only = ON"_s);
        const auto writable = qScopeGuard([this] { QSqlQuery(m_db).exec(u"PRAGMA query_only = OFF"_s); });
        try {
            for (; next < statements.size(); ++next)
                step(next);
        } catch (const Error &e) {
            if (!e.message().contains("readonly database"_L1))
                throw;
        }
    }
    result.ms = double(timer.nsecsElapsed()) / 1e6;
    result.canReadAgain = next == statements.size();
    if (result.canReadAgain)
        return result;

    // This one changes something.
    result.changes = true;
    if (m_backedUp != m_path) {
        result.backup = backup();
        m_backedUp = m_path;
    }
    const auto totalChanges = [this] {
        QSqlQuery query(m_db);
        return query.exec(u"SELECT total_changes()"_s) && query.next() ? query.value(0).toLongLong() : 0;
    };
    try {
        transaction([&] {
            const QHash<QString, QString> before = structure();
            const qint64 changesBefore = totalChanges();
            for (; next < statements.size(); ++next)
                step(next);
            result.changedRows = totalChanges() - changesBefore;
            const QHash<QString, QString> after = structure();
            for (auto it = before.cbegin(); it != before.cend(); ++it) {
                if (!after.contains(it.key()))
                    result.structure << it.key() + u" (removed)"_s;
                else if (after[it.key()] != it.value())
                    result.structure << it.key() + u" (changed)"_s;
            }
            result.structure.sort();
            result.ms = double(timer.nsecsElapsed()) / 1e6;
            {
                m_waiting = true;
                const auto done = qScopeGuard([this] { m_waiting = false; });
                if (!keep(result))
                    throw Undone{};
            }
            if (!result.structure.isEmpty())
                forgetImport(); // its record may no longer fit
            log(u"SQL"_s, u"%1 rows changed"_s.arg(result.changedRows), statements.join(u";\n"_s).left(2000));
        });
        result.kept = true;
        if (m_kind == Kind::Generic) {
            chooseRows({}, {}); // rows with the same numbers may be others now
            forgetLostPictures();
        }
    } catch (const Undone &) {
    }
    return result;
}

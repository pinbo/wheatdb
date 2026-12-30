#include "database.h"

#include "rowreader.h"
#include "trialimport.h"

#include <QCollator>
#include <QDate>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QSqlError>
#include <QSqlRecord>
#include <QUuid>

#include <cmath>

using namespace Qt::StringLiterals;

namespace {

// Qt binds a null QString as SQL NULL; an empty form field should be ''.
QVariant text(const QString &s)
{
    return s.isNull() ? QVariant(u""_s) : QVariant(s);
}

QVariant textOrNull(const QString &s)
{
    return s.isEmpty() ? QVariant() : QVariant(s);
}

QString today()
{
    return QDate::currentDate().toString(Qt::ISODate);
}

void requireText(const QString &value, const QString &label)
{
    if (value.trimmed().isEmpty())
        throw Error(u"%1 is required."_s.arg(label));
}

QString readResource(const QString &name)
{
    QFile file(u":/"_s + name);
    if (!file.open(QIODevice::ReadOnly))
        throw Error(u"Missing built-in file %1."_s.arg(name));
    return QString::fromUtf8(file.readAll());
}

void writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.flush())
        throw Error(u"Cannot write %1: %2"_s.arg(path, file.errorString()));
}

// Dates come as text in several forms.
QVariant dateText(const QString &s, const QString &column, int fileRow, QStringList *warnings)
{
    if (s.isEmpty())
        return {};
    if (const QDate date = readDate(s); date.isValid())
        return date.toString(Qt::ISODate);
    if (warnings)
        *warnings << u"Row %1: %2 \"%3\" is not a date and was left out"_s.arg(fileRow).arg(column, s);
    return {};
}

// Columns kept as extra information, added to those stored before (JSON).
QVariant withExtras(const QVariant &before, const RowReader &row, const QStringList &extras)
{
    QJsonObject kept = QJsonDocument::fromJson(before.toString().toUtf8()).object();
    for (const QString &column : extras) {
        if (const QString value = row.optionalText(column); !value.isEmpty())
            kept.insert(column.mid(extraPrefix.size()), value);
    }
    return kept.isEmpty() ? QVariant() : QVariant(QString::fromUtf8(QJsonDocument(kept).toJson(QJsonDocument::Compact)));
}

QStringList nameList(const QString &text)
{
    QStringList names;
    for (const QString &name : text.split(u',', Qt::SkipEmptyParts)) {
        if (!name.trimmed().isEmpty())
            names << name.trimmed();
    }
    return names;
}

} // namespace

QString buildPedigree(const QString &female, const QString &male, const QString &crossType,
                      const QString &backcrossGeneration)
{
    if (crossType == "Backcross"_L1) {
        QString dose = u"*"_s;
        if (backcrossGeneration == "BC1"_L1 || backcrossGeneration == "BC1F1"_L1)
            dose = u"*2"_s;
        else if (backcrossGeneration == "BC2"_L1 || backcrossGeneration == "BC2F1"_L1)
            dose = u"*3"_s;
        return female + dose + " / "_L1 + male;
    }
    if (crossType == "Three-Way Cross"_L1)
        return female + " // "_L1 + male;
    if (crossType == "Wheat x Maize DH"_L1)
        return female + " / "_L1 + male + " (DH)"_L1;
    if (crossType == "Self/Selection"_L1)
        return female + " (Sel)"_L1;
    return female + " / "_L1 + male;
}

QString Database::defaultPath()
{
    return QDir::homePath() + u"/BreedingDB/master_wheat.sqlite"_s;
}

Database::Database(const QString &path)
{
    open(path, Mode::OpenOrCreate);
}

void Database::openExisting(const QString &path)
{
    open(path, Mode::Existing);
}

void Database::createNew(const QString &path, Kind kind)
{
    open(path, Mode::New, kind);
}

int Database::saveAs(const QString &path, const Progress &progress)
{
    if (QFileInfo::exists(path))
        throw Error(u"%1 already exists. Choose a new name, so that no data is overwritten."_s.arg(path));
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        throw Error(u"Cannot create folder %1"_s.arg(QFileInfo(path).absolutePath()));
    QStringList pictures;
    try {
        run(u"VACUUM INTO ?"_s, {path});
        const int missing = copyPictures(path, progress, &pictures);
        open(path, Mode::Existing);
        return missing;
    } catch (...) {
        QFile::remove(path);
        for (const QString &file : std::as_const(pictures))
            QFile::remove(file);
        if (!pictures.isEmpty())
            QDir().rmdir(QFileInfo(pictures.constFirst()).absolutePath());
        throw;
    }
}

void Database::open(const QString &path, Mode mode, Kind newKind)
{
    const bool exists = QFileInfo::exists(path);
    if (mode == Mode::Existing && !exists)
        throw Error(u"%1 was not found."_s.arg(path));
    if (mode == Mode::New && exists)
        throw Error(u"%1 already exists. Use Open Database, or choose a new name."_s.arg(path));
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        throw Error(u"Cannot create folder %1"_s.arg(QFileInfo(path).absolutePath()));

    const QString oldPath = m_path, oldConnection = m_connection;
    const Kind oldKind = m_kind;
    QSqlDatabase oldDb = m_db;
    m_path = QFileInfo(path).absoluteFilePath();
    m_connection = QUuid::createUuid().toString();
    m_db = QSqlDatabase::addDatabase(u"QSQLITE"_s, m_connection);
    m_db.setDatabaseName(m_path);
    try {
        if (!m_db.open())
            throw Error(u"Cannot open %1: %2"_s.arg(path, m_db.lastError().text()));
        // media_files is the last table in schema.sql.
        bool isWheatDb = false, isGeneric = false, isEmpty = false;
        try {
            isWheatDb = scalar(u"SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' "
                               u"AND name IN ('germplasm', 'plots', 'media_files')"_s).toInt() == 3;
            isEmpty = scalar(u"SELECT COUNT(*) FROM sqlite_master"_s).toInt() == 0;
            if (!isWheatDb && scalar(u"SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = 'wheatdb_info'"_s).isValid())
                isGeneric = scalar(u"SELECT value FROM wheatdb_info WHERE name = 'kind'"_s).toString() == "generic"_L1;
        } catch (const Error &) {
            throw Error(u"%1 is not a database."_s.arg(path));
        }
        if (!isWheatDb && !isGeneric && (mode == Mode::Existing || !isEmpty))
            throw Error(u"%1 is not a WheatDB database. It was not changed."_s.arg(path));
        run(u"PRAGMA foreign_keys = ON"_s);
        m_kind = isGeneric || (isEmpty && newKind == Kind::Generic) ? Kind::Generic : Kind::Breeding;
        if (isGeneric && scalar(u"PRAGMA user_version"_s).toInt() > 1)
            throw Error(u"This database was made by a newer version of WheatDB. Please update the app."_s);
        if (isWheatDb)
            migrate(true);
        else if (m_kind == Kind::Generic && isEmpty)
            makeGenericSchema();
        else if (m_kind == Kind::Generic)
            ; // nothing to update yet
        else
            applySchema();
    } catch (...) {
        m_db.close();
        m_db = oldDb;
        m_kind = oldKind;
        QSqlDatabase::removeDatabase(m_connection);
        if (mode == Mode::New)
            QFile::remove(m_path);
        m_path = oldPath;
        m_connection = oldConnection;
        throw;
    }
    m_subset = {}; // it was kept in the old connection
    m_choice = {};
    m_chosenTable.clear();
    if (!oldConnection.isEmpty()) {
        oldDb.close();
        oldDb = QSqlDatabase();
        QSqlDatabase::removeDatabase(oldConnection);
    }
}

Database::~Database()
{
    m_db.close();
    m_db = QSqlDatabase();
    QSqlDatabase::removeDatabase(m_connection);
}

QSqlQuery Database::run(const QString &sql, const QVariantList &values, qint64 *logged)
{
    if (m_waiting)
        throw Error(u"Another command is still running."_s);
    const qint64 number = m_log.add(sql, values);
    if (logged)
        *logged = number;
    QElapsedTimer timer;
    timer.start();
    QSqlQuery query(m_db);
    query.setForwardOnly(true);
    bool ok = query.prepare(sql);
    if (ok) {
        for (const QVariant &v : values)
            query.addBindValue(v);
        ok = query.exec();
    }
    const QString error = ok ? QString() : query.lastError().databaseText();
    const double ms = double(timer.nsecsElapsed()) / 1e6;
    m_log.finish(number, ms, ok && !query.isSelect() && changesRows(sql) ? query.numRowsAffected() : -1, error);
    if (!ok)
        throw Error(error);
    return query;
}

QVariant Database::scalar(const QString &sql, const QVariantList &values)
{
    qint64 logged = 0;
    QSqlQuery query = run(sql, values, &logged);
    const bool found = query.next();
    m_log.finish(logged, 0, found);
    return found ? query.value(0) : QVariant();
}

QVariantList Database::rowOf(const QSqlQuery &query, int columns)
{
    QVariantList row;
    row.reserve(columns);
    for (int i = 0; i < columns; ++i)
        row << (query.isNull(i) ? QVariant() : query.value(i));
    return row;
}

void Database::each(const QString &sql, const QVariantList &values, const RowSink &sink)
{
    qint64 logged = 0, rows = 0;
    QSqlQuery query = run(sql, values, &logged);
    QElapsedTimer timer;
    timer.start();
    const int count = query.record().count();
    while (query.next()) {
        ++rows;
        sink(rowOf(query, count));
    }
    const QString error = query.lastError().isValid() ? query.lastError().databaseText() : QString();
    m_log.finish(logged, double(timer.nsecsElapsed()) / 1e6, rows, error);
    if (!error.isEmpty())
        throw Error(error);
}

Rows Database::select(const QString &sql, const QVariantList &values)
{
    Rows rows;
    each(sql, values, [&rows](const QVariantList &row) { rows << row; });
    return rows;
}

void Database::transaction(const std::function<void()> &body)
{
    if (m_inTransaction) {
        body();
        return;
    }
    if (m_waiting)
        throw Error(u"Another command is still running."_s);
    if (!m_db.transaction())
        throw Error(m_db.lastError().databaseText());
    m_log.add(u"BEGIN"_s);
    m_log.setInTransaction(true);
    m_inTransaction = true;
    try {
        body();
        if (!m_db.commit())
            throw Error(m_db.lastError().databaseText());
        m_inTransaction = false;
        m_log.setInTransaction(false);
        m_log.add(u"COMMIT"_s);
    } catch (...) {
        m_inTransaction = false;
        m_db.rollback();
        m_log.setInTransaction(false);
        m_log.add(u"ROLLBACK"_s);
        throw;
    }
}

void Database::applySchema()
{
    if (m_kind == Kind::Generic)
        throw Error(u"%1 is a generic database."_s.arg(m_path));
    const QStringList statements = splitSql(readResource(u"schema.sql"_s));
    for (const QString &sql : statements)
        run(sql);
    migrate(false);
}

void Database::migrate(bool existing)
{
    constexpr int latest = 5;
    const int version = scalar(u"PRAGMA user_version"_s).toInt();
    if (version > latest)
        throw Error(u"This database was made by a newer version of WheatDB. Please update the app."_s);
    if (version == latest)
        return;
    if (existing)
        backup();
    transaction([&] {
        for (int v = version + 1; v <= latest; ++v) {
            const QStringList statements =
                splitSql(readResource(u"migrations/%1.sql"_s.arg(v, 3, 10, QChar(u'0'))));
            for (const QString &sql : statements)
                run(sql);
            run(u"PRAGMA user_version = %1"_s.arg(v));
        }
    });
}

void Database::log(const QString &action, const QString &item, const QString &details)
{
    run(u"INSERT INTO change_log (changed_at, action, item, details) VALUES (?, ?, ?, ?)"_s,
        {QDateTime::currentDateTime().toString(u"yyyy-MM-dd HH:mm:ss"_s), action, text(item),
         textOrNull(details)});
}

QString Database::backup()
{
    const QString dir = QFileInfo(m_path).absolutePath() + u"/Backups"_s;
    if (!QDir().mkpath(dir))
        throw Error(u"Cannot create folder %1"_s.arg(dir));
    const QString base = u"%1/%2_%3"_s.arg(
        dir, QFileInfo(m_path).completeBaseName(), QDateTime::currentDateTime().toString(u"yyyy-MM-dd_HHmmss"_s));
    QString file = base + u".sqlite"_s;
    for (int i = 2; QFileInfo::exists(file); ++i)
        file = u"%1_%2.sqlite"_s.arg(base).arg(i);
    // A consistent snapshot, including changes still in the write-ahead log.
    run(u"VACUUM INTO ?"_s, {file});
    return file;
}

QString Database::recordCross(const CrossRecord &c)
{
    requireText(c.crossCode, u"Cross code"_s);
    requireText(c.female, u"Female parent"_s);
    requireText(c.male, u"Male parent"_s);
    requireText(c.resultingDesignation, u"Resulting designation"_s);

    const QString pedigree = buildPedigree(c.female, c.male, c.crossType, c.backcrossGeneration);
    transaction([&] {
        const auto parentId = [&](const QString &designation) {
            run(u"INSERT INTO germplasm (designation, germplasm_type) VALUES (?, 'Breeding Line') "
               u"ON CONFLICT(designation) DO NOTHING"_s, {designation});
            return scalar(u"SELECT germplasm_id FROM germplasm WHERE designation = ?"_s, {designation});
        };
        const QVariant femaleId = parentId(c.female);
        const QVariant maleId = parentId(c.male);
        const QString type = c.crossType == "Wheat x Maize DH"_L1 ? u"DH Line"_s : u"F1"_s;

        const QVariant resultId = scalar(uR"(
            INSERT INTO germplasm (
                designation, germplasm_type, filial_generation,
                female_parent_id, male_parent_id, cross_type,
                backcross_generation, pedigree_string, notes
            )
            VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)
            RETURNING germplasm_id
        )"_s, {c.resultingDesignation, type, text(c.filialGeneration), femaleId, maleId, c.crossType,
               textOrNull(c.backcrossGeneration), pedigree, textOrNull(c.notes)});

        run(uR"(
            INSERT INTO crosses (
                cross_code, female_germplasm_id, male_germplasm_id,
                cross_type, pollination_date, seeds_harvested,
                resulting_germplasm_id, notes
            )
            VALUES (?, ?, ?, ?, ?, ?, ?, ?)
        )"_s, {c.crossCode, femaleId, maleId, c.crossType, today(), c.seedsHarvested, resultId,
               textOrNull(c.notes)});
        log(u"Cross"_s, c.crossCode, u"%1 = %2"_s.arg(c.resultingDesignation, pedigree));
    });
    return pedigree;
}

int Database::importFieldBook(const QString &file, const TrialInfo &trial, QStringList *warnings)
{
    requireText(trial.code, u"Trial code"_s);
    requireText(trial.locationCode, u"Location code"_s);
    Table table = readTable(file);
    table.requireColumns({u"plot_barcode"_s, u"designation"_s, u"rep"_s, u"range_row"_s, u"pass_col"_s});
    for (const ImportField &field : importFields()) {
        // The trial is described by the arguments here.
        if (const qsizetype i = table.columns.indexOf(field.key); field.ofTrial && i >= 0)
            table.columns[i].clear();
    }
    return importPlots(table, QFileInfo(file).fileName(), trial, 0, warnings).plots;
}

QVariant Database::findOrAddLocation(const QString &name, QStringList *warnings)
{
    const QVariant id = scalar(u"SELECT location_id FROM locations WHERE location_code = ? COLLATE NOCASE "
                              u"OR location_name = ? COLLATE NOCASE ORDER BY location_code = ? DESC LIMIT 1"_s,
                               {name, name, name});
    if (id.isValid())
        return id;
    if (warnings)
        *warnings << u"Location \"%1\" was added. Complete its record in the Locations tab."_s.arg(name);
    return locationId(name, name, u"Field"_s);
}

Database::ImportResult Database::importPlots(const Table &table, const QString &source, const TrialInfo &defaults,
                                             qint64 intoTrial, QStringList *warnings, const QList<QVariantMap> &newTraits)
{
    const auto has = [&](const QString &column) { return table.columns.contains(column); };
    if (!has(u"plot_barcode"_s) && !has(u"plot_number"_s))
        throw Error(u"Match a column to the plot barcode or to the plot number."_s);

    if (const auto problems = checkPlots(table, defaults, intoTrial, newTraits);
        std::any_of(problems.cbegin(), problems.cend(), [](const ImportProblem &p) { return p.mustFix; }))
        throw ImportError(problems);

    struct Target {
        qint64 id = 0;
        QString code;
        QHash<QString, QString> first; // values that must be the same in all rows
        QHash<QString, int> entries;   // by designation
        int lastEntry = 0;
    };
    QHash<QString, Target> targets;
    ImportResult result;

    importTransaction([&] {
        for (const QVariantMap &trait : newTraits) {
            if (has(trait[u"trait_code"_s].toString()))
                save(u"traits"_s, 0, trait);
        }
        QHash<QString, Trait> known;
        for (const Trait &t : traits())
            known.insert(t.code, t);
        QList<Trait> inFile; // in the order of the file's columns
        QStringList extras;
        for (const QString &column : table.columns) {
            if (known.contains(column))
                inFile << known.take(column);
            else if (column.startsWith(extraPrefix))
                extras << column;
        }

        const auto target = [&](const RowReader &row, int fileRow) -> Target & {
            const QString code = intoTrial ? QString()
                : has(u"trial_code"_s)     ? row.requiredText(u"trial_code"_s) : defaults.code;
            const auto existing = targets.find(code);
            if (existing != targets.end())
                return *existing;
            Target t;
            t.id = intoTrial;
            t.code = code;
            if (intoTrial) {
                t.code = scalar(u"SELECT trial_code FROM trials WHERE trial_id = ?"_s, {intoTrial}).toString();
                if (t.code.isEmpty())
                    throw Error(u"This trial no longer exists."_s);
            } else {
                requireText(code, u"Trial code"_s);
                const auto textOf = [&](const QString &column, const QString &fallback) {
                    const QString s = row.optionalText(column);
                    return s.isEmpty() ? fallback : s;
                };
                t.id = scalar(u"SELECT trial_id FROM trials WHERE trial_code = ?"_s, {code}).toLongLong();
                const QString name = textOf(u"trial_name"_s, defaults.name);
                if (t.id) {
                    if (!name.isEmpty())
                        run(u"UPDATE trials SET trial_name = ? WHERE trial_id = ?"_s, {name, t.id});
                    for (const QString &column : {u"planting_date"_s, u"harvest_date"_s}) { // only if it has none
                        if (const QVariant date = dateText(row.optionalText(column), column, fileRow, warnings); date.isValid())
                            run(u"UPDATE trials SET %1 = ? WHERE trial_id = ? AND COALESCE(%1, '') = ''"_s.arg(column), {date, t.id});
                    }
                    if (has(u"trial_code"_s) && warnings)
                        *warnings << u"Trial %1 was already in the database: its plots were updated or added to."_s.arg(code);
                } else {
                    const QString place = textOf(u"location"_s, QString());
                    QVariant location;
                    if (!place.isEmpty())
                        location = findOrAddLocation(place, warnings);
                    else if (!defaults.locationName.isEmpty())
                        location = locationId(defaults.locationCode, defaults.locationName, defaults.environment);
                    else {
                        requireText(defaults.locationCode, u"Location"_s);
                        location = findOrAddLocation(defaults.locationCode, warnings);
                    }
                    const qint64 year = row.optionalInteger(u"harvest_year"_s, defaults.harvestYear).toLongLong();
                    if (year < 1900 || year > 2200)
                        throw Error(u"Row %1: harvest_year %2 is not a year."_s.arg(fileRow).arg(year));
                    t.id = scalar(uR"(
                        INSERT INTO trials (trial_code, trial_name, harvest_year, season, trial_type, location_id,
                                            experimental_design, planting_date, harvest_date, notes)
                        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?) RETURNING trial_id
                    )"_s, {code, name.isEmpty() ? code : name, year, text(textOf(u"season"_s, defaults.season)),
                           text(textOf(u"trial_type"_s, defaults.type)), location,
                           textOrNull(row.optionalText(u"experimental_design"_s)),
                           dateText(row.optionalText(u"planting_date"_s), u"planting_date"_s, fileRow, warnings),
                           dateText(row.optionalText(u"harvest_date"_s), u"harvest_date"_s, fileRow, warnings),
                           textOrNull(row.optionalText(u"notes"_s))}).toLongLong();
                }
            }
            for (const QVariantList &r : select(u"SELECT g.designation, p.entry_number FROM plots p "
                                               u"JOIN germplasm g ON p.germplasm_id = g.germplasm_id "
                                               u"WHERE p.trial_id = ? AND p.entry_number IS NOT NULL"_s, {t.id})) {
                t.entries.insert(r[0].toString(), r[1].toInt());
                t.lastEntry = std::max(t.lastEntry, r[1].toInt());
            }
            result.trials << t.code;
            return *targets.insert(code, t);
        };

        QSet<qint64> seenPlots;
        for (qsizetype i = 0; i < table.rows.size(); ++i) {
            const RowReader row(table, i);
            const int fileRow = table.fileRows[i];
            Target &trial = target(row, fileRow);
            if (!intoTrial) {
                for (const QString &column : {u"location"_s, u"harvest_year"_s}) {
                    const QString value = row.optionalText(column);
                    if (value.isEmpty())
                        continue;
                    if (trial.first.value(column, value) != value)
                        throw Error(u"Row %1: trial %2 has more than one %3 (%4 and %5). Give each its own trial name."_s
                                        .arg(fileRow).arg(trial.code, column, trial.first[column], value));
                    trial.first.insert(column, value);
                }
            }

            const QString barcode = has(u"plot_barcode"_s)
                ? row.requiredText(u"plot_barcode"_s)
                : trial.code + u'-' + row.requiredText(u"plot_number"_s);
            const Rows old = select(u"SELECT p.plot_id, p.trial_id, t.trial_code, g.designation FROM plots p "
                                   u"JOIN trials t ON p.trial_id = t.trial_id "
                                   u"JOIN germplasm g ON p.germplasm_id = g.germplasm_id WHERE p.plot_barcode = ?"_s, {barcode});
            if (!old.isEmpty() && old[0][1].toLongLong() != trial.id) {
                throw Error(u"Row %1: plot %2 already belongs to trial %3. To add data to that trial, "
                            u"select it and use Import Data."_s.arg(fileRow).arg(barcode, old[0][2].toString()));
            }

            const QString designation = old.isEmpty() ? row.requiredText(u"designation"_s)
                                                      : row.optionalText(u"designation"_s);
            if (!designation.isEmpty()) {
                const QString type = row.optionalText(u"germplasm_type"_s);
                run(uR"(
                    INSERT INTO germplasm (designation, germplasm_type, pedigree_string)
                    VALUES (?, ?, ?) ON CONFLICT(designation) DO NOTHING
                )"_s, {designation, type.isEmpty() ? u"Breeding Line"_s : type,
                       textOrNull(row.optionalText(u"pedigree"_s))});
            }
            if (!old.isEmpty() && !designation.isEmpty() && designation != old[0][3].toString() && warnings) {
                *warnings << u"Row %1: plot %2 holds %3 in the database, not %4. The line was not changed."_s
                                 .arg(fileRow).arg(barcode, old[0][3].toString(), designation);
            }

            // Position of the plot. Columns that are not in the file change nothing.
            QStringList columns;
            QVariantList values;
            const auto set = [&](const QString &column, const QVariant &value) {
                columns << column;
                values << value;
            };
            for (const QString &column : {u"rep"_s, u"range_row"_s, u"pass_col"_s}) {
                if (has(column))
                    set(column, row.integer(column));
            }
            if (has(u"block"_s))
                set(u"block"_s, row.optionalInteger(u"block"_s));
            if (has(u"plot_number"_s))
                set(u"plot_number"_s, textOrNull(row.optionalText(u"plot_number"_s)));

            if (!extras.isEmpty()) {
                const QVariant before = old.isEmpty() ? QVariant()
                    : scalar(u"SELECT extra_data FROM plots WHERE plot_id = ?"_s, {old[0][0]});
                if (const QVariant kept = withExtras(before, row, extras); kept.isValid())
                    set(u"extra_data"_s, kept);
            }

            qint64 plotId = 0;
            if (old.isEmpty()) {
                QVariant entry = row.optionalInteger(u"entry_number"_s);
                if (!has(u"entry_number"_s)) { // lines are numbered in the order they appear
                    if (!trial.entries.contains(designation))
                        trial.entries.insert(designation, ++trial.lastEntry);
                    entry = trial.entries[designation];
                }
                set(u"entry_number"_s, entry);
                set(u"is_check"_s, row.flag(u"is_check"_s) ? 1 : 0);
                set(u"plot_barcode"_s, barcode);
                set(u"trial_id"_s, trial.id);
                set(u"germplasm_id"_s, scalar(u"SELECT germplasm_id FROM germplasm WHERE designation = ?"_s, {designation}));
                const QStringList marks(columns.size(), u"?"_s);
                plotId = scalar(u"INSERT INTO plots (%1) VALUES (%2) RETURNING plot_id"_s
                                    .arg(columns.join(u", "_s), marks.join(u", "_s)), values).toLongLong();
            } else {
                plotId = old[0][0].toLongLong();
                if (!columns.isEmpty()) {
                    values << plotId;
                    run(u"UPDATE plots SET %1 = ? WHERE plot_id = ?"_s.arg(columns.join(u" = ?, "_s)), values);
                }
            }

            const bool firstRowOfPlot = !seenPlots.contains(plotId);
            seenPlots.insert(plotId);

            storeValues(plotId, table, i, inFile, firstRowOfPlot, warnings);
        }
        result.plots = int(table.rows.size());
        log(u"Import"_s, result.trials.join(u", "_s), u"%1 plots from %2"_s.arg(result.plots).arg(source));
    });
    return result;
}

// Returns the number of values stored.
int Database::storeValues(qint64 plotId, const Table &table, qsizetype index, const QList<Trait> &traits,
                          bool firstRow, QStringList *warnings)
{
    const RowReader row(table, index);
    int stored = 0;
    for (const Trait &trait : traits) {
        const QVariant value = row.value(trait.code);
        if (!value.isValid() || isNoValue(row.optionalText(trait.code)))
            continue;
        // A new import replaces earlier imported values. Blank cells and values
        // from other observers are left alone.
        const QString newText = trait.isText ? cellText(value) : QString();
        const QVariant number = trait.isText ? QVariant() : QVariant(row.real(trait.code));
        if (!trait.isText && trait.outOfRange(number.toDouble()) && warnings) {
            *warnings << u"Row %1: %2 = %3 is outside the valid range"_s
                             .arg(table.fileRows[index]).arg(trait.code, cellText(number));
        }
        bool outlier = false;
        if (firstRow) {
            // An unchanged value keeps its outlier flag.
            outlier = scalar(u"SELECT 1 FROM observations WHERE plot_id = ? AND trait_id = ? "
                            u"AND observer = 'wheatdb_import' AND is_outlier = 1 "
                            u"AND (value_numeric = ? OR value_text = ?)"_s,
                             {plotId, trait.id, number, textOrNull(newText)}).isValid();
            run(u"DELETE FROM observations WHERE plot_id = ? AND trait_id = ? "
               u"AND observer = 'wheatdb_import'"_s, {plotId, trait.id});
        }
        run(uR"(
            INSERT INTO observations (plot_id, trait_id, value_numeric, value_text, observer, is_outlier)
            VALUES (?, ?, ?, ?, 'wheatdb_import', ?)
        )"_s, {plotId, trait.id, number, textOrNull(newText), outlier ? 1 : 0});
        ++stored;
    }
    return stored;
}

QHash<QString, Database::PlotPlace> Database::plotPlaces()
{
    QHash<QString, PlotPlace> places;
    for (const QVariantList &r : select(u"SELECT p.plot_barcode, p.plot_id, t.trial_code FROM plots p "
                                        u"JOIN trials t ON p.trial_id = t.trial_id"_s))
        places.insert(r[0].toString(), {r[1].toLongLong(), r[2].toString()});
    return places;
}

Database::PhenotypeResult Database::importPhenotypes(const Table &table, const QString &source,
                                                     const QList<QVariantMap> &newTraits, QStringList *warnings)
{
    if (!table.columns.contains(u"plot_barcode"_s))
        throw Error(u"Choose the column with the plot names."_s);
    if (const auto problems = checkPhenotypes(table, newTraits);
        std::any_of(problems.cbegin(), problems.cend(), [](const ImportProblem &p) { return p.mustFix; }))
        throw ImportError(problems);
    PhenotypeResult result;
    importTransaction([&] {
        for (const QVariantMap &trait : newTraits) {
            if (table.columns.contains(trait[u"trait_code"_s].toString()))
                save(u"traits"_s, 0, trait);
        }
        QList<Trait> inFile;
        for (const Trait &t : traits()) {
            if (table.columns.contains(t.code))
                inFile << t;
        }
        const QStringList extras = table.columns.filter(QRegularExpression(u'^' + QRegularExpression::escape(extraPrefix)));
        if (inFile.isEmpty() && extras.isEmpty())
            throw Error(u"There are no trait values to import. Choose a trait for at least one column."_s);

        const QHash<QString, PlotPlace> places = plotPlaces();
        QSet<qint64> seen;
        for (qsizetype i = 0; i < table.rows.size(); ++i) {
            const RowReader row(table, i);
            const QString barcode = row.requiredText(u"plot_barcode"_s);
            const PlotPlace place = places.value(barcode);
            if (!place.id) {
                ++result.skipped;
                if (warnings)
                    *warnings << u"Row %1: plot %2 is not in the database, skipped"_s.arg(table.fileRows[i]).arg(barcode);
                continue;
            }
            if (!result.trials.contains(place.trial))
                result.trials << place.trial;
            if (!extras.isEmpty()) {
                const QVariant kept =
                    withExtras(scalar(u"SELECT extra_data FROM plots WHERE plot_id = ?"_s, {place.id}), row, extras);
                run(u"UPDATE plots SET extra_data = ? WHERE plot_id = ?"_s, {kept, place.id});
            }
            result.values += storeValues(place.id, table, i, inFile, !seen.contains(place.id), warnings);
            seen.insert(place.id);
        }
        if (seen.isEmpty())
            throw Error(u"None of the plot names in this file is in the database. Import or create the trial first."_s);
        result.plots = int(seen.size());
        log(u"Import"_s, result.trials.join(u", "_s),
            u"%1 trait values for %2 plots from %3"_s.arg(result.values).arg(result.plots).arg(source));
    });
    return result;
}

QList<Database::KeptColumn> Database::keptColumns()
{
    QHash<QString, KeptColumn> found;
    each(u"SELECT extra_data FROM plots WHERE extra_data IS NOT NULL"_s, {}, [&](const QVariantList &r) {
        const QJsonObject kept = QJsonDocument::fromJson(r[0].toString().toUtf8()).object();
        for (auto it = kept.begin(); it != kept.end(); ++it) {
            const QString value = cellText(it.value().toVariant()).trimmed();
            KeptColumn &column = found[it.key()];
            if (isNoValue(value))
                continue;
            if (column.values++ == 0)
                column.example = value;
            bool number = false;
            const double d = value.toDouble(&number);
            column.numbers += number && std::isfinite(d);
        }
    });
    QList<KeptColumn> columns;
    for (auto it = found.begin(); it != found.end(); ++it) {
        it->name = it.key();
        columns << *it;
    }
    QCollator order;
    order.setNumericMode(true); // day 9 before day 10
    std::sort(columns.begin(), columns.end(), [&](const auto &a, const auto &b) { return order.compare(a.name, b.name) < 0; });
    return columns;
}

Database::KeptResult Database::keptToTraits(const QHash<QString, QString> &traitOf, const QList<QVariantMap> &newTraits,
                                            QStringList *warnings)
{
    KeptResult result;
    importTransaction([&] {
        for (const QVariantMap &trait : newTraits)
            save(u"traits"_s, 0, trait);
        QHash<QString, Trait> byCode;
        for (const Trait &t : traits())
            byCode.insert(t.code, t);
        QSet<QString> used;
        for (const QString &code : traitOf) {
            if (!byCode.contains(code))
                throw Error(u"There is no trait %1."_s.arg(code));
            if (used.contains(code))
                throw Error(u"Two columns are matched to the trait %1."_s.arg(code));
            used << code;
        }

        QList<qint64> plots; // read first, because the plots are changed below
        each(u"SELECT plot_id FROM plots WHERE extra_data IS NOT NULL"_s, {}, [&](const QVariantList &r) { plots << r[0].toLongLong(); });
        for (const qint64 plotId : std::as_const(plots)) {
            const Rows found = select(u"SELECT extra_data, plot_barcode FROM plots WHERE plot_id = ?"_s, {plotId});
            const QVariantList plot = found.value(0);
            QJsonObject kept = QJsonDocument::fromJson(plot.value(0).toString().toUtf8()).object();
            const int before = result.values;
            bool changed = false;
            for (const QString &column : kept.keys()) {
                const auto code = traitOf.constFind(column);
                if (code == traitOf.cend())
                    continue;
                const QString value = cellText(kept[column].toVariant()).trimmed();
                if (isNoValue(value)) {
                    kept.remove(column);
                    changed = true;
                    continue;
                }
                const Trait &trait = byCode[*code];
                bool number = false;
                const double d = value.toDouble(&number);
                const auto stay = [&](const QString &reason) {
                    ++result.stayed;
                    if (warnings)
                        *warnings << u"Plot %1: %2 = %3 stays as extra information, because %4."_s
                                         .arg(plot[1].toString(), *code, value, reason);
                };
                if (!trait.isText && !(number && std::isfinite(d))) {
                    stay(u"it is not a number"_s);
                    continue;
                }
                const Rows old = select(u"SELECT value_numeric, value_text FROM current_observations "
                                        u"WHERE plot_id = ? AND trait_id = ?"_s, {plotId, trait.id});
                if (!old.isEmpty()) {
                    const bool same = trait.isText ? old[0][1].toString() == value : old[0][0].isValid() && old[0][0].toDouble() == d;
                    if (!same) {
                        stay(u"the plot has another value for this trait"_s);
                        continue;
                    }
                } else {
                    if (!trait.isText && trait.outOfRange(d) && warnings)
                        *warnings << u"Plot %1: %2 = %3 is outside the valid range"_s.arg(plot[1].toString(), *code, value);
                    run(u"INSERT INTO observations (plot_id, trait_id, value_numeric, value_text, observer) "
                        u"VALUES (?, ?, ?, ?, 'wheatdb_import')"_s,
                        {plotId, trait.id, trait.isText ? QVariant() : QVariant(d), trait.isText ? QVariant(value) : QVariant()});
                    ++result.values;
                }
                kept.remove(column);
                changed = true;
            }
            if (changed) {
                run(u"UPDATE plots SET extra_data = ? WHERE plot_id = ?"_s,
                    {kept.isEmpty() ? QVariant() : QVariant(QString::fromUtf8(QJsonDocument(kept).toJson(QJsonDocument::Compact))), plotId});
            }
            result.plots += result.values > before;
        }
        log(u"Kept columns"_s, QStringList(used.cbegin(), used.cend()).first(std::min<qsizetype>(10, used.size())).join(u", "_s),
            u"%1 values of %2 plots became trait values"_s.arg(result.values).arg(result.plots));
    });
    return result;
}

Database::AccessionResult Database::compareAccessions(const Table &table)
{
    return readAccessions(table, true, false, nullptr);
}

Database::AccessionResult Database::importAccessions(const Table &table, const QString &source, bool overwrite,
                                                     QStringList *warnings)
{
    AccessionResult result;
    importTransaction([&] {
        result = readAccessions(table, overwrite, true, warnings);
        log(u"Import"_s, u"Accessions"_s,
            u"%1 lines added and %2 updated from %3 (%4)"_s.arg(result.added).arg(result.updated)
                .arg(source, overwrite ? u"overwrite"_s : u"merge"_s));
    });
    return result;
}

Database::AccessionResult Database::readAccessions(const Table &table, bool overwrite, bool write, QStringList *warnings)
{
    if (!table.columns.contains(u"designation"_s))
        throw Error(u"Choose the column with the accession names."_s);
    // What a line gets when nobody says otherwise, so it counts as blank.
    static const QHash<QString, QString> defaults{{u"species"_s, u"Triticum aestivum"_s},
                                                  {u"germplasm_type"_s, u"Breeding Line"_s}};
    QStringList columns;
    for (const ImportField &field : accessionFields()) {
        if (field.key != "designation"_L1 && table.columns.contains(field.key))
            columns << field.key;
    }
    QStringList extras;
    for (const QString &column : table.columns) {
        if (column.startsWith(extraPrefix))
            extras << column;
    }

    QHash<QString, QVariantMap> lines; // by designation
    QHash<QString, QString> names;     // designations and synonyms in lower case -> designation
    QSqlQuery query = run(u"SELECT * FROM germplasm"_s);
    const QSqlRecord record = query.record();
    while (query.next()) {
        QVariantMap line;
        for (int i = 0; i < record.count(); ++i)
            line.insert(record.fieldName(i), query.isNull(i) ? QVariant() : query.value(i));
        const QString designation = line[u"designation"_s].toString();
        names.insert(designation.toLower(), designation);
        lines.insert(designation, line);
    }
    query.finish();
    for (const QVariantMap &line : std::as_const(lines)) {
        for (const QString &synonym : nameList(line[u"synonyms"_s].toString())) {
            if (!names.contains(synonym.toLower()))
                names.insert(synonym.toLower(), line[u"designation"_s].toString());
        }
    }

    AccessionResult result;
    QSet<QString> seen;
    for (qsizetype i = 0; i < table.rows.size(); ++i) {
        const RowReader row(table, i);
        const QString designation = row.requiredText(u"designation"_s);
        if (seen.contains(designation))
            throw Error(u"Row %1: accession %2 is in the file twice."_s.arg(table.fileRows[i]).arg(designation));
        seen.insert(designation);
        const bool isNew = !lines.contains(designation);
        const QVariantMap old = lines.value(designation);
        QVariantMap values;
        QStringList replaced;
        const auto differs = [&](const QString &label, const QString &before, const QString &after) {
            replaced << u"%1: %2 → %3"_s.arg(label, before, after);
        };

        for (const QString &column : std::as_const(columns)) {
            const QString value = row.optionalText(column);
            const QString before = old.value(column).toString().trimmed();
            if (value.isEmpty() || value == before)
                continue;
            if (before.isEmpty() || before == defaults.value(column)) {
                values.insert(column, value);
                continue;
            }
            if (column == "synonyms"_L1) { // a line can have several, so a merge keeps all of them
                QStringList all = nameList(before);
                for (const QString &synonym : nameList(value)) {
                    if (!all.contains(synonym, Qt::CaseInsensitive))
                        all << synonym;
                }
                if (nameList(before).size() < all.size())
                    values.insert(column, all.join(u", "_s));
            }
            differs(column, before, value);
            if (overwrite)
                values.insert(column, value);
        }
        if (!extras.isEmpty()) {
            const QJsonObject before = QJsonDocument::fromJson(old.value(u"extra_data"_s).toString().toUtf8()).object();
            QJsonObject after = before;
            for (const QString &column : std::as_const(extras)) {
                const QString name = column.mid(extraPrefix.size());
                const QString value = row.optionalText(column), kept = before[name].toString();
                if (value.isEmpty() || value == kept)
                    continue;
                if (!kept.isEmpty())
                    differs(name, kept, value);
                if (kept.isEmpty() || overwrite)
                    after.insert(name, value);
            }
            if (after != before)
                values.insert(u"extra_data"_s, QString::fromUtf8(QJsonDocument(after).toJson(QJsonDocument::Compact)));
        }

        for (const QString &difference : std::as_const(replaced))
            result.differences << designation + u" — "_s + difference;
        isNew ? ++result.added : ++result.existing;
        if (!isNew && !values.isEmpty())
            ++result.updated;
        if (isNew && warnings) {
            QStringList candidates{designation};
            candidates += nameList(row.optionalText(u"synonyms"_s));
            for (const QString &name : std::as_const(candidates)) {
                const QString other = names.value(name.toLower());
                if (other.isEmpty())
                    continue;
                *warnings << u"Row %1: %2 was added as a new line, but may be the same as %3, which has the same name "
                             u"or synonym (%4)"_s.arg(table.fileRows[i]).arg(designation, other, name);
                break;
            }
        }
        if (!write)
            continue;
        if (isNew) {
            values.insert(u"designation"_s, designation);
            const QStringList marks(values.size(), u"?"_s);
            run(u"INSERT INTO germplasm (%1) VALUES (%2)"_s.arg(values.keys().join(u", "_s), marks.join(u", "_s)),
                values.values());
        } else if (!values.isEmpty()) {
            QVariantList bound = values.values();
            bound << old[u"germplasm_id"_s];
            run(u"UPDATE germplasm SET %1 = ? WHERE germplasm_id = ?"_s.arg(values.keys().join(u" = ?, "_s)), bound);
            if (overwrite && !replaced.isEmpty())
                log(u"Edit"_s, u"Line "_s + designation, replaced.join(u"; "_s));
        }
    }
    return result;
}

int Database::importKasp(const QString &file, QStringList *warnings)
{
    const Table table = readTable(file);
    table.requireColumns({u"designation"_s, u"marker_name"_s, u"allele_call"_s});
    const QString plate = QFileInfo(file).fileName();
    static const QStringList noCall{u""_s, u"NTC"_s, u"Undetermined"_s, u"?"_s};

    int imported = 0;
    importTransaction([&] {
        for (qsizetype i = 0; i < table.rows.size(); ++i) {
            const RowReader row(table, i);
            const QString call = row.optionalText(u"allele_call"_s);
            if (noCall.contains(call))
                continue;
            const QVariant germplasmId =
                scalar(u"SELECT germplasm_id FROM germplasm WHERE designation = ?"_s,
                       {text(row.optionalText(u"designation"_s))});
            if (!germplasmId.isValid()) {
                if (warnings) {
                    *warnings << u"Row %1: line \"%2\" is not in the database, skipped"_s
                                     .arg(table.fileRows[i]).arg(row.optionalText(u"designation"_s));
                }
                continue;
            }

            const QString marker = row.requiredText(u"marker_name"_s);
            run(u"INSERT INTO markers (marker_name, assay_type) VALUES (?, 'KASP') "
               u"ON CONFLICT(marker_name) DO NOTHING"_s, {marker});
            const QVariant markerId =
                scalar(u"SELECT marker_id FROM markers WHERE marker_name = ?"_s, {marker});
            run(uR"(
                INSERT INTO genotype_calls (germplasm_id, marker_id, allele_call, genotyping_date, source_file)
                VALUES (?, ?, ?, ?, ?)
                ON CONFLICT(germplasm_id, marker_id) DO UPDATE SET
                    allele_call=excluded.allele_call, genotyping_date=excluded.genotyping_date,
                    source_file=excluded.source_file
            )"_s, {germplasmId, markerId, call, today(), plate});
            ++imported;
        }
        log(u"Import"_s, plate, u"%1 marker calls"_s.arg(imported));
    });
    return imported;
}

Table Database::labelData(qint64 trialId, PlotOrder order)
{
    static const QStringList names{
        u"plot_barcode"_s, u"plot_number"_s, u"designation"_s, u"entry_number"_s, u"rep"_s, u"block"_s,
        u"range_row"_s, u"pass_col"_s, u"check"_s, u"pedigree"_s, u"generation"_s, u"stage"_s, u"market_class"_s,
        u"trial_code"_s, u"trial_name"_s, u"harvest_year"_s, u"season"_s, u"trial_type"_s, u"location_code"_s,
        u"location_name"_s, u"planting_date"_s};
    const QString sorting = order == PlotOrder::Field ? u"p.range_row, p.pass_col"_s
        : order == PlotOrder::PlotNumber ? u"p.plot_number IS NULL, CAST(p.plot_number AS INTEGER), p.plot_number"_s
                                         : u"p.entry_number, p.rep"_s;
    const Rows rows = select(uR"(
        SELECT p.plot_barcode, p.plot_number, g.designation, p.entry_number, p.rep, p.block,
               p.range_row, p.pass_col, CASE WHEN p.is_check = 1 THEN 'Check' END, g.pedigree_string,
               g.filial_generation, g.stage, g.market_class, t.trial_code, t.trial_name, t.harvest_year,
               t.season, t.trial_type, l.location_code, l.location_name, t.planting_date, p.extra_data
        FROM plots p
        JOIN trials t ON p.trial_id = t.trial_id
        JOIN germplasm g ON p.germplasm_id = g.germplasm_id
        LEFT JOIN locations l ON t.location_id = l.location_id
        WHERE %1
        ORDER BY %2, p.plot_id
    )"_s.arg(trialId ? u"t.trial_id = %1"_s.arg(trialId) : u"p.plot_id IN (SELECT plot_id FROM temp.subset_plots)"_s,
             (trialId ? QString() : u"t.harvest_year DESC, t.trial_code, "_s) + sorting));
    if (rows.isEmpty())
        throw Error(trialId ? u"This trial has no plots."_s : u"There are no plots in the subset."_s);

    Table table;
    table.columns = names;
    QList<QJsonObject> extras;
    for (const QVariantList &row : rows) {
        extras << QJsonDocument::fromJson(row.last().toString().toUtf8()).object();
        for (const QString &name : extras.last().keys()) {
            if (!table.columns.contains(name))
                table.columns << name;
        }
    }
    for (qsizetype r = 0; r < rows.size(); ++r) {
        QList<QVariant> cells = rows[r].first(names.size());
        for (qsizetype c = names.size(); c < table.columns.size(); ++c)
            cells << extras[r].value(table.columns[c]).toVariant();
        table.rows << cells;
        table.fileRows << int(r) + 2;
    }
    return table;
}

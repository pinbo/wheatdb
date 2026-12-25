// Editing, lists, trials and analysis. Opening, upgrading and importing are in database.cpp.
#include "database.h"

#include <QJsonArray>
#include <QDate>
#include <QMap>
#include <QRegularExpression>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSqlRecord>

#include <cmath>
#include <limits>

using namespace Qt::StringLiterals;

namespace {

constexpr double missing = std::numeric_limits<double>::quiet_NaN();

struct TableInfo {
    QString id;
    QString label; // column that names a record in the history
    QString title;
};

const TableInfo &tableInfo(const QString &table)
{
    static const QHash<QString, TableInfo> tables{
        {u"germplasm"_s, {u"germplasm_id"_s, u"designation"_s, u"Line"_s}},
        {u"crosses"_s, {u"cross_id"_s, u"cross_code"_s, u"Cross"_s}},
        {u"trials"_s, {u"trial_id"_s, u"trial_code"_s, u"Trial"_s}},
        {u"seed_lots"_s, {u"seed_lot_id"_s, u"lot_barcode"_s, u"Seed lot"_s}},
        {u"locations"_s, {u"location_id"_s, u"location_code"_s, u"Location"_s}},
        {u"traits"_s, {u"trait_id"_s, u"trait_code"_s, u"Trait"_s}},
        {u"markers"_s, {u"marker_id"_s, u"marker_name"_s, u"Marker"_s}},
    };
    const auto it = tables.constFind(table);
    if (it == tables.cend())
        throw Error(u"Unknown table %1"_s.arg(table));
    return *it;
}

QString like(const QString &search)
{
    return u'%' + search.trimmed() + u'%';
}

QString shown(const QVariant &v)
{
    const QString s = cellText(v);
    return s.isEmpty() ? u"(blank)"_s : s;
}

// Highest number at the end of codes that start with prefix, plus one.
QString nextCode(const Rows &codes, const QString &prefix, int width)
{
    int last = 0;
    for (const QVariantList &row : codes) {
        bool ok = false;
        const int n = row[0].toString().mid(prefix.size()).toInt(&ok);
        if (ok)
            last = std::max(last, n);
    }
    return prefix + u"%1"_s.arg(last + 1, width, 10, QChar(u'0'));
}

// The plus sign keeps SQLite from going through the whole subset for every trial.
QString inSubset(bool subsetOnly)
{
    return subsetOnly ? u" AND +p.plot_id IN (SELECT plot_id FROM temp.subset_plots)"_s : QString();
}

QString idList(const QList<qint64> &ids)
{
    QStringList texts;
    for (qint64 id : ids)
        texts << QString::number(id);
    return texts.join(u',');
}

} // namespace

bool Trait::outOfRange(double value) const
{
    return (min.isValid() && value < min.toDouble()) || (max.isValid() && value > max.toDouble());
}

QString nextGeneration(const QString &generation)
{
    static const QRegularExpression pattern(u"^(BC\\d+F|F|DH)(\\d+)$"_s);
    const auto match = pattern.match(generation.trimmed());
    if (!match.hasMatch())
        return generation;
    return match.captured(1) + QString::number(match.captured(2).toInt() + 1);
}

MarkerMatch matchAllele(const QString &call, const QString &favorable)
{
    if (favorable.trimmed().isEmpty() || call.trimmed().isEmpty())
        return MarkerMatch::Unknown;
    const QString wanted = favorable.trimmed();
    static const QRegularExpression separator(u"[:/|]"_s);
    const QStringList alleles = call.split(separator);
    qsizetype hits = 0;
    for (const QString &allele : alleles)
        hits += allele.trimmed().compare(wanted, Qt::CaseInsensitive) == 0;
    if (hits == alleles.size())
        return MarkerMatch::Favorable;
    return hits > 0 ? MarkerMatch::Mixed : MarkerMatch::Unfavorable;
}

QList<double> selectionIndex(const Analysis &a)
{
    QList<double> index(a.entries.size(), 0);
    bool weighted = false;
    for (qsizetype t = 0; t < a.traits.size(); ++t) {
        const double weight = a.traits[t].weight;
        if (weight == 0)
            continue;
        weighted = true;
        double n = 0, sum = 0, squares = 0;
        for (const AnalysisEntry &e : a.entries) {
            if (std::isnan(e.means[t]))
                continue;
            ++n;
            sum += e.means[t];
        }
        const double mean = sum / n;
        for (const AnalysisEntry &e : a.entries) {
            if (!std::isnan(e.means[t]))
                squares += (e.means[t] - mean) * (e.means[t] - mean);
        }
        const double sd = n > 1 ? std::sqrt(squares / (n - 1)) : 0;
        for (qsizetype i = 0; i < a.entries.size(); ++i) {
            const double value = a.entries[i].means[t];
            index[i] += std::isnan(value) ? missing : (sd > 0 ? weight * (value - mean) / sd : 0);
        }
    }
    if (!weighted)
        index.fill(missing);
    return index;
}

// ---- lists ----

void Database::germplasm(const RowSink &sink, const QString &search, const QString &stage, const QString &status)
{
    const QString q = like(search);
    each(uR"(
        SELECT g.germplasm_id, g.designation, g.germplasm_type, g.filial_generation, g.stage, g.status,
               f.designation, m.designation, g.pedigree_string, g.market_class, g.accession_number, g.notes,
               g.species, g.synonyms, g.population, g.organization, g.variety_name, g.country_of_origin, g.extra_data
        FROM germplasm g
        LEFT JOIN germplasm f ON g.female_parent_id = f.germplasm_id
        LEFT JOIN germplasm m ON g.male_parent_id = m.germplasm_id
        WHERE (g.designation LIKE ? OR g.pedigree_string LIKE ? OR g.filial_generation LIKE ?
               OR g.accession_number LIKE ? OR g.synonyms LIKE ? OR g.variety_name LIKE ?)
          AND (? = '' OR g.stage = ?) AND (? = '' OR g.status = ?)
        ORDER BY g.designation
    )"_s, {q, q, q, q, q, q, stage + u""_s, stage + u""_s, status + u""_s, status + u""_s}, sink);
}

Rows Database::germplasm(const QString &search, const QString &stage, const QString &status)
{
    Rows rows;
    germplasm([&rows](const QVariantList &row) { rows << row; }, search, stage, status);
    return rows;
}

void Database::crosses(const RowSink &sink, const QString &search)
{
    const QString q = like(search);
    each(uR"(
        SELECT c.cross_id, c.cross_code, f.designation, m.designation, c.cross_type, c.pollination_date,
               c.seeds_harvested, r.designation, r.pedigree_string, c.notes
        FROM crosses c
        JOIN germplasm f ON c.female_germplasm_id = f.germplasm_id
        JOIN germplasm m ON c.male_germplasm_id = m.germplasm_id
        LEFT JOIN germplasm r ON c.resulting_germplasm_id = r.germplasm_id
        WHERE c.cross_code LIKE ? OR f.designation LIKE ? OR m.designation LIKE ? OR r.designation LIKE ?
        ORDER BY c.cross_id DESC
    )"_s, {q, q, q, q}, sink);
}

Rows Database::trials()
{
    return select(uR"(
        SELECT t.trial_id, t.trial_code, t.harvest_year, t.trial_name, t.trial_type, l.location_name,
               t.season, t.experimental_design, t.planting_date, t.harvest_date,
               (SELECT COUNT(*) FROM plots p WHERE p.trial_id = t.trial_id)
        FROM trials t LEFT JOIN locations l ON t.location_id = l.location_id
        ORDER BY t.harvest_year DESC, t.trial_code
    )"_s);
}

void Database::inventory(const RowSink &sink, const QString &search, bool hideDepleted)
{
    const QString q = like(search);
    each(uR"(
        SELECT s.seed_lot_id, s.lot_barcode, g.designation, s.harvest_year, s.storage_location,
               s.current_weight_g, s.initial_weight_g, s.kernel_count, ROUND(s.tkw_g, 2),
               s.germination_pct, s.seed_treatment, s.notes
        FROM seed_lots s JOIN germplasm g ON s.germplasm_id = g.germplasm_id
        WHERE (s.lot_barcode LIKE ? OR g.designation LIKE ? OR s.storage_location LIKE ?)
          AND (? = 0 OR s.is_depleted = 0)
        ORDER BY s.harvest_year DESC, g.designation
    )"_s, {q, q, q, hideDepleted ? 1 : 0}, sink);
}

void Database::markerCalls(const RowSink &sink, const QString &search)
{
    const QString q = like(search);
    each(uR"(
        SELECT gc.call_id, g.designation, m.gene_or_qtl, m.marker_name, m.chromosome,
               gc.allele_call, m.favorable_allele, gc.genotyping_date, gc.source_file
        FROM genotype_calls gc
        JOIN germplasm g ON gc.germplasm_id = g.germplasm_id
        JOIN markers m ON gc.marker_id = m.marker_id
        WHERE g.designation LIKE ? OR m.marker_name LIKE ? OR m.gene_or_qtl LIKE ?
        ORDER BY g.designation, m.chromosome, m.marker_name
    )"_s, {q, q, q}, sink);
}

Rows Database::markersCalled(const QString &search)
{
    const QString q = like(search);
    return select(uR"(
        SELECT m.marker_id, m.marker_name, m.favorable_allele FROM markers m
        WHERE EXISTS (SELECT 1 FROM genotype_calls gc JOIN germplasm g ON gc.germplasm_id = g.germplasm_id
                      WHERE gc.marker_id = m.marker_id
                        AND (g.designation LIKE ? OR m.marker_name LIKE ? OR m.gene_or_qtl LIKE ?))
        ORDER BY m.chromosome, m.marker_name
    )"_s, {q, q, q});
}

Rows Database::locations()
{
    return select(u"SELECT location_id, location_code, location_name, environment_type, latitude, "
                   "longitude, notes FROM locations ORDER BY location_code"_s);
}

Rows Database::locationList()
{
    return select(u"SELECT location_id, location_name, location_code, country_code, country_name, program, "
                   "location_type, latitude, longitude, altitude, noaa_station_id "
                   "FROM locations ORDER BY location_name"_s);
}

Rows Database::traitList()
{
    return select(u"SELECT trait_id, trait_name, trait_code, protocol_notes, category, unit, data_type, "
                   "min_valid, max_valid, index_weight, ontology_id FROM traits ORDER BY category, trait_name"_s);
}

Rows Database::markerList()
{
    return select(u"SELECT marker_id, marker_name, gene_or_qtl, chromosome, position_bp, "
                   "favorable_allele, assay_type FROM markers ORDER BY chromosome, marker_name"_s);
}

void Database::history(const RowSink &sink, const QString &search)
{
    const QString q = like(search);
    each(u"SELECT change_id, changed_at, action, item, details FROM change_log "
                   "WHERE action LIKE ? OR item LIKE ? OR details LIKE ? "
                   "ORDER BY change_id DESC"_s, {q, q, q}, sink);
}

Rows Database::progeny(qint64 id)
{
    return select(u"SELECT germplasm_id, designation, germplasm_type, filial_generation, stage, status, "
                   "pedigree_string FROM germplasm WHERE female_parent_id = ? OR male_parent_id = ? "
                   "ORDER BY designation"_s, {id, id});
}

Rows Database::performance(qint64 id)
{
    return select(uR"(
        SELECT MIN(o.observation_id), t.harvest_year, t.trial_code, l.location_name, tr.trait_name, tr.unit,
               ROUND(AVG(o.value_numeric), 2), COUNT(*),
               ROUND((SELECT AVG(o2.value_numeric) FROM current_observations o2
                      JOIN plots p2 ON o2.plot_id = p2.plot_id
                      WHERE p2.trial_id = t.trial_id AND o2.trait_id = tr.trait_id AND o2.is_outlier = 0), 2)
        FROM plots p
        JOIN trials t ON p.trial_id = t.trial_id
        LEFT JOIN locations l ON t.location_id = l.location_id
        JOIN current_observations o ON o.plot_id = p.plot_id AND o.is_outlier = 0
        JOIN traits tr ON o.trait_id = tr.trait_id
        WHERE p.germplasm_id = ? AND o.value_numeric IS NOT NULL
        GROUP BY t.trial_id, tr.trait_id
        ORDER BY t.harvest_year DESC, t.trial_code, tr.trait_name
    )"_s, {id});
}

QHash<qint64, Database::LineUse> Database::lineUse()
{
    QHash<qint64, LineUse> use;
    const auto collect = [&](const QString &sql, QString LineUse::*text) {
        each(sql, {}, [&](const QVariantList &r) {
            QString &list = use[r[0].toLongLong()].*text;
            if (!list.isEmpty())
                list += u", "_s;
            list += r[1].toString();
        });
    };
    collect(u"SELECT x.germplasm_id, t.trial_code FROM (SELECT DISTINCT germplasm_id, trial_id FROM plots) x "
             "JOIN trials t ON t.trial_id = x.trial_id ORDER BY t.harvest_year DESC, t.trial_code"_s, &LineUse::trials);
    collect(u"SELECT x.germplasm_id, t.trait_code FROM (SELECT DISTINCT p.germplasm_id, o.trait_id FROM plots p "
             "CROSS JOIN observations o ON o.plot_id = p.plot_id) x "
             "JOIN traits t ON t.trait_id = x.trait_id ORDER BY t.trait_code"_s, &LineUse::traits);
    return use;
}

Database::LineTrials Database::lineTrials(const QList<qint64> &ids)
{
    LineTrials result;
    QJsonArray array;
    for (qint64 id : ids)
        array << id;
    const QString chosen = QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
    QHash<std::pair<qint64, qint64>, qsizetype> rowOfPair; // by line and trial
    QSet<qint64> lines, trials;
    each(uR"(
        SELECT g.germplasm_id, t.trial_id, g.designation, t.harvest_year, t.trial_code, l.location_name, COUNT(*)
        FROM json_each(?) j
        CROSS JOIN germplasm g ON g.germplasm_id = j.value
        CROSS JOIN plots p ON p.germplasm_id = g.germplasm_id
        CROSS JOIN trials t ON t.trial_id = p.trial_id
        LEFT JOIN locations l ON l.location_id = t.location_id
        GROUP BY g.germplasm_id, t.trial_id
        ORDER BY g.designation, t.harvest_year DESC, t.trial_code
    )"_s, {chosen}, [&](const QVariantList &r) {
        rowOfPair.insert({r[0].toLongLong(), r[1].toLongLong()}, result.rows.size());
        lines.insert(r[0].toLongLong());
        trials.insert(r[1].toLongLong());
        result.plots += r[6].toLongLong();
        result.rows << r.sliced(1);
    });
    result.lines = lines.size();
    result.trials = trials.size();

    const Rows values = select(uR"(
        SELECT p.germplasm_id, p.trial_id, o.trait_id, AVG(o.value_numeric), GROUP_CONCAT(DISTINCT o.value_text)
        FROM json_each(?) j
        CROSS JOIN plots p ON p.germplasm_id = j.value
        CROSS JOIN observations o ON o.plot_id = p.plot_id
        WHERE o.is_outlier = 0 AND o.observation_id = (SELECT MAX(x.observation_id) FROM observations x
                                                       WHERE x.plot_id = o.plot_id AND x.trait_id = o.trait_id)
        GROUP BY p.germplasm_id, p.trial_id, o.trait_id
    )"_s, {chosen});
    QSet<qint64> used;
    for (const QVariantList &v : values)
        used.insert(v[2].toLongLong());
    QHash<qint64, qsizetype> column;
    for (const Trait &t : traits()) {
        if (used.contains(t.id)) {
            column.insert(t.id, 6 + result.traits.size());
            result.traits << t;
        }
    }
    for (QVariantList &row : result.rows)
        row.resize(6 + result.traits.size());
    for (const QVariantList &v : values) {
        result.rows[rowOfPair[{v[0].toLongLong(), v[1].toLongLong()}]][column[v[2].toLongLong()]] =
            v[3].isNull() ? v[4] : QVariant(QString::number(v[3].toDouble(), 'g', 6).toDouble());
    }
    return result;
}

Rows Database::genotypes(qint64 id)
{
    return select(u"SELECT gc.call_id, m.gene_or_qtl, m.marker_name, m.chromosome, gc.allele_call, "
                   "m.favorable_allele, gc.genotyping_date FROM genotype_calls gc "
                   "JOIN markers m ON gc.marker_id = m.marker_id WHERE gc.germplasm_id = ? "
                   "ORDER BY m.chromosome, m.marker_name"_s, {id});
}

Rows Database::seedOf(qint64 id)
{
    return select(u"SELECT seed_lot_id, lot_barcode, harvest_year, storage_location, current_weight_g, "
                   "germination_pct FROM seed_lots WHERE germplasm_id = ? ORDER BY harvest_year DESC"_s, {id});
}

Rows Database::seedTransactions(qint64 id)
{
    return select(u"SELECT transaction_id, transaction_date, change_g, balance_g, reason "
                   "FROM seed_transactions WHERE seed_lot_id = ? ORDER BY transaction_id DESC"_s, {id});
}

QStringList Database::designations()
{
    QStringList list;
    for (const QVariantList &row : select(u"SELECT designation FROM germplasm ORDER BY designation"_s))
        list << row[0].toString();
    return list;
}

QList<Trait> Database::traits()
{
    QList<Trait> list;
    for (const QVariantList &r : select(u"SELECT trait_id, trait_code, trait_name, unit, data_type, min_valid, "
                                         "max_valid, index_weight, ontology_id FROM traits ORDER BY trait_id"_s)) {
        const QString type = r[4].toString();
        list << Trait{r[0].toLongLong(), r[1].toString(), r[2].toString(), r[3].toString(),
                      type == "TEXT"_L1 || type == "CATEGORICAL"_L1, r[5], r[6], r[7].toDouble(), r[8].toString()};
    }
    return list;
}

qint64 Database::germplasmId(const QString &designation)
{
    return scalar(u"SELECT germplasm_id FROM germplasm WHERE designation = ?"_s, {designation + u""_s}).toLongLong();
}

PedigreeGraph Database::pedigrees()
{
    QList<PedigreeGraph::LineRecord> lines;
    for (const QVariantList &r : select(u"SELECT germplasm_id, designation, pedigree_string, female_parent_id, "
                                         "male_parent_id, cross_type, germplasm_type, filial_generation, stage "
                                         "FROM germplasm ORDER BY designation"_s)) {
        QStringList info;
        for (int i : {6, 7, 8, 2}) {
            if (!r[i].toString().isEmpty())
                info << r[i].toString();
        }
        lines << PedigreeGraph::LineRecord{r[0].toLongLong(), r[1].toString(), r[2].toString(), r[3].toLongLong(),
                                           r[4].toLongLong(), r[5].toString(), info.join(u'\n')};
    }
    return PedigreeGraph(lines);
}

QList<qint64> Database::entriesOf(qint64 trialId)
{
    QList<qint64> ids;
    for (const QVariantList &r : select(u"SELECT DISTINCT germplasm_id FROM plots WHERE trial_id = ?"_s, {trialId}))
        ids << r[0].toLongLong();
    return ids;
}

QString Database::nextCrossCode()
{
    const QString prefix = QDate::currentDate().toString(u"yy"_s) + u"X-"_s;
    return nextCode(select(u"SELECT cross_code FROM crosses WHERE cross_code LIKE ?"_s, {prefix + u'%'}), prefix, 3);
}

QString Database::nextLotBarcode()
{
    const QString prefix = QDate::currentDate().toString(u"'LOT'yy-"_s);
    return nextCode(select(u"SELECT lot_barcode FROM seed_lots WHERE lot_barcode LIKE ?"_s, {prefix + u'%'}), prefix, 5);
}

// ---- editing ----

QVariantMap Database::record(const QString &table, qint64 id)
{
    QSqlQuery query = run(u"SELECT * FROM %1 WHERE %2 = ?"_s.arg(table, tableInfo(table).id), {id});
    if (!query.next())
        throw Error(u"This record no longer exists."_s);
    QVariantMap map;
    const auto names = query.record();
    for (int i = 0; i < names.count(); ++i)
        map.insert(names.fieldName(i), query.isNull(i) ? QVariant() : query.value(i));
    return map;
}

qint64 Database::save(const QString &table, qint64 id, const QVariantMap &values)
{
    const TableInfo &info = tableInfo(table);
    if (values.isEmpty())
        return id;
    transaction([&] {
        QStringList details;
        QString name = values.value(info.label).toString();
        if (id == 0) {
            const QStringList columns = values.keys();
            const QStringList marks(columns.size(), u"?"_s);
            id = scalar(u"INSERT INTO %1 (%2) VALUES (%3) RETURNING %4"_s.arg(
                            table, columns.join(u", "_s), marks.join(u", "_s), info.id),
                        values.values()).toLongLong();
            log(u"Add"_s, info.title + u' ' + name);
            return;
        }
        const QVariantMap old = record(table, id);
        if (name.isEmpty())
            name = old.value(info.label).toString();
        QStringList columns;
        QVariantList changed;
        for (auto it = values.cbegin(); it != values.cend(); ++it) {
            const QVariant before = old.value(it.key());
            const bool same = before.isValid() == it.value().isValid()
                && (cellText(before) == cellText(it.value())
                    || (before.typeId() != QMetaType::QString && it.value().typeId() != QMetaType::QString
                        && before.toDouble() == it.value().toDouble()));
            if (same)
                continue;
            columns << it.key() + u" = ?"_s;
            changed << it.value();
            details << u"%1: %2 → %3"_s.arg(it.key(), shown(before), shown(it.value()));
        }
        if (columns.isEmpty())
            return;
        changed << id;
        run(u"UPDATE %1 SET %2 WHERE %3 = ?"_s.arg(table, columns.join(u", "_s), info.id), changed);
        log(u"Edit"_s, info.title + u' ' + name, details.join(u"; "_s));
    });
    return id;
}

void Database::remove(const QString &table, qint64 id)
{
    const TableInfo &info = tableInfo(table);
    const QString name = record(table, id).value(info.label).toString();
    try {
        transaction([&] {
            if (table == "trials"_L1) {
                run(u"DELETE FROM observations WHERE plot_id IN (SELECT plot_id FROM plots WHERE trial_id = ?)"_s, {id});
                run(u"DELETE FROM plots WHERE trial_id = ?"_s, {id});
            }
            run(u"DELETE FROM %1 WHERE %2 = ?"_s.arg(table, info.id), {id});
            log(u"Delete"_s, info.title + u' ' + name);
        });
    } catch (const Error &e) {
        if (e.message().contains("FOREIGN KEY"_L1))
            throw Error(u"%1 %2 cannot be deleted because other records use it."_s.arg(info.title, name));
        throw;
    }
}

qint64 Database::saveLocation(qint64 id, QVariantMap values)
{
    const auto inRange = [&](const QString &column, const QString &label, double limit) {
        const QVariant v = values.value(column);
        if (v.isValid() && std::abs(v.toDouble()) > limit)
            throw Error(u"%1 must be between -%2 and %2."_s.arg(label).arg(limit));
    };
    inRange(u"latitude"_s, u"Latitude"_s, 90);
    inRange(u"longitude"_s, u"Longitude"_s, 180);
    if (values.value(u"country_code"_s).isValid())
        values[u"country_code"_s] = values[u"country_code"_s].toString().toUpper();
    if (values.contains(u"location_type"_s)) {
        const QString type = values[u"location_type"_s].toString();
        const bool allowed = QStringList{u"Field"_s, u"Greenhouse"_s, u"Growth Chamber"_s, u"Lab"_s}.contains(type);
        values.insert(u"environment_type"_s, allowed ? type
                          : type == "Screenhouse"_L1 ? u"Greenhouse"_s
                          : type == "Storage"_L1     ? u"Lab"_s : u"Field"_s);
    } else if (id == 0) {
        values.insert(u"location_type"_s, u"Field"_s);
        values.insert(u"environment_type"_s, u"Field"_s);
    }
    return save(u"locations"_s, id, values);
}

int Database::importLocations(const QString &file)
{
    const Table table = readTable(file);
    const auto find = [&](const QStringList &names) {
        for (qsizetype i = 0; i < table.columns.size(); ++i) {
            if (names.contains(table.columns[i].trimmed(), Qt::CaseInsensitive))
                return table.columns[i];
        }
        return QString();
    };
    const QString name = find({u"Name"_s, u"location_name"_s});
    const QString code = find({u"Abbreviation"_s, u"location_code"_s});
    if (name.isEmpty() || code.isEmpty())
        throw Error(u"The file needs the columns Name and Abbreviation."_s);
    struct Column { QString file, database; bool number; };
    QList<Column> columns;
    for (const Column &c : {Column{u"Country Code"_s, u"country_code"_s, false},
                            Column{u"Country Name"_s, u"country_name"_s, false},
                            Column{u"Program"_s, u"program"_s, false}, Column{u"Type"_s, u"location_type"_s, false},
                            Column{u"Latitude"_s, u"latitude"_s, true}, Column{u"Longitude"_s, u"longitude"_s, true},
                            Column{u"Altitude"_s, u"altitude"_s, true},
                            Column{u"NOAA Station ID"_s, u"noaa_station_id"_s, false}}) {
        const QString found = find({c.file, c.database});
        if (!found.isEmpty())
            columns << Column{found, c.database, c.number};
    }
    transaction([&] {
        for (qsizetype i = 0; i < table.rows.size(); ++i) {
            const auto fail = [&](const QString &problem) {
                throw Error(u"Row %1: %2"_s.arg(table.fileRows[i]).arg(problem));
            };
            QVariantMap values{{u"location_name"_s, cellText(table.at(i, name)).trimmed()},
                               {u"location_code"_s, cellText(table.at(i, code)).trimmed()}};
            if (values[u"location_name"_s].toString().isEmpty() || values[u"location_code"_s].toString().isEmpty())
                fail(u"Name and Abbreviation cannot be empty"_s);
            for (const Column &c : std::as_const(columns)) {
                const QString text = cellText(table.at(i, c.file)).trimmed();
                if (text.isEmpty())
                    continue; // blank cells change nothing
                bool ok = true;
                const QVariant value = c.number ? QVariant(text.toDouble(&ok)) : QVariant(text);
                if (!ok || (c.number && !std::isfinite(value.toDouble())))
                    fail(u"%1 is not a number: \"%2\""_s.arg(c.file, text));
                values.insert(c.database, value);
            }
            try {
                saveLocation(scalar(u"SELECT location_id FROM locations WHERE location_code = ?"_s,
                                    {values[u"location_code"_s]}).toLongLong(), values);
            } catch (const Error &e) {
                fail(e.message());
            }
        }
    });
    return int(table.rows.size());
}

void Database::setStage(const QList<qint64> &ids, const QString &stage, const QString &status)
{
    QVariantMap values;
    if (!stage.isEmpty())
        values.insert(u"stage"_s, stage);
    if (!status.isEmpty())
        values.insert(u"status"_s, status);
    transaction([&] {
        for (qint64 id : ids)
            save(u"germplasm"_s, id, values);
    });
}

int Database::deriveLines(const QList<qint64> &parentIds, int perParent, const QString &generation,
                          const QString &stage)
{
    int created = 0;
    transaction([&] {
        for (qint64 parentId : parentIds) {
            const QVariantMap parent = record(u"germplasm"_s, parentId);
            const QString name = parent.value(u"designation"_s).toString();
            const QString type = parent.value(u"germplasm_type"_s).toString();
            int number = 0;
            for (int i = 0; i < perParent; ++i) {
                QString designation;
                do {
                    designation = u"%1-%2"_s.arg(name).arg(++number);
                } while (germplasmId(designation) != 0);
                save(u"germplasm"_s, 0, {
                    {u"designation"_s, designation},
                    {u"germplasm_type"_s, type == "DH Line"_L1 ? type : u"Breeding Line"_s},
                    {u"filial_generation"_s, generation.isEmpty()
                        ? nextGeneration(parent.value(u"filial_generation"_s).toString()) : generation},
                    {u"female_parent_id"_s, parentId},
                    {u"cross_type"_s, u"Self/Selection"_s},
                    {u"backcross_generation"_s, parent.value(u"backcross_generation"_s)},
                    {u"pedigree_string"_s, parent.value(u"pedigree_string"_s)},
                    {u"market_class"_s, parent.value(u"market_class"_s)},
                    {u"stage"_s, stage.isEmpty() ? QVariant() : QVariant(stage)},
                    {u"status"_s, u"Active"_s},
                });
                ++created;
            }
        }
    });
    return created;
}

// ---- trials ----

QVariant Database::locationId(const QString &code, const QString &name, const QString &environment)
{
    return scalar(uR"(
        INSERT INTO locations (location_code, location_name, environment_type, location_type)
        VALUES (?, ?, ?, ?)
        ON CONFLICT(location_code) DO UPDATE SET location_name=excluded.location_name
        RETURNING location_id
    )"_s, {code, name + u""_s, environment, environment});
}

qint64 Database::createTrial(const TrialInfo &trial, const DesignSpec &design, const QList<qint64> &entryIds)
{
    if (trial.code.isEmpty() || trial.locationCode.isEmpty())
        throw Error(u"Trial code and location are required."_s);
    if (design.entries != entryIds.size())
        throw Error(u"The design does not match the entry list."_s);
    const QList<PlannedPlot> plots = makeDesign(design);
    if (scalar(u"SELECT 1 FROM trials WHERE trial_code = ?"_s, {trial.code}).isValid())
        throw Error(u"Trial %1 already exists."_s.arg(trial.code));

    qint64 trialId = 0;
    transaction([&] {
        QVariant location = scalar(u"SELECT location_id FROM locations WHERE location_code = ?"_s, {trial.locationCode});
        if (!location.isValid()) {
            location = locationId(trial.locationCode, trial.locationName.isEmpty() ? trial.locationCode
                                                                                   : trial.locationName,
                                  trial.environment);
        }
        trialId = save(u"trials"_s, 0, {
            {u"trial_code"_s, trial.code}, {u"trial_name"_s, trial.name + u""_s},
            {u"harvest_year"_s, trial.harvestYear}, {u"season"_s, trial.season + u""_s},
            {u"trial_type"_s, trial.type + u""_s}, {u"location_id"_s, location},
            {u"experimental_design"_s, design.description()}});
        for (const PlannedPlot &p : plots) {
            run(u"INSERT INTO plots (plot_barcode, trial_id, germplasm_id, entry_number, is_check, rep, block, "
                 "range_row, pass_col, plot_number) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"_s,
                {u"%1-%2"_s.arg(trial.code).arg(p.number), trialId, entryIds[p.entry], p.entry + 1,
                 design.checks.contains(p.entry) ? 1 : 0, p.rep, p.block ? QVariant(p.block) : QVariant(),
                 p.range, p.pass, QString::number(p.number)});
        }
    });
    return trialId;
}

TrialInfo Database::trialInfo(qint64 trialId)
{
    const Rows rows = select(uR"(
        SELECT t.trial_code, t.trial_name, t.harvest_year, t.season, t.trial_type,
               l.location_code, l.location_name, l.environment_type
        FROM trials t LEFT JOIN locations l ON t.location_id = l.location_id WHERE t.trial_id = ?
    )"_s, {trialId});
    if (rows.isEmpty())
        throw Error(u"This trial no longer exists."_s);
    const QVariantList &r = rows[0];
    return {r[0].toString(), r[1].toString(), r[2].toInt(), r[3].toString(), r[4].toString(),
            r[5].toString(), r[6].toString(), r[7].toString()};
}

TrialGrid Database::trialGrid(qint64 trialId)
{
    TrialGrid grid;
    grid.plots = select(uR"(
        SELECT p.plot_id, p.plot_barcode, p.entry_number, g.designation, g.pedigree_string, p.is_check,
               p.rep, p.block, p.range_row, p.pass_col, p.plot_number
        FROM plots p JOIN germplasm g ON p.germplasm_id = g.germplasm_id
        WHERE p.trial_id = ? ORDER BY p.range_row, p.pass_col, p.plot_id
    )"_s, {trialId});
    for (const QVariantList &r : select(u"SELECT plot_id, extra_data FROM plots WHERE trial_id = ? "
                                        "AND extra_data IS NOT NULL"_s, {trialId})) {
        const QVariantMap values = QJsonDocument::fromJson(r[1].toString().toUtf8()).object().toVariantMap();
        grid.extras.insert(r[0].toLongLong(), values);
        for (const QString &name : values.keys()) {
            if (!grid.extraColumns.contains(name))
                grid.extraColumns << name;
        }
    }
    QSet<qint64> used;
    for (const QVariantList &r : select(uR"(
             SELECT o.plot_id, o.trait_id, COALESCE(o.value_numeric, o.value_text), o.is_outlier
             FROM plots p JOIN current_observations o ON o.plot_id = p.plot_id
             WHERE p.trial_id = ?
         )"_s, {trialId})) {
        if (!r[2].isValid())
            continue;
        used.insert(r[1].toLongLong());
        grid.values.insert({r[0].toLongLong(), r[1].toLongLong()}, {r[2], r[3].toBool()});
    }
    for (const Trait &t : traits()) {
        if (used.contains(t.id))
            grid.traits << t;
    }
    return grid;
}

void Database::setObservation(qint64 plotId, qint64 traitId, const QString &input)
{
    const QString value = input.trimmed();
    transaction([&] {
        const QVariantMap trait = record(u"traits"_s, traitId);
        const QString type = trait.value(u"data_type"_s).toString();
        const bool isText = type == "TEXT"_L1 || type == "CATEGORICAL"_L1;
        const QString item = scalar(u"SELECT plot_barcode FROM plots WHERE plot_id = ?"_s, {plotId}).toString()
            + u' ' + trait.value(u"trait_code"_s).toString();
        const Rows old = select(u"SELECT observation_id, COALESCE(value_numeric, value_text) "
                                 "FROM current_observations WHERE plot_id = ? AND trait_id = ?"_s, {plotId, traitId});
        QVariant number;
        if (!isText && !value.isEmpty()) {
            bool ok = false;
            const double d = value.toDouble(&ok);
            if (!ok || !std::isfinite(d))
                throw Error(u"\"%1\" is not a number."_s.arg(value));
            number = d;
        }
        const QVariant textValue = isText && !value.isEmpty() ? QVariant(value) : QVariant();
        if (value.isEmpty()) {
            // Remove every recorded value, so that an older one does not reappear.
            run(u"DELETE FROM observations WHERE plot_id = ? AND trait_id = ?"_s, {plotId, traitId});
        } else if (old.isEmpty()) {
            run(u"INSERT INTO observations (plot_id, trait_id, value_numeric, value_text, observer) "
                 "VALUES (?, ?, ?, ?, 'manual')"_s, {plotId, traitId, number, textValue});
        } else {
            run(u"UPDATE observations SET value_numeric = ?, value_text = ? WHERE observation_id = ?"_s,
                {number, textValue, old[0][0]});
        }
        log(u"Edit"_s, item, u"%1 → %2"_s.arg(old.isEmpty() ? u"(blank)"_s : shown(old[0][1]),
                                             value.isEmpty() ? u"(blank)"_s : value));
    });
}

void Database::setOutlier(qint64 plotId, qint64 traitId, bool outlier)
{
    transaction([&] {
        run(u"UPDATE observations SET is_outlier = ? WHERE observation_id = "
             "(SELECT MAX(observation_id) FROM observations WHERE plot_id = ? AND trait_id = ?)"_s,
            {outlier ? 1 : 0, plotId, traitId});
        log(u"Edit"_s, scalar(u"SELECT plot_barcode FROM plots WHERE plot_id = ?"_s, {plotId}).toString() + u' '
                + scalar(u"SELECT trait_code FROM traits WHERE trait_id = ?"_s, {traitId}).toString(),
            outlier ? u"marked as outlier"_s : u"outlier mark removed"_s);
    });
}

QList<Trait> Database::measuredTraits(const QList<qint64> &trialIds, bool subsetOnly)
{
    QList<Trait> measured;
    for (const Trait &t : traits()) {
        if (!t.isText && scalar(uR"(
                SELECT EXISTS (SELECT 1 FROM plots p JOIN current_observations o ON o.plot_id = p.plot_id
                               WHERE p.trial_id IN (%1) AND o.trait_id = ? AND o.value_numeric IS NOT NULL
                                 AND o.is_outlier = 0%2)
            )"_s.arg(idList(trialIds), inSubset(subsetOnly)), {t.id}).toBool())
            measured << t;
    }
    return measured;
}

Analysis Database::analyse(const QList<qint64> &trialIds, const QList<qint64> &traitIds, bool subsetOnly)
{
    Analysis result;
    struct TrialData {
        QString code;
        QHash<qint64, QList<PlotValue>> values; // by trait id
        int blocks = 0;
    };
    QList<TrialData> trials;
    QHash<qint64, int> entryIndex;
    QSet<qint64> usedTraits;
    const QString chosenTraits = traitIds.isEmpty() ? QString() : u" AND o.trait_id IN (%1)"_s.arg(idList(traitIds));

    for (qint64 trialId : trialIds) {
        TrialData data;
        data.code = record(u"trials"_s, trialId).value(u"trial_code"_s).toString();
        QHash<qint64, std::pair<int, int>> plots; // plot id -> entry, block
        QMap<QPair<int, int>, int> blocks;        // rep and block within rep
        each(uR"(
            SELECT p.plot_id, p.germplasm_id, g.designation, p.is_check, p.rep, p.block, g.stage, g.species
            FROM plots p JOIN germplasm g ON p.germplasm_id = g.germplasm_id WHERE p.trial_id = ?
        )"_s + inSubset(subsetOnly), {trialId}, [&](const QVariantList &p) {
            const qint64 germplasmId = p[1].toLongLong();
            if (!entryIndex.contains(germplasmId)) {
                entryIndex.insert(germplasmId, int(result.entries.size()));
                AnalysisEntry entry;
                entry.germplasmId = germplasmId;
                entry.designation = p[2].toString();
                entry.stage = p[6].toString();
                entry.species = p[7].toString();
                result.entries << entry;
            }
            const int index = entryIndex[germplasmId];
            AnalysisEntry &entry = result.entries[index];
            entry.check = entry.check || p[3].toBool();
            ++entry.plots;
            const QPair<int, int> key(p[4].toInt(), p[5].toInt());
            if (!blocks.contains(key))
                blocks.insert(key, int(blocks.size()));
            plots.insert(p[0].toLongLong(), {index, blocks[key]});
        });
        data.blocks = int(blocks.size());
        each(uR"(
            SELECT o.plot_id, o.trait_id, o.value_numeric, o.is_outlier
            FROM plots p JOIN current_observations o ON o.plot_id = p.plot_id
            WHERE p.trial_id = ? AND o.value_numeric IS NOT NULL
        )"_s + chosenTraits + inSubset(subsetOnly), {trialId}, [&](const QVariantList &o) {
            if (o[3].toBool()) {
                ++result.outliers;
                return;
            }
            const auto [entry, block] = plots[o[0].toLongLong()];
            data.values[o[1].toLongLong()] << PlotValue{entry, block, o[2].toDouble()};
            usedTraits.insert(o[1].toLongLong());
        });
        trials << data;
    }

    const int entries = int(result.entries.size());
    for (const Trait &trait : traits()) {
        if (trait.isText || !usedTraits.contains(trait.id))
            continue;
        QList<PlotValue> trialMeans;
        int trialsWithData = 0;
        Fit fit;
        for (qsizetype t = 0; t < trials.size(); ++t) {
            const QList<PlotValue> values = trials[t].values.value(trait.id);
            if (values.isEmpty())
                continue;
            ++trialsWithData;
            fit = fitEntries(values, entries, trials[t].blocks);
            if (!fit.connected) {
                result.notes << u"%1, %2: blocks share no lines, so means are not adjusted for blocks."_s
                                    .arg(trials[t].code, trait.code);
            }
            for (int e = 0; e < entries; ++e) {
                if (!std::isnan(fit.means[e]))
                    trialMeans << PlotValue{e, int(t), fit.means[e]};
            }
        }
        if (trialMeans.isEmpty())
            continue;
        if (trialsWithData > 1) {
            // Second stage: trials take the place of blocks.
            fit = fitEntries(trialMeans, entries, int(trials.size()));
            if (!fit.connected) {
                result.notes << u"%1: the trials share no lines, so means cannot be compared fairly between trials."_s
                                    .arg(trait.code);
            }
        }
        const qsizetype column = result.traits.size();
        result.traits << trait;
        result.fits << fit;
        for (int e = 0; e < entries; ++e) {
            result.entries[e].means.resize(column + 1);
            result.entries[e].means[column] = fit.means[e];
        }
    }
    return result;
}

// ---- seed ----

QList<ChartRecord> Database::chartRecords(const QList<qint64> &trialIds, const QList<qint64> &traitIds, int *outliers,
                                          bool subsetOnly)
{
    if (outliers)
        *outliers = 0;
    // Most texts are the same in many plots, which can then share one copy.
    QSet<QString> texts;
    const auto shared = [&texts](const QVariant &v) { return *texts.insert(v.toString()); };
    const QString chosen = idList(trialIds);
    QList<ChartRecord> records;
    QHash<qint64, qsizetype> places;
    each(uR"(
        SELECT p.plot_id, p.germplasm_id, p.plot_barcode, g.designation, t.trial_code, l.location_name,
               t.harvest_year, p.rep, p.block, g.species, g.stage, p.is_check
        FROM plots p
        JOIN trials t ON p.trial_id = t.trial_id
        JOIN germplasm g ON p.germplasm_id = g.germplasm_id
        LEFT JOIN locations l ON t.location_id = l.location_id
        WHERE p.trial_id IN (%1)%2 ORDER BY p.plot_id
    )"_s.arg(chosen, inSubset(subsetOnly)), {}, [&](const QVariantList &r) {
        places.insert(r[0].toLongLong(), records.size());
        records << ChartRecord{r[1].toLongLong(), r[2].toString(), shared(r[3]), shared(r[4]), shared(r[5]),
                               shared(r[6]), shared(r[7]), shared(r[8]), shared(r[9]), shared(r[10]),
                               r[11].toBool(), {}};
    });
    each(uR"(
        SELECT o.plot_id, o.trait_id, o.value_numeric, o.is_outlier
        FROM plots p JOIN current_observations o ON o.plot_id = p.plot_id
        WHERE p.trial_id IN (%1) AND o.trait_id IN (%2) AND o.value_numeric IS NOT NULL%3
    )"_s.arg(chosen, idList(traitIds), inSubset(subsetOnly)), {}, [&](const QVariantList &r) {
        if (!r[3].toBool())
            records[places[r[0].toLongLong()]].values.insert(r[1].toLongLong(), r[2].toDouble());
        else if (outliers)
            ++*outliers;
    });
    return records;
}

qint64 Database::addSeedLot(const QVariantMap &values, double weight)
{
    if (weight < 0)
        throw Error(u"The weight cannot be negative."_s);
    qint64 id = 0;
    transaction([&] {
        QVariantMap all = values;
        all.insert(u"initial_weight_g"_s, weight);
        all.insert(u"current_weight_g"_s, 0.0);
        id = save(u"seed_lots"_s, 0, all);
        if (weight > 0)
            adjustSeed(id, weight, u"Initial weight"_s);
    });
    return id;
}

void Database::adjustSeed(qint64 lotId, double change, const QString &reason)
{
    transaction([&] {
        const QVariantMap lot = record(u"seed_lots"_s, lotId);
        const double before = lot.value(u"current_weight_g"_s).toDouble();
        double balance = before + change;
        if (balance < -1e-6)
            throw Error(u"Only %1 g left in this lot."_s.arg(formatReal(before)));
        balance = balance < 1e-6 ? 0 : balance;
        run(u"UPDATE seed_lots SET current_weight_g = ?, is_depleted = ? WHERE seed_lot_id = ?"_s,
            {balance, balance == 0 ? 1 : 0, lotId});
        run(u"INSERT INTO seed_transactions (seed_lot_id, transaction_date, change_g, balance_g, reason) "
             "VALUES (?, ?, ?, ?, ?)"_s,
            {lotId, QDate::currentDate().toString(Qt::ISODate), change, balance, reason + u""_s});
        log(u"Seed"_s, lot.value(u"lot_barcode"_s).toString(),
            u"%1%2 g, balance %3 g. %4"_s.arg(change > 0 ? u"+"_s : QString(), formatReal(change),
                                             formatReal(balance), reason));
    });
}

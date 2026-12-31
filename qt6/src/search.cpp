// Finding plots and lines, and the subset that analysis, charts and labels can use.
#include "database.h"
#include "rowreader.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace {

using Test = SearchCondition::Test;

const QList<std::pair<Test, QString>> &tests()
{
    static const QList<std::pair<Test, QString>> list{
        {Test::Contains, u"contains"_s}, {Test::NotContains, u"does not contain"_s}, {Test::Is, u"is"_s},
        {Test::IsNot, u"is not"_s}, {Test::OneOf, u"is one of"_s}, {Test::NotOneOf, u"is none of"_s},
        {Test::AtLeast, u"is at least"_s}, {Test::AtMost, u"is at most"_s}, {Test::MoreThan, u"is more than"_s},
        {Test::LessThan, u"is less than"_s}, {Test::Between, u"is between"_s}, {Test::Blank, u"is blank"_s},
        {Test::NotBlank, u"is not blank"_s}};
    return list;
}

const QString anyColumn = u"any"_s; // key of the field for all columns of a table

// What a value is compared with
QVariant operand(const QString &text, const SearchField &field);

double numberIn(const QString &text, const SearchField &field)
{
    bool ok = false;
    const double value = text.trimmed().toDouble(&ok);
    if (!ok || !std::isfinite(value))
        throw Error(u"%1: \"%2\" is not a number."_s.arg(field.name, text.trimmed()));
    return value;
}

QVariant operand(const QString &text, const SearchField &field)
{
    if (!field.date)
        return field.number ? QVariant(numberIn(text, field)) : QVariant(text);
    const QDate date = readDate(text.trimmed());
    if (!date.isValid())
        throw Error(field.name + u": \""_s + text.trimmed() + u"\" is not a date. Type it as 2024-05-31."_s);
    return date.toString(Qt::ISODate);
}

QString jsonList(const QJsonArray &array)
{
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
}

// The condition in SQL, where expression gives the value. Blank values are not equal to anything.
QString conditionSql(const SearchField &field, const QString &expression, const SearchCondition &c, QVariantList *values)
{
    const QString text = c.value.trimmed();
    if (needsValue(c.test) && text.isEmpty())
        throw Error(u"%1: type a value, or remove the condition."_s.arg(field.name));
    const QString filled = u"COALESCE((%1), '')"_s.arg(expression);
    switch (c.test) {
    case Test::Contains:
    case Test::NotContains: {
        QStringList choices;
        for (QString choice : text.split(u'|', Qt::SkipEmptyParts)) {
            choice = choice.trimmed();
            if (choice.isEmpty())
                continue;
            choice.replace(u'\\', "\\\\"_L1).replace(u'%', "\\%"_L1).replace(u'_', "\\_"_L1);
            choices << u"%1 LIKE ? ESCAPE '\\'"_s.arg(filled);
            *values << u'%' + choice + u'%';
        }
        if (choices.isEmpty())
            throw Error(u"%1: type a value, or remove the condition."_s.arg(field.name));
        return (c.test == Test::Contains ? u"(%1)"_s : u"NOT (%1)"_s).arg(choices.join(" OR "_L1));
    }
    case Test::Is:
    case Test::IsNot:
        if (field.number || field.date) {
            *values << operand(text, field);
            return (c.test == Test::Is ? u"(%1) = ?"_s : u"(%1) IS NOT ?"_s).arg(expression);
        }
        *values << text;
        return (c.test == Test::Is ? u"(%1) = ? COLLATE NOCASE"_s : u"(%1) IS NOT ? COLLATE NOCASE"_s).arg(expression);
    case Test::OneOf:
    case Test::NotOneOf: {
        QJsonArray items;
        for (const QString &item : listItems(c.value))
            items << QJsonValue::fromVariant(operand(item, field));
        if (items.isEmpty())
            throw Error(u"%1: the list is empty."_s.arg(field.name));
        *values << jsonList(items);
        const QString in = u"(%1) COLLATE NOCASE IN (SELECT value FROM json_each(?))"_s.arg(expression);
        return c.test == Test::OneOf ? in : u"NOT COALESCE(%1, 0)"_s.arg(in);
    }
    case Test::AtLeast:
    case Test::AtMost:
    case Test::MoreThan:
    case Test::LessThan: {
        *values << operand(text, field);
        const QString op = c.test == Test::AtLeast ? u">="_s : c.test == Test::AtMost ? u"<="_s
                         : c.test == Test::MoreThan ? u">"_s : u"<"_s;
        return u"(%1) %2 ?"_s.arg(expression, op);
    }
    case Test::Between: {
        if (field.date) {
            static const QRegularExpression between(u"\\s*(?:\\.\\.|,|;|\\s-\\s|\\bto\\b|\\band\\b|\\s)\\s*"_s);
            const QStringList ends = text.split(between, Qt::SkipEmptyParts);
            if (ends.size() != 2)
                throw Error(field.name + u": type the first and last date, such as 2024-01-01..2024-06-30."_s);
            const QString a = operand(ends[0], field).toString(), b = operand(ends[1], field).toString();
            *values << std::min(a, b) << std::max(a, b);
            return u"(%1) BETWEEN ? AND ?"_s.arg(expression);
        }
        static const QRegularExpression range(u"^\\s*(-?[\\d.eE+]+?)\\s*(?:\\.\\.|,|;|\\s-\\s|(?<=\\d)-|\\bto\\b|\\band\\b|\\s)\\s*(-?[\\d.eE+]+)\\s*$"_s);
        const QRegularExpressionMatch match = range.match(text);
        if (!match.hasMatch())
            throw Error(u"%1: type the lowest and highest value, such as 80..95."_s.arg(field.name));
        const double a = numberIn(match.captured(1), field), b = numberIn(match.captured(2), field);
        *values << std::min(a, b) << std::max(a, b);
        return u"(%1) BETWEEN ? AND ?"_s.arg(expression);
    }
    case Test::Blank: return u"%1 = ''"_s.arg(filled);
    case Test::NotBlank: return u"%1 <> ''"_s.arg(filled);
    }
    return {};
}

// Values in use: the last one recorded, without outliers.
const QString currentValue = u"o.is_outlier = 0 AND o.observation_id = (SELECT MAX(x.observation_id) FROM observations x "
                             u"WHERE x.plot_id = o.plot_id AND x.trait_id = o.trait_id)"_s;

const QString plotTables = u"plots p CROSS JOIN trials t ON t.trial_id = p.trial_id "
                           u"CROSS JOIN germplasm g ON g.germplasm_id = p.germplasm_id "
                           u"LEFT JOIN locations l ON l.location_id = t.location_id"_s;

} // namespace

QString testName(Test test, bool date)
{
    if (date) {
        switch (test) {
        case Test::AtLeast: return u"is on or after"_s;
        case Test::AtMost: return u"is on or before"_s;
        case Test::MoreThan: return u"is after"_s;
        case Test::LessThan: return u"is before"_s;
        default: break;
        }
    }
    for (const auto &[t, name] : tests()) {
        if (t == test)
            return name;
    }
    return {};
}

QList<Test> testsFor(const SearchField &field)
{
    if (field.key == anyColumn)
        return {Test::Contains, Test::NotContains};
    if (field.number || field.date)
        return {Test::AtLeast, Test::AtMost, Test::Between, Test::MoreThan, Test::LessThan, Test::Is, Test::IsNot,
                Test::OneOf, Test::NotOneOf, Test::Blank, Test::NotBlank};
    return {Test::Contains, Test::NotContains, Test::Is, Test::IsNot, Test::OneOf, Test::NotOneOf, Test::Blank,
            Test::NotBlank};
}

bool needsValue(Test test)
{
    return test != Test::Blank && test != Test::NotBlank;
}

QStringList listItems(const QString &text)
{
    static const QRegularExpression separator(u"[,;\\t\\r\\n\\x{2028}\\x{2029}]"_s);
    QStringList items;
    for (const QString &item : text.split(separator, Qt::SkipEmptyParts)) {
        if (!item.trimmed().isEmpty())
            items << item.trimmed();
    }
    return items;
}

QJsonObject toJson(const Search &search)
{
    QJsonArray conditions;
    for (const SearchCondition &c : search.conditions)
        conditions << QJsonObject{{u"field"_s, c.field}, {u"test"_s, testName(c.test)}, {u"value"_s, c.value}};
    QJsonObject json{{u"lines"_s, search.lines}, {u"conditions"_s, conditions}};
    if (!search.table.isEmpty()) {
        json.insert(u"table"_s, search.table);
        json.insert(u"any"_s, search.any);
    }
    return json;
}

Search searchFromJson(const QJsonObject &json)
{
    Search search;
    search.lines = json[u"lines"_s].toBool();
    search.table = json[u"table"_s].toString();
    search.any = json[u"any"_s].toBool();
    for (const QJsonValue &v : json[u"conditions"_s].toArray()) {
        SearchCondition c{v[u"field"_s].toString(), Test::Contains, v[u"value"_s].toString()};
        for (const auto &[test, name] : tests()) {
            if (name == v[u"test"_s].toString())
                c.test = test;
        }
        search.conditions << c;
    }
    return search;
}

QList<SearchField> Database::searchFields(bool withDataOnly)
{
    using F = SearchField;
    QSet<qint64> usedTraits, usedMarkers;
    if (withDataOnly) {
        each(u"SELECT DISTINCT trait_id FROM observations WHERE plot_id IS NOT NULL"_s, {},
             [&](const QVariantList &r) { usedTraits.insert(r[0].toLongLong()); });
        each(u"SELECT DISTINCT marker_id FROM genotype_calls"_s, {},
             [&](const QVariantList &r) { usedMarkers.insert(r[0].toLongLong()); });
    }
    QList<F> fields{
        {u"line.designation"_s, u"Designation"_s, F::Line, false, 0, u"g.designation"_s},
        {u"line.pedigree"_s, u"Pedigree"_s, F::Line, false, 0, u"g.pedigree_string"_s},
        {u"line.stage"_s, u"Stage"_s, F::Line, false, 0, u"g.stage"_s},
        {u"line.status"_s, u"Status"_s, F::Line, false, 0, u"g.status"_s},
        {u"line.type"_s, u"Line type"_s, F::Line, false, 0, u"g.germplasm_type"_s},
        {u"line.generation"_s, u"Generation"_s, F::Line, false, 0, u"g.filial_generation"_s},
        {u"line.species"_s, u"Species"_s, F::Line, false, 0, u"g.species"_s},
        {u"line.market_class"_s, u"Market class"_s, F::Line, false, 0, u"g.market_class"_s},
        {u"line.accession"_s, u"Accession number"_s, F::Line, false, 0, u"g.accession_number"_s},
        {u"line.synonyms"_s, u"Synonyms"_s, F::Line, false, 0, u"g.synonyms"_s},
        {u"line.variety"_s, u"Variety name"_s, F::Line, false, 0, u"g.variety_name"_s},
        {u"line.population"_s, u"Population"_s, F::Line, false, 0, u"g.population"_s},
        {u"line.organization"_s, u"Organization"_s, F::Line, false, 0, u"g.organization"_s},
        {u"line.country"_s, u"Country of origin"_s, F::Line, false, 0, u"g.country_of_origin"_s},
        {u"line.notes"_s, u"Line notes"_s, F::Line, false, 0, u"g.notes"_s},
        {u"trial.code"_s, u"Trial code"_s, F::Trial, false, 0, u"t.trial_code"_s},
        {u"trial.name"_s, u"Trial name"_s, F::Trial, false, 0, u"t.trial_name"_s},
        {u"trial.year"_s, u"Harvest year"_s, F::Trial, true, 0, u"t.harvest_year"_s},
        {u"trial.season"_s, u"Season"_s, F::Trial, false, 0, u"t.season"_s},
        {u"trial.type"_s, u"Trial type"_s, F::Trial, false, 0, u"t.trial_type"_s},
        {u"trial.design"_s, u"Design"_s, F::Trial, false, 0, u"t.experimental_design"_s},
        {u"trial.location"_s, u"Location"_s, F::Trial, false, 0, u"l.location_name"_s},
        {u"trial.location_code"_s, u"Location code"_s, F::Trial, false, 0, u"l.location_code"_s},
        {u"plot.barcode"_s, u"Plot barcode"_s, F::Plot, false, 0, u"p.plot_barcode"_s},
        {u"plot.number"_s, u"Plot number"_s, F::Plot, false, 0, u"p.plot_number"_s},
        {u"plot.check"_s, u"Check (yes or no)"_s, F::Plot, false, 0, u"CASE WHEN p.is_check = 1 THEN 'yes' ELSE 'no' END"_s},
        {u"plot.entry"_s, u"Entry"_s, F::Plot, true, 0, u"p.entry_number"_s},
        {u"plot.rep"_s, u"Rep"_s, F::Plot, true, 0, u"p.rep"_s},
        {u"plot.block"_s, u"Block"_s, F::Plot, true, 0, u"p.block"_s},
        {u"plot.range"_s, u"Range"_s, F::Plot, true, 0, u"p.range_row"_s},
        {u"plot.pass"_s, u"Pass"_s, F::Plot, true, 0, u"p.pass_col"_s},
    };
    for (const Trait &t : traits()) {
        if (withDataOnly && !usedTraits.contains(t.id))
            continue;
        fields << F{u"trait."_s + t.code, t.unit.isEmpty() ? t.name : u"%1 (%2)"_s.arg(t.name, t.unit), F::Trait,
                    !t.isText, t.id, {}};
    }
    for (const QVariantList &m : select(u"SELECT marker_id, marker_name, gene_or_qtl FROM markers ORDER BY marker_name"_s)) {
        if (withDataOnly && !usedMarkers.contains(m[0].toLongLong()))
            continue;
        const QString gene = m[2].toString();
        fields << F{u"marker."_s + m[1].toString(), gene.isEmpty() ? m[1].toString() : u"%1 (%2)"_s.arg(m[1].toString(), gene),
                    F::Marker, false, m[0].toLongLong(),
                    u"SELECT c.allele_call FROM genotype_calls c WHERE c.germplasm_id = g.germplasm_id AND c.marker_id = %1"_s
                        .arg(m[0].toLongLong())};
    }
    return fields;
}

QStringList Database::searchSuggestions(const SearchField &field)
{
    static const QHash<QChar, QString> tables{{u'g', u"germplasm g"_s}, {u't', u"trials t"_s}, {u'l', u"locations l"_s}};
    if (field.key == "plot.check"_L1)
        return {u"yes"_s, u"no"_s};
    QString sql;
    if (field.level == SearchField::Marker)
        sql = u"SELECT DISTINCT allele_call FROM genotype_calls WHERE marker_id = %1 LIMIT 100"_s.arg(field.id);
    else if (field.number || !tables.contains(field.sql.at(0)) || field.level == SearchField::Trait)
        return {};
    else
        sql = u"SELECT DISTINCT %1 FROM %2 WHERE %1 <> '' ORDER BY 1 LIMIT 5000"_s.arg(field.sql, tables[field.sql.at(0)]);
    QStringList values;
    for (const QVariantList &r : select(sql))
        values << r[0].toString();
    return values;
}

Database::SearchResult Database::search(const Search &search)
{
    QHash<QString, SearchField> fields;
    for (const SearchField &f : searchFields())
        fields.insert(f.key, f);

    // The conditions that a plot must meet, those of a line, and those on the mean of its plots.
    QStringList plotSql, lineSql, meanSql;
    QVariantList plotValues, lineValues, meanValues;
    bool aboutPlots = false;
    SearchResult result;
    result.lines = search.lines;
    for (const SearchCondition &c : search.conditions) {
        if (!fields.contains(c.field)) {
            throw Error(u"This database has no %1. Remove or change that condition."_s
                            .arg(QString(c.field).replace("trait."_L1, "trait "_L1).replace("marker."_L1, "marker "_L1)));
        }
        const SearchField f = fields[c.field];
        if (f.level == SearchField::Trait) {
            if (search.lines) {
                const QString mean = u"SELECT %1 FROM plots q CROSS JOIN found_plots f ON f.plot_id = q.plot_id "
                                     u"CROSS JOIN observations o ON o.plot_id = q.plot_id AND o.trait_id = %2 "
                                     u"WHERE q.germplasm_id = g.germplasm_id AND %3"_s
                                         .arg(f.number ? u"AVG(o.value_numeric)"_s : u"GROUP_CONCAT(DISTINCT o.value_text)"_s)
                                         .arg(f.id).arg(currentValue);
                meanSql << conditionSql(f, mean, c, &meanValues);
            } else {
                const QString value = u"SELECT %1 FROM observations o WHERE o.plot_id = p.plot_id AND o.trait_id = %2 AND %3"_s
                                          .arg(f.number ? u"o.value_numeric"_s : u"o.value_text"_s).arg(f.id).arg(currentValue);
                plotSql << conditionSql(f, value, c, &plotValues);
                result.byValue = true;
            }
        } else {
            plotSql << conditionSql(f, f.level == SearchField::Marker ? u'(' + f.sql + u')' : f.sql, c, &plotValues);
            if (f.level == SearchField::Line || f.level == SearchField::Marker)
                lineSql << conditionSql(f, f.level == SearchField::Marker ? u'(' + f.sql + u')' : f.sql, c, &lineValues);
            else
                aboutPlots = true;
        }
        if (const std::pair marker(f.id, f.key.sliced(f.key.indexOf(u'.') + 1));
            f.level == SearchField::Marker && !result.markers.contains(marker))
            result.markers << marker;
        QString value = c.value.simplified();
        if (value.size() > 60)
            value = u"%1 values"_s.arg(listItems(c.value).size());
        result.description << (f.name + u' ' + testName(c.test) + (needsValue(c.test) ? u' ' + value : QString()));

        // Names in a list that are not in the database are often misspelled.
        if (c.test == SearchCondition::OneOf && (f.key == "line.designation"_L1 || f.key == "plot.barcode"_L1
                                                 || f.key == "trial.code"_L1)) {
            QSet<QString> known;
            each(u"SELECT lower(%1) FROM %2"_s.arg(f.sql, f.level == SearchField::Line ? u"germplasm g"_s
                     : f.level == SearchField::Trial ? u"trials t"_s : u"plots p"_s), {},
                 [&](const QVariantList &r) { known.insert(r[0].toString()); });
            for (const QString &item : listItems(c.value)) {
                if (!known.contains(item.toLower()))
                    result.unknown << item;
            }
        }
    }
    const auto where = [](const QStringList &conditions) {
        return conditions.isEmpty() ? QString() : u" WHERE "_s + conditions.join(u" AND "_s);
    };

    transaction([&] {
        run(u"CREATE TEMP TABLE IF NOT EXISTS found_plots (place INTEGER PRIMARY KEY, plot_id INTEGER UNIQUE)"_s);
        run(u"CREATE TEMP TABLE IF NOT EXISTS found_lines (place INTEGER PRIMARY KEY, germplasm_id INTEGER UNIQUE)"_s);
        run(u"CREATE TEMP TABLE IF NOT EXISTS found_means (place INTEGER, trait_id INTEGER, value, "
            u"PRIMARY KEY (place, trait_id)) WITHOUT ROWID"_s);
        for (const QString &table : {u"found_plots"_s, u"found_lines"_s, u"found_means"_s})
            run(u"DELETE FROM temp."_s + table);
        run(u"INSERT INTO found_plots (plot_id) SELECT p.plot_id FROM %1%2 ORDER BY t.harvest_year DESC, t.trial_code, "
            u"p.range_row, p.pass_col, p.plot_id"_s.arg(plotTables, where(plotSql)), plotValues);
        if (search.lines) {
            QStringList conditions = lineSql;
            if (aboutPlots)
                conditions << u"EXISTS (SELECT 1 FROM plots q JOIN found_plots f ON f.plot_id = q.plot_id "
                              u"WHERE q.germplasm_id = g.germplasm_id)"_s;
            run(u"INSERT INTO found_lines (germplasm_id) SELECT g.germplasm_id FROM germplasm g%1 ORDER BY g.designation"_s
                    .arg(where(conditions + meanSql)), lineValues + meanValues);
            if (!meanSql.isEmpty())
                run(u"DELETE FROM found_plots WHERE plot_id IN (SELECT p.plot_id FROM plots p WHERE p.germplasm_id NOT IN "
                    u"(SELECT germplasm_id FROM found_lines))"_s);
            run(u"INSERT INTO found_means SELECT n.place, o.trait_id, COALESCE(AVG(o.value_numeric), GROUP_CONCAT(DISTINCT o.value_text)) "
                u"FROM found_plots f CROSS JOIN plots p ON p.plot_id = f.plot_id "
                u"CROSS JOIN found_lines n ON n.germplasm_id = p.germplasm_id "
                u"CROSS JOIN observations o ON o.plot_id = p.plot_id WHERE %1 GROUP BY n.place, o.trait_id"_s.arg(currentValue));
        }
    });
    const Rows counts = select(u"SELECT COUNT(*), COUNT(DISTINCT p.germplasm_id), COUNT(DISTINCT p.trial_id) "
                               u"FROM found_plots f CROSS JOIN plots p ON p.plot_id = f.plot_id"_s);
    result.plotCount = counts[0][0].toLongLong();
    result.lineCount = search.lines ? scalar(u"SELECT COUNT(*) FROM found_lines"_s).toLongLong() : counts[0][1].toLongLong();
    result.trialCount = counts[0][2].toLongLong();
    QSet<qint64> used;
    for (const QVariantList &r : select(search.lines ? u"SELECT DISTINCT trait_id FROM found_means"_s
             : u"SELECT DISTINCT o.trait_id FROM found_plots f CROSS JOIN observations o ON o.plot_id = f.plot_id AND o.is_outlier = 0"_s))
        used.insert(r[0].toLongLong());
    for (const Trait &t : traits()) {
        if (used.contains(t.id))
            result.traits << t;
    }
    return result;
}

void Database::foundRows(const SearchResult &found, const RowSink &sink)
{
    QString markers;
    for (const auto &[id, name] : found.markers) {
        markers += u", (SELECT c.allele_call FROM genotype_calls c WHERE c.germplasm_id = g.germplasm_id "
                   u"AND c.marker_id = %1)"_s.arg(id);
    }
    QSqlQuery rows = found.lines
        ? run(uR"(
              SELECT n.place, g.germplasm_id, g.designation, g.pedigree_string, g.filial_generation, g.stage, g.status,
                     (SELECT COUNT(*) FROM plots q CROSS JOIN found_plots f ON f.plot_id = q.plot_id
                      WHERE q.germplasm_id = g.germplasm_id),
                     (SELECT COUNT(DISTINCT q.trial_id) FROM plots q CROSS JOIN found_plots f ON f.plot_id = q.plot_id
                      WHERE q.germplasm_id = g.germplasm_id)%1
              FROM found_lines n CROSS JOIN germplasm g ON g.germplasm_id = n.germplasm_id ORDER BY n.place
          )"_s.arg(markers))
        : run(uR"(
              SELECT f.place, p.plot_id, t.trial_code, t.harvest_year, l.location_name, p.plot_barcode, p.plot_number,
                     p.entry_number, g.designation, g.pedigree_string, g.stage, p.is_check, p.rep, p.block,
                     p.range_row, p.pass_col%1
              FROM found_plots f CROSS JOIN plots p ON p.plot_id = f.plot_id
              CROSS JOIN trials t ON t.trial_id = p.trial_id
              CROSS JOIN germplasm g ON g.germplasm_id = p.germplasm_id
              LEFT JOIN locations l ON l.location_id = t.location_id ORDER BY f.place
          )"_s.arg(markers));
    QSqlQuery values = found.lines
        ? run(u"SELECT place, trait_id, value FROM found_means ORDER BY place, trait_id"_s)
        : run(u"SELECT f.place, o.trait_id, COALESCE(o.value_numeric, o.value_text) FROM found_plots f "
              u"CROSS JOIN observations o ON o.plot_id = f.plot_id WHERE %1 ORDER BY f.place"_s.arg(currentValue));
    QHash<qint64, int> column;
    const int fixed = (found.lines ? lineColumns : plotColumns) + int(found.markers.size());
    for (qsizetype i = 0; i < found.traits.size(); ++i)
        column.insert(found.traits[i].id, fixed + 1 + int(i));
    // Both are in the same order.
    bool more = values.next();
    while (rows.next()) {
        const qint64 place = rows.value(0).toLongLong();
        QVariantList row;
        row.reserve(fixed + 1 + found.traits.size());
        for (int i = 0; i <= fixed; ++i)
            row << (rows.isNull(i + 1) ? QVariant() : rows.value(i + 1));
        row.resize(fixed + 1 + found.traits.size());
        for (; more && values.value(0).toLongLong() <= place; more = values.next()) {
            const auto c = column.constFind(values.value(1).toLongLong());
            if (values.value(0).toLongLong() == place && c != column.cend() && !values.isNull(2)) {
                const QVariant v = values.value(2);
                row[*c] = found.lines && v.typeId() == QMetaType::Double ? QVariant(QString::number(v.toDouble(), 'g', 6).toDouble()) : v;
            }
        }
        sink(row);
    }
}

void Database::setSubset(const SearchResult &found, const QList<qint64> *ids)
{
    Subset subset;
    transaction([&] {
        run(u"CREATE TEMP TABLE IF NOT EXISTS subset_plots (plot_id INTEGER PRIMARY KEY)"_s);
        run(u"DELETE FROM temp.subset_plots"_s);
        if (!ids) {
            run(u"INSERT INTO subset_plots SELECT plot_id FROM found_plots"_s);
        } else {
            for (qsizetype start = 0; start < ids->size(); start += 1000) {
                QJsonArray part;
                for (qint64 id : ids->sliced(start, std::min<qsizetype>(1000, ids->size() - start)))
                    part << id;
                run(found.lines ? u"INSERT OR IGNORE INTO subset_plots SELECT p.plot_id FROM json_each(?) j "
                                  u"CROSS JOIN plots p ON p.germplasm_id = j.value CROSS JOIN found_plots f ON f.plot_id = p.plot_id"_s
                                : u"INSERT OR IGNORE INTO subset_plots SELECT value FROM json_each(?)"_s, {jsonList(part)});
            }
        }
        subset.plots = scalar(u"SELECT COUNT(*) FROM subset_plots"_s).toLongLong();
    });
    subset.description = found.description.join(u"; "_s);
    if (ids)
        subset.description += subset.description.isEmpty() ? u"chosen rows"_s : u"; chosen rows"_s;
    subset.byValue = found.byValue;
    m_subset = subset;
}

QList<qint64> Database::foundLines(const SearchResult &found, const QList<qint64> *ids)
{
    if (found.lines && ids)
        return *ids;
    QList<qint64> lines;
    QSet<qint64> known;
    const auto add = [&](const QVariantList &r) {
        if (const qint64 id = r[0].toLongLong(); !known.contains(id)) {
            known.insert(id);
            lines << id;
        }
    };
    if (found.lines) {
        each(u"SELECT germplasm_id FROM found_lines ORDER BY place"_s, {}, add);
    } else if (!ids) {
        each(u"SELECT p.germplasm_id FROM found_plots f CROSS JOIN plots p ON p.plot_id = f.plot_id ORDER BY f.place"_s, {}, add);
    } else {
        for (qsizetype start = 0; start < ids->size(); start += 1000) {
            QJsonArray part;
            for (qint64 id : ids->sliced(start, std::min<qsizetype>(1000, ids->size() - start)))
                part << id;
            each(u"SELECT p.germplasm_id FROM json_each(?) j CROSS JOIN plots p ON p.plot_id = j.value"_s, {jsonList(part)}, add);
        }
    }
    return lines;
}

QSet<qint64> Database::subsetTrials()
{
    QSet<qint64> trials;
    if (m_subset.plots == 0)
        return trials;
    for (const QVariantList &r : select(u"SELECT DISTINCT p.trial_id FROM subset_plots s CROSS JOIN plots p ON p.plot_id = s.plot_id"_s))
        trials.insert(r[0].toLongLong());
    return trials;
}

QStringList foundColumns(const Database::SearchResult &found)
{
    QStringList columns = found.lines
        ? QStringList{u"Designation"_s, u"Pedigree"_s, u"Generation"_s, u"Stage"_s, u"Status"_s, u"Plots"_s, u"Trials"_s}
        : QStringList{u"Trial"_s, u"Year"_s, u"Location"_s, u"Barcode"_s, u"Plot"_s, u"Entry"_s, u"Designation"_s,
                      u"Pedigree"_s, u"Stage"_s, u"Check"_s, u"Rep"_s, u"Block"_s, u"Range"_s, u"Pass"_s};
    for (const auto &marker : found.markers)
        columns << marker.second;
    for (const Trait &t : found.traits)
        columns << (t.unit.isEmpty() ? t.code : u"%1 (%2)"_s.arg(t.code, t.unit));
    return columns;
}

// ---- Tables of a generic database ----

QList<SearchField> Database::tableSearchFields(const UserTable &table)
{
    QList<SearchField> fields;
    if (table.columns.isEmpty())
        return fields;
    // All values of a row in one text. A function takes a limited number of columns at a time.
    QStringList parts;
    constexpr qsizetype most = 100;
    for (qsizetype i = 0; i < table.columns.size(); i += most) {
        QStringList names;
        for (qsizetype c = i; c < std::min(i + most, table.columns.size()); ++c)
            names << u"CAST("_s + quotedName(table.columns[c].name) + u" AS TEXT)"_s;
        parts << u"COALESCE((SELECT group_concat(value, char(31)) FROM json_each(json_array("_s + names.join(u", "_s) + u"))), '')"_s;
    }
    fields << SearchField{anyColumn, u"(any column)"_s, SearchField::Line, false, 0, parts.join(u" || char(31) || "_s)};
    for (const UserColumn &c : table.columns) {
        SearchField field{u"column."_s + c.name, c.name, SearchField::Line, c.type == UserColumn::Number || c.type == UserColumn::Whole, 0,
                          quotedName(c.name)};
        field.date = c.type == UserColumn::Date;
        fields << field;
    }
    return fields;
}

QStringList Database::tableSuggestions(const QString &table, const SearchField &field)
{
    if (field.number || field.date || field.key == anyColumn)
        return {};
    QStringList values;
    // Long texts and columns that differ in every row are no use as a list.
    for (const QVariantList &r : select(u"SELECT DISTINCT "_s + field.sql + u" FROM main."_s + quotedName(table) + u" WHERE "_s + field.sql
                                        + u" <> '' AND length("_s + field.sql + u") <= 200 ORDER BY 1 LIMIT 5000"_s))
        values << r[0].toString();
    return values;
}

Database::TableSearch Database::searchTable(const Search &search)
{
    TableSearch found;
    found.table = userTable(search.table);
    const QList<SearchField> fields = tableSearchFields(found.table);
    QStringList conditions;
    for (const SearchCondition &c : search.conditions) {
        const auto field = std::find_if(fields.cbegin(), fields.cend(), [&](const SearchField &f) { return f.key.compare(c.field, Qt::CaseInsensitive) == 0; });
        if (field == fields.cend())
            throw Error(u"The table "_s + found.table.name + u" has no column \""_s + c.field.section(u'.', 1) + u"\". Remove or change that condition."_s);
        QString value = field->sql;
        // SQL commands can put text into a column for numbers, and text is more than any number.
        if (field->number && c.test != Test::Blank && c.test != Test::NotBlank)
            value = u"CASE WHEN typeof("_s + value + u") IN ('integer', 'real') THEN "_s + value + u" END"_s;
        else if (!field->number && field->key != anyColumn)
            value = u"CAST("_s + value + u" AS TEXT)"_s;
        conditions << u'(' + conditionSql(*field, value, c, &found.values) + u')';
        // Entries of a list that are nowhere in the table are often misspelled.
        if (c.test == Test::OneOf) {
            QSet<QString> known;
            each(u"SELECT DISTINCT lower("_s + field->sql + u") FROM main."_s + quotedName(found.table.name), {},
                 [&](const QVariantList &r) { known.insert(r[0].toString()); });
            for (const QString &item : listItems(c.value)) {
                const bool there = field->number
                    ? std::any_of(known.cbegin(), known.cend(), [n = numberIn(item, *field)](const QString &k) { return !k.isEmpty() && k.toDouble() == n; })
                    : known.contains(operand(item, *field).toString().toLower());
                if (!there)
                    found.unknown << item;
            }
        }
    }
    if (!conditions.isEmpty())
        found.where = u" WHERE "_s + conditions.join(search.any ? u" OR "_s : u" AND "_s);
    const QString from = u"SELECT COUNT(*) FROM main."_s + quotedName(found.table.name);
    found.all = scalar(from).toLongLong();
    found.count = scalar(from + found.where, found.values).toLongLong();
    return found;
}

void Database::foundTableRows(const TableSearch &found, const RowSink &sink)
{
    QStringList columns{u"rowid"_s};
    for (const UserColumn &c : found.table.columns)
        columns << quotedName(c.name);
    each(u"SELECT "_s + columns.join(u", "_s) + u" FROM main."_s + quotedName(found.table.name) + found.where + u" ORDER BY rowid"_s, found.values, sink);
}

#include "lookup.h"

#include "comparison.h"
#include "lookupparts.h"
#include "report.h"

#include <QDate>
#include <QJsonDocument>
#include <QMap>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace Qt::StringLiterals;

using namespace lookup;

namespace {

constexpr qsizetype modelSize = 12000; // of a table for the model

QString line(const QStringList &cells)
{
    QStringList clean;
    for (QString c : cells)
        clean << c.replace(u'|', u'/').simplified();
    return u"| "_s + clean.join(u" | "_s) + u" |\n"_s;
}

QString shortText(const QVariant &value) // without decimals that only cost space
{
    if (value.typeId() == QMetaType::Double && std::abs(value.toDouble()) < 1e6)
        return QString::number(value.toDouble(), 'g', 6);
    return cellText(value).left(300);
}

} // namespace

// ---- Shared with the look-ups in tables ----

namespace lookup {

QString markdown(const LookupTable &t, qsizetype most)
{
    if (t.rows.isEmpty())
        return u"No rows.\n\n"_s;
    const qsizetype shown = std::min(most, t.rows.size());
    QList<qsizetype> used;
    QStringList blank, headers, rule;
    for (qsizetype c = 0; c < t.columns.size(); ++c) {
        if (std::any_of(t.rows.cbegin(), t.rows.cbegin() + shown, [c](const QVariantList &r) { return !cellText(r.value(c)).isEmpty(); })) {
            used << c;
            headers << t.columns[c];
            rule << u"---"_s;
        } else {
            blank << t.columns[c];
        }
    }
    QString text = line(headers) + line(rule);
    qsizetype count = 0;
    for (; count < shown && text.size() < modelSize; ++count) {
        QStringList cells;
        for (qsizetype c : std::as_const(used))
            cells << shortText(t.rows[count].value(c));
        text += line(cells);
    }
    text += u'\n';
    if (count < t.total)
        text += u"These are the first %1 of %2 rows. The user has a table with all of them and can save it.\n"_s.arg(count).arg(t.total);
    if (!blank.isEmpty())
        text += u"Blank here, and left out: %1.\n"_s.arg(blank.join(u", "_s));
    return text + u'\n';
}

// Models send a single value where a list is expected, numbers as text and so on.
QStringList strings(const QJsonValue &value)
{
    if (value.isArray()) {
        QStringList list;
        for (const QJsonValue &v : value.toArray())
            list << strings(v);
        return list;
    }
    const QString text = value.isObject() ? QString() : cellText(value.toVariant()).trimmed();
    return text.isEmpty() ? QStringList() : QStringList{text};
}

QString first(const QJsonValue &value)
{
    return strings(value).value(0);
}

bool same(const QString &a, const QString &b)
{
    return a.compare(b, Qt::CaseInsensitive) == 0;
}

LookupResult query(Database &db, const QJsonObject &a, const Database::KeepGoing &keepGoing, const RowSink &all)
{
    const QStringList statements = splitSql(a["sql"_L1].toString());
    if (statements.size() != 1)
        throw Error(u"Give one SQL command in sql."_s);
    static const QRegularExpression reading(u"^\\s*(SELECT|WITH)\\b"_s, QRegularExpression::CaseInsensitiveOption);
    if (!reading.match(statements[0]).hasMatch() || !isReadingSql(statements[0]))
        throw Error(u"Only SELECT is possible. The data cannot be changed from here."_s);
    LookupResult r{first(a["title"_L1]), {}, {}};
    if (r.title.isEmpty())
        r.title = u"SQL query"_s;
    LookupTable t{u"Result"_s, {}, {}};
    const auto columns = [&](const QStringList &names) {
        t.columns = names;
        if (all)
            all(QVariantList(names.cbegin(), names.cend()));
    };
    db.readManually(statements[0], keepGoing, [&](const QVariantList &row) {
        ++t.total;
        if (t.rows.size() < LookupTable::limit)
            t.rows << row;
        if (all)
            all(row);
    }, columns);
    r.text = markdown(t) + u"```sql\n%1\n```\n"_s.arg(statements[0].trimmed());
    r.tables << t;
    return r;
}

QJsonObject parameter(const QString &type, const QString &description)
{
    if (type == "list"_L1)
        return {{u"type"_s, u"array"_s}, {u"items"_s, QJsonObject{{u"type"_s, u"string"_s}}}, {u"description"_s, description}};
    return {{u"type"_s, type}, {u"description"_s, description}};
}

QJsonObject tool(const QString &name, const QString &description, const QJsonObject &parameters, const QStringList &required)
{
    return {{u"type"_s, u"function"_s},
            {u"function"_s, QJsonObject{{u"name"_s, name}, {u"description"_s, description},
                                        {u"parameters"_s, QJsonObject{{u"type"_s, u"object"_s}, {u"properties"_s, parameters},
                                                                      {u"required"_s, QJsonArray::fromStringList(required)}}}}}};
}

} // namespace lookup

namespace {

constexpr double missing = std::numeric_limits<double>::quiet_NaN();

QVariant rounded(double x)
{
    if (std::isnan(x))
        return {};
    const double size = std::abs(x);
    return QString::number(x, 'f', size >= 1000 ? 0 : size >= 100 ? 1 : 2).toDouble();
}

int distance(const QString &a, const QString &b) // letters to change, add or remove
{
    QList<int> row(b.size() + 1);
    for (int j = 0; j <= b.size(); ++j)
        row[j] = j;
    for (qsizetype i = 1; i <= a.size(); ++i) {
        int corner = std::exchange(row[0], int(i));
        for (qsizetype j = 1; j <= b.size(); ++j) {
            const int here = std::min({row[j] + 1, row[j - 1] + 1, corner + (a[i - 1] != b[j - 1])});
            corner = std::exchange(row[j], here);
        }
    }
    return row.last();
}

QStringList similarLines(Database &db, const QString &name, qsizetype most)
{
    const QString plain = plainName(name);
    QList<std::pair<int, QString>> near;
    if (plain.isEmpty())
        return {};
    for (const QString &d : db.designations()) {
        const QString other = plainName(d);
        const int allowed = plain.size() < 5 ? 1 : 2;
        int away = other == plain ? 0 : std::abs(other.size() - plain.size()) <= allowed ? distance(plain, other) : 99;
        if (away > allowed && plain.size() >= 3 && other.contains(plain))
            away = allowed + 1;
        if (away <= allowed + 1 && (away <= allowed || other.contains(plain)))
            near << std::pair(away, d);
    }
    std::stable_sort(near.begin(), near.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    QStringList names;
    for (const auto &n : near.first(std::min(most, near.size())))
        names << n.second;
    return names;
}

// The line with this name, accession number, synonym or variety name.
std::pair<qint64, QString> lineNamed(Database &db, const QString &name)
{
    if (name.isEmpty())
        throw Error(u"Name a line."_s);
    if (const qint64 id = db.germplasmId(name))
        return {id, name};
    const Rows found = db.germplasm(name);
    for (const QVariantList &r : found) {
        if (same(r[1].toString(), name))
            return {r[0].toLongLong(), r[1].toString()};
    }
    QList<std::pair<qint64, QString>> others;
    for (const QVariantList &r : found) {
        QStringList names{r[10].toString().trimmed(), r[16].toString().trimmed()};
        for (const QString &s : listItems(r[13].toString()))
            names << s;
        if (names.contains(name, Qt::CaseInsensitive))
            others << std::pair(r[0].toLongLong(), r[1].toString());
    }
    if (others.size() == 1)
        return others[0];
    QStringList near;
    for (const auto &o : std::as_const(others))
        near << o.second;
    if (near.isEmpty())
        near = similarLines(db, name, 8);
    if (near.size() == 1 && plainName(near[0]) == plainName(name)) // only written differently
        return {db.germplasmId(near[0]), near[0]};
    throw Error(u"There is no line named \"%1\".%2"_s.arg(name, near.isEmpty() ? u" Use find_lines to search for it."_s
                                                                               : u" Similar names: %1."_s.arg(near.join(u", "_s))));
}

QString traitName(const Trait &t)
{
    return t.unit.isEmpty() ? t.name : u"%1 (%2)"_s.arg(t.name, t.unit);
}

// The one with this code or name.
Trait traitNamed(const QList<Trait> &traits, const QString &name)
{
    for (const Trait &t : traits) {
        if (same(t.code, name) || same(t.name, name) || same(traitName(t), name))
            return t;
    }
    QList<Trait> near;
    for (const Trait &t : traits) {
        if (t.name.contains(name, Qt::CaseInsensitive) || t.code.contains(name, Qt::CaseInsensitive))
            near << t;
    }
    if (near.size() == 1)
        return near[0];
    QStringList names;
    for (const Trait &t : near.isEmpty() ? traits : near)
        names << u"%1 (%2)"_s.arg(t.code, t.name);
    throw Error(u"No trait \"%1\" has data here. Use one of these codes: %2."_s.arg(name, names.join(u", "_s)));
}

struct Place { // of a trial
    QStringList codes, locations;
    QList<int> years;

    explicit Place(const QJsonObject &a) : codes(strings(a["trials"_L1])), locations(strings(a["locations"_L1]))
    {
        for (const QString &y : strings(a["years"_L1])) {
            static const QRegularExpression range(u"^(\\d{4})\\s*(?:-|to|\\.\\.)\\s*(\\d{4})$"_s);
            if (const auto m = range.match(y); m.hasMatch() && m.captured(2).toInt() - m.captured(1).toInt() < 200) {
                for (int year = m.captured(1).toInt(); year <= m.captured(2).toInt(); ++year)
                    years << year;
            } else if (y.toInt() > 0) {
                years << y.toInt();
            } else {
                throw Error(u"\"%1\" is not a year."_s.arg(y));
            }
        }
    }
    bool isEmpty() const { return codes.isEmpty() && locations.isEmpty() && years.isEmpty(); }
    bool fits(const QString &code, const QString &name, int year, const QString &location, const QString &locationCode) const
    {
        const auto in = [](const QStringList &list, const QString &x, const QString &y) {
            return list.isEmpty() || std::any_of(list.cbegin(), list.cend(), [&](const QString &s) { return same(s, x) || same(s, y); });
        };
        const bool there = in(locations, location, locationCode)
            || std::any_of(locations.cbegin(), locations.cend(), [&](const QString &s) { return location.contains(s, Qt::CaseInsensitive); });
        return in(codes, code, name) && there && (years.isEmpty() || years.contains(year));
    }
};

QHash<QString, QString> locationCodes(Database &db) // by name
{
    QHash<QString, QString> codes;
    for (const QVariantList &l : db.locations())
        codes.insert(l[2].toString(), l[1].toString());
    return codes;
}

Rows trialsAt(Database &db, const Place &place)
{
    const QHash<QString, QString> codes = locationCodes(db);
    Rows trials;
    for (const QVariantList &t : db.trials()) {
        const QString location = t[5].toString();
        if (place.fits(t[1].toString(), t[3].toString(), t[2].toInt(), location, codes.value(location)))
            trials << t;
    }
    if (trials.isEmpty())
        throw Error(u"No trial matches. Use list_trials to see the trials."_s);
    return trials;
}

// ---- The tools ----

LookupResult listTrials(Database &db, const QJsonObject &a)
{
    LookupResult r{u"Trials"_s, {}, {}};
    const QString text = first(a["text"_L1]);
    LookupTable t{u"Trials"_s, {u"Trial"_s, u"Name"_s, u"Year"_s, u"Location"_s, u"Season"_s, u"Type"_s, u"Design"_s, u"Planted"_s, u"Harvested"_s, u"Plots"_s}, {}};
    for (const QVariantList &x : trialsAt(db, Place(a))) {
        if (text.isEmpty() || (x[1].toString() + u'\n' + x[3].toString() + u'\n' + x[4].toString()).contains(text, Qt::CaseInsensitive))
            t.rows << QVariantList{x[1], x[3], x[2], x[5], x[6], x[4], x[7], x[8], x[9], x[10]};
    }
    t.total = t.rows.size();
    r.text = markdown(t, 100);
    r.tables << t;
    return r;
}

LookupResult findLines(Database &db, const QJsonObject &a)
{
    const QString text = first(a["text"_L1]);
    if (text.isEmpty())
        throw Error(u"Give a name or a part of it in text."_s);
    LookupResult r{u"Lines matching \"%1\""_s.arg(text), {}, {}};
    LookupTable t{u"Lines"_s, {u"Line"_s, u"Accession"_s, u"Variety"_s, u"Synonyms"_s, u"Stage"_s, u"Status"_s, u"Generation"_s, u"Pedigree"_s, u"Trials"_s, u"Years"_s}, {}};
    QList<qint64> ids;
    const auto add = [&](const QVariantList &x) {
        ++t.total;
        if (t.rows.size() < LookupTable::limit) {
            t.rows << QVariantList{x[1], x[10], x[16], x[13], x[4], x[5], x[3], x[8], {}, {}};
            ids << x[0].toLongLong();
        }
    };
    db.germplasm(add, text);
    // The exact name first, then names that start with the text
    QList<qsizetype> order(t.rows.size());
    for (qsizetype i = 0; i < order.size(); ++i)
        order[i] = i;
    const auto quality = [&](qsizetype i) {
        const QString name = t.rows[i][0].toString();
        return same(name, text) ? 0 : name.startsWith(text, Qt::CaseInsensitive) ? 1 : name.contains(text, Qt::CaseInsensitive) ? 2 : 3;
    };
    std::stable_sort(order.begin(), order.end(), [&](qsizetype x, qsizetype y) { return quality(x) < quality(y); });
    Rows rows;
    QList<qint64> sorted;
    for (qsizetype i : std::as_const(order)) {
        rows << t.rows[i];
        sorted << ids[i];
    }
    t.rows = rows;
    ids = sorted;
    if (t.rows.isEmpty()) {
        const QStringList near = similarLines(db, text, 10);
        if (near.isEmpty())
            throw Error(u"No line has \"%1\" in its name, accession number, synonyms, variety name or pedigree, and no name is similar."_s.arg(text));
        r.text = u"No line contains \"%1\". These names are similar, ask the user if one is meant:\n\n"_s.arg(text);
        for (const QString &name : near) {
            const qint64 id = db.germplasmId(name);
            const QVariantMap g = db.record(u"germplasm"_s, id);
            t.rows << QVariantList{name, g[u"accession_number"_s], g[u"variety_name"_s], g[u"synonyms"_s], g[u"stage"_s], g[u"status"_s], g[u"filial_generation"_s], g[u"pedigree_string"_s], {}, {}};
            ids << id;
        }
        t.total = t.rows.size();
    }
    QHash<QString, std::pair<int, QSet<int>>> use;
    if (ids.size() <= 200) {
        for (const QVariantList &x : db.lineTrials(ids).rows) {
            auto &u = use[x[1].toString()];
            ++u.first;
            u.second << x[2].toInt();
        }
        for (QVariantList &x : t.rows) {
            const auto u = use.value(x[0].toString());
            QList<int> years = u.second.values();
            std::sort(years.begin(), years.end());
            QStringList names;
            for (int y : std::as_const(years))
                names << QString::number(y);
            x[8] = u.first;
            x[9] = names.join(u", "_s);
        }
    }
    r.text += markdown(t);
    r.tables << t;
    return r;
}

LookupResult lineDetails(Database &db, const QJsonObject &a)
{
    const auto [id, name] = lineNamed(db, first(a["line"_L1]));
    LookupResult r{u"Details of %1"_s.arg(name), {}, {}};
    const QVariantMap g = db.record(u"germplasm"_s, id);
    r.text = u"# %1\n\n"_s.arg(name);
    for (const auto &[label, key] : {std::pair{u"Accession number"_s, u"accession_number"_s}, std::pair{u"Synonyms"_s, u"synonyms"_s},
                                     std::pair{u"Variety name"_s, u"variety_name"_s}, std::pair{u"Pedigree"_s, u"pedigree_string"_s},
                                     std::pair{u"Generation"_s, u"filial_generation"_s}, std::pair{u"Type"_s, u"germplasm_type"_s},
                                     std::pair{u"Stage"_s, u"stage"_s}, std::pair{u"Status"_s, u"status"_s},
                                     std::pair{u"Market class"_s, u"market_class"_s}, std::pair{u"Species"_s, u"species"_s},
                                     std::pair{u"Population"_s, u"population"_s}, std::pair{u"Organization"_s, u"organization"_s},
                                     std::pair{u"Country"_s, u"country_of_origin"_s}, std::pair{u"Notes"_s, u"notes"_s}}) {
        if (const QString value = cellText(g[key]).simplified(); !value.isEmpty())
            r.text += u"- %1: %2\n"_s.arg(label, value);
    }
    for (const auto &[label, key] : {std::pair{u"Female parent"_s, u"female_parent_id"_s}, std::pair{u"Male parent"_s, u"male_parent_id"_s}}) {
        if (const qint64 parent = g[key].toLongLong())
            r.text += u"- %1: %2\n"_s.arg(label, db.record(u"germplasm"_s, parent)[u"designation"_s].toString());
    }
    r.text += u'\n';
    const auto add = [&](const QString &title, const QStringList &columns, const Rows &rows, const QList<int> &from) {
        if (rows.isEmpty())
            return;
        LookupTable t{title, columns, {}, rows.size()};
        for (const QVariantList &x : rows) {
            QVariantList row;
            for (int c : from)
                row << x[c];
            t.rows << row;
        }
        r.text += u"### %1\n\n"_s.arg(title) + markdown(t);
        r.tables << t;
    };
    const Rows trials = db.lineTrials({id}).rows;
    add(u"Trials"_s, {u"Year"_s, u"Trial"_s, u"Location"_s, u"Plots"_s}, trials, {2, 3, 4, 5});
    if (trials.isEmpty())
        r.text += u"It was in no trial.\n\n"_s;
    add(u"Markers"_s, {u"Gene"_s, u"Marker"_s, u"Chromosome"_s, u"Call"_s, u"Favorable"_s}, db.genotypes(id), {1, 2, 3, 4, 5});
    add(u"Seed lots"_s, {u"Lot"_s, u"Year"_s, u"Storage"_s, u"Weight (g)"_s, u"Germination (%)"_s}, db.seedOf(id), {1, 2, 3, 4, 5});
    add(u"Crosses"_s, {u"Cross"_s, u"Female"_s, u"Male"_s, u"Type"_s, u"Date"_s, u"Result"_s}, db.lineCrosses(id), {1, 2, 3, 4, 5, 6});
    add(u"Progeny"_s, {u"Line"_s, u"Generation"_s, u"Stage"_s, u"Status"_s}, db.progeny(id), {1, 3, 4, 5});
    add(u"Decisions and changes"_s, {u"Date"_s, u"Action"_s, u"Details"_s}, db.lineHistory(id), {1, 2, 3});
    return r;
}

LookupResult linePerformance(Database &db, const QJsonObject &a)
{
    QList<std::pair<qint64, QString>> lines;
    for (const QString &name : strings(a["lines"_L1])) {
        if (const auto l = lineNamed(db, name); !lines.contains(l))
            lines << l;
    }
    if (lines.isEmpty())
        throw Error(u"Name one or more lines in lines."_s);
    if (lines.size() > 10)
        throw Error(u"At most 10 lines at once. For many lines use trial_results or extract_data."_s);
    QStringList names;
    QList<qint64> ids;
    for (const auto &l : std::as_const(lines)) {
        ids << l.first;
        names << l.second;
    }
    LookupResult r{u"Performance of %1"_s.arg(names.join(u", "_s)), {}, {}};

    const Place place(a);
    const QHash<QString, QString> codes = locationCodes(db);
    struct Trial {
        qint64 id;
        QString code, location;
        int year;
    };
    QList<Trial> trials;
    QList<qint64> trialIds;
    for (const QVariantList &x : db.lineTrials(ids).rows) {
        const QString location = x[4].toString();
        if (!trialIds.contains(x[0].toLongLong()) && place.fits(x[3].toString(), {}, x[2].toInt(), location, codes.value(location))) {
            trialIds << x[0].toLongLong();
            trials << Trial{x[0].toLongLong(), x[3].toString(), location, x[2].toInt()};
        }
    }
    if (trials.isEmpty()) {
        throw Error((lines.size() == 1 ? u"This line was in no trial%1."_s : u"These lines were in no trial%1."_s)
                        .arg(place.isEmpty() ? QString() : u" at these places or years"_s));
    }
    std::stable_sort(trials.begin(), trials.end(), [](const Trial &x, const Trial &y) { return x.year < y.year; });
    trialIds.clear();
    for (const Trial &t : std::as_const(trials))
        trialIds << t.id;
    if (trials.size() > 200)
        throw Error(u"These lines were in %1 trials. Choose years or locations with at most 200."_s.arg(trials.size()));
    QList<qint64> traitIds;
    const QList<Trait> measured = db.measuredTraits(trialIds);
    if (measured.isEmpty())
        throw Error(u"These trials have no numeric trait values."_s);
    for (const QString &t : strings(a["traits"_L1]))
        traitIds << traitNamed(measured, t).id;
    const Analysis analysis = db.analyse(trialIds, traitIds);

    LookupTable each{u"Each trial"_s, {u"Line"_s, u"Trait"_s, u"Year"_s, u"Trial"_s, u"Location"_s, u"Line mean"_s, u"Trial mean"_s, u"Difference"_s,
                                       u"Rank"_s, u"Lines in trial"_s, u"Checks mean"_s, u"Difference from checks"_s}, {}};
    LookupTable summary{u"Over years and locations"_s, {u"Line"_s, u"Trait"_s, u"Trials of"_s, u"Trials"_s, u"Line mean"_s, u"Mean of trials"_s, u"Difference"_s,
                                                        u"% of trial mean"_s, u"Above mean in"_s, u"Trials with checks"_s, u"Difference from checks"_s}, {}};
    struct Sum {
        int trials = 0, above = 0, checked = 0;
        double line = 0, trial = 0, checks = 0;
    };
    QHash<qint64, int> entryOf;
    for (int e = 0; e < analysis.entries.size(); ++e)
        entryOf.insert(analysis.entries[e].germplasmId, e);
    bool anyChecks = false;
    for (const auto &[id, name] : std::as_const(lines)) {
        const int entry = entryOf.value(id, -1);
        for (qsizetype t = 0; entry >= 0 && t < analysis.traits.size(); ++t) {
            const Trait &trait = analysis.traits[t];
            QHash<int, QList<double>> values; // of all lines, by trial
            QHash<int, double> own;
            for (const PlotValue &v : analysis.trialMeans[t]) {
                values[v.block] << v.value;
                if (v.entry == entry)
                    own.insert(v.block, v.value);
            }
            QHash<int, double> checks;
            for (const CheckComparison::Row &row : compareWithChecks(analysis, t).rows) {
                if (row.entry == entry) {
                    for (const CheckComparison::InTrial &x : row.trials)
                        checks.insert(x.trial, x.checks);
                }
            }
            anyChecks = anyChecks || !checks.isEmpty();
            Sum all;
            QMap<int, Sum> years;
            QMap<QString, Sum> locations;
            for (int i = 0; i < trials.size(); ++i) {
                if (!own.contains(i))
                    continue;
                const double value = own[i];
                double mean = 0;
                int rank = 1;
                for (double v : std::as_const(values[i])) {
                    mean += v / double(values[i].size());
                    rank += trait.weight < 0 ? v < value : v > value;
                }
                const double check = checks.value(i, missing);
                each.rows << QVariantList{name, traitName(trait), trials[i].year, trials[i].code, trials[i].location, rounded(value), rounded(mean),
                                          rounded(value - mean), rank, int(values[i].size()), rounded(check), rounded(value - check)};
                for (Sum *s : {&all, &years[trials[i].year], &locations[trials[i].location]}) {
                    ++s->trials;
                    s->above += value > mean;
                    s->line += value;
                    s->trial += mean;
                    if (!std::isnan(check)) {
                        ++s->checked;
                        s->checks += value - check;
                    }
                }
            }
            const auto add = [&](const QString &group, const Sum &s) {
                const double n = s.trials;
                summary.rows << QVariantList{name, traitName(trait), group, s.trials, rounded(s.line / n), rounded(s.trial / n), rounded((s.line - s.trial) / n),
                                             s.trial > 0 ? rounded(100 * s.line / s.trial) : QVariant(), u"%1 of %2"_s.arg(s.above).arg(s.trials), s.checked,
                                             s.checked ? rounded(s.checks / s.checked) : QVariant()};
            };
            if (all.trials == 0)
                continue;
            add(u"All"_s, all);
            for (auto it = years.cbegin(); years.size() > 1 && it != years.cend(); ++it)
                add(QString::number(it.key()), it.value());
            for (auto it = locations.cbegin(); locations.size() > 1 && it != locations.cend(); ++it)
                add(it.key().isEmpty() ? u"No location"_s : it.key(), it.value());
        }
    }
    if (each.rows.isEmpty())
        throw Error(u"There are no values of these traits for these lines."_s);
    each.total = each.rows.size();
    summary.total = summary.rows.size();
    QSet<int> years;
    QSet<QString> places;
    for (const Trial &t : std::as_const(trials)) {
        years << t.year;
        places << t.location;
    }
    r.text = u"### %1\n\nTrials: %2, years: %3, locations: %4. Every trial counts the same. Trial mean is the mean of all lines in the same trials, so "
             u"Difference is fair across good and bad years, while Line mean is not. "_s.arg(summary.title).arg(trials.size()).arg(years.size()).arg(places.size());
    r.text += anyChecks ? u"Checks are the lines marked as checks in the same trials.\n\n"_s : u"No line is marked as a check in these trials.\n\n"_s;
    r.text += markdown(summary, 80);
    r.text += u"### %1\n\nRank 1 is the highest value%2.\n\n"_s
                  .arg(each.title, std::any_of(analysis.traits.cbegin(), analysis.traits.cend(), [](const Trait &t) { return t.weight < 0; })
                                       ? u", or the lowest for traits where low is better"_s : QString()) + markdown(each, 60);
    for (const QString &note : analysis.notes)
        r.text += u"- "_s + note.simplified() + u'\n';
    r.text += u"%1 values marked as outliers were left out.\n"_s.arg(analysis.outliers);
    r.tables << summary << each;
    return r;
}

LookupResult trialResults(Database &db, const QJsonObject &a)
{
    const Rows trials = trialsAt(db, Place(a));
    if (trials.size() > 40) {
        throw Error(u"%1 trials match. Choose at most 40 by trials, years or locations, or use query for simple means over many trials."_s
                        .arg(trials.size()));
    }
    ReportScope scope;
    QStringList codes;
    for (const QVariantList &t : trials) {
        scope.trials << t[0].toLongLong();
        codes << t[1].toString();
    }
    const QList<Trait> traits = db.measuredTraits(scope.trials);
    if (traits.isEmpty())
        throw Error(u"These trials have no numeric trait values."_s);
    if (const QString by = first(a["order_by"_L1]); !by.isEmpty() && !by.contains("index"_L1, Qt::CaseInsensitive))
        scope.orderBy = traitNamed(traits, by).id;
    else if (std::none_of(traits.cbegin(), traits.cend(), [](const Trait &t) { return t.weight != 0; }))
        throw Error(u"No trait of these trials has a weight in the selection index. Give one of these in order_by: %1."_s.arg([&] {
            QStringList names;
            for (const Trait &t : traits)
                names << t.code;
            return names.join(u", "_s);
        }()));
    scope.lines = std::clamp(first(a["lines"_L1]).toInt(), 0, 100);
    if (scope.lines == 0)
        scope.lines = 15;
    LookupResult r{u"Results of %1"_s.arg(codes.size() > 4 ? u"%1 trials"_s.arg(codes.size()) : codes.join(u", "_s)), {}, {}};
    r.text = reportResults(db, scope);
    r.tables = markdownTables(r.text);
    // The lines are what is asked for most often
    std::stable_sort(r.tables.begin(), r.tables.end(), [](const LookupTable &x, const LookupTable &y) {
        return (x.title == "Line means"_L1) > (y.title == "Line means"_L1);
    });
    return r;
}

SearchCondition condition(const QJsonObject &c, const QList<SearchField> &fields)
{
    const QString asked = first(c["field"_L1]);
    const SearchField *field = nullptr;
    for (const SearchField &f : fields) {
        if (same(f.key, asked))
            field = &f;
    }
    if (!field) { // without the first part, or by its name
        QList<const SearchField *> near;
        for (const SearchField &f : fields) {
            if (same(f.key.section(u'.', 1), asked) || same(f.name, asked) || same(f.key.section(u'.', 1), asked.section(u'.', 1)))
                near << &f;
        }
        if (near.size() != 1) {
            QStringList keys;
            for (const SearchField &f : fields)
                keys << f.key;
            throw Error(u"There is no field \"%1\". Fields: %2."_s.arg(asked, keys.join(u", "_s).left(6000)));
        }
        field = near[0];
    }
    static const QHash<QString, SearchCondition::Test> tests{
        {u"contains"_s, SearchCondition::Contains}, {u"not_contains"_s, SearchCondition::NotContains}, {u"is"_s, SearchCondition::Is}, {u"="_s, SearchCondition::Is},
        {u"=="_s, SearchCondition::Is}, {u"is_not"_s, SearchCondition::IsNot}, {u"!="_s, SearchCondition::IsNot}, {u"one_of"_s, SearchCondition::OneOf},
        {u"in"_s, SearchCondition::OneOf}, {u"none_of"_s, SearchCondition::NotOneOf}, {u"at_least"_s, SearchCondition::AtLeast}, {u">="_s, SearchCondition::AtLeast},
        {u"at_most"_s, SearchCondition::AtMost}, {u"<="_s, SearchCondition::AtMost}, {u"more_than"_s, SearchCondition::MoreThan}, {u">"_s, SearchCondition::MoreThan},
        {u"less_than"_s, SearchCondition::LessThan}, {u"<"_s, SearchCondition::LessThan}, {u"between"_s, SearchCondition::Between},
        {u"blank"_s, SearchCondition::Blank}, {u"not_blank"_s, SearchCondition::NotBlank}};
    const QString test = first(c["test"_L1]).toLower().replace(u' ', u'_');
    if (!tests.contains(test))
        throw Error(u"There is no test \"%1\". Use contains, is, one_of, at_least, at_most, between, blank or not_blank."_s.arg(test));
    SearchCondition result{field->key, tests[test], {}};
    if (!testsFor(*field).contains(result.test)) {
        if (field->number && result.test == SearchCondition::Contains)
            result.test = SearchCondition::Is;
        else
            throw Error(u"%1 is text, so use contains, is or one_of."_s.arg(field->key));
    }
    const QStringList values = strings(c["value"_L1]);
    if (values.size() > 1 && result.test == SearchCondition::Is)
        result.test = SearchCondition::OneOf;
    result.value = result.test == SearchCondition::Between ? values.join(u".."_s) : result.test == SearchCondition::Contains ? values.join(u" | "_s) : values.join(u", "_s);
    return result;
}

LookupResult extractData(Database &db, const QJsonObject &a, const RowSink &all)
{
    LookupResult r;
    r.hasSearch = true;
    const QString kind = first(a["rows"_L1]).toLower();
    if (!kind.startsWith("plot"_L1) && !kind.startsWith("line"_L1))
        throw Error(u"Set rows to plots or lines."_s);
    r.search.lines = kind.startsWith("line"_L1);
    const QList<SearchField> fields = db.searchFields();
    for (const QJsonValue &c : a["conditions"_L1].toArray())
        r.search.conditions << condition(c.toObject(), fields);
    Database::SearchResult found = db.search(r.search);
    r.title = (found.lines ? u"Lines"_s : u"Plots"_s) + (found.description.isEmpty() ? QString() : u": "_s + found.description.join(u"; "_s));
    if (const QStringList wanted = strings(a["traits"_L1]); !wanted.isEmpty() && !found.traits.isEmpty()) {
        QList<Trait> chosen;
        for (const QString &t : wanted)
            chosen << traitNamed(found.traits, t);
        found.traits = chosen;
    }
    LookupTable t{found.lines ? u"Lines"_s : u"Plots"_s, foundColumns(found), {}};
    if (all)
        all(QVariantList(t.columns.cbegin(), t.columns.cend()));
    struct Stat {
        qint64 n = 0;
        double sum = 0, min = 0, max = 0;
    };
    const qsizetype firstTrait = t.columns.size() - found.traits.size();
    QList<Stat> stats(found.traits.size());
    db.foundRows(found, [&](const QVariantList &row) {
        const QVariantList cells = row.sliced(1);
        ++t.total;
        if (t.rows.size() < LookupTable::limit)
            t.rows << cells;
        if (all)
            all(cells);
        for (qsizetype i = 0; i < stats.size(); ++i) {
            bool number = false;
            const double x = found.traits[i].isText || cells[firstTrait + i].isNull() ? 0 : cells[firstTrait + i].toDouble(&number);
            if (!number)
                continue;
            Stat &s = stats[i];
            s.min = s.n ? std::min(s.min, x) : x;
            s.max = s.n ? std::max(s.max, x) : x;
            s.sum += x;
            ++s.n;
        }
    });
    r.text = u"%1 plots of %2 lines in %3 trials match.%4%5\n\n"_s.arg(found.plotCount).arg(found.lineCount).arg(found.trialCount)
                 .arg(found.lines ? u" Trait values are plain means of the plots of a line, not adjusted for years or places."_s : QString(),
                      found.unknown.isEmpty() ? QString() : u" Not in the database: %1."_s.arg(found.unknown.join(u", "_s).left(1000)))
        + markdown(t);
    LookupTable summary{u"Traits over all rows"_s, {u"Trait"_s, u"Code"_s, u"Rows with a value"_s, u"Mean"_s, u"Lowest"_s, u"Highest"_s}, {}};
    for (qsizetype i = 0; i < stats.size(); ++i) {
        if (const Stat &s = stats[i]; s.n)
            summary.rows << QVariantList{traitName(found.traits[i]), found.traits[i].code, s.n, rounded(s.sum / double(s.n)), rounded(s.min), rounded(s.max)};
    }
    summary.total = summary.rows.size();
    r.tables << t;
    if (summary.total && t.total > 1) {
        r.text += u"### %1\n\n"_s.arg(summary.title) + markdown(summary);
        r.tables << summary;
    }
    return r;
}

} // namespace

QJsonArray lookupTools(Database::Kind kind)
{
    if (kind == Database::Kind::Generic)
        return tableTools();
    const QJsonObject trials = parameter(u"list"_s, u"Trial codes. Leave out for all."_s);
    const QJsonObject years = parameter(u"list"_s, u"Harvest years, such as 2023 or 2020-2023. Leave out for all."_s);
    const QJsonObject locations = parameter(u"list"_s, u"Location names. Leave out for all."_s);
    const QJsonObject traits = parameter(u"list"_s, u"Trait codes. Leave out for all."_s);
    const QJsonObject conditions{
        {u"type"_s, u"array"_s},
        {u"description"_s, u"All must be met. Leave out for everything."_s},
        {u"items"_s, QJsonObject{
            {u"type"_s, u"object"_s},
            {u"properties"_s, QJsonObject{
                {u"field"_s, parameter(u"string"_s, u"line.designation, line.pedigree, line.stage, line.status, line.generation, line.accession, line.market_class, "
                   u"line.population, line.country, trial.code, trial.year, trial.location, trial.type, plot.check (yes or no), plot.rep, plot.barcode, "
                   u"trait.CODE such as trait.GY_BUAC, or marker.NAME"_s)},
                {u"test"_s, QJsonObject{{u"type"_s, u"string"_s},
                    {u"enum"_s, QJsonArray{u"contains"_s, u"not_contains"_s, u"is"_s, u"is_not"_s, u"one_of"_s, u"none_of"_s, u"at_least"_s, u"at_most"_s,
                                           u"more_than"_s, u"less_than"_s, u"between"_s, u"blank"_s, u"not_blank"_s}}}},
                {u"value"_s, parameter(u"string"_s, u"For one_of, with commas between. For between, such as 80..95."_s)}}},
            {u"required"_s, QJsonArray{u"field"_s, u"test"_s}}}}};
    return {
        tool(u"list_trials"_s, u"Trials with year, location, design and number of plots."_s,
             {{u"text"_s, parameter(u"string"_s, u"Part of the code, name or type"_s)}, {u"years"_s, years}, {u"locations"_s, locations}}),
        tool(u"find_lines"_s, u"Finds lines (accessions, varieties) by a part of the name, accession number, synonym or pedigree. Also finds similar names "
                              u"if the spelling is wrong."_s,
             {{u"text"_s, parameter(u"string"_s, u"One name or a part of it"_s)}}, {u"text"_s}),
        tool(u"line_details"_s, u"Everything recorded about one line except trait values: pedigree, parents, stage, notes, trials, markers, seed, crosses, progeny."_s,
             {{u"line"_s, parameter(u"string"_s, u"Name of the line"_s)}}, {u"line"_s}),
        tool(u"line_performance"_s, u"How one or a few lines did over years and locations: means, difference from the trial mean and from the checks, "
                                    u"and rank in each trial. Use it to summarize or compare lines."_s,
             {{u"lines"_s, parameter(u"list"_s, u"Names of 1 to 10 lines"_s)}, {u"traits"_s, traits}, {u"years"_s, years}, {u"locations"_s, locations}}, {u"lines"_s}),
        tool(u"trial_results"_s, u"Analysis of up to 40 trials together: the best lines with adjusted means of all traits, comparison with checks, LSD, heritability, "
                                 u"ANOVA and data problems. Use it to rank lines."_s,
             {{u"trials"_s, trials}, {u"years"_s, years}, {u"locations"_s, locations},
              {u"order_by"_s, parameter(u"string"_s, u"Trait code that ranks the lines. Leave out for the selection index."_s)},
              {u"lines"_s, parameter(u"integer"_s, u"How many of the best lines, 15 if left out"_s)}}),
        tool(u"extract_data"_s, u"Finds plots, or lines with their means, that meet conditions, and gives the user a table with all of them to save. "
                                u"Use it to extract data."_s,
             {{u"rows"_s, QJsonObject{{u"type"_s, u"string"_s}, {u"enum"_s, QJsonArray{u"plots"_s, u"lines"_s}}, {u"description"_s, u"One row for each plot, or for each line"_s}}},
              {u"conditions"_s, conditions}, {u"traits"_s, traits}}, {u"rows"_s}),
        tool(u"query"_s, u"Runs one SQLite SELECT, for what the other tools cannot do, such as counts or other groups. Tables:\n"
                         u"germplasm(germplasm_id, designation, pedigree_string, filial_generation, stage, status, market_class, accession_number, synonyms, variety_name, "
                         u"female_parent_id, male_parent_id, population, organization, country_of_origin, notes)\n"
                         u"trials(trial_id, trial_code, trial_name, harvest_year, season, trial_type, location_id, experimental_design, planting_date, harvest_date)\n"
                         u"locations(location_id, location_code, location_name, latitude, longitude, altitude)\n"
                         u"plots(plot_id, plot_barcode, plot_number, trial_id, germplasm_id, entry_number, is_check, rep, block, range_row, pass_col)\n"
                         u"current_observations(plot_id, trait_id, value_numeric, value_text, is_outlier): one value for each plot and trait; use only is_outlier = 0\n"
                         u"traits(trait_id, trait_code, trait_name, unit, index_weight)\n"
                         u"markers(marker_id, marker_name, gene_or_qtl, chromosome, favorable_allele), genotype_calls(germplasm_id, marker_id, allele_call)\n"
                         u"seed_lots(seed_lot_id, lot_barcode, germplasm_id, harvest_year, storage_location, current_weight_g, germination_pct, is_depleted)\n"
                         u"crosses(cross_code, female_germplasm_id, male_germplasm_id, resulting_germplasm_id, cross_type, pollination_date, seeds_harvested)\n"
                         u"change_log(changed_at, action, item, details)\n"
                         u"Name the column with lines designation. Show names, not ids."_s,
             {{u"sql"_s, parameter(u"string"_s, u"One SELECT command"_s)}, {u"title"_s, parameter(u"string"_s, u"What the result shows, in a few words"_s)}}, {u"sql"_s})};
}

QString lookupOverview(Database &db)
{
    if (db.kind() == Database::Kind::Generic)
        return tableOverview(db);
    const auto shorten = [](const QStringList &list, qsizetype most) {
        return list.size() > most ? list.first(most).join(u", "_s) + u" and %1 more"_s.arg(list.size() - most) : list.join(u", "_s);
    };
    QString text = u"Today is %1. This database has %2 lines. "_s.arg(QDate::currentDate().toString(Qt::ISODate)).arg(db.designations().size());
    const Rows trials = db.trials();
    if (trials.isEmpty()) {
        text += u"There are no trials.\n"_s;
    } else {
        QMap<int, int> years;
        QMap<QString, int> locations;
        QStringList codes;
        for (const QVariantList &t : trials) {
            ++years[t[2].toInt()];
            ++locations[t[5].toString().isEmpty() ? u"no location"_s : t[5].toString()];
            codes << t[1].toString();
        }
        QStringList y, l;
        for (auto it = years.cbegin(); it != years.cend(); ++it)
            y << u"%1 (%2)"_s.arg(it.key()).arg(it.value());
        for (auto it = locations.cbegin(); it != locations.cend(); ++it)
            l << u"%1 (%2)"_s.arg(it.key()).arg(it.value());
        text += u"Trials: %1.\nYears with their number of trials: %2.\nLocations: %3.\nTrial codes: %4.\n"_s
                    .arg(trials.size()).arg(shorten(y, 60), shorten(l, 40), shorten(codes, 40));
    }
    QStringList traits, markers;
    for (const SearchField &f : db.searchFields(true)) {
        if (f.level == SearchField::Trait)
            traits << f.key.section(u'.', 1) + u" = "_s + f.name;
        else if (f.level == SearchField::Marker)
            markers << f.name;
    }
    text += u"Traits with data: %1.\n"_s.arg(traits.isEmpty() ? u"none"_s : shorten(traits, 80));
    if (!markers.isEmpty())
        text += u"Markers with data: %1.\n"_s.arg(shorten(markers, 40));
    return text;
}

LookupResult runLookup(Database &db, const QString &tool, const QJsonObject &a, const Database::KeepGoing &keepGoing, const RowSink &all)
{
    if (db.kind() == Database::Kind::Generic)
        return runTableLookup(db, tool, a, keepGoing, all);
    if (tool == "extract_data"_L1)
        return extractData(db, a, all);
    if (tool == "query"_L1)
        return query(db, a, keepGoing, all);
    LookupResult r;
    if (tool == "list_trials"_L1)
        r = listTrials(db, a);
    else if (tool == "find_lines"_L1)
        r = findLines(db, a);
    else if (tool == "line_details"_L1)
        r = lineDetails(db, a);
    else if (tool == "line_performance"_L1)
        r = linePerformance(db, a);
    else if (tool == "trial_results"_L1)
        r = trialResults(db, a);
    else
        throw Error(u"There is no tool \"%1\"."_s.arg(tool));
    return r;
}

int lineColumn(const QStringList &columns)
{
    for (int i = 0; i < columns.size(); ++i) {
        if (same(columns[i], u"line"_s) || same(columns[i], u"designation"_s))
            return i;
    }
    return -1;
}

QList<LookupTable> markdownTables(const QString &text)
{
    QList<LookupTable> tables;
    QString title;
    bool inside = false;
    for (const QString &line : text.split(u'\n')) {
        if (line.startsWith(u'#'))
            title = line.mid(line.lastIndexOf(u'#') + 1).trimmed();
        if (!line.startsWith("| "_L1) || !line.endsWith(" |"_L1)) {
            inside = false;
            continue;
        }
        const QStringList cells = line.sliced(2).chopped(2).split(u" | "_s);
        if (!inside) {
            inside = true;
            tables << LookupTable{title, cells, {}};
        } else if (cells[0] != "---"_L1) {
            QVariantList row;
            for (const QString &cell : cells) {
                bool number = false;
                const double x = cell.toDouble(&number);
                row << (number ? QVariant(x) : QVariant(cell));
            }
            tables.last().rows << row;
            tables.last().total = tables.last().rows.size();
        }
    }
    return tables;
}

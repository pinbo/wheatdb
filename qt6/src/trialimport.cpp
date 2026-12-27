#include "trialimport.h"

#include "database.h"

#include <QRegularExpression>
#include <QSet>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

// "Plot_Name " and "plot name" are the same name.
QString simplified(const QString &name)
{
    QString s;
    for (const QChar c : name) {
        if (c.isLetterOrNumber())
            s += c.toLower();
    }
    return s;
}

QJsonObject toObject(const QHash<QString, QString> &hash)
{
    QJsonObject object;
    for (auto it = hash.cbegin(); it != hash.cend(); ++it)
        object.insert(it.key(), it.value());
    return object;
}

QHash<QString, QString> fromObject(const QJsonObject &object)
{
    QHash<QString, QString> hash;
    for (auto it = object.begin(); it != object.end(); ++it)
        hash.insert(it.key(), it.value().toString());
    return hash;
}

} // namespace

const QList<ImportField> &importFields()
{
    static const QList<ImportField> fields{
        {u"plot_barcode"_s, u"Plot barcode"_s, false,
         {u"plotbarcode"_s, u"barcode"_s, u"plotname"_s, u"plotid"_s, u"observationunitname"_s}},
        {u"designation"_s, u"Designation"_s, false,
         {u"designation"_s, u"accessionname"_s, u"germplasmname"_s, u"linename"_s, u"line"_s, u"variety"_s,
          u"cultivar"_s, u"genotype"_s, u"entryname"_s, u"name"_s}},
        {u"entry_number"_s, u"Entry"_s, false, {u"entrynumber"_s, u"entry"_s, u"entryno"_s, u"ent"_s}},
        {u"plot_number"_s, u"Plot number"_s, false, {u"plotnumber"_s, u"plotno"_s, u"plotnum"_s, u"plot"_s}},
        {u"rep"_s, u"Rep"_s, false,
         {u"rep"_s, u"repnumber"_s, u"repno"_s, u"replicate"_s, u"replication"_s}},
        {u"block"_s, u"Block"_s, false, {u"block"_s, u"blocknumber"_s, u"blockno"_s}},
        {u"range_row"_s, u"Range (row)"_s, false,
         {u"rangerow"_s, u"rownumber"_s, u"row"_s, u"range"_s, u"rangenumber"_s}},
        {u"pass_col"_s, u"Pass (column)"_s, false,
         {u"passcol"_s, u"colnumber"_s, u"columnnumber"_s, u"col"_s, u"column"_s, u"pass"_s, u"passnumber"_s}},
        {u"is_check"_s, u"Check"_s, false, {u"ischeck"_s, u"isacontrol"_s, u"iscontrol"_s, u"check"_s, u"control"_s}},
        {u"pedigree"_s, u"Pedigree"_s, false, {u"pedigree"_s, u"pedigreestring"_s, u"parentage"_s}},
        {u"germplasm_type"_s, u"Line type"_s, false, {u"germplasmtype"_s, u"linetype"_s}},
        {u"trial_code"_s, u"Trial code"_s, true,
         {u"trialcode"_s, u"trialname"_s, u"trial"_s, u"studyname"_s, u"experiment"_s}},
        {u"trial_name"_s, u"Trial name"_s, true, {u"trialtitle"_s, u"trialname"_s}},
        {u"harvest_year"_s, u"Harvest year"_s, true, {u"harvestyear"_s, u"year"_s}},
        {u"season"_s, u"Season"_s, true, {u"season"_s}},
        {u"trial_type"_s, u"Trial type"_s, true, {u"trialtype"_s}},
        {u"location"_s, u"Location"_s, true, {u"location"_s, u"locationcode"_s, u"locationname"_s, u"site"_s}},
        {u"experimental_design"_s, u"Design"_s, true, {u"experimentaldesign"_s, u"designtype"_s, u"design"_s}},
        {u"planting_date"_s, u"Planting date"_s, true, {u"plantingdate"_s, u"planted"_s, u"sowingdate"_s}},
        {u"harvest_date"_s, u"Harvest date"_s, true, {u"harvestdate"_s, u"harvested"_s}},
        {u"notes"_s, u"Notes"_s, true, {u"notes"_s, u"description"_s, u"trialdescription"_s}},
    };
    return fields;
}

const QList<ImportField> &accessionFields()
{
    static const QList<ImportField> fields{
        {u"designation"_s, u"Accession name (designation)"_s, false,
         {u"accessionname"_s, u"designation"_s, u"germplasmname"_s, u"linename"_s, u"line"_s, u"entryname"_s,
          u"accession"_s, u"name"_s}},
        {u"species"_s, u"Species"_s, false, {u"speciesname"_s, u"species"_s}},
        {u"synonyms"_s, u"Synonyms"_s, false, {u"synonyms"_s, u"synonym"_s, u"alias"_s, u"othernames"_s}},
        {u"population"_s, u"Population"_s, false, {u"populationname"_s, u"population"_s}},
        {u"organization"_s, u"Organization"_s, false,
         {u"organizationnames"_s, u"organizationname"_s, u"organization"_s, u"organizations"_s}},
        {u"variety_name"_s, u"Variety name"_s, false,
         {u"varietys"_s, u"variety"_s, u"varietyname"_s, u"varieties"_s, u"cultivar"_s}},
        {u"country_of_origin"_s, u"Country of origin"_s, false,
         {u"countryoforigins"_s, u"countryoforigin"_s, u"country"_s, u"origin"_s}},
        {u"accession_number"_s, u"Accession number / PI"_s, false,
         {u"accessionnumbers"_s, u"accessionnumber"_s, u"pinumber"_s, u"pi"_s}},
        {u"pedigree_string"_s, u"Pedigree"_s, false,
         {u"purdypedigree"_s, u"pedigree"_s, u"pedigreestring"_s, u"parentage"_s}},
        {u"filial_generation"_s, u"Generation"_s, false, {u"filialgeneration"_s, u"generation"_s}},
        {u"germplasm_type"_s, u"Line type"_s, false, {u"germplasmtype"_s, u"linetype"_s}},
        {u"market_class"_s, u"Market class"_s, false, {u"marketclass"_s}},
        {u"notes"_s, u"Notes"_s, false, {u"notess"_s, u"notes"_s, u"note"_s, u"description"_s}},
    };
    return fields;
}

TraitColumn readTraitColumn(const QString &column)
{
    static const QRegularExpression id(u"^(.+)\\|([A-Za-z_]+[A-Za-z0-9_]*:\\d+)$"_s);
    const auto match = id.match(column.trimmed());
    if (!match.hasMatch())
        return {column.trimmed(), {}, {}};
    const QString label = match.captured(1).trimmed();
    const qsizetype bar = label.indexOf(u'|');
    TraitColumn t{(bar < 0 ? label : label.first(bar)).trimmed(), {}, match.captured(2)};
    if (bar >= 0)
        t.series = t.name;
    // T3 can put a short name first, as in "YLD kg/ha = Grain yield - kg/ha".
    if (const qsizetype equal = t.name.indexOf(u" = "_s); equal > 0)
        t.name = t.name.sliced(equal + 3).trimmed();
    if (const qsizetype dash = t.name.lastIndexOf(u" - "_s); dash > 0) {
        t.unit = t.name.sliced(dash + 3).trimmed();
        t.name = t.name.first(dash).trimmed();
        if (t.unit.compare("standard deviation"_L1, Qt::CaseInsensitive) == 0) {
            t.name += u", "_s + t.unit; // or it would have the name of the trait itself
            t.unit.clear();
        }
    }
    if (bar >= 0)
        t.name += u", "_s + label.sliced(bar + 1).replace(u'|', u", "_s).simplified();
    return t;
}

QList<ColumnLine> columnLines(const QStringList &columns, bool grouped)
{
    QList<ColumnLine> lines;
    QHash<QString, qsizetype> lineOf; // by series
    for (const QString &column : columns) {
        const QString series = grouped ? readTraitColumn(column).series : QString();
        if (!series.isEmpty()) {
            if (const auto it = lineOf.constFind(series); it != lineOf.cend()) {
                lines[*it].columns << column;
                continue;
            }
            lineOf.insert(series, lines.size());
        }
        lines << ColumnLine{column, {column}};
    }
    for (ColumnLine &line : lines) {
        if (line.columns.size() > 1)
            line.label = u"%1 (%2 columns)"_s.arg(readTraitColumn(line.columns[0]).series).arg(line.columns.size());
    }
    const auto rank = [](const ColumnLine &line) {
        const TraitColumn t = readTraitColumn(line.columns[0]);
        return t.ontologyId.isEmpty() ? 2 : t.series.isEmpty() ? 0 : 1;
    };
    std::stable_sort(lines.begin(), lines.end(), [&](const ColumnLine &a, const ColumnLine &b) { return rank(a) < rank(b); });
    return lines;
}

bool isNoValue(const QString &text)
{
    static const QSet<QString> missing{u""_s, u"."_s, u"-"_s, u"na"_s, u"n/a"_s, u"nan"_s, u"null"_s, u"#n/a"_s, u"#n/a!"_s};
    return missing.contains(text.trimmed().toLower());
}

QString matchingTrait(const QString &column, const QList<Trait> &traits)
{
    const TraitColumn wanted = readTraitColumn(column);
    if (!wanted.ontologyId.isEmpty()) {
        for (const Trait &t : traits) {
            if (t.ontologyId.compare(wanted.ontologyId, Qt::CaseInsensitive) == 0)
                return t.code;
        }
    }
    const auto plain = [](QString unit) { return unit.remove(u' ').toLower(); };
    for (const Trait &t : traits) {
        const bool sameName = simplified(wanted.name) == simplified(t.code) || simplified(wanted.name) == simplified(t.name);
        const bool otherId = !wanted.ontologyId.isEmpty() && !t.ontologyId.isEmpty();
        // Without a unit in a T3 name there is no telling whether it is the same trait.
        const bool sameUnit = wanted.ontologyId.isEmpty() || plain(wanted.unit) == plain(t.unit);
        if (sameName && sameUnit && !otherId)
            return t.code;
    }
    return {};
}

QVariantMap proposedTrait(const QString &column, bool isText, const QStringList &usedCodes)
{
    const TraitColumn t = readTraitColumn(column);
    QString base = t.name.toUpper().replace(u"STANDARD DEVIATION"_s, u"SD"_s);
    static const QRegularExpression other(u"[^\\p{L}\\p{N}]+"_s);
    base.replace(other, u"_"_s);
    if (const QString unit = simplified(t.unit).toUpper(); !unit.isEmpty() && unit.size() <= 6)
        base += u'_' + unit;
    base = base.left(40);
    while (base.startsWith(u'_'))
        base.removeFirst();
    while (base.endsWith(u'_'))
        base.chop(1);
    if (base.isEmpty())
        base = u"TRAIT"_s;
    QString code = base;
    for (int i = 2; usedCodes.contains(code, Qt::CaseInsensitive); ++i)
        code = u"%1_%2"_s.arg(base).arg(i);

    QString category = u"Agronomic"_s;
    static const QList<std::pair<QString, QRegularExpression>> categories{
        {u"Imaging"_s, QRegularExpression(u"\\bUAS\\b|\\bUAV\\b|\\bNDVI\\b|\\bNDRE\\b"_s, QRegularExpression::CaseInsensitiveOption)},
        {u"Disease"_s, QRegularExpression(u"rust|blight|mildew|virus|disease|blotch|smut|fhb|don\\b"_s, QRegularExpression::CaseInsensitiveOption)},
        {u"Quality"_s, QRegularExpression(u"protein|gluten|falling|flour|dough|loaf|hardness|moisture"_s, QRegularExpression::CaseInsensitiveOption)},
        {u"Yield Component"_s, QRegularExpression(u"yield|weight|kernel|spike|tiller"_s, QRegularExpression::CaseInsensitiveOption)}};
    for (const auto &[name, pattern] : categories) {
        if (pattern.match(t.name).hasMatch()) {
            category = name;
            break;
        }
    }
    return {{u"trait_name"_s, t.name},
            {u"trait_code"_s, code},
            {u"category"_s, category},
            {u"unit"_s, t.unit.isEmpty() ? QVariant() : QVariant(t.unit)},
            {u"data_type"_s, isText ? u"TEXT"_s : u"NUMERIC"_s},
            {u"ontology_id"_s, t.ontologyId.isEmpty() ? QVariant() : QVariant(t.ontologyId)}};
}

bool ImportTemplate::fits(const QStringList &fileColumns) const
{
    return !columns.isEmpty() && std::all_of(columns.cbegin(), columns.cend(), [&](const QString &column) {
        return fileColumns.contains(column);
    });
}

QJsonObject ImportTemplate::toJson() const
{
    return {{u"headerRow"_s, headerRow}, {u"columns"_s, toObject(columns)}, {u"others"_s, toObject(others)}};
}

ImportTemplate ImportTemplate::fromJson(const QJsonObject &json)
{
    ImportTemplate t;
    t.headerRow = std::max(1, json[u"headerRow"_s].toInt(1));
    t.columns = fromObject(json[u"columns"_s].toObject());
    t.others = fromObject(json[u"others"_s].toObject());
    return t;
}

ImportTemplate suggestTemplate(const QStringList &fileColumns, const QList<Trait> &traits,
                               const QList<ImportField> &fields)
{
    ImportTemplate t;
    QHash<QString, QString> free; // simplified name -> column
    for (const QString &column : fileColumns) {
        if (!free.contains(simplified(column)))
            free.insert(simplified(column), column);
    }
    for (const ImportField &field : fields) {
        for (const QString &name : field.names) {
            if (free.contains(name)) {
                t.columns.insert(field.key, free.take(name));
                break;
            }
        }
    }
    const QStringList matched = t.columns.values();
    QSet<QString> found;
    for (const QString &column : fileColumns) {
        const QString code = matched.contains(column) ? QString() : matchingTrait(column, traits);
        if (!code.isEmpty() && !found.contains(code)) {
            t.others.insert(column, code);
            found << code;
        }
    }
    return t;
}

Table applyTemplate(const Table &table, const ImportTemplate &t, const QList<ImportField> &fields)
{
    QList<std::pair<QString, qsizetype>> wanted; // new name, column in the file
    QSet<QString> used, traitCodes;
    for (const ImportField &field : fields) {
        const QString column = t.columns.value(field.key);
        if (const qsizetype i = table.columns.indexOf(column); !column.isEmpty() && i >= 0) {
            wanted << std::pair(field.key, i);
            used << column;
        }
    }
    for (qsizetype i = 0; i < table.columns.size(); ++i) {
        const QString &column = table.columns[i];
        const QString use = t.others.value(column, ImportTemplate::Keep);
        if (used.contains(column) || use == ImportTemplate::Ignore)
            continue;
        if (use == ImportTemplate::Keep) {
            wanted << std::pair(extraPrefix + column, i);
        } else {
            if (traitCodes.contains(use))
                throw Error(u"Two columns are matched to the trait %1."_s.arg(use));
            traitCodes << use;
            wanted << std::pair(use, i);
        }
    }

    Table result;
    result.fileRows = table.fileRows;
    result.rows.resize(table.rows.size());
    for (const auto &[name, column] : std::as_const(wanted)) {
        const bool filled = std::any_of(table.rows.cbegin(), table.rows.cend(),
                                        [column](const auto &row) { return row[column].isValid(); });
        if (!filled)
            continue;
        result.columns << name;
        result.fileNames.insert(name, table.columns[column]);
        for (qsizetype r = 0; r < table.rows.size(); ++r)
            result.rows[r] << table.rows[r][column];
    }
    return result;
}

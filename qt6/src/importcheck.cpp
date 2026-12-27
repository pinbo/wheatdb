// Finds everything that is wrong in a file with plots or trait values, before anything is stored.
#include "database.h"

#include "rowreader.h"
#include "trialimport.h"

#include <QSet>

QList<Trait> Database::traitsOf(const Table &table, const QList<QVariantMap> &newTraits)
{
    QList<Trait> all = traits(), found;
    for (const QVariantMap &t : newTraits) {
        Trait trait;
        trait.code = t[u"trait_code"_s].toString();
        const QString type = t[u"data_type"_s].toString();
        trait.isText = type == "TEXT"_L1 || type == "CATEGORICAL"_L1;
        trait.min = t.value(u"min_valid"_s);
        trait.max = t.value(u"max_valid"_s);
        all << trait;
    }
    for (const Trait &t : std::as_const(all)) {
        if (table.columns.contains(t.code))
            found << t;
    }
    return found;
}

void Database::checkTraits(const RowReader &row, const Table &table, const QList<Trait> &traits, QList<ImportProblem> &problems)
{
    for (const Trait &trait : traits) {
        const QString text = row.optionalText(trait.code);
        if (trait.isText || isNoValue(text))
            continue;
        const qsizetype before = problems.size();
        const double value = row.real(trait.code);
        if (problems.size() > before || !trait.outOfRange(value))
            continue;
        const auto limit = [](const QVariant &v) { return v.isValid() && !v.isNull() ? cellText(v) : u"any"_s; };
        problems << ImportProblem{row.fileRow(), {}, table.nameInFile(trait.code),
                                  u"= %1 is outside the valid range (%2 to %3)"_s.arg(text, limit(trait.min), limit(trait.max)), false};
    }
}

QList<ImportProblem> Database::checkPlots(const Table &table, const TrialInfo &defaults, qint64 intoTrial,
                                          const QList<QVariantMap> &newTraits)
{
    const auto has = [&](const QString &column) { return table.columns.contains(column); };
    struct Known {
        qint64 id = 0;
        QHash<QString, QString> first; // values that must be the same in all rows
    };
    QHash<QString, Known> trials;
    QHash<QString, int> rowOf; // by plot
    QSet<QString> told;
    QList<ImportProblem> problems;
    const QList<Trait> inFile = traitsOf(table, newTraits);
    QString intoCode;
    if (intoTrial)
        intoCode = scalar(u"SELECT trial_code FROM trials WHERE trial_id = ?"_s, {intoTrial}).toString();
    else if (!has(u"trial_code"_s) && defaults.code.trimmed().isEmpty())
        problems << ImportProblem{0, {}, {}, u"Trial code is required."_s};

    for (qsizetype i = 0; i < table.rows.size(); ++i) {
        const qsizetype before = problems.size();
        const RowReader row(table, i, &problems);
        const auto add = [&](const QString &column, const QString &problem, bool mustFix = true) {
            problems << ImportProblem{table.fileRows[i], {}, column.isEmpty() ? column : table.nameInFile(column), problem, mustFix};
        };

        const QString code = intoTrial ? intoCode : has(u"trial_code"_s) ? row.requiredText(u"trial_code"_s) : defaults.code;
        if (!trials.contains(code)) {
            Known trial;
            trial.id = intoTrial ? intoTrial : scalar(u"SELECT trial_id FROM trials WHERE trial_code = ?"_s, {code}).toLongLong();
            trials.insert(code, trial);
            if (!trial.id && !code.isEmpty()) {
                if (row.optionalText(u"location"_s).isEmpty() && defaults.locationName.trimmed().isEmpty() && defaults.locationCode.trimmed().isEmpty())
                    add(u"location"_s, u"is empty, and the new trial %1 needs one"_s.arg(code));
                const qsizetype errors = problems.size();
                const qint64 year = row.optionalInteger(u"harvest_year"_s, defaults.harvestYear).toLongLong();
                if (problems.size() == errors && (year < 1900 || year > 2200))
                    add(u"harvest_year"_s, u"%1 is not a year"_s.arg(year));
            }
            if (!intoTrial) {
                for (const QString &column : {u"planting_date"_s, u"harvest_date"_s}) {
                    if (const QString text = row.optionalText(column); !text.isEmpty() && !readDate(text).isValid())
                        add(column, u"\"%1\" is not a date and will be left out"_s.arg(text), false);
                }
            }
        }
        Known &trial = trials[code];
        if (!intoTrial) {
            for (const QString &column : {u"location"_s, u"harvest_year"_s}) {
                const QString value = row.optionalText(column);
                if (value.isEmpty() || code.isEmpty())
                    continue;
                if (const QString first = trial.first.value(column, value); first != value) {
                    const QString key = code + u'\n' + column + u'\n' + value;
                    if (!told.contains(key))
                        add(column, u"%1: trial %2 has more than one (%3 before). Give each its own trial name"_s.arg(value, code, first));
                    told.insert(key);
                }
                if (!trial.first.contains(column))
                    trial.first.insert(column, value);
            }
        }

        QString barcode;
        if (has(u"plot_barcode"_s)) {
            barcode = row.requiredText(u"plot_barcode"_s);
        } else if (const QString number = row.requiredText(u"plot_number"_s); !number.isEmpty()) {
            barcode = code + u'-' + number;
        }
        bool isNew = !barcode.isEmpty();
        if (!barcode.isEmpty()) {
            const Rows old = select(u"SELECT p.trial_id, t.trial_code FROM plots p JOIN trials t ON p.trial_id = t.trial_id "
                                    u"WHERE p.plot_barcode = ?"_s, {barcode});
            isNew = old.isEmpty();
            if (!isNew && old[0][0].toLongLong() != trial.id) {
                add({}, u"plot %1 already belongs to trial %2. To add data to that trial, select it and use Import Data."_s
                            .arg(barcode, old[0][1].toString()));
            }
            if (const int first = rowOf.value(barcode))
                add({}, u"plot %1 is also in row %2"_s.arg(barcode).arg(first), false);
            else
                rowOf.insert(barcode, table.fileRows[i]);
        }
        if (isNew) {
            row.requiredText(u"designation"_s);
            row.optionalInteger(u"entry_number"_s);
            row.flag(u"is_check"_s);
        }
        for (const QString &column : {u"rep"_s, u"range_row"_s, u"pass_col"_s}) {
            if (has(column))
                row.integer(column);
        }
        row.optionalInteger(u"block"_s);
        checkTraits(row, table, inFile, problems);
        for (qsizetype p = before; p < problems.size(); ++p)
            problems[p].plot = barcode;
    }
    return problems;
}

QList<ImportProblem> Database::checkPhenotypes(const Table &table, const QList<QVariantMap> &newTraits)
{
    QList<ImportProblem> problems;
    const QList<Trait> inFile = traitsOf(table, newTraits);
    const QHash<QString, PlotPlace> places = plotPlaces();
    QHash<QString, int> rowOf; // by plot
    for (qsizetype i = 0; i < table.rows.size(); ++i) {
        const qsizetype before = problems.size();
        const RowReader row(table, i, &problems);
        const QString barcode = row.requiredText(u"plot_barcode"_s);
        if (!barcode.isEmpty() && !places.contains(barcode)) {
            problems << ImportProblem{table.fileRows[i], barcode, {}, u"plot %1 is not in the database and will be skipped"_s.arg(barcode), false};
            continue;
        }
        if (const int first = rowOf.value(barcode))
            problems << ImportProblem{table.fileRows[i], {}, {}, u"plot %1 is also in row %2"_s.arg(barcode).arg(first), false};
        else if (!barcode.isEmpty())
            rowOf.insert(barcode, table.fileRows[i]);
        checkTraits(row, table, inFile, problems);
        for (qsizetype p = before; p < problems.size(); ++p)
            problems[p].plot = barcode;
    }
    return problems;
}

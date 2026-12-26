// Finding likely mistakes, and merging lines that were entered twice.
#include "trialdata.h"

#include <QMap>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

QString DataIssue::kindName(Kind kind)
{
    switch (kind) {
    case OutOfRange: return u"Outside the valid range"_s;
    case Unusual: return u"Unusual value"_s;
    case MissingValues: return u"Missing values"_s;
    case SamePosition: return u"Same place in the field"_s;
    case Replication: return u"Uneven replication"_s;
    case SimilarNames: return u"Similar names"_s;
    }
    return {};
}

QString plainName(const QString &designation)
{
    const QString name = designation.simplified().toUpper();
    QString plain;
    bool gap = false;
    for (const QChar c : name) {
        if (!c.isLetterOrNumber()) {
            gap = true;
            continue;
        }
        const QChar next = c == u'O' ? QChar(u'0') : c;
        if (gap && !plain.isEmpty() && plain.back().isDigit() && next.isDigit())
            plain += u'-';
        plain += next;
        gap = false;
    }
    return plain;
}

static double median(QList<double> values)
{
    std::sort(values.begin(), values.end());
    const qsizetype n = values.size();
    return (values[(n - 1) / 2] + values[n / 2]) / 2;
}

QList<DataIssue> Database::dataIssues(const QList<qint64> &trialIds, bool names)
{
    QList<DataIssue> issues;
    Analysis lines;
    const QList<TrialData> trials = trialData(trialIds, {}, false, AnalysisModel::FromDesign, lines);
    const QList<Trait> allTraits = traits();
    const auto nameList = [](const QStringList &all) {
        return all.first(std::min<qsizetype>(8, all.size())).join(u", "_s)
            + (all.size() > 8 ? u" and %1 more"_s.arg(all.size() - 8) : QString());
    };
    for (qsizetype t = 0; t < trials.size(); ++t) {
        const TrialData &trial = trials[t];
        const auto valueIssue = [&](DataIssue::Kind kind, const TrialData::Plot &plot, const Trait &trait, double value,
                                    const QString &problem) {
            DataIssue issue{kind, trial.code, plot.barcode, lines.entries[plot.entry].designation, trait.code, cellText(value), problem};
            issue.trialId = trialIds[t];
            issue.plotId = plot.id;
            issue.traitId = trait.id;
            issue.item = plot.barcode + u' ' + trait.code;
            issue.details = DataIssue::kindName(kind) + u": "_s + issue.value;
            issues << issue;
        };
        const auto trialIssue = [&](DataIssue::Kind kind, const QString &plot, const QString &line, const QString &trait,
                                    const QString &problem) {
            DataIssue issue{kind, trial.code, plot, line, trait, {}, problem};
            issue.trialId = trialIds[t];
            issue.item = QStringList{trial.code, plot, line, trait}.join(u' ').simplified();
            issue.details = DataIssue::kindName(kind) + u": "_s + problem;
            issues << issue;
            return issues.size() - 1;
        };

        for (const Trait &trait : allTraits) {
            const QList<FieldPlot> values = trial.values.value(trait.id);
            const QList<int> plotOf = trial.plotOf.value(trait.id);
            if (values.isEmpty())
                continue;
            QList<PlotValue> forFit; // without values that are clearly wrong
            QList<qsizetype> index;
            for (qsizetype i = 0; i < values.size(); ++i) {
                const double v = values[i].value;
                if (trait.outOfRange(v)) {
                    valueIssue(DataIssue::OutOfRange, trial.plots[plotOf[i]], trait, v,
                               u"Valid values are %1 to %2."_s.arg(trait.min.isValid() ? cellText(trait.min) : u"any"_s,
                                                                   trait.max.isValid() ? cellText(trait.max) : u"any"_s));
                } else {
                    forFit << PlotValue{values[i].line, values[i].block, v};
                    index << i;
                }
            }
            if (forFit.size() < 8)
                continue;
            const Fit fit = fitEntries(forFit, int(lines.entries.size()), trial.blocks);
            const double df = fit.errorDf;
            const auto expected = [](double x) { return cellText(QString::number(x, 'g', 4).toDouble()); };
            if (fit.connected && fit.errorDf >= 5 && fit.residuals.size() == forFit.size()) {
                // Each value against the others, allowing for the number of plots looked at. The residual of a line
                // with few plots varies less, and that of a single plot is always 0.
                QHash<int, int> plotsOf;
                for (const PlotValue &v : std::as_const(forFit))
                    ++plotsOf[v.entry];
                double replicated = 0;
                for (const PlotValue &v : std::as_const(forFit))
                    replicated += plotsOf[v.entry] > 1;
                const double share = std::min(1.0, df / double(forFit.size() - plotsOf.size())); // the rest is for the blocks
                for (qsizetype i = 0; i < forFit.size() && std::sqrt(fit.errorMs) > 1e-9 * (std::abs(fit.mean) + 1); ++i) {
                    const double free = (1 - 1.0 / plotsOf[forFit[i].entry]) * share;
                    if (free <= 0)
                        continue;
                    const double z = fit.residuals[i] / std::sqrt(fit.errorMs * free), rest = df - z * z;
                    if (std::abs(z) < 2 || (rest > 1e-9 && fTestP(z * z * (df - 1) / rest, 1, df - 1) * replicated > 0.01))
                        continue;
                    valueIssue(DataIssue::Unusual, trial.plots[plotOf[index[i]]], trait, forFit[i].value,
                               u"About %1 is expected from the other plots of the line."_s
                                   .arg(expected(forFit[i].value - fit.residuals[i] / free)));
                }
            } else {
                // Lines without reps can only be compared with each other.
                QList<double> all;
                for (const PlotValue &v : std::as_const(forFit))
                    all << v.value;
                const double middle = median(all);
                for (double &v : all)
                    v = std::abs(v - middle);
                const double spread = 1.4826 * median(all);
                for (qsizetype i = 0; i < forFit.size() && spread > 0; ++i) {
                    if (std::abs(forFit[i].value - middle) > 5 * spread)
                        valueIssue(DataIssue::Unusual, trial.plots[plotOf[index[i]]], trait, forFit[i].value,
                                   u"Far from the other plots. Half of them are above %1."_s.arg(expected(middle)));
                }
            }
        }

        // Values recorded in most plots, but not in all. Outliers are not missing.
        QHash<qint64, QSet<qint64>> measured;
        each(u"SELECT DISTINCT o.trait_id, o.plot_id FROM plots p CROSS JOIN observations o ON o.plot_id = p.plot_id "
             u"WHERE p.trial_id = ?"_s, {trialIds[t]}, [&](const QVariantList &r) { measured[r[0].toLongLong()] << r[1].toLongLong(); });
        for (const Trait &trait : allTraits) {
            const QSet<qint64> have = measured.value(trait.id);
            if (have.size() * 2 < trial.plots.size() || have.size() >= trial.plots.size() || have.isEmpty())
                continue;
            QStringList without;
            qint64 first = 0;
            for (const TrialData::Plot &p : trial.plots) {
                if (have.contains(p.id))
                    continue;
                without << p.barcode;
                if (!first)
                    first = p.id;
            }
            const qsizetype i = trialIssue(DataIssue::MissingValues, without.size() == 1 ? without[0] : QString(), {}, trait.code,
                                           u"%1 of %2 plots have no value: %3"_s.arg(without.size()).arg(trial.plots.size()).arg(nameList(without)));
            issues[i].plotId = first;
            if (without.size() == 1)
                issues[i].traitId = trait.id;
        }

        QMap<std::pair<int, int>, QStringList> places;
        for (const TrialData::Plot &p : trial.plots) {
            if (p.range > 0 && p.pass > 0)
                places[{p.range, p.pass}] << p.barcode;
        }
        for (auto it = places.cbegin(); it != places.cend(); ++it) {
            if (it->size() > 1)
                trialIssue(DataIssue::SamePosition, it->at(0), {}, {},
                           u"Range %1, pass %2 has %3 plots: %4"_s.arg(it.key().first).arg(it.key().second).arg(it->size()).arg(nameList(*it)));
        }

        // Where most lines are once in every rep, others may be a mistake. Checks are often repeated.
        QMap<int, QMap<int, int>> perRep; // entry -> rep -> plots
        QSet<int> checks;
        for (const TrialData::Plot &p : trial.plots) {
            ++perRep[p.entry][p.rep];
            if (p.check)
                checks.insert(p.entry);
        }
        for (int check : std::as_const(checks))
            perRep.remove(check);
        const auto isEven = [&](const QMap<int, int> &reps) {
            return reps.size() == trial.reps && std::all_of(reps.cbegin(), reps.cend(), [](int n) { return n == 1; });
        };
        const auto even = std::count_if(perRep.cbegin(), perRep.cend(), isEven);
        if (trial.reps > 1 && even < perRep.size() && even * 10 >= perRep.size() * 8) {
            for (auto it = perRep.cbegin(); it != perRep.cend(); ++it) {
                if (isEven(*it))
                    continue;
                QStringList twice;
                for (auto r = it->cbegin(); r != it->cend(); ++r) {
                    if (*r > 1)
                        twice << u"%1 plots in rep %2"_s.arg(*r).arg(r.key());
                }
                const QString reps = it->size() < trial.reps ? u"In %1 of %2 reps"_s.arg(it->size()).arg(trial.reps) : QString();
                trialIssue(DataIssue::Replication, {}, lines.entries[it.key()].designation, {},
                           QStringList{reps, twice.join(u", "_s)}.filter(QRegularExpression(u"."_s)).join(u"; "_s)
                               + (twice.isEmpty() ? u"."_s : u". If it is a check, right-click it in Trials & Plots to mark it."_s));
            }
        }
    }

    if (names) {
        struct Name { qint64 id; QString name; };
        QHash<QString, QList<Name>> byName;
        QList<std::pair<Name, QString>> synonyms;
        each(u"SELECT germplasm_id, designation, synonyms FROM germplasm ORDER BY germplasm_id"_s, {}, [&](const QVariantList &r) {
            const Name name{r[0].toLongLong(), r[1].toString()};
            if (const QString plain = plainName(name.name); !plain.isEmpty())
                byName[plain] << name;
            for (const QString &s : r[2].toString().split(u',', Qt::SkipEmptyParts))
                synonyms << std::pair(name, s.trimmed());
        });
        QSet<std::pair<qint64, qint64>> seen;
        const auto add = [&](const Name &a, const Name &b, const QString &problem) {
            if (a.id == b.id || seen.contains({a.id, b.id}) || seen.contains({b.id, a.id}))
                return;
            seen.insert({a.id, b.id});
            DataIssue issue{DataIssue::SimilarNames, {}, {}, a.name, {}, b.name, problem};
            issue.lineId = a.id;
            issue.otherLineId = b.id;
            issue.item = a.name + u" / "_s + b.name;
            issue.details = DataIssue::kindName(DataIssue::SimilarNames);
            issues << issue;
        };
        QStringList keys = byName.keys();
        keys.sort();
        for (const QString &key : std::as_const(keys)) {
            const QList<Name> &same = byName[key];
            for (qsizetype i = 1; i < same.size(); ++i)
                add(same[0], same[i], u"%1 and %2 may be one line."_s.arg(same[0].name, same[i].name));
        }
        for (const auto &[line, synonym] : std::as_const(synonyms)) {
            for (const Name &other : byName.value(plainName(synonym)))
                add(line, other, u"%1 is also a synonym of %2."_s.arg(other.name, line.name));
        }
    }

    QSet<std::pair<QString, QString>> accepted;
    each(u"SELECT item, details FROM change_log WHERE action = 'Checked'"_s, {},
         [&](const QVariantList &r) { accepted.insert({r[0].toString(), r[1].toString()}); });
    issues.removeIf([&](const DataIssue &i) { return accepted.contains({i.item, i.details}); });
    return issues;
}

QString Database::issueHint(const QStringList &codes)
{
    QList<qint64> ids;
    for (const QVariantList &t : trials()) {
        if (codes.contains(t[1].toString()))
            ids << t[0].toLongLong();
    }
    if (ids.isEmpty() || ids.size() > 100) // would take long
        return {};
    const qsizetype count = dataIssues(ids, false).size();
    return count == 0 ? QString()
                      : u"\n\nThe Data Checks tab lists %1 thing(s) to look at, such as unusual or missing values."_s.arg(count);
}

void Database::acceptIssues(const QList<DataIssue> &issues)
{
    transaction([&] {
        for (const DataIssue &issue : issues)
            log(u"Checked"_s, issue.item, issue.details);
    });
}

int Database::setCheck(qint64 trialId, qint64 germplasmId, bool check)
{
    int plots = 0;
    transaction([&] {
        plots = scalar(u"SELECT COUNT(*) FROM plots WHERE trial_id = ? AND germplasm_id = ?"_s, {trialId, germplasmId}).toInt();
        run(u"UPDATE plots SET is_check = ? WHERE trial_id = ? AND germplasm_id = ?"_s, {check ? 1 : 0, trialId, germplasmId});
        log(u"Edit"_s, u"Trial "_s + scalar(u"SELECT trial_code FROM trials WHERE trial_id = ?"_s, {trialId}).toString(),
            (check ? u"%1 is a check"_s : u"%1 is not a check"_s)
                .arg(scalar(u"SELECT designation FROM germplasm WHERE germplasm_id = ?"_s, {germplasmId}).toString()));
    });
    return plots;
}

QString Database::mergeLines(qint64 keepId, qint64 removeId)
{
    if (keepId == removeId)
        throw Error(u"Choose two different lines."_s);
    const QVariantMap keep = record(u"germplasm"_s, keepId), gone = record(u"germplasm"_s, removeId);
    const QString keepName = keep[u"designation"_s].toString(), goneName = gone[u"designation"_s].toString();
    for (const QString &parent : {u"female_parent_id"_s, u"male_parent_id"_s}) {
        if (keep[parent].toLongLong() == removeId || gone[parent].toLongLong() == keepId)
            throw Error(u"One of these lines is a parent of the other, so they cannot be merged."_s);
    }
    QString summary;
    transaction([&] {
        const auto move = [&](const QString &table, const QString &column) {
            const qint64 count = scalar(u"SELECT COUNT(*) FROM %1 WHERE %2 = ?"_s.arg(table, column), {removeId}).toLongLong();
            run(u"UPDATE %1 SET %2 = ? WHERE %2 = ?"_s.arg(table, column), {keepId, removeId});
            return count;
        };
        const qint64 plots = move(u"plots"_s, u"germplasm_id"_s), lots = move(u"seed_lots"_s, u"germplasm_id"_s);
        move(u"pictures"_s, u"germplasm_id"_s);
        const qint64 crosses = move(u"crosses"_s, u"female_germplasm_id"_s) + move(u"crosses"_s, u"male_germplasm_id"_s)
            + move(u"crosses"_s, u"resulting_germplasm_id"_s);
        const qint64 progeny = move(u"germplasm"_s, u"female_parent_id"_s) + move(u"germplasm"_s, u"male_parent_id"_s);
        // A marker can only have one call per line.
        const QStringList conflicts = [&] {
            QStringList list;
            for (const QVariantList &r : select(u"SELECT m.marker_name, a.allele_call, b.allele_call FROM genotype_calls a "
                                                u"JOIN genotype_calls b ON b.marker_id = a.marker_id AND b.germplasm_id = ? "
                                                u"JOIN markers m ON m.marker_id = a.marker_id "
                                                u"WHERE a.germplasm_id = ? AND a.allele_call <> b.allele_call"_s, {removeId, keepId}))
                list << u"%1 (%2 kept, %3 lost)"_s.arg(r[0].toString(), r[1].toString(), r[2].toString());
            return list;
        }();
        run(u"DELETE FROM genotype_calls WHERE germplasm_id = ? AND marker_id IN "
            u"(SELECT marker_id FROM genotype_calls WHERE germplasm_id = ?)"_s, {removeId, keepId});
        const qint64 calls = move(u"genotype_calls"_s, u"germplasm_id"_s);

        QVariantMap values;
        QStringList synonyms = keep[u"synonyms"_s].toString().split(u',', Qt::SkipEmptyParts);
        synonyms << goneName << gone[u"synonyms"_s].toString().split(u',', Qt::SkipEmptyParts);
        for (QString &s : synonyms)
            s = s.trimmed();
        synonyms.removeDuplicates();
        synonyms.removeAll(keepName);
        values.insert(u"synonyms"_s, synonyms.join(u", "_s));
        for (auto it = gone.cbegin(); it != gone.cend(); ++it) { // fills in what the kept line does not have
            if (keep.value(it.key()).toString().isEmpty() && !it->toString().isEmpty() && !values.contains(it.key()))
                values.insert(it.key(), *it);
        }
        save(u"germplasm"_s, keepId, values);
        run(u"DELETE FROM germplasm WHERE germplasm_id = ?"_s, {removeId});
        summary = u"%1 plots, %2 seed lots, %3 crosses, %4 progeny and %5 marker calls of %6 are now of %7."_s
                      .arg(plots).arg(lots).arg(crosses).arg(progeny).arg(calls).arg(goneName, keepName);
        if (!conflicts.isEmpty())
            summary += u" Marker calls that differed: %1."_s.arg(conflicts.join(u", "_s));
        log(u"Merge"_s, u"Line "_s + keepName, summary);
    });
    return summary;
}

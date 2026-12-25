// Line means, analysis of variance and field correction of trials.
#include "database.h"

#include <QSet>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <limits>
#include <thread>
#include <vector>

using namespace Qt::StringLiterals;

namespace {

constexpr double missing = std::numeric_limits<double>::quiet_NaN();

QString idList(const QList<qint64> &ids)
{
    QStringList list;
    for (qint64 id : ids)
        list << QString::number(id);
    return list.join(u',');
}

QString inSubset(bool subsetOnly) // see breeding.cpp
{
    return subsetOnly ? u" AND +p.plot_id IN (SELECT plot_id FROM temp.subset_plots)"_s : QString();
}

// Runs the tasks on all processors, while this thread reports the progress.
void runAll(int tasks, const std::function<void(int)> &task, const std::function<bool(int, int)> &progress)
{
    std::atomic<int> next = 0, done = 0;
    std::vector<std::thread> workers;
    const int count = std::min<int>(tasks, std::max(1u, std::thread::hardware_concurrency()));
    for (int i = 0; i < count; ++i) {
        workers.emplace_back([&] {
            for (int t = next++; t < tasks; t = next++) {
                task(t);
                ++done;
            }
        });
    }
    bool stopped = false;
    while (done < tasks && !stopped) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        if (progress && !progress(done, tasks)) {
            stopped = true;
            next = tasks; // nothing new is started
        }
    }
    for (std::thread &worker : workers)
        worker.join();
    if (stopped)
        throw Error(u"The analysis was stopped."_s);
}

} // namespace

struct Database::TrialData {
    struct Plot {
        int entry, rep, repGroup, range, pass; // repGroup: 0, 1, ... in this trial
        QString barcode;
        bool check;
    };
    QString code, design;
    AnalysisModel::Terms terms;
    int reps = 0, blocks = 0; // blocks: those in the model
    bool splitReps = false;   // reps have several blocks, which the model leaves out
    QList<Plot> plots;
    QHash<qint64, QList<FieldPlot>> values; // by trait id
    QHash<qint64, QList<int>> plotOf;       // for each value
};

AnalysisModel::Terms termsOfDesign(const QString &design)
{
    const QString d = design.toLower();
    if (d.contains("rcbd"_L1) || d.contains("complete block"_L1))
        return AnalysisModel::Reps;
    if (d.contains("crd"_L1) || d.contains("completely random"_L1))
        return AnalysisModel::LinesOnly;
    return AnalysisModel::RepsAndBlocks;
}

QList<Database::TrialData> Database::trialData(const QList<qint64> &trialIds, const QList<qint64> &traitIds,
                                               bool subsetOnly, AnalysisModel::Terms terms, Analysis &result)
{
    QList<TrialData> trials;
    QHash<qint64, int> entryIndex;
    const QString chosenTraits = traitIds.isEmpty() ? QString() : u" AND o.trait_id IN (%1)"_s.arg(idList(traitIds));
    for (qint64 trialId : trialIds) {
        TrialData data;
        const QVariantMap trial = record(u"trials"_s, trialId);
        data.code = trial.value(u"trial_code"_s).toString();
        data.design = trial.value(u"experimental_design"_s).toString();
        data.terms = terms == AnalysisModel::FromDesign ? termsOfDesign(data.design) : terms;
        QHash<qint64, std::pair<int, int>> plots; // plot id -> plot, block in the model
        QHash<int, int> reps;
        QHash<std::pair<int, int>, int> blocks, allBlocks;
        each(uR"(
            SELECT p.plot_id, p.germplasm_id, g.designation, p.is_check, p.rep, p.block, g.stage, g.species,
                   p.range_row, p.pass_col, p.plot_barcode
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
            const int rep = p[4].toInt(), block = p[5].toInt();
            if (!reps.contains(rep))
                reps.insert(rep, int(reps.size()));
            const std::pair<int, int> own(rep, block);
            allBlocks.insert(own, 0);
            const std::pair<int, int> key(data.terms == AnalysisModel::LinesOnly ? 0 : rep,
                                          data.terms == AnalysisModel::RepsAndBlocks ? block : 0);
            if (!blocks.contains(key))
                blocks.insert(key, int(blocks.size()));
            plots.insert(p[0].toLongLong(), {int(data.plots.size()), blocks[key]});
            data.plots << TrialData::Plot{index, rep, reps[rep], p[8].toInt(), p[9].toInt(), p[10].toString(), p[3].toBool()};
        });
        data.reps = int(reps.size());
        data.blocks = int(blocks.size());
        data.splitReps = data.terms == AnalysisModel::Reps && allBlocks.size() > reps.size();
        each(uR"(
            SELECT o.plot_id, o.trait_id, o.value_numeric, o.is_outlier
            FROM plots p JOIN current_observations o ON o.plot_id = p.plot_id
            WHERE p.trial_id = ? AND o.value_numeric IS NOT NULL
        )"_s + chosenTraits + inSubset(subsetOnly), {trialId}, [&](const QVariantList &o) {
            if (o[3].toBool()) {
                ++result.outliers;
                return;
            }
            const auto [place, block] = plots[o[0].toLongLong()];
            const TrialData::Plot &plot = data.plots[place];
            data.values[o[1].toLongLong()] << FieldPlot{plot.entry, block, o[2].toDouble(), plot.range, plot.pass};
            data.plotOf[o[1].toLongLong()] << place;
        });
        trials << data;
    }

    // What the user should know about the model.
    QStringList split, crd;
    for (const TrialData &t : std::as_const(trials)) {
        if (t.splitReps)
            split << t.code;
        if (terms == AnalysisModel::FromDesign && t.terms == AnalysisModel::LinesOnly && t.reps > 1)
            crd << t.code;
        if (t.design.contains("split"_L1, Qt::CaseInsensitive))
            result.notes << u"%1: a split-plot is analysed as if it had one factor, the lines. Use the R tab for the full model."_s.arg(t.code);
    }
    const auto names = [](const QStringList &codes) {
        return codes.first(std::min<qsizetype>(5, codes.size())).join(", "_L1) + (codes.size() > 5 ? u" and %1 more"_s.arg(codes.size() - 5) : QString());
    };
    if (!split.isEmpty())
        result.notes << u"%1: reps have several blocks, which this model leaves out. Choose \"Lines, reps and blocks\" to use them."_s.arg(names(split));
    if (!crd.isEmpty())
        result.notes << u"%1: the design is CRD, so reps are not in the model. If reps are blocks in the field, choose \"Lines and reps (RCBD)\"."_s.arg(names(crd));
    return trials;
}

Analysis Database::analyse(const QList<qint64> &trialIds, const QList<qint64> &traitIds, bool subsetOnly,
                           const AnalysisModel &model)
{
    Analysis result;
    const QList<TrialData> trials = trialData(trialIds, traitIds, subsetOnly, model.terms, result);
    const int entries = int(result.entries.size());

    struct Task {
        qsizetype trial;
        qint64 traitId;
        FieldFit fit;
    };
    QList<Task> tasks;
    QHash<std::pair<qsizetype, qint64>, qsizetype> taskOf;
    if (model.correction != FieldCorrection::None) {
        for (qsizetype t = 0; t < trials.size(); ++t) {
            for (auto it = trials[t].values.cbegin(); it != trials[t].values.cend(); ++it) {
                taskOf.insert({t, it.key()}, tasks.size());
                tasks << Task{t, it.key(), {}};
            }
        }
        Task *list = tasks.data();
        runAll(int(tasks.size()), [&](int i) {
            const TrialData &t = trials[list[i].trial];
            list[i].fit = fitField(*t.values.constFind(list[i].traitId), entries, t.blocks, model.correction);
        }, model.progress);
    }

    QHash<QString, QStringList> uncorrected; // reason -> trials and traits
    QStringList noTrend;                     // trials
    for (const Trait &trait : traits()) {
        if (trait.isText)
            continue;
        QList<PlotValue> trialMeans;
        int trialsWithData = 0, corrected = 0;
        double efficiency = 0;
        Fit fit;
        for (qsizetype t = 0; t < trials.size(); ++t) {
            const QList<FieldPlot> plots = trials[t].values.value(trait.id);
            if (plots.isEmpty())
                continue;
            ++trialsWithData;
            QList<PlotValue> values;
            for (const FieldPlot &p : plots)
                values << PlotValue{p.line, p.block, p.value};
            fit = fitEntries(values, entries, trials[t].blocks);
            if (!fit.connected) {
                result.notes << u"%1, %2: blocks share no lines, so means are not adjusted for blocks."_s
                                    .arg(trials[t].code, trait.code);
            }
            if (model.correction != FieldCorrection::None) {
                const FieldFit &better = tasks[taskOf[{t, trait.id}]].fit;
                if (better.fitted) {
                    ++corrected;
                    if (better.noTrend && !noTrend.contains(trials[t].code))
                        noTrend << trials[t].code;
                    efficiency += std::pow(fit.lsd / better.lsd, 2);
                    fit = better;
                } else {
                    uncorrected[better.problem] << trials[t].code + u' ' + trait.code;
                }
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
        result.efficiency << (corrected ? 100 * efficiency / corrected : missing);
        for (int e = 0; e < entries; ++e) {
            result.entries[e].means.resize(column + 1);
            result.entries[e].means[column] = fit.means[e];
        }
    }
    for (auto it = uncorrected.cbegin(); it != uncorrected.cend(); ++it) {
        const QStringList &where = it.value();
        result.notes << u"No field correction for %1%2: %3."_s
                            .arg(where.first(std::min<qsizetype>(5, where.size())).join(", "_L1),
                                 where.size() > 5 ? u" and %1 more"_s.arg(where.size() - 5) : QString(), it.key());
    }
    if (!noTrend.isEmpty()) {
        result.notes << u"%1%2: too few ranges or passes for a trend (5 are needed), so only ranges and passes are corrected."_s
                            .arg(noTrend.first(std::min<qsizetype>(5, noTrend.size())).join(", "_L1),
                                 noTrend.size() > 5 ? u" and %1 more"_s.arg(noTrend.size() - 5) : QString());
    }
    return result;
}

TraitAnalysis Database::analyseTrait(const QList<qint64> &trialIds, qint64 traitId, bool subsetOnly,
                                     const AnalysisModel &model)
{
    TraitAnalysis result;
    result.lsd = result.correctedLsd = missing;
    Analysis lines;
    QList<TrialData> trials = trialData(trialIds, {traitId}, subsetOnly, model.terms, lines);
    trials.removeIf([&](const TrialData &t) { return t.values.value(traitId).isEmpty(); });
    result.notes = lines.notes;
    if (trials.isEmpty())
        return result;
    const int entries = int(lines.entries.size());

    // Each trial by itself, and the blocks of all trials numbered together.
    struct Mean {
        double sum = 0;
        int n = 0;
        void add(double v) { sum += v; ++n; }
        double level() const { return n ? sum * sum / n : 0; }
    };
    Mean total;
    double rawSs = 0, trialLevel = 0, repLevel = 0, blockLevel = 0, errorSs = 0;
    int repCount = 0, blockCount = 0, errorDf = 0;
    bool connected = true;
    QList<PlotValue> all;
    int offset = 0;
    Fit fit;
    // Values are taken as differences from the first one, which keeps digits in the sums of squares.
    const double base = trials[0].values.value(traitId)[0].value;
    for (const TrialData &t : std::as_const(trials)) {
        QList<PlotValue> values;
        Mean whole;
        QList<Mean> reps(t.reps), blocks(t.blocks);
        const QList<FieldPlot> plots = t.values.value(traitId);
        for (qsizetype i = 0; i < plots.size(); ++i) {
            const double v = plots[i].value - base;
            values << PlotValue{plots[i].line, plots[i].block, plots[i].value};
            all << PlotValue{plots[i].line, plots[i].block + offset, plots[i].value};
            rawSs += v * v;
            total.add(v);
            whole.add(v);
            blocks[plots[i].block].add(v);
            reps[t.terms == AnalysisModel::LinesOnly ? 0 : t.plots[t.plotOf.value(traitId)[i]].repGroup].add(v);
        }
        offset += t.blocks;
        trialLevel += whole.level();
        for (const Mean &m : std::as_const(reps)) {
            repLevel += m.level();
            repCount += m.n > 0;
        }
        for (const Mean &m : std::as_const(blocks)) {
            blockLevel += m.level();
            blockCount += m.n > 0;
        }
        fit = fitEntries(values, entries, t.blocks);
        connected = connected && fit.connected;
        if (fit.connected) {
            errorSs += fit.errorSs;
            errorDf += fit.errorDf;
        }
    }
    const bool blocksInReps = blockCount > repCount;

    const int trialCount = int(trials.size());
    const auto row = [&](const QString &source, double df, double ss) {
        if (df > 0)
            result.anova << TraitAnalysis::Row{source, df, std::max(0.0, ss), std::max(0.0, ss) / df, missing, missing};
    };
    const auto test = [&](const QString &source, const QString &against) {
        const auto find = [&](const QString &name) {
            return std::find_if(result.anova.begin(), result.anova.end(), [&](const auto &r) { return r.source == name; });
        };
        const auto tested = find(source), error = find(against);
        if (tested == result.anova.end() || error == result.anova.end() || !(error->ms > 1e-12 * std::max(1.0, rawSs / total.n)))
            return;
        tested->f = tested->ms / error->ms;
        tested->p = fTestP(tested->f, tested->df, error->df);
    };
    const QString inTrial = trialCount > 1 ? u" in trial"_s : QString();
    const QString trialRow = u"Trial"_s, repRow = u"Rep"_s + inTrial, blockRow = u"Block in rep"_s, lineRow = u"Line"_s,
                  interactionRow = u"Line × trial"_s, errorRow = u"Error"_s;
    row(trialRow, trialCount - 1, trialLevel - total.level());
    row(repRow, repCount - trialCount, repLevel - trialLevel);
    if (blocksInReps)
        row(blockRow, blockCount - repCount, blockLevel - repLevel);
    if (!connected) {
        result.notes << u"Blocks share no lines, so lines cannot be separated from blocks and there is no test."_s;
    } else if (trialCount == 1) {
        row(lineRow, fit.entries - 1, fit.blockOnlySs - fit.errorSs);
    } else if (blockCount > 2500) {
        result.notes << u"Lines cannot be separated from trials with more than 2,500 reps or blocks. Select fewer trials."_s;
    } else {
        const Fit together = fitEntries(all, entries, offset);
        if (!together.connected) {
            result.notes << u"The trials are not linked by shared lines, so lines cannot be compared between trials."_s;
        } else {
            row(lineRow, together.entries - 1, together.blockOnlySs - together.errorSs);
            row(interactionRow, together.errorDf - errorDf, together.errorSs - errorSs);
        }
    }
    if (connected)
        row(errorRow, errorDf, errorSs);
    const bool interaction = std::any_of(result.anova.cbegin(), result.anova.cend(), [&](const auto &r) { return r.source == interactionRow; });
    test(trialRow, repCount > trialCount ? repRow : errorRow);
    test(repRow, errorRow);
    test(blockRow, errorRow);
    test(lineRow, interaction ? interactionRow : errorRow);
    test(interactionRow, errorRow);
    result.anova << TraitAnalysis::Row{u"Total"_s, double(total.n - 1), rawSs - total.level(), missing, missing, missing};

    if (connected && errorDf < 1)
        result.notes << u"Lines are not replicated, so there is no error to test against."_s;
    if (blocksInReps)
        result.notes << u"Lines are adjusted for blocks, but blocks are not adjusted for lines."_s;
    if (interaction)
        result.notes << u"Lines are tested against line × trial, so that the result holds for trials in general."_s;

    if (trialCount > 1) {
        if (model.correction != FieldCorrection::None)
            result.notes << u"This table has no field correction. The line means and trait statistics have it."_s;
        return result;
    }

    const TrialData &t = trials[0];
    const QList<FieldPlot> plots = t.values.value(traitId);
    result.lsd = fit.lsd;
    Fit used = fit;
    double usedDf = fit.errorDf;
    if (model.correction != FieldCorrection::None) {
        result.field = fitField(plots, entries, t.blocks, model.correction);
        if (result.field.fitted) {
            used = result.field;
            usedDf = result.field.components.constLast().effectiveDf;
            result.correctedLsd = result.field.lsd;
            if (result.field.noTrend)
                result.notes << u"There are too few ranges or passes for a trend (5 are needed)."_s;
        } else {
            result.notes << u"No field correction: %1."_s.arg(result.field.problem);
        }
    }
    const double spread = std::sqrt(used.errorMs * usedDf / double(plots.size()));
    for (qsizetype i = 0; i < plots.size() && used.residuals.size() == plots.size(); ++i) {
        const TrialData::Plot &p = t.plots[t.plotOf.value(traitId)[i]];
        result.plots << TraitAnalysis::Plot{p.barcode, lines.entries[p.entry].designation, p.rep, p.range, p.pass, p.check,
                                            plots[i].value, used.fieldEffects[i], used.residuals[i],
                                            spread > 0 ? used.residuals[i] / spread : missing};
    }
    return result;
}

void Database::plotTable(const QList<qint64> &trialIds, const RowSink &sink, bool subsetOnly)
{
    QVariantList names{u"trial"_s, u"year"_s, u"location"_s, u"barcode"_s, u"plot"_s, u"entry"_s, u"line"_s, u"pedigree"_s,
                       u"stage"_s, u"check"_s, u"rep"_s, u"block"_s, u"range"_s, u"pass"_s};
    QHash<qint64, qsizetype> column;
    for (const Trait &t : traits()) { // with text traits, unlike measuredTraits()
        if (scalar(u"SELECT EXISTS (SELECT 1 FROM plots p CROSS JOIN observations o ON o.plot_id = p.plot_id AND o.trait_id = %1 "
                    "WHERE o.is_outlier = 0 AND p.trial_id IN (%2)%3)"_s.arg(t.id).arg(idList(trialIds), inSubset(subsetOnly))).toBool()) {
            column.insert(t.id, names.size());
            names << t.code;
        }
    }
    sink(names);
    for (qint64 trialId : trialIds) {
        QHash<qint64, qsizetype> rowOf;
        Rows rows;
        each(uR"(
            SELECT p.plot_id, t.trial_code, t.harvest_year, l.location_name, p.plot_barcode, p.plot_number, p.entry_number,
                   g.designation, g.pedigree_string, g.stage, CASE WHEN p.is_check = 1 THEN 'TRUE' ELSE 'FALSE' END,
                   p.rep, p.block, p.range_row, p.pass_col
            FROM plots p JOIN trials t ON t.trial_id = p.trial_id JOIN germplasm g ON g.germplasm_id = p.germplasm_id
            LEFT JOIN locations l ON l.location_id = t.location_id
            WHERE p.trial_id = ?%1 ORDER BY p.range_row, p.pass_col, p.plot_id
        )"_s.arg(inSubset(subsetOnly)), {trialId}, [&](const QVariantList &r) {
            rowOf.insert(r[0].toLongLong(), rows.size());
            rows << r.sliced(1);
            rows.last().resize(names.size());
        });
        each(uR"(
            SELECT o.plot_id, o.trait_id, COALESCE(o.value_numeric, o.value_text)
            FROM plots p JOIN current_observations o ON o.plot_id = p.plot_id
            WHERE p.trial_id = ? AND o.is_outlier = 0%1
        )"_s.arg(inSubset(subsetOnly)), {trialId}, [&](const QVariantList &o) {
            const auto c = column.constFind(o[1].toLongLong());
            if (c != column.cend())
                rows[rowOf[o[0].toLongLong()]][*c] = o[2];
        });
        for (const QVariantList &row : std::as_const(rows))
            sink(row);
    }
}

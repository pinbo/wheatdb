#include "comparison.h"

#include <QMap>

#include <algorithm>
#include <cmath>
#include <limits>

CheckComparison compareWithChecks(const Analysis &analysis, qsizetype trait, const QSet<int> &chosen)
{
    constexpr double missing = std::numeric_limits<double>::quiet_NaN();
    CheckComparison result;
    QMap<int, QList<PlotValue>> trials; // the block is the trial
    for (const PlotValue &v : analysis.trialMeans[trait])
        trials[v.block] << v;
    const bool lowIsGood = analysis.traits[trait].weight < 0;
    QMap<int, CheckComparison::Row> rows;
    QSet<int> all;
    QList<int> firstChecks;
    for (auto t = trials.begin(); t != trials.end(); ++t) {
        QList<PlotValue> &values = t.value();
        std::sort(values.begin(), values.end(), [&](const PlotValue &a, const PlotValue &b) {
            return lowIsGood ? a.value < b.value : a.value > b.value;
        });
        double sum = 0;
        QList<int> checks;
        for (const PlotValue &v : std::as_const(values)) {
            all.insert(v.entry);
            if (chosen.isEmpty() ? analysis.trialChecks.contains({v.entry, t.key()}) : chosen.contains(v.entry)) {
                checks << v.entry;
                sum += v.value;
            }
        }
        std::sort(checks.begin(), checks.end());
        if (!checks.isEmpty()) {
            if (firstChecks.isEmpty())
                firstChecks = checks;
            else if (checks != firstChecks)
                result.sameChecks = false;
        }
        int rank = 0;
        for (qsizetype i = 0; i < values.size(); ++i) {
            const PlotValue &v = values[i];
            if (i == 0 || v.value != values[i - 1].value) // equal means share a rank
                rank = int(i) + 1;
            QList<int> others = checks;
            const bool isCheck = others.removeOne(v.entry);
            if (others.isEmpty())
                continue;
            rows[v.entry].entry = v.entry;
            rows[v.entry].trials << CheckComparison::InTrial{
                t.key(), v.value, (sum - (isCheck ? v.value : 0)) / double(others.size()), others, rank, int(values.size())};
        }
    }
    for (CheckComparison::Row &row : rows) {
        const double n = double(row.trials.size());
        for (const CheckComparison::InTrial &t : std::as_const(row.trials)) {
            row.mean += t.mean / n;
            row.checks += t.checks / n;
            row.higher += t.mean > t.checks;
        }
        row.difference = row.mean - row.checks;
        row.percent = row.checks > 0 ? 100 * row.mean / row.checks : missing;
        double squares = 0;
        for (const CheckComparison::InTrial &t : std::as_const(row.trials))
            squares += std::pow(t.mean - t.checks - row.difference, 2);
        const double variance = n > 1 ? squares / (n - 1) / n : 0; // of the mean difference
        row.p = n > 2 && variance > 0 ? fTestP(row.difference * row.difference / variance, 1, n - 1) : missing;
        result.rows << row;
    }
    result.without = int(all.size() - result.rows.size());
    return result;
}

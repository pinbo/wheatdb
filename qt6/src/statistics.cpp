#include "statistics.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace {

constexpr double missing = std::numeric_limits<double>::quiet_NaN();

// Regularised incomplete beta function (continued fraction, Lentz's method).
double incompleteBeta(double a, double b, double x)
{
    if (x <= 0)
        return 0;
    if (x >= 1)
        return 1;
    if (x > (a + 1) / (a + b + 2))
        return 1 - incompleteBeta(b, a, 1 - x);
    const double front = std::exp(std::lgamma(a + b) - std::lgamma(a) - std::lgamma(b)
                                  + a * std::log(x) + b * std::log(1 - x)) / a;
    constexpr double tiny = 1e-300;
    const auto nonZero = [](double v) { return std::abs(v) < tiny ? tiny : v; };
    double c = 1;
    double d = 1 / nonZero(1 - (a + b) * x / (a + 1));
    double h = d;
    for (int m = 1; m < 1000; ++m) {
        double k = m * (b - m) * x / ((a + 2 * m - 1) * (a + 2 * m));
        d = 1 / nonZero(1 + k * d);
        c = nonZero(1 + k / c);
        h *= d * c;
        k = -(a + m) * (a + b + m) * x / ((a + 2 * m) * (a + 2 * m + 1));
        d = 1 / nonZero(1 + k * d);
        c = nonZero(1 + k / c);
        h *= d * c;
        if (std::abs(d * c - 1) < 1e-13)
            break;
    }
    return front * h;
}

// Solves a*x = y for a symmetric positive definite matrix, in place.
void solve(QList<QList<double>> &a, QList<double> &y)
{
    const qsizetype n = y.size();
    for (qsizetype i = 0; i < n; ++i) {
        for (qsizetype r = i + 1; r < n; ++r) {
            const double factor = a[r][i] / a[i][i];
            if (factor == 0)
                continue;
            for (qsizetype c = i; c < n; ++c)
                a[r][c] -= factor * a[i][c];
            y[r] -= factor * y[i];
        }
    }
    for (qsizetype i = n - 1; i >= 0; --i) {
        for (qsizetype c = i + 1; c < n; ++c)
            y[i] -= a[i][c] * y[c];
        y[i] /= a[i][i];
    }
}

} // namespace

double fTestP(double f, double df1, double df2)
{
    return incompleteBeta(df2 / 2, df1 / 2, df2 / (df2 + df1 * f));
}

double tQuantile975(double df)
{
    double low = 0, high = 1000;
    for (int i = 0; i < 100; ++i) {
        const double t = (low + high) / 2;
        // Two-sided p of t equals the upper tail of F(1, df) at t squared.
        (fTestP(t * t, 1, df) > 0.05 ? low : high) = t;
    }
    return low;
}

Fit fitEntries(const QList<PlotValue> &values, int entryCount, int blockCount)
{
    Fit fit;
    fit.means = QList<double>(entryCount, missing);
    fit.mean = fit.min = fit.max = missing;
    fit.errorMs = fit.cv = fit.f = fit.p = fit.heritability = fit.lsd = missing;
    fit.count = int(values.size());
    if (values.isEmpty())
        return fit;

    QList<double> entryN(entryCount, 0), entrySum(entryCount, 0);
    QList<double> blockN(blockCount, 0), blockSum(blockCount, 0);
    double total = 0;
    fit.min = fit.max = values[0].value;
    for (const PlotValue &v : values) {
        entryN[v.entry] += 1;
        entrySum[v.entry] += v.value;
        blockN[v.block] += 1;
        blockSum[v.block] += v.value;
        total += v.value;
        fit.min = std::min(fit.min, v.value);
        fit.max = std::max(fit.max, v.value);
    }
    fit.mean = total / fit.count;

    // Blocks are comparable only if shared entries link them all together.
    QList<int> group(entryCount + blockCount);
    std::iota(group.begin(), group.end(), 0);
    const auto root = [&](int i) {
        while (group[i] != i)
            i = group[i] = group[group[i]];
        return i;
    };
    for (const PlotValue &v : values)
        group[root(v.entry)] = root(entryCount + v.block);
    QList<int> usedBlocks;
    for (int b = 0; b < blockCount; ++b) {
        if (blockN[b] > 0)
            usedBlocks << b;
    }
    for (int b : std::as_const(usedBlocks))
        fit.connected = fit.connected && root(entryCount + b) == root(entryCount + usedBlocks[0]);

    if (!fit.connected) {
        for (int e = 0; e < entryCount; ++e) {
            if (entryN[e] > 0)
                fit.means[e] = entrySum[e] / entryN[e];
        }
        return fit;
    }

    // Normal equations with the entries eliminated: one unknown per block.
    const qsizetype nb = usedBlocks.size();
    QList<int> blockIndex(blockCount, -1);
    for (qsizetype i = 0; i < nb; ++i)
        blockIndex[usedBlocks[i]] = int(i);
    QList<QList<int>> blocksOfEntry(entryCount);
    for (const PlotValue &v : values)
        blocksOfEntry[v.entry] << blockIndex[v.block];
    QList<QList<double>> a(nb, QList<double>(nb, 1.0)); // the 1 makes the block effects sum to zero
    QList<double> effect(nb);
    for (qsizetype i = 0; i < nb; ++i) {
        a[i][i] += blockN[usedBlocks[i]];
        effect[i] = blockSum[usedBlocks[i]];
    }
    for (int e = 0; e < entryCount; ++e) {
        for (int i : std::as_const(blocksOfEntry[e])) {
            effect[i] -= entrySum[e] / entryN[e];
            for (int j : std::as_const(blocksOfEntry[e]))
                a[i][j] -= 1 / entryN[e];
        }
    }
    solve(a, effect);

    int &entries = fit.entries;
    fit.blocks = int(nb);
    double inverseN = 0;
    for (int e = 0; e < entryCount; ++e) {
        if (entryN[e] == 0)
            continue;
        ++entries;
        inverseN += 1 / entryN[e];
        double sum = entrySum[e];
        for (int i : std::as_const(blocksOfEntry[e]))
            sum -= effect[i];
        fit.means[e] = sum / entryN[e];
    }

    double &errorSs = fit.errorSs, &blockOnlySs = fit.blockOnlySs;
    for (const PlotValue &v : values) {
        const double residual = v.value - fit.means[v.entry] - effect[blockIndex[v.block]];
        const double fromBlock = v.value - blockSum[v.block] / blockN[v.block];
        fit.residuals << residual;
        fit.fieldEffects << effect[blockIndex[v.block]];
        errorSs += residual * residual;
        blockOnlySs += fromBlock * fromBlock;
    }
    fit.errorDf = fit.count - entries - int(nb) + 1;
    if (fit.errorDf < 1)
        return fit;
    fit.errorMs = errorSs / fit.errorDf;
    if (fit.mean != 0)
        fit.cv = 100 * std::sqrt(fit.errorMs) / std::abs(fit.mean);
    fit.lsd = tQuantile975(fit.errorDf) * std::sqrt(2 * fit.errorMs * inverseN / entries);
    if (entries > 1 && fit.errorMs > 1e-12 * std::max(1.0, fit.mean * fit.mean)) {
        fit.f = std::max(0.0, blockOnlySs - errorSs) / (entries - 1) / fit.errorMs;
        fit.p = fTestP(fit.f, entries - 1, fit.errorDf);
        fit.heritability = fit.f > 1 ? 1 - 1 / fit.f : 0;
    }
    return fit;
}

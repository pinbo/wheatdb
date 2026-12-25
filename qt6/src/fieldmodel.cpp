#include "fieldmodel.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <vector>

using namespace Qt::StringLiterals;

namespace {

using Vector = std::vector<double>;

struct Matrix {
    qsizetype rows = 0, columns = 0;
    Vector data;
    Matrix(qsizetype r = 0, qsizetype c = 0) : rows(r), columns(c), data(size_t(r * c), 0.0) {}
    double &operator()(qsizetype r, qsizetype c) { return data[size_t(r * columns + c)]; }
    double operator()(qsizetype r, qsizetype c) const { return data[size_t(r * columns + c)]; }
};

// Inverse of a symmetric positive definite matrix. False if it is not.
bool invert(Matrix &a, double *logDeterminant)
{
    *logDeterminant = 0;
    const qsizetype n = a.rows;
    for (qsizetype j = 0; j < n; ++j) { // Cholesky, lower triangle
        for (qsizetype i = j; i < n; ++i) {
            double sum = a(i, j);
            for (qsizetype k = 0; k < j; ++k)
                sum -= a(i, k) * a(j, k);
            if (i == j) {
                if (!(sum > 0))
                    return false;
                a(j, j) = std::sqrt(sum);
                *logDeterminant += std::log(sum);
            } else {
                a(i, j) = sum / a(j, j);
            }
        }
    }
    Matrix l(n, n); // inverse of the triangle, stored transposed to run along rows
    for (qsizetype j = 0; j < n; ++j) {
        l(j, j) = 1 / a(j, j);
        for (qsizetype i = j + 1; i < n; ++i) {
            double sum = 0;
            for (qsizetype k = j; k < i; ++k)
                sum -= a(i, k) * l(j, k);
            l(j, i) = sum / a(i, i);
        }
    }
    for (qsizetype i = 0; i < n; ++i) {
        for (qsizetype j = i; j < n; ++j) {
            double sum = 0;
            for (qsizetype k = j; k < n; ++k)
                sum += l(i, k) * l(j, k);
            a(i, j) = a(j, i) = sum;
        }
    }
    return true;
}

// Eigenvalues and vectors (in columns) of a small symmetric matrix, by Jacobi rotations.
void eigen(Matrix a, Vector &values, Matrix &vectors)
{
    const qsizetype n = a.rows;
    vectors = Matrix(n, n);
    for (qsizetype i = 0; i < n; ++i)
        vectors(i, i) = 1;
    for (int sweep = 0; sweep < 100; ++sweep) {
        double off = 0;
        for (qsizetype i = 0; i < n; ++i)
            for (qsizetype j = i + 1; j < n; ++j)
                off += a(i, j) * a(i, j);
        if (off < 1e-24)
            break;
        for (qsizetype p = 0; p < n; ++p) {
            for (qsizetype q = p + 1; q < n; ++q) {
                if (std::abs(a(p, q)) < 1e-300)
                    continue;
                const double theta = (a(q, q) - a(p, p)) / (2 * a(p, q));
                const double t = (theta >= 0 ? 1 : -1) / (std::abs(theta) + std::sqrt(theta * theta + 1));
                const double c = 1 / std::sqrt(t * t + 1), s = t * c;
                for (qsizetype k = 0; k < n; ++k) {
                    const double x = a(k, p), y = a(k, q);
                    a(k, p) = c * x - s * y;
                    a(k, q) = s * x + c * y;
                }
                for (qsizetype k = 0; k < n; ++k) {
                    const double x = a(p, k), y = a(q, k);
                    a(p, k) = c * x - s * y;
                    a(q, k) = s * x + c * y;
                    const double v = vectors(k, p), w = vectors(k, q);
                    vectors(k, p) = c * v - s * w;
                    vectors(k, q) = s * v + c * w;
                }
            }
        }
    }
    values.resize(size_t(n));
    for (qsizetype i = 0; i < n; ++i)
        values[size_t(i)] = a(i, i);
}

// The part of a cubic P-spline that bends, scaled so that its coefficients have equal variances.
Matrix bends(const Vector &x, int segments)
{
    const double low = *std::min_element(x.begin(), x.end()), high = *std::max_element(x.begin(), x.end());
    const double step = (high - low) / segments;
    const int n = segments + 3;
    Matrix basis(qsizetype(x.size()), n);
    for (size_t i = 0; i < x.size(); ++i) {
        const int segment = std::clamp(int((x[i] - low) / step), 0, segments - 1);
        const double u = (x[i] - low) / step - segment;
        basis(qsizetype(i), segment) = std::pow(1 - u, 3) / 6;
        basis(qsizetype(i), segment + 1) = (3 * u * u * u - 6 * u * u + 4) / 6;
        basis(qsizetype(i), segment + 2) = (-3 * u * u * u + 3 * u * u + 3 * u + 1) / 6;
        basis(qsizetype(i), segment + 3) = u * u * u / 6;
    }
    Matrix penalty(n, n); // of second differences
    for (int r = 0; r + 2 < n; ++r) {
        const double d[3] = {1, -2, 1};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                penalty(r + i, r + j) += d[i] * d[j];
    }
    Vector values;
    Matrix vectors;
    eigen(penalty, values, vectors);
    std::vector<int> used;
    for (int i = 0; i < n; ++i) {
        if (values[size_t(i)] > 1e-9)
            used.push_back(i);
    }
    Matrix result(qsizetype(x.size()), qsizetype(used.size()));
    for (qsizetype r = 0; r < result.rows; ++r) {
        for (qsizetype c = 0; c < result.columns; ++c) {
            double sum = 0;
            for (int k = 0; k < n; ++k)
                sum += basis(r, k) * vectors(k, used[size_t(c)]);
            result(r, c) = sum / std::sqrt(values[size_t(used[size_t(c)])]);
        }
    }
    return result;
}

struct Term {
    QString name;
    qsizetype first = 0, size = 0;
};

// Cross products after taking the mean of each group from every column.
struct Equations {
    Matrix a;
    Vector b;
    double c = 0;
    std::vector<qsizetype> fixed; // those that can be estimated
};

Equations equations(const Matrix &w, const Vector &y, const std::vector<int> &group, int groups, qsizetype fixedCount)
{
    const qsizetype n = w.rows, q = w.columns;
    Matrix means(groups, q);
    Vector yMeans(size_t(groups), 0.0), count(size_t(groups), 0.0);
    for (qsizetype i = 0; i < n; ++i) {
        const int g = group[size_t(i)];
        count[size_t(g)] += 1;
        yMeans[size_t(g)] += y[size_t(i)];
        for (qsizetype j = 0; j < q; ++j)
            means(g, j) += w(i, j);
    }
    for (int g = 0; g < groups; ++g) {
        if (count[size_t(g)] == 0)
            continue;
        yMeans[size_t(g)] /= count[size_t(g)];
        for (qsizetype j = 0; j < q; ++j)
            means(g, j) /= count[size_t(g)];
    }
    Equations e;
    e.a = Matrix(q, q);
    e.b.assign(size_t(q), 0.0);
    Vector row(static_cast<size_t>(q));
    for (qsizetype i = 0; i < n; ++i) {
        const int g = group[size_t(i)];
        const double value = y[size_t(i)] - yMeans[size_t(g)];
        for (qsizetype j = 0; j < q; ++j)
            row[size_t(j)] = w(i, j) - means(g, j);
        e.c += value * value;
        for (qsizetype j = 0; j < q; ++j) {
            const double x = row[size_t(j)];
            if (x == 0)
                continue;
            e.b[size_t(j)] += x * value;
            double *target = &e.a(j, 0);
            for (qsizetype k = 0; k < q; ++k)
                target[k] += x * row[size_t(k)];
        }
    }
    // Fixed columns that are not a combination of the ones before them (Gram-Schmidt on the cross products).
    std::vector<Vector> done;
    for (qsizetype j = 0; j < fixedCount; ++j) {
        double raw = 0;
        for (qsizetype i = 0; i < n; ++i)
            raw += w(i, j) * w(i, j);
        Vector column;
        double left = e.a(j, j);
        for (size_t k = 0; k < done.size(); ++k) {
            double sum = e.a(j, e.fixed[k]);
            for (size_t m = 0; m < k; ++m)
                sum -= column[m] * done[k][m];
            column.push_back(sum / done[k][k]);
            left -= column.back() * column.back();
        }
        if (left > 1e-9 * std::max(raw, 1e-300)) {
            column.push_back(std::sqrt(left));
            done.push_back(column);
            e.fixed.push_back(j);
        }
    }
    return e;
}

// The equations for the chosen columns, with the penalties of the random ones on the diagonal.
struct Solution {
    std::vector<qsizetype> columns;
    Matrix inverse;
    Vector effects;
    double quadratic = 0; // weighted sum of squares of the residuals, in units of the error variance
    double errorSs = 0;
    double logDeterminant = 0;
};

bool solve(const Equations &e, const std::vector<Term> &terms, const Vector &penalties, Solution &s)
{
    s.columns = e.fixed;
    Vector diagonal(e.fixed.size(), 0.0);
    for (size_t t = 0; t < terms.size(); ++t) {
        if (!std::isfinite(penalties[t]))
            continue;
        for (qsizetype j = 0; j < terms[t].size; ++j) {
            s.columns.push_back(terms[t].first + j);
            diagonal.push_back(penalties[t]);
        }
    }
    const qsizetype q = qsizetype(s.columns.size());
    s.inverse = Matrix(q, q);
    for (qsizetype i = 0; i < q; ++i) {
        for (qsizetype j = 0; j < q; ++j)
            s.inverse(i, j) = e.a(s.columns[size_t(i)], s.columns[size_t(j)]);
        s.inverse(i, i) += diagonal[size_t(i)];
    }
    s.logDeterminant = 0;
    if (q > 0 && !invert(s.inverse, &s.logDeterminant))
        return false;
    s.effects.assign(size_t(q), 0.0);
    s.quadratic = e.c;
    for (qsizetype i = 0; i < q; ++i) {
        for (qsizetype j = 0; j < q; ++j)
            s.effects[size_t(i)] += s.inverse(i, j) * e.b[size_t(s.columns[size_t(j)])];
        s.quadratic -= s.effects[size_t(i)] * e.b[size_t(s.columns[size_t(i)])];
    }
    s.errorSs = s.quadratic;
    for (qsizetype i = 0; i < q; ++i)
        s.errorSs -= diagonal[size_t(i)] * s.effects[size_t(i)] * s.effects[size_t(i)];
    return true;
}

} // namespace

FieldFit fitField(const QList<FieldPlot> &plots, int lineCount, int blockCount, FieldCorrection correction)
{
    constexpr double missing = std::numeric_limits<double>::quiet_NaN();
    QList<PlotValue> values;
    for (const FieldPlot &p : plots)
        values << PlotValue{p.line, p.block, p.value};
    FieldFit fit;
    static_cast<Fit &>(fit) = fitEntries(values, lineCount, blockCount); // what does not depend on the model
    const auto failed = [&](const QString &why) {
        fit.problem = why;
        return fit;
    };
    const qsizetype n = plots.size();
    std::set<int> ranges, passes, blocks;
    std::vector<int> lineOf(static_cast<size_t>(lineCount), -1); // only lines with values
    int lines = 0;
    for (const FieldPlot &p : plots) {
        if (p.range < 1 || p.pass < 1)
            return failed(u"some plots have no range and pass"_s);
        ranges.insert(p.range);
        passes.insert(p.pass);
        blocks.insert(p.block);
        if (lineOf[size_t(p.line)] < 0)
            lineOf[size_t(p.line)] = lines++;
    }
    if (ranges.size() < 3 || passes.size() < 3)
        return failed(u"at least 3 ranges and 3 passes are needed"_s);
    if (lines < 2 || n - lines < 10)
        return failed(u"too few lines are replicated"_s);
    if (!fit.connected)
        return failed(u"blocks share no lines"_s);

    // Columns: blocks, linear trends, then the random effects.
    const auto scaled = [n](const auto &place, const std::set<int> &all) {
        Vector x;
        const double middle = (*all.begin() + *all.rbegin()) / 2.0, half = (*all.rbegin() - *all.begin()) / 2.0;
        for (qsizetype i = 0; i < n; ++i)
            x.push_back((place(i) - middle) / half);
        return x;
    };
    const Vector r = scaled([&](qsizetype i) { return plots[i].range; }, ranges);
    const Vector p = scaled([&](qsizetype i) { return plots[i].pass; }, passes);
    std::vector<Vector> columns;
    std::vector<Term> terms;
    const auto addDummies = [&](const auto &place, const std::set<int> &all) {
        for (int level : all) {
            Vector column(size_t(n), 0.0);
            for (qsizetype i = 0; i < n; ++i)
                column[size_t(i)] = place(i) == level;
            columns.push_back(column);
        }
    };
    const bool trend = correction == FieldCorrection::Trend && ranges.size() >= 5 && passes.size() >= 5;
    fit.noTrend = correction == FieldCorrection::Trend && !trend;
    addDummies([&](qsizetype i) { return plots[i].block; }, blocks);
    if (trend) {
        columns.push_back(r);
        columns.push_back(p);
        columns.push_back(r);
        for (size_t i = 0; i < r.size(); ++i)
            columns.back()[i] *= p[i];
    }
    const qsizetype fixedCount = qsizetype(columns.size());
    const auto addTerm = [&](const QString &name, const auto &add) {
        Term term{name, qsizetype(columns.size()), 0};
        add();
        term.size = qsizetype(columns.size()) - term.first;
        terms.push_back(term);
    };
    addTerm(u"Ranges"_s, [&] { addDummies([&](qsizetype i) { return plots[i].range; }, ranges); });
    addTerm(u"Passes"_s, [&] { addDummies([&](qsizetype i) { return plots[i].pass; }, passes); });
    if (trend) {
        const auto segments = [](size_t positions, int most) { return std::clamp(int(positions) / 2, 2, most); };
        const Matrix rangeBends = bends(r, segments(ranges.size(), 10)), passBends = bends(p, segments(passes.size(), 10));
        const Matrix rangeFew = bends(r, segments(ranges.size(), 5)), passFew = bends(p, segments(passes.size(), 5));
        const auto addProducts = [&](const Matrix &a, const Vector *factor, const Matrix *b) {
            for (qsizetype i = 0; i < a.columns; ++i) {
                for (qsizetype j = 0; j < (b ? b->columns : 1); ++j) {
                    Vector column(static_cast<size_t>(n));
                    for (qsizetype k = 0; k < n; ++k)
                        column[size_t(k)] = a(k, i) * (factor ? (*factor)[size_t(k)] : 1) * (b ? (*b)(k, j) : 1);
                    columns.push_back(column);
                }
            }
        };
        addTerm(u"Trend along ranges"_s, [&] { addProducts(rangeBends, nullptr, nullptr); });
        addTerm(u"Trend along passes"_s, [&] { addProducts(passBends, nullptr, nullptr); });
        addTerm(u"Trend along ranges, changing with pass"_s, [&] { addProducts(rangeBends, &p, nullptr); });
        addTerm(u"Trend along passes, changing with range"_s, [&] { addProducts(passBends, &r, nullptr); });
        addTerm(u"Local trend"_s, [&] { addProducts(rangeFew, nullptr, &passFew); });
    }

    Matrix w(n, qsizetype(columns.size()));
    for (qsizetype j = 0; j < w.columns; ++j)
        for (qsizetype i = 0; i < n; ++i)
            w(i, j) = columns[size_t(j)][size_t(i)];
    Vector y;
    std::vector<int> group;
    for (const FieldPlot &plot : plots) {
        y.push_back(plot.value - fit.mean);
        group.push_back(lineOf[size_t(plot.line)]);
    }
    const Equations full = equations(w, y, group, lines, fixedCount);
    const double fixedDf = double(n - lines) - double(full.fixed.size());
    if (fixedDf < 5 || full.c < 1e-12 * n * std::max(1.0, fit.mean * fit.mean))
        return failed(u"there is too little variation or replication"_s);

    // REML: each variance is the sum of squares of its effects over their effective number (Harville 1977).
    // The penalty is the error variance over the variance of the term. It is limited rather than infinite, as a
    // variance that is zero at first may grow again when others change.
    const double infinite = std::numeric_limits<double>::infinity();
    Vector unit, effective(terms.size(), 0.0); // penalty that gives a term as much variation as the error
    for (const Term &t : terms) {
        double size = 0;
        for (qsizetype j = 0; j < t.size; ++j)
            size += full.a(t.first + j, t.first + j);
        unit.push_back(size > 1e-12 ? size / double(n) : infinite);
    }
    Solution s;
    double errorVariance = 0, errorDf = 0;
    const auto estimate = [&](Vector &penalties, int rounds, double *deviance) {
        for (int round = 0; round < rounds; ++round) {
            if (!solve(full, terms, penalties, s))
                return false;
            errorDf = fixedDf;
            Vector sums(terms.size(), 0.0);
            size_t place = full.fixed.size();
            double logs = 0;
            for (size_t t = 0; t < terms.size(); ++t) {
                effective[t] = 0;
                if (!std::isfinite(penalties[t]))
                    continue;
                double trace = 0;
                for (qsizetype j = 0; j < terms[t].size; ++j, ++place) {
                    trace += s.inverse(qsizetype(place), qsizetype(place));
                    sums[t] += s.effects[place] * s.effects[place];
                }
                effective[t] = std::max(0.0, double(terms[t].size) - penalties[t] * trace);
                errorDf -= effective[t];
                logs += double(terms[t].size) * std::log(penalties[t]);
            }
            if (errorDf < 1)
                return false;
            errorVariance = s.errorSs / errorDf;
            *deviance = fixedDf * std::log(s.quadratic / fixedDf) + s.logDeterminant - logs;
            double change = 0;
            Vector next = penalties;
            for (size_t t = 0; t < terms.size(); ++t) {
                if (!std::isfinite(penalties[t]))
                    continue;
                next[t] = std::clamp(errorVariance * effective[t] / std::max(sums[t], 1e-300), unit[t] * 1e-6, unit[t] * 1e6);
                change = std::max(change, std::abs(std::log(next[t] / penalties[t])) * std::min(1.0, effective[t]));
            }
            if (change < 1e-7)
                return true;
            penalties = next;
        }
        return true;
    };
    // There can be several solutions, for example with the variation in ranges or in a smooth trend. Try some
    // starting points and keep the most likely one.
    Vector best;
    double bestDeviance = infinite;
    for (int start = 0; start < (trend ? 4 : 1); ++start) {
        Vector penalties = unit;
        for (size_t t = 0; t < terms.size(); ++t) {
            const bool smooth = t >= 2, local = t + 1 == terms.size();
            penalties[t] *= start == 0 ? 3 : start == 1 ? (smooth ? 1 : 100) : start == 2 ? (smooth ? 100 : 1) : (local ? 1 : 100);
        }
        double deviance = infinite;
        if (estimate(penalties, 300, &deviance) && deviance < bestDeviance) {
            best = penalties;
            bestDeviance = deviance;
        }
    }
    if (best.empty() || !estimate(best, 700, &bestDeviance))
        return failed(u"the model cannot be solved"_s);
    const Vector penalties = best;
    if (!solve(full, terms, penalties, s))
        return failed(u"the model cannot be solved"_s);

    // Lines: compared with the same model, with the same variances, without them.
    const Equations reduced = equations(w, y, std::vector<int>(size_t(n), 0), 1, fixedCount);
    Solution without;
    if (!solve(reduced, terms, penalties, without))
        return failed(u"the model cannot be solved"_s);
    fit.lineDf = double(lines) + double(full.fixed.size()) - 1 - double(reduced.fixed.size());
    fit.errorDf = int(std::lround(errorDf));
    fit.errorMs = errorVariance;
    fit.cv = fit.mean != 0 ? 100 * std::sqrt(errorVariance) / std::abs(fit.mean) : missing;
    fit.f = std::max(0.0, without.quadratic - s.quadratic) / fit.lineDf / errorVariance;
    fit.p = fTestP(fit.f, fit.lineDf, errorDf);
    fit.heritability = fit.f > 1 ? 1 - 1 / fit.f : 0;

    // Mean of each line, at the average of all field effects.
    const qsizetype q = qsizetype(s.columns.size());
    Matrix lineMeans(lines, q);
    Vector lineY(size_t(lines), 0.0), count(size_t(lines), 0.0), average(size_t(q), 0.0);
    for (qsizetype i = 0; i < n; ++i) {
        const int line = group[size_t(i)];
        count[size_t(line)] += 1;
        lineY[size_t(line)] += y[size_t(i)];
        for (qsizetype j = 0; j < q; ++j) {
            const double x = w(i, s.columns[size_t(j)]);
            lineMeans(line, j) += x;
            average[size_t(j)] += x / double(n);
        }
    }
    double level = fit.mean;
    for (qsizetype j = 0; j < q; ++j)
        level += average[size_t(j)] * s.effects[size_t(j)];
    Vector lineEffect(static_cast<size_t>(lines));
    double diagonal = 0;
    Vector sum(size_t(q), 0.0), product(static_cast<size_t>(q));
    double inverseCount = 0;
    for (int line = 0; line < lines; ++line) {
        double effect = lineY[size_t(line)] / count[size_t(line)];
        for (qsizetype j = 0; j < q; ++j) {
            lineMeans(line, j) /= count[size_t(line)];
            effect -= lineMeans(line, j) * s.effects[size_t(j)];
            sum[size_t(j)] += lineMeans(line, j);
        }
        lineEffect[size_t(line)] = effect;
        inverseCount += 1 / count[size_t(line)];
        for (qsizetype j = 0; j < q; ++j) {
            double v = 0;
            for (qsizetype k = 0; k < q; ++k)
                v += s.inverse(j, k) * lineMeans(line, k);
            diagonal += v * lineMeans(line, j);
        }
    }
    double all = 0; // sum over all pairs of lines
    for (qsizetype j = 0; j < q; ++j)
        for (qsizetype k = 0; k < q; ++k)
            all += sum[size_t(j)] * s.inverse(j, k) * sum[size_t(k)];
    const double averageVariance = 2 * errorVariance
        * ((inverseCount + diagonal) - (inverseCount + all) / lines) / (lines - 1); // of a difference
    fit.lsd = tQuantile975(errorDf) * std::sqrt(averageVariance);
    for (int line = 0; line < lineCount; ++line) {
        if (lineOf[size_t(line)] >= 0)
            fit.means[line] = lineEffect[size_t(lineOf[size_t(line)])] + level;
    }

    fit.residuals.clear();
    fit.fieldEffects.clear();
    for (qsizetype i = 0; i < n; ++i) {
        double effect = fit.mean - level;
        for (qsizetype j = 0; j < q; ++j)
            effect += w(i, s.columns[size_t(j)]) * s.effects[size_t(j)];
        fit.fieldEffects << effect;
        fit.residuals << plots[i].value - fit.means[plots[i].line] - effect;
    }
    for (size_t t = 0; t < terms.size(); ++t) {
        fit.components << VarianceComponent{terms[t].name, effective[t] > 1e-3 ? errorVariance / penalties[t] : 0.0,
                                            effective[t] > 1e-3 ? effective[t] : 0.0};
    }
    fit.components << VarianceComponent{u"Error"_s, errorVariance, errorDf};
    fit.deviance = bestDeviance;
    fit.fitted = true;
    return fit;
}

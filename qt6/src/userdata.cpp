#include "userdata.h"

#include "chartdata.h"
#include "statistics.h"

#include <QHash>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <vector>

using namespace Qt::StringLiterals;

namespace {

constexpr double missing = std::numeric_limits<double>::quiet_NaN();
constexpr int mostEffects = 1500; // solved together; the largest grouping does not count

// Text in a column with numbers does not count, also if it looks like a number.
bool numberIn(const QVariant &cell, double *x)
{
    switch (cell.typeId()) {
    case QMetaType::Double: case QMetaType::Int: case QMetaType::LongLong: case QMetaType::UInt: case QMetaType::ULongLong:
        *x = cell.toDouble();
        return std::isfinite(*x);
    default:
        return false;
    }
}

QVariant shown(double x) // five digits are enough to read
{
    if (!std::isfinite(x))
        return {};
    return (std::abs(x) >= 10000 ? QString::number(x, 'f', 0) : QString::number(x, 'g', 5)).toDouble();
}

QVariant shownP(double p)
{
    if (!std::isfinite(p))
        return {};
    return p < 0.0001 ? QVariant(u"< 0.0001"_s) : QVariant(QString::number(p, 'f', 4).toDouble());
}

int columnOf(const UserData &data, const QString &name)
{
    const int c = data.column(name);
    if (c < 0)
        throw Error(u"The data has no column \""_s + name + u"\"."_s);
    return c;
}

// Groups of the rows by the text in their cells. Rows that are blank in one of the columns get -1.
Factor factorOf(const UserData &data, const QList<int> &rows, const QList<int> &columns)
{
    Factor f;
    QStringList names;
    for (const int r : rows) {
        QStringList parts;
        for (const int c : columns)
            parts << cellText(data.rows[r][c]);
        names << parts.join(u" / "_s);
    }
    f.names = names;
    sortNaturally(f.names);
    f.names.removeDuplicates();
    QHash<QString, int> number;
    for (int i = 0; i < f.names.size(); ++i)
        number.insert(f.names[i], i);
    for (const QString &name : std::as_const(names))
        f.level << number[name];
    f.count = int(f.names.size());
    return f;
}

// Sum of squares of an effect, and its test.
struct Source {
    QString name;
    double df = 0, ss = 0;
    double ms() const { return df > 0 ? ss / df : missing; }
};

} // namespace

FactorFit fitFactors(const QList<double> &values, const QList<const Factor *> &factors)
{
    FactorFit fit;
    const qsizetype n = values.size();
    if (n == 0)
        return fit;
    const double mean = std::accumulate(values.cbegin(), values.cend(), 0.0) / double(n);
    fit.rank = 1;
    if (factors.isEmpty()) {
        for (const double v : values)
            fit.rss += (v - mean) * (v - mean);
        return fit;
    }
    // The grouping with the most groups is eliminated first, which needs no equations.
    qsizetype big = 0;
    for (qsizetype i = 1; i < factors.size(); ++i) {
        if (factors[i]->count > factors[big]->count)
            big = i;
    }
    QList<int> offset(factors.size(), -1);
    int p = 0;
    for (qsizetype i = 0; i < factors.size(); ++i) {
        if (i != big) {
            offset[i] = p;
            p += factors[i]->count;
        }
    }
    if (p > mostEffects)
        throw Error(u"There are too many groups to separate their effects (%1). Choose columns with fewer different values, or fewer rows."_s.arg(p));

    const Factor &main = *factors[big];
    std::vector<std::vector<int>> members(size_t(main.count));
    for (qsizetype r = 0; r < n; ++r)
        members[size_t(main.level[r])].push_back(int(r));
    std::vector<std::vector<double>> a(size_t(p), std::vector<double>(size_t(p), 0.0));
    std::vector<double> right(size_t(p), 0.0), whole(size_t(p), 0.0);
    std::vector<double> count(size_t(p), 0.0);
    const auto others = [&](qsizetype r, const auto &action) {
        for (qsizetype i = 0; i < factors.size(); ++i) {
            if (i != big)
                action(size_t(offset[i] + factors[i]->level[r]));
        }
    };
    int used = 0;
    for (const auto &rows : members) {
        if (rows.empty())
            continue;
        ++used;
        double sum = 0;
        std::vector<size_t> touched;
        for (const int r : rows) {
            const double y = values[r] - mean;
            sum += y;
            others(r, [&](size_t i) {
                if (count[i]++ == 0)
                    touched.push_back(i);
                right[i] += y;
                whole[i] += 1;
                others(r, [&](size_t j) { a[i][j] += 1; });
            });
        }
        const double size = double(rows.size());
        for (const size_t i : touched) {
            right[i] -= count[i] * sum / size;
            for (const size_t j : touched)
                a[i][j] -= count[i] * count[j] / size;
        }
        for (const size_t i : touched)
            count[i] = 0;
    }
    // Elimination that leaves out effects which follow from the others.
    std::vector<bool> kept(size_t(p), false);
    int independent = 0;
    for (size_t i = 0; i < size_t(p); ++i) {
        if (!(a[i][i] > 1e-9 * std::max(1.0, whole[i])))
            continue;
        kept[i] = true;
        ++independent;
        const std::vector<double> &row = a[i];
        for (size_t r = i + 1; r < size_t(p); ++r) {
            const double factor = a[r][i] / row[i];
            if (factor == 0)
                continue;
            std::vector<double> &changed = a[r];
            for (size_t c = i; c < size_t(p); ++c)
                changed[c] -= factor * row[c];
            right[r] -= factor * right[i];
        }
    }
    std::vector<double> effect(size_t(p), 0.0);
    for (size_t i = size_t(p); i-- > 0;) {
        if (!kept[i])
            continue;
        double x = right[i];
        for (size_t c = i + 1; c < size_t(p); ++c)
            x -= a[i][c] * effect[c];
        effect[i] = x / a[i][i];
    }
    QList<double> mainEffect(main.count, missing);
    for (size_t l = 0; l < members.size(); ++l) {
        if (members[l].empty())
            continue;
        double sum = 0;
        for (const int r : members[l]) {
            sum += values[r] - mean;
            others(r, [&](size_t i) { sum -= effect[i]; });
        }
        mainEffect[qsizetype(l)] = sum / double(members[l].size());
    }
    for (qsizetype r = 0; r < n; ++r) {
        double left = values[r] - mean - mainEffect[main.level[r]];
        others(r, [&](size_t i) { left -= effect[i]; });
        fit.rss += left * left;
    }
    fit.rank = used + independent;
    for (qsizetype i = 0; i < factors.size(); ++i) {
        if (i == big)
            fit.effects << mainEffect;
        else
            fit.effects << QList<double>(effect.cbegin() + offset[i], effect.cbegin() + offset[i] + factors[i]->count);
    }
    return fit;
}

QStringList meanLetters(const QList<double> &means, double lsd)
{
    QList<std::pair<qsizetype, qsizetype>> sets; // first and last mean with the letter
    for (qsizetype i = 0; i < means.size(); ++i) {
        qsizetype last = i;
        while (last + 1 < means.size() && means[i] - means[last + 1] < lsd)
            ++last;
        if (sets.isEmpty() || last > sets.last().second)
            sets << std::pair(i, last);
    }
    const auto letter = [](qsizetype i) {
        const QString text(QChar(u'a' + char16_t(i % 26)));
        return i < 26 ? text : text + QString::number(i / 26);
    };
    QStringList letters;
    for (qsizetype i = 0; i < means.size(); ++i) {
        QString text;
        for (qsizetype s = 0; s < sets.size(); ++s) {
            if (i >= sets[s].first && i <= sets[s].second)
                text += letter(s);
        }
        letters << text;
    }
    return letters;
}

DataResult summarizeData(const UserData &data, const QStringList &values, const QString &group, const QString &second)
{
    if (values.isEmpty())
        throw Error(u"Choose one or more columns with numbers."_s);
    QStringList groups;
    for (const QString &g : {group, second}) {
        if (!g.isEmpty() && !groups.contains(g))
            groups << g;
    }
    QList<int> by, all(data.rows.size());
    for (const QString &g : std::as_const(groups))
        by << columnOf(data, g);
    std::iota(all.begin(), all.end(), 0);
    const Factor f = factorOf(data, all, by);
    QList<QVariantList> labels(f.count); // the cells themselves, so that numbers sort as numbers
    for (qsizetype r = 0; r < data.rows.size(); ++r) {
        QVariantList &label = labels[f.level[r]];
        if (label.isEmpty()) {
            for (const int c : std::as_const(by))
                label << (cellText(data.rows[r][c]).isEmpty() ? QVariant(u"(blank)"_s) : data.rows[r][c]);
        }
    }
    ResultTable t{u"Summary"_s, {u"Column"_s}, {}};
    t.columns << groups << u"Values"_s << u"Blank"_s << u"Mean"_s << u"SD"_s << u"CV %"_s << u"SE"_s << u"Lowest"_s << u"Quartile 1"_s
              << u"Median"_s << u"Quartile 3"_s << u"Highest"_s;
    for (const QString &name : values) {
        const int c = columnOf(data, name);
        QList<QList<double>> numbers(f.count);
        QList<int> blank(f.count, 0);
        for (qsizetype r = 0; r < data.rows.size(); ++r) {
            double x = 0;
            if (numberIn(data.rows[r][c], &x))
                numbers[f.level[r]] << x;
            else
                ++blank[f.level[r]];
        }
        for (int g = 0; g < f.count; ++g) {
            const QList<double> &x = numbers[g];
            if (x.isEmpty())
                continue;
            const BoxStats s = boxStats(x);
            double squares = 0;
            for (const double v : x)
                squares += (v - s.mean) * (v - s.mean);
            const double sd = x.size() > 1 ? std::sqrt(squares / double(x.size() - 1)) : missing;
            const auto [low, high] = std::minmax_element(x.cbegin(), x.cend());
            t.rows << QVariantList{name} + labels[g]
                    + QVariantList{x.size(), blank[g], shown(s.mean), shown(sd), s.mean != 0 ? shown(100 * sd / std::abs(s.mean)) : QVariant(),
                                   shown(sd / std::sqrt(double(x.size()))), shown(*low), shown(s.q1), shown(s.median), shown(s.q3), shown(*high)};
        }
    }
    if (t.rows.isEmpty())
        throw Error(u"The chosen rows have no numbers in these columns."_s);
    return {{t}, {}};
}

DataResult compareGroups(const UserData &data, const DataChoice &choice)
{
    if (choice.values.isEmpty())
        throw Error(u"Choose one or more columns with numbers."_s);
    if (choice.group.isEmpty())
        throw Error(u"Choose the column with the groups to compare."_s);
    const bool two = !choice.second.isEmpty(), blocks = !choice.block.isEmpty(), within = blocks && two && choice.blockWithin;
    if ((two && choice.second == choice.group) || (blocks && (choice.block == choice.group || choice.block == choice.second)))
        throw Error(u"Choose different columns for the groups and the block."_s);
    const int groupColumn = columnOf(data, choice.group);
    const int secondColumn = two ? columnOf(data, choice.second) : -1, blockColumn = blocks ? columnOf(data, choice.block) : -1;
    const QString cross = choice.group + u" × "_s + choice.second;
    const QString blockName = within ? choice.block + u" in "_s + choice.second : choice.block;

    DataResult result;
    const auto note = [&](const QString &text) {
        if (!result.notes.contains(text))
            result.notes << text;
    };
    ResultTable anova{u"Analysis of variance"_s, {u"Column"_s, u"Source"_s, u"df"_s, u"Sum of squares"_s, u"Mean square"_s, u"F"_s, u"P"_s}, {}};
    ResultTable quality{u"Statistics"_s, {u"Column"_s, u"Rows"_s, u"Mean"_s, u"CV %"_s, u"R²"_s, u"Error df"_s, u"LSD 0.05 of "_s + choice.group}, {}};
    if (two)
        quality.columns << u"LSD 0.05 of "_s + choice.second;
    struct Means {
        QStringList heads;
        QList<QHash<QString, QVariantList>> of; // per column of values: count, mean, adjusted, letters
        QHash<QString, QVariantList> labels;
        QStringList order;
    };
    Means forGroup{{choice.group}, {}, {}, {}}, forSecond{{choice.second}, {}, {}, {}}, forCells{{choice.group, choice.second}, {}, {}, {}};
    qsizetype leftOut = 0;

    for (const QString &name : choice.values) {
        const int c = columnOf(data, name);
        QList<int> rows;
        QList<double> y;
        for (int r = 0; r < data.rows.size(); ++r) {
            double x = 0;
            if (!numberIn(data.rows[r][c], &x))
                continue;
            const auto blank = [&](int column) { return column >= 0 && cellText(data.rows[r][column]).isEmpty(); };
            if (blank(groupColumn) || blank(secondColumn) || blank(blockColumn)) {
                ++leftOut;
                continue;
            }
            rows << r;
            y << x;
        }
        const Factor a = factorOf(data, rows, {groupColumn});
        const Factor b = two ? factorOf(data, rows, {secondColumn}) : Factor();
        const Factor cell = two ? factorOf(data, rows, {groupColumn, secondColumn}) : Factor();
        const Factor block = !blocks ? Factor() : within ? factorOf(data, rows, {secondColumn, blockColumn}) : factorOf(data, rows, {blockColumn});
        for (Means *m : {&forGroup, &forSecond, &forCells})
            m->of << QHash<QString, QVariantList>();
        if (y.isEmpty()) {
            note(name + u" has no numbers in these rows."_s);
            continue;
        }
        const double n = double(y.size()), mean = std::accumulate(y.cbegin(), y.cend(), 0.0) / n;
        const double total = fitFactors(y, {}).rss;

        // Each source is what the fit gets worse without it.
        QList<const Factor *> additive{&a};
        if (two && !within)
            additive << &b;
        if (blocks)
            additive << &block;
        const auto without = [&](const Factor *factor) {
            QList<const Factor *> rest = additive;
            rest.removeOne(factor);
            return fitFactors(y, rest);
        };
        const FactorFit main = fitFactors(y, additive);
        QList<Source> sources;
        const auto source = [&](const QString &label, const FactorFit &smaller, const FactorFit &larger) {
            sources << Source{label, double(larger.rank - smaller.rank), std::max(0.0, smaller.rss - larger.rss)};
        };
        if (within) {
            const FactorFit unblocked = fitFactors(y, {&a, &b});
            source(choice.second, fitFactors(y, {&a}), unblocked);
            source(blockName, unblocked, main);
        } else if (blocks) {
            source(blockName, without(&block), main);
        }
        source(choice.group, without(&a), main);
        if (two && !within)
            source(choice.second, without(&b), main);
        Source error{u"Error"_s, n - main.rank, main.rss};
        if (two) {
            const FactorFit full = blocks ? fitFactors(y, {&cell, &block}) : fitFactors(y, {&cell});
            if (n - full.rank >= 1) {
                source(cross, main, full);
                error = {u"Error"_s, n - full.rank, full.rss};
            } else if (error.df >= 1) {
                note(u"There are no repeated rows, so "_s + cross + u" cannot be told from the error and is part of it."_s);
            }
        }
        const auto usable = [&](const Source &x) { return x.df >= 1 && x.ms() > 1e-12 * std::max(1.0, mean * mean); };
        if (error.df < 1)
            note(u"The groups have no repeated rows, so there is no error to test against."_s);
        double groupP = missing, secondP = missing, sum = 0;
        for (const Source &s : std::as_const(sources)) {
            sum += s.ss;
            if (s.df <= 0) {
                if (s.name != cross)
                    note(s.name + u" cannot be separated from the other columns, or has only one group."_s);
                continue;
            }
            // Second groups with blocks of their own are compared with these blocks.
            Source against = error;
            if (within && s.name == choice.second) {
                against = *std::find_if(sources.cbegin(), sources.cend(), [&](const Source &x) { return x.name == blockName; });
                note(choice.second + u" is tested against "_s + blockName + u'.');
            }
            const bool can = usable(against);
            const double f = can ? s.ms() / against.ms() : missing, p = can ? fTestP(f, s.df, against.df) : missing;
            if (s.name == choice.group)
                groupP = p;
            else if (s.name == choice.second)
                secondP = p;
            anova.rows << QVariantList{name, s.name, qint64(s.df), shown(s.ss), shown(s.ms()), shown(f), shownP(p)};
        }
        if (error.df >= 1)
            anova.rows << QVariantList{name, error.name, qint64(error.df), shown(error.ss), shown(error.ms()), {}, {}};
        anova.rows << QVariantList{name, u"Total"_s, qint64(n - 1), shown(total), {}, {}, {}};
        if (std::abs(sum + error.ss - total) > 1e-6 * std::max(1e-12, total) && error.df >= 1)
            note(u"The groups have unequal numbers of rows. Each source is adjusted for the others (type II), so the sums of squares do not add up to the total."_s);

        int levels = 0;
        for (const Factor *factor : std::as_const(additive))
            levels += factor->count;
        const bool connected = main.rank == levels - int(additive.size()) + 1;
        if (!connected)
            note(u"Some groups share no blocks or second groups with the others, so means are not adjusted."_s);
        const auto lsd = [&](const Factor &factor, const Source &against) {
            QList<int> count(factor.count, 0);
            for (const int l : factor.level)
                ++count[l];
            double inverse = 0;
            for (const int k : std::as_const(count))
                inverse += 1.0 / k;
            return usable(against) && factor.count > 1 ? tQuantile975(against.df) * std::sqrt(2 * against.ms() * inverse / factor.count) : missing;
        };
        const double groupLsd = lsd(a, error);
        // Those of blocks within are the ones for the second groups
        Source secondError = error;
        for (const Source &s : std::as_const(sources)) {
            if (within && s.name == blockName)
                secondError = s;
        }
        const double secondLsd = two ? lsd(b, secondError) : missing;

        const auto average = [](const QList<double> &x) { return std::accumulate(x.cbegin(), x.cend(), 0.0) / double(x.size()); };
        const auto keep = [&](Means &m, const Factor &factor, const QList<int> &columns, const QList<double> &adjusted, double difference, double p) {
            QList<double> sums(factor.count, 0);
            QList<int> count(factor.count, 0);
            for (qsizetype i = 0; i < y.size(); ++i) {
                sums[factor.level[i]] += y[i];
                ++count[factor.level[i]];
                if (const QString &key = factor.names[factor.level[i]]; !m.labels.contains(key)) {
                    QVariantList label;
                    for (const int column : columns)
                        label << data.rows[rows[i]][column];
                    m.labels.insert(key, label);
                    m.order << key;
                }
            }
            QList<double> best(factor.count);
            QList<int> order(factor.count);
            std::iota(order.begin(), order.end(), 0);
            for (int l = 0; l < factor.count; ++l)
                best[l] = adjusted.isEmpty() ? sums[l] / count[l] : adjusted[l];
            QStringList letters(factor.count);
            if (std::isfinite(difference) && p < 0.05) {
                std::stable_sort(order.begin(), order.end(), [&](int x, int z) { return best[x] > best[z]; });
                QList<double> sorted;
                for (const int l : std::as_const(order))
                    sorted << best[l];
                const QStringList found = meanLetters(sorted, difference);
                for (int i = 0; i < order.size(); ++i)
                    letters[order[i]] = found[i];
            }
            for (int l = 0; l < factor.count; ++l)
                m.of.last().insert(factor.names[l], {count[l], sums[l] / count[l], best[l], letters[l]});
        };
        // For the average block and second group
        const auto adjusted = [&](const Factor *factor) {
            QList<double> means;
            if (!connected || additive.size() < 2)
                return means;
            double base = mean;
            for (qsizetype i = 0; i < additive.size(); ++i)
                base += additive[i] == factor ? 0 : average(main.effects[i]);
            for (const double e : main.effects[additive.indexOf(factor)])
                means << base + e;
            return means;
        };
        keep(forGroup, a, {groupColumn}, adjusted(&a), groupLsd, groupP);
        if (two) {
            keep(forSecond, b, {secondColumn}, within ? QList<double>() : adjusted(&b), secondLsd, secondP);
            keep(forCells, cell, {groupColumn, secondColumn}, {}, missing, missing);
        }
        QVariantList row{name, y.size(), shown(mean), usable(error) && mean != 0 ? shown(100 * std::sqrt(error.ms()) / std::abs(mean)) : QVariant(),
                         total > 0 && error.df >= 1 ? shown(1 - error.ss / total) : QVariant(), qint64(std::max(0.0, error.df)), shown(groupLsd)};
        if (two)
            row << shown(secondLsd);
        quality.rows << row;
    }
    if (quality.rows.isEmpty())
        throw Error(u"The chosen rows have no numbers in these columns, or no groups."_s);
    if (leftOut > 0)
        note(u"%1 values were left out, because their group or block is blank."_s.arg(leftOut));

    // One column of values: details. Several: a column for each.
    const auto meansTable = [&](const QString &title, Means &m, bool letters) {
        ResultTable t{title, m.heads, {}};
        const bool one = choice.values.size() == 1;
        bool different = false, anyLetters = false;
        for (const auto &values : std::as_const(m.of)) {
            for (const QVariantList &v : values) {
                different = different || std::abs(v[1].toDouble() - v[2].toDouble()) > 1e-9 * std::max(1.0, std::abs(v[1].toDouble()));
                anyLetters = anyLetters || !v[3].toString().isEmpty();
            }
        }
        anyLetters = anyLetters && letters;
        if (one) {
            t.columns << u"Rows"_s << u"Mean of "_s + choice.values[0];
            if (different)
                t.columns << u"Adjusted mean"_s;
            if (anyLetters)
                t.columns << u"Letters"_s;
        } else {
            for (const QString &name : choice.values)
                t.columns << (t.columns.contains(name) ? name + u" (mean)"_s : name);
        }
        sortNaturally(m.order);
        for (const QString &key : std::as_const(m.order)) {
            QVariantList row = m.labels[key];
            for (const auto &values : std::as_const(m.of)) {
                const QVariantList v = values.value(key);
                if (!one) {
                    row << (v.isEmpty() ? QVariant() : shown(v[2].toDouble()));
                    continue;
                }
                row << v[0] << shown(v[1].toDouble());
                if (different)
                    row << shown(v[2].toDouble());
                if (anyLetters)
                    row << v[3];
            }
            t.rows << row;
        }
        if (one) { // the best first
            const qsizetype by = m.heads.size() + (different ? 2 : 1);
            std::stable_sort(t.rows.begin(), t.rows.end(), [by](const QVariantList &x, const QVariantList &z) { return x[by].toDouble() > z[by].toDouble(); });
        }
        if (different)
            note((one ? u"Adjusted means"_s : u"Means"_s) + u" are for the average of the other columns in the analysis."_s);
        if (anyLetters && one)
            note(u"Groups with a letter in common do not differ (LSD, 0.05). There are letters only if the test of all groups is significant."_s);
        result.tables << t;
    };
    result.tables << anova;
    meansTable(u"Means of "_s + choice.group, forGroup, true);
    if (two) {
        meansTable(u"Means of "_s + choice.second, forSecond, true);
        meansTable(u"Means of "_s + cross, forCells, false);
    }
    result.tables << quality;
    if (choice.values.size() > 10)
        note(u"%1 columns were tested at once. About 1 in 20 tests is below 0.05 by chance."_s.arg(choice.values.size()));
    return result;
}

DataResult correlateData(const UserData &data, const QStringList &values)
{
    if (values.size() < 2)
        throw Error(u"Choose at least two columns with numbers."_s);
    if (values.size() > 150)
        throw Error(u"Choose at most 150 columns, because each is compared with every other."_s);
    QList<int> columns;
    for (const QString &name : values)
        columns << columnOf(data, name);
    ResultTable t{u"Correlations"_s, {u"Column 1"_s, u"Column 2"_s, u"Rows"_s, u"r"_s, u"P"_s}, {}};
    for (qsizetype i = 0; i < columns.size(); ++i) {
        for (qsizetype j = i + 1; j < columns.size(); ++j) {
            QList<double> x, y;
            for (const QVariantList &row : data.rows) {
                double a = 0, b = 0;
                if (numberIn(row[columns[i]], &a) && numberIn(row[columns[j]], &b)) {
                    x << a;
                    y << b;
                }
            }
            const Trend trend = fitTrend(x, y);
            t.rows << QVariantList{values[i], values[j], x.size(), std::isnan(trend.r) ? QVariant() : QVariant(QString::number(trend.r, 'f', 3).toDouble()),
                                   shownP(trend.p)};
        }
    }
    return {{t}, {u"Pearson correlations of the rows. Differences between groups, such as trials or years, can create or hide a correlation."_s}};
}

#include "chartdata.h"

#include "statistics.h"

#include <QCollator>
#include <QLocale>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

using namespace Qt::StringLiterals;

namespace {

double quantile(const QList<double> &sorted, double q)
{
    const double place = q * double(sorted.size() - 1);
    const qsizetype below = qsizetype(place);
    const qsizetype above = std::min(below + 1, sorted.size() - 1);
    return sorted[below] + (place - double(below)) * (sorted[above] - sorted[below]);
}

// The nearest of 1, 2, 5 times a power of ten.
double roundStep(double step)
{
    const double power = std::pow(10, std::floor(std::log10(step)));
    const double lead = step / power;
    return power * (lead < 1.5 ? 1 : lead < 3.5 ? 2 : lead < 7.5 ? 5 : 10);
}

} // namespace

QString groupName(const ChartRecord &r, GroupBy by)
{
    const auto named = [](const QString &name) { return name.isEmpty() ? u"(not recorded)"_s : name; };
    switch (by) {
    case GroupBy::None: return {};
    case GroupBy::Trial: return named(r.trial);
    case GroupBy::Location: return named(r.location);
    case GroupBy::Year: return named(r.year);
    case GroupBy::Rep: return r.rep.isEmpty() ? named({}) : u"Rep "_s + r.rep;
    case GroupBy::Block: return r.block.isEmpty() ? named({}) : u"Block "_s + r.block;
    case GroupBy::Line: return named(r.line);
    case GroupBy::Check: return r.check ? u"Checks"_s : u"Entries"_s;
    case GroupBy::Species: return named(r.species);
    case GroupBy::Stage: return named(r.stage);
    }
    return {};
}

void sortNaturally(QStringList &names)
{
    QCollator collator{QLocale(QLocale::English)}; // the C locale has no number sorting
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(names.begin(), names.end(), [&](const QString &a, const QString &b) {
        const int order = collator.compare(a, b);
        return order ? order < 0 : a < b;
    });
}

BoxStats boxStats(QList<double> values)
{
    BoxStats s;
    if (values.isEmpty())
        return s;
    std::sort(values.begin(), values.end());
    s.count = values.size();
    s.mean = std::accumulate(values.cbegin(), values.cend(), 0.0) / double(s.count);
    s.q1 = quantile(values, 0.25);
    s.median = quantile(values, 0.5);
    s.q3 = quantile(values, 0.75);
    const double reach = 1.5 * (s.q3 - s.q1);
    s.low = s.q1;
    s.high = s.q3;
    for (double v : std::as_const(values)) {
        if (v < s.q1 - reach || v > s.q3 + reach) {
            s.outside << v;
        } else {
            s.low = std::min(s.low, v);
            s.high = std::max(s.high, v);
        }
    }
    return s;
}

int Bins::of(double value) const
{
    return std::clamp(int(std::floor((value - start) / width + 1e-9)), 0, count - 1);
}

Bins makeBins(const QList<double> &values, int wanted)
{
    Bins bins;
    if (values.isEmpty())
        return bins;
    const auto [lowest, highest] = std::minmax_element(values.cbegin(), values.cend());
    const double low = *lowest, high = *highest;
    if (high <= low) {
        bins.start = low - 0.5;
        bins.count = 1;
        return bins;
    }
    if (wanted > 0) {
        bins.start = low;
        bins.width = (high - low) / wanted;
        bins.count = wanted;
        return bins;
    }
    // Freedman-Diaconis, within reason and with round edges.
    const BoxStats s = boxStats(values);
    double width = 2 * (s.q3 - s.q1) / std::cbrt(double(values.size()));
    width = std::clamp(width, (high - low) / 40, (high - low) / 5);
    width = roundStep(width);
    if (std::all_of(values.cbegin(), values.cend(), [](double v) { return v == std::floor(v); }))
        width = std::max(1.0, width); // no gaps between whole numbers
    bins.width = width;
    bins.start = std::floor(low / width + 1e-9) * width;
    bins.count = int(std::floor((high - bins.start) / width + 1e-9)) + 1;
    return bins;
}

Trend fitTrend(const QList<double> &x, const QList<double> &y)
{
    constexpr double missing = std::numeric_limits<double>::quiet_NaN();
    Trend t{x.size(), missing, missing, missing, missing};
    if (t.count < 3)
        return t;
    const double n = double(t.count);
    const double mx = std::accumulate(x.cbegin(), x.cend(), 0.0) / n;
    const double my = std::accumulate(y.cbegin(), y.cend(), 0.0) / n;
    double xx = 0, yy = 0, xy = 0;
    for (qsizetype i = 0; i < x.size(); ++i) {
        xx += (x[i] - mx) * (x[i] - mx);
        yy += (y[i] - my) * (y[i] - my);
        xy += (x[i] - mx) * (y[i] - my);
    }
    if (xx <= 0)
        return t;
    t.slope = xy / xx;
    t.intercept = my - t.slope * mx;
    if (yy <= 0)
        return t;
    t.r = std::clamp(xy / std::sqrt(xx * yy), -1.0, 1.0);
    const double rest = 1 - t.r * t.r;
    t.p = rest < 1e-14 ? 0 : fTestP(t.r * t.r * (n - 2) / rest, 1, n - 2);
    return t;
}

QList<double> niceTicks(double low, double high, int wanted)
{
    if (!(high > low))
        return {low};
    const double step = roundStep((high - low) / std::max(1, wanted));
    QList<double> ticks;
    for (double i = std::ceil(low / step - 1e-9); i * step <= high + step * 1e-9; ++i)
        ticks << i * step;
    return ticks;
}

QString tickText(double value, double step)
{
    const int decimals = step > 0 ? std::max(0, int(std::ceil(-std::log10(step) - 1e-9))) : 2;
    if (std::abs(value) < step * 1e-6)
        value = 0;
    return QLocale(QLocale::English).toString(value, 'f', decimals);
}

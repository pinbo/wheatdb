#pragma once

#include <QList>
#include <QString>

// Numbers by trait id. A chart needs few of them, but for very many plots, so they take little space.
class TraitValues {
public:
    void insert(qint64 trait, double value) { m_values.append({trait, value}); }
    const double *find(qint64 trait) const // null if there is none
    {
        for (const auto &v : m_values) {
            if (v.first == trait)
                return &v.second;
        }
        return nullptr;
    }
    bool isEmpty() const { return m_values.isEmpty(); }

private:
    QList<std::pair<qint64, double>> m_values;
};

// One plot, or one line with its adjusted means, as used by the charts.
struct ChartRecord {
    qint64 germplasmId = 0;
    QString plot; // blank for line means
    QString line;
    QString trial;
    QString location;
    QString year;
    QString rep;
    QString block;
    QString species;
    QString stage;
    bool check = false;
    TraitValues values; // only those that count
};

enum class GroupBy { None, Trial, Location, Year, Rep, Block, Line, Check, Species, Stage };
QString groupName(const ChartRecord &record, GroupBy by);
void sortNaturally(QStringList &names); // "Rep 2" before "Rep 10"

// Quartiles are interpolated (the default in R and Excel's QUARTILE.INC). Whiskers reach the last
// value within 1.5 times the box height, and values beyond them are listed as outside.
struct BoxStats {
    qsizetype count = 0;
    double mean = 0, low = 0, q1 = 0, median = 0, q3 = 0, high = 0;
    QList<double> outside;
};
BoxStats boxStats(QList<double> values);

// Equal bins that cover all values. Each holds its lower edge, the last one its upper edge as well.
struct Bins {
    double start = 0, width = 1;
    int count = 0;
    int of(double value) const;
};
Bins makeBins(const QList<double> &values, int wanted = 0); // 0: chosen from the data

// Straight line y = intercept + slope * x, with the correlation. NaN where it cannot be worked out.
struct Trend {
    qsizetype count = 0;
    double slope, intercept, r, p;
};
Trend fitTrend(const QList<double> &x, const QList<double> &y);

// Round numbers from low to high, about as many as wanted.
QList<double> niceTicks(double low, double high, int wanted);
QString tickText(double value, double step);

#include "chartview.h"

#include "tablereader.h"

#include <QHash>
#include <QMouseEvent>
#include <QPageSize>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QToolTip>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace {

// White on screen, in dark mode and on paper, like the pedigree drawing.
const QColor surface(0xff, 0xff, 0xff), ink(0x19, 0x19, 0x19), softInk(0x66, 0x66, 0x66);
const QColor gridColor(0xe7, 0xe7, 0xe7), axisColor(0xc2, 0xc2, 0xc2), otherColor(0xb0, 0xb0, 0xb0);
// These three can be told apart in any pairing, also by color-blind readers.
const QColor seriesColors[] = {QColor(0x25, 0x7d, 0xe0), QColor(0xf4, 0x72, 0x30), QColor(0x00, 0xb8, 0x94)};
const QColor boxFill(0xcc, 0xe3, 0xfd), checkFill(0xfd, 0xdc, 0xca);

constexpr double boxRow = 24, rankRow = 21, panelHeight = 170;
constexpr int upright = 12; // more boxes than this lie down

QFont chartFont(int pixels, bool bold = false)
{
    QFont font;
    font.setPixelSize(pixels);
    font.setWeight(bold ? QFont::DemiBold : QFont::Normal);
    return font;
}

double textWidth(const QFont &font, const QString &text)
{
    return QFontMetricsF(font).horizontalAdvance(text);
}

double widest(const QFont &font, const QStringList &texts)
{
    double width = 0;
    for (const QString &text : texts)
        width = std::max(width, textWidth(font, text));
    return width;
}

void text(QPainter &p, const QRectF &area, int flags, const QString &s, const QColor &color = softInk)
{
    p.setPen(color);
    p.drawText(area, flags | Qt::TextDontClip, s);
}

void uprightTitle(QPainter &p, double x, const QRectF &area, const QString &s)
{
    p.save();
    p.translate(x, area.center().y());
    p.rotate(-90);
    text(p, QRectF(-area.height() / 2, -8, area.height(), 16), Qt::AlignCenter, s);
    p.restore();
}

struct Axis {
    double low, high, step;
    QList<double> ticks;
    QStringList labels;
    double at(double value) const { return (value - low) / (high - low); } // 0 to 1
};

Axis makeAxis(double low, double high, int wanted, bool fromZero = false)
{
    if (!(high > low)) {
        const double room = std::max(1.0, std::abs(low) * 0.05);
        low -= room;
        high += room;
    }
    const double room = (high - low) * 0.05;
    Axis a{fromZero ? 0 : low - room, high + room, 1, {}, {}};
    a.ticks = niceTicks(a.low, a.high, wanted);
    a.step = a.ticks.size() > 1 ? a.ticks[1] - a.ticks[0] : 1;
    for (double t : std::as_const(a.ticks))
        a.labels << tickText(t, a.step);
    return a;
}

void drawMarker(QPainter &p, const QPointF &c, int shape, const QColor &color, double r = 4)
{
    p.setPen(QPen(surface, 1.2));
    p.setBrush(color);
    if (shape == 1)
        p.drawRect(QRectF(c.x() - r * 0.9, c.y() - r * 0.9, 1.8 * r, 1.8 * r));
    else if (shape == 2)
        p.drawPolygon(QPolygonF{c + QPointF(0, -1.2 * r), c + QPointF(1.15 * r, 0.9 * r), c + QPointF(-1.15 * r, 0.9 * r)});
    else
        p.drawEllipse(c, r, r);
}

void referenceLine(QPainter &p, const QPointF &a, const QPointF &b)
{
    QPen pen(softInk, 1.5);
    pen.setDashPattern({4, 2.7});
    p.setPen(pen);
    p.drawLine(a, b);
}

// Vertical grid lines with labels below, and above as well for tall charts.
void valueAxisBelow(QPainter &p, const QRectF &area, const Axis &a, const QString &title, bool above)
{
    p.setFont(chartFont(12));
    for (qsizetype i = 0; i < a.ticks.size(); ++i) {
        const double x = area.left() + a.at(a.ticks[i]) * area.width();
        p.setPen(QPen(gridColor, 1));
        p.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        text(p, QRectF(x - 50, area.bottom() + 5, 100, 16), Qt::AlignHCenter, a.labels[i]);
        if (above)
            text(p, QRectF(x - 50, area.top() - 20, 100, 16), Qt::AlignHCenter, a.labels[i]);
    }
    p.setPen(QPen(axisColor, 1));
    p.drawLine(area.bottomLeft(), area.bottomRight());
    text(p, QRectF(area.left(), area.bottom() + 25, area.width(), 16), Qt::AlignHCenter, title);
}

void valueAxisLeft(QPainter &p, const QRectF &area, const Axis &a)
{
    p.setFont(chartFont(12));
    for (qsizetype i = 0; i < a.ticks.size(); ++i) {
        const double y = area.bottom() - a.at(a.ticks[i]) * area.height();
        p.setPen(QPen(gridColor, 1));
        p.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        text(p, QRectF(area.left() - 108, y - 8, 100, 16), Qt::AlignRight | Qt::AlignVCenter, a.labels[i]);
    }
}

// Entries of the legend from left to right.
void legend(QPainter &p, double x, double y, const QList<std::tuple<QString, int, QColor>> &entries)
{
    p.setFont(chartFont(12));
    for (const auto &[name, shape, color] : entries) {
        drawMarker(p, {x + 5, y + 8}, shape, color, 4.5);
        text(p, QRectF(x + 15, y, 10, 16), Qt::AlignLeft | Qt::AlignVCenter, name);
        x += 15 + textWidth(p.font(), name) + 20;
    }
}

QString shortNumber(double v)
{
    return std::abs(v) >= 1000 ? tickText(v, 1) : QString::number(v, 'g', 4);
}

} // namespace

void orderByMedian(QList<Chart::Group> &groups, int order)
{
    if (order == 0)
        return;
    QHash<QString, double> medians;
    for (const auto &g : std::as_const(groups)) {
        QList<double> values;
        for (const auto &m : g.marks)
            values << m.y;
        medians.insert(g.name, boxStats(values).median);
    }
    std::stable_sort(groups.begin(), groups.end(), [&](const auto &a, const auto &b) {
        return order == 1 ? medians[a.name] > medians[b.name] : medians[a.name] < medians[b.name];
    });
}

bool keepThreeGroups(QList<Chart::Group> &groups)
{
    if (groups.size() <= 3)
        return false;
    QList<Chart::Group> bySize = groups;
    std::stable_sort(bySize.begin(), bySize.end(), [](const auto &a, const auto &b) { return a.marks.size() > b.marks.size(); });
    const QStringList large{bySize[0].name, bySize[1].name, bySize[2].name};
    QList<Chart::Group> kept;
    Chart::Group other{u"%1 other groups"_s.arg(groups.size() - 3), {}, false};
    for (const auto &g : std::as_const(groups)) {
        if (large.contains(g.name))
            kept << g;
        else
            other.marks << g.marks;
    }
    groups = kept << other;
    return true;
}

QString chartNumber(double v)
{
    return QString::number(v, 'g', std::abs(v) >= 1000 ? 6 : 4);
}

QString pText(double p)
{
    return p < 0.0001 ? u"P < 0.0001"_s : u"P = "_s + QString::number(p, 'f', 4);
}

ChartView::ChartView(QWidget *parent) : QWidget(parent)
{
    setMouseTracking(true);
}

void ChartView::setChart(const Chart &chart)
{
    m_hits.clear(); // they point into the old chart
    m_drawing = {};
    m_chart = chart;
    m_hover = -1;
    int height = 360;
    const int groups = int(chart.groups.size());
    if (chart.type == Chart::Box && sideways())
        height = int(130 + groups * boxRow + 40);
    else if (chart.type == Chart::Histogram && groups > 1)
        height = int(110 + groups * panelHeight);
    else if (chart.type == Chart::Ranking)
        height = int(150 + chart.groups[0].marks.size() * rankRow);
    else if (chart.type == Chart::Matrix)
        height = int(170 + chart.names.size() * 44);
    setMinimumSize(520, height);
    update();
}

bool ChartView::sideways() const
{
    return m_chart.groups.size() > upright;
}

void ChartView::draw(QPainter &p, const QSizeF &size, QList<Hit> *hits) const
{
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    p.fillRect(QRectF({}, size), surface);
    if (m_chart.type == Chart::Empty) {
        p.setFont(chartFont(14));
        p.setPen(softInk);
        p.drawText(QRectF({}, size).adjusted(40, 40, -40, -40), Qt::AlignCenter | Qt::TextWordWrap, m_chart.subtitle);
        return;
    }
    const double wide = size.width() - 40;
    const QFont titleFont = chartFont(16, true), subtitleFont = chartFont(12);
    p.setFont(titleFont);
    text(p, QRectF(20, 14, wide, 22), Qt::AlignLeft | Qt::AlignVCenter,
         QFontMetricsF(titleFont).elidedText(m_chart.title, Qt::ElideRight, wide), ink);
    p.setFont(subtitleFont);
    text(p, QRectF(20, 38, wide, 16), Qt::AlignLeft | Qt::AlignVCenter,
         QFontMetricsF(subtitleFont).elidedText(m_chart.subtitle, Qt::ElideRight, wide));

    const QRectF area(20, 66, wide, size.height() - 66 - 14);
    switch (m_chart.type) {
    case Chart::Box: drawBoxes(p, area, hits); break;
    case Chart::Histogram: drawHistogram(p, area, hits); break;
    case Chart::Scatter: drawScatter(p, area, hits); break;
    case Chart::Ranking: drawRanking(p, area, hits); break;
    case Chart::Matrix: drawMatrix(p, area, hits); break;
    case Chart::Empty: break;
    }
}

void ChartView::drawBoxes(QPainter &p, const QRectF &whole, QList<Hit> *hits) const
{
    const auto &groups = m_chart.groups;
    double low = INFINITY, high = -INFINITY;
    QStringList names;
    bool anyCheck = false;
    for (const auto &g : groups) {
        names << g.name;
        anyCheck = anyCheck || g.check;
        for (const auto &m : g.marks) {
            low = std::min(low, m.y);
            high = std::max(high, m.y);
        }
    }
    const bool lying = sideways();
    const QFont font = chartFont(12);
    p.setFont(font);
    const Axis axis = makeAxis(low, high, 6);
    QRectF area = whole;
    if (anyCheck) {
        legend(p, area.left(), area.top(), {{u"Entries"_s, 1, seriesColors[0]}, {u"Checks"_s, 1, seriesColors[1]}});
        area.setTop(area.top() + 26);
    }
    double slot = 0;
    if (lying) {
        area.adjust(std::min(widest(font, names), 220.0) + 10, 20, -10, -44);
        slot = area.height() / double(groups.size());
        valueAxisBelow(p, area, axis, m_chart.yTitle, true);
    } else {
        area.adjust(widest(font, axis.labels) + 32, 4, 0, 0);
        slot = area.width() / double(groups.size());
        const bool slanted = widest(font, names) > slot - 8;
        area.setBottom(area.bottom() - (slanted ? std::min(widest(font, names), 160.0) * 0.72 + 18 : 24));
        valueAxisLeft(p, area, axis);
        uprightTitle(p, whole.left() + 6, area, m_chart.yTitle);
        for (qsizetype i = 0; i < groups.size(); ++i) {
            const double x = area.left() + (double(i) + 0.5) * slot;
            if (!slanted) {
                text(p, QRectF(x - slot / 2, area.bottom() + 6, slot, 16), Qt::AlignHCenter, names[i]);
            } else {
                p.save();
                p.translate(x + 4, area.bottom() + 8);
                p.rotate(-45);
                text(p, QRectF(-200, 0, 200, 16), Qt::AlignRight | Qt::AlignTop,
                     QFontMetricsF(font).elidedText(names[i], Qt::ElideMiddle, 160));
                p.restore();
            }
        }
    }

    const double thick = std::min(lying ? 14.0 : 56.0, slot * 0.6);
    for (qsizetype i = 0; i < groups.size(); ++i) {
        const auto &g = groups[i];
        QList<double> values;
        for (const auto &m : g.marks)
            values << m.y;
        const BoxStats s = boxStats(values);
        const double middle = (lying ? area.top() : area.left()) + (double(i) + 0.5) * slot;
        const auto at = [&](double value, double across) {
            return lying ? QPointF(area.left() + axis.at(value) * area.width(), middle + across)
                         : QPointF(middle + across, area.bottom() - axis.at(value) * area.height());
        };
        const QColor color = g.check ? seriesColors[1] : seriesColors[0];
        if (lying) {
            text(p, QRectF(area.left() - 230, middle - 8, 222, 16), Qt::AlignRight | Qt::AlignVCenter,
                 QFontMetricsF(font).elidedText(g.name, Qt::ElideMiddle, 220), ink);
        }
        p.setPen(QPen(color, 1.5));
        p.drawLine(at(s.low, 0), at(s.q1, 0));
        p.drawLine(at(s.q3, 0), at(s.high, 0));
        p.drawLine(at(s.low, -thick / 5), at(s.low, thick / 5));
        p.drawLine(at(s.high, -thick / 5), at(s.high, thick / 5));
        p.setBrush(g.check ? checkFill : boxFill);
        const QRectF box = QRectF(at(s.q1, -thick / 2), at(s.q3, thick / 2)).normalized();
        p.drawRoundedRect(box, 2, 2);
        p.setPen(QPen(ink, 2, Qt::SolidLine, Qt::FlatCap));
        p.drawLine(at(s.median, -thick / 2), at(s.median, thick / 2));
        if (hits) {
            const QRectF reach = QRectF(at(s.low, -slot / 2), at(s.high, slot / 2)).normalized().adjusted(-2, -2, 2, 2);
            hits->append({reach, u"%1\n%2 values\nMedian %3, mean %4\nMiddle half %5 to %6\nWhiskers %7 to %8"_s
                                     .arg(g.name.isEmpty() ? u"All"_s : g.name).arg(s.count)
                                     .arg(shortNumber(s.median), shortNumber(s.mean), shortNumber(s.q1),
                                          shortNumber(s.q3), shortNumber(s.low), shortNumber(s.high)), false});
        }
        for (qsizetype k = 0; k < g.marks.size(); ++k) {
            const auto &m = g.marks[k];
            const bool outside = m.y < s.low || m.y > s.high;
            if (!outside && !m_chart.showPoints)
                continue;
            // Spread sideways in a fixed pattern, so that the chart looks the same every time.
            const double spread = m_chart.showPoints ? (std::fmod(double(k) * 0.618034, 1.0) - 0.5) * thick * 0.8 : 0;
            const QPointF c = at(m.y, spread);
            if (outside) {
                p.setPen(QPen(color, 1.5));
                p.setBrush(surface);
                p.drawEllipse(c, 3.2, 3.2);
            } else {
                QColor dot = color;
                dot.setAlphaF(0.55f);
                p.setPen(Qt::NoPen);
                p.setBrush(dot);
                p.drawEllipse(c, 2.2, 2.2);
            }
            if (hits)
                hits->append({QRectF(c.x() - 4, c.y() - 4, 8, 8), {}, true, &m});
        }
    }
}

void ChartView::drawHistogram(QPainter &p, const QRectF &whole, QList<Hit> *hits) const
{
    const Bins &bins = m_chart.bins;
    const qsizetype panels = m_chart.groups.size();
    QList<QList<int>> counts;
    int most = 1;
    for (const auto &g : m_chart.groups) {
        QList<int> n(bins.count, 0);
        for (const auto &m : g.marks)
            ++n[bins.of(m.x)];
        most = std::max(most, *std::max_element(n.cbegin(), n.cend()));
        counts << n;
    }
    Axis up = makeAxis(0, most, panels > 1 ? 3 : 6, true);
    for (qsizetype i = up.ticks.size() - 1; i >= 0; --i) { // counts are whole numbers
        if (up.ticks[i] != std::round(up.ticks[i])) {
            up.ticks.removeAt(i);
            up.labels.removeAt(i);
        }
    }
    p.setFont(chartFont(12));
    const double left = whole.left() + widest(p.font(), up.labels) + 32;
    const double end = bins.start + bins.width * bins.count, room = bins.width * 0.3;
    Axis along{bins.start - room, end + room, 1, {}, {}};
    along.ticks = niceTicks(along.low, along.high, int((whole.right() - left) / 90));
    along.step = along.ticks.size() > 1 ? along.ticks[1] - along.ticks[0] : 1;
    for (double t : std::as_const(along.ticks))
        along.labels << tickText(t, along.step);

    const double each = (whole.height() - 44) / double(panels);
    for (qsizetype i = 0; i < panels; ++i) {
        const auto &g = m_chart.groups[i];
        const QRectF area(QPointF(left, whole.top() + double(i) * each + 26),
                          QPointF(whole.right() - 8, whole.top() + double(i + 1) * each));
        valueAxisLeft(p, area, up);
        const auto x = [&](double v) { return area.left() + along.at(v) * area.width(); };
        double sum = 0;
        for (const auto &m : g.marks)
            sum += m.x;
        const double mean = sum / double(g.marks.size());
        for (int b = 0; b < bins.count; ++b) {
            const double from = bins.start + b * bins.width, to = from + bins.width;
            const double top = area.bottom() - up.at(counts[i][b]) * area.height();
            const QRectF bar(QPointF(x(from) + 1, top), QPointF(x(to) - 1, area.bottom()));
            if (counts[i][b] > 0) {
                const double r = std::min({3.0, bar.width() / 2, bar.height()});
                QPainterPath path;
                path.moveTo(bar.bottomLeft());
                path.lineTo(bar.left(), bar.top() + r);
                path.quadTo(bar.topLeft(), {bar.left() + r, bar.top()});
                path.lineTo(bar.right() - r, bar.top());
                path.quadTo(bar.topRight(), {bar.right(), bar.top() + r});
                path.lineTo(bar.bottomRight());
                path.closeSubpath();
                p.fillPath(path, seriesColors[0]);
            }
            if (hits) {
                hits->append({QRectF(QPointF(x(from), area.top()), QPointF(x(to), area.bottom())),
                              u"%1 to %2\n%3 of %4 (%5%)"_s.arg(shortNumber(from), shortNumber(to))
                                  .arg(counts[i][b]).arg(g.marks.size())
                                  .arg(100.0 * counts[i][b] / double(g.marks.size()), 0, 'f', 1), false});
            }
        }
        referenceLine(p, {x(mean), area.top() - 4}, {x(mean), area.bottom()});
        p.setFont(chartFont(12));
        const QString note = u"Mean "_s + shortNumber(mean);
        const double width = textWidth(p.font(), note);
        const double place = std::clamp(x(mean) - width / 2, area.left() + (g.name.isEmpty() ? 0 : 190), area.right() - width);
        text(p, QRectF(place, area.top() - 22, width, 16), Qt::AlignLeft | Qt::AlignVCenter, note);
        if (!g.name.isEmpty()) {
            p.setFont(chartFont(12, true));
            text(p, QRectF(area.left(), area.top() - 22, 180, 16), Qt::AlignLeft | Qt::AlignVCenter,
                 QFontMetricsF(p.font()).elidedText(u"%1 (%2)"_s.arg(g.name).arg(g.marks.size()), Qt::ElideMiddle, 180), ink);
        }
        p.setPen(QPen(axisColor, 1));
        p.drawLine(area.bottomLeft(), area.bottomRight());
        if (i == panels - 1) {
            p.setFont(chartFont(12));
            for (qsizetype t = 0; t < along.ticks.size(); ++t)
                text(p, QRectF(x(along.ticks[t]) - 50, area.bottom() + 5, 100, 16), Qt::AlignHCenter, along.labels[t]);
            text(p, QRectF(area.left(), area.bottom() + 25, area.width(), 16), Qt::AlignHCenter, m_chart.xTitle);
        }
    }
    uprightTitle(p, whole.left() + 6, whole.adjusted(0, 26, 0, -44), m_chart.yTitle);
}

void ChartView::drawScatter(QPainter &p, const QRectF &whole, QList<Hit> *hits) const
{
    double x0 = INFINITY, x1 = -INFINITY, y0 = INFINITY, y1 = -INFINITY;
    for (const auto &g : m_chart.groups) {
        for (const auto &m : g.marks) {
            x0 = std::min(x0, m.x);
            x1 = std::max(x1, m.x);
            y0 = std::min(y0, m.y);
            y1 = std::max(y1, m.y);
        }
    }
    const auto styleOf = [&](qsizetype i) { // groups past the third share one gray
        return i < 3 ? std::pair(int(i), seriesColors[i]) : std::pair(0, otherColor);
    };
    QRectF area = whole;
    if (m_chart.groups.size() > 1) {
        QList<std::tuple<QString, int, QColor>> entries;
        for (qsizetype i = 0; i < m_chart.groups.size(); ++i)
            entries << std::tuple(u"%1 (%2)"_s.arg(m_chart.groups[i].name).arg(m_chart.groups[i].marks.size()),
                                  styleOf(i).first, styleOf(i).second);
        legend(p, area.left(), area.top(), entries);
        area.setTop(area.top() + 26);
    }
    p.setFont(chartFont(12));
    const Axis up = makeAxis(y0, y1, 6);
    area.adjust(widest(p.font(), up.labels) + 32, 4, -8, -44);
    const Axis along = makeAxis(x0, x1, std::max(2, int(area.width() / 100)));
    valueAxisLeft(p, area, up);
    valueAxisBelow(p, area, along, m_chart.xTitle, false);
    uprightTitle(p, whole.left() + 6, area, m_chart.yTitle);
    const auto at = [&](double x, double y) {
        return QPointF(area.left() + along.at(x) * area.width(), area.bottom() - up.at(y) * area.height());
    };

    qsizetype total = 0;
    for (const auto &g : m_chart.groups)
        total += g.marks.size();
    const double r = total > 800 ? 3 : 4;
    for (qsizetype i = m_chart.groups.size() - 1; i >= 0; --i) {
        for (const auto &m : m_chart.groups[i].marks) {
            const QPointF c = at(m.x, m.y);
            QColor color = styleOf(i).second;
            color.setAlphaF(total > 300 ? 0.6f : 0.9f);
            drawMarker(p, c, styleOf(i).first, color, r);
            if (hits)
                hits->append({QRectF(c.x() - r, c.y() - r, 2 * r, 2 * r), {}, true, &m});
        }
    }
    if (m_chart.showTrend && !std::isnan(m_chart.trend.slope)) {
        p.save();
        p.setClipRect(area);
        p.setPen(QPen(ink, 2));
        const auto line = [&](double x) { return at(x, m_chart.trend.intercept + m_chart.trend.slope * x); };
        p.drawLine(line(x0), line(x1));
        p.restore();
    }
    if (m_chart.labels == Chart::NoLabels)
        return;
    // Names that would cover each other, or could be taken for the name of another point, are left out.
    // Checks go first.
    p.setFont(chartFont(11));
    QList<QRectF> used;
    QList<QPointF> points;
    for (const auto &g : m_chart.groups) {
        for (const auto &m : g.marks) {
            points << at(m.x, m.y);
        }
    }
    for (bool checks : {true, false}) {
        if (!checks && m_chart.labels == Chart::CheckLabels)
            break;
        for (const auto &g : m_chart.groups) {
            for (const auto &m : g.marks) {
                if (m.check != checks)
                    continue;
                const QPointF c = at(m.x, m.y);
                const double width = textWidth(p.font(), m.name);
                const QSizeF space(width, 14);
                for (const QPointF &corner : {c + QPointF(7, -7), c + QPointF(-7 - width, -7), c + QPointF(-width / 2, -20),
                                              c + QPointF(-width / 2, 6)}) {
                    const QRectF place(corner, space);
                    const QRectF around = place.adjusted(-11, -8, 11, 8);
                    if (!area.contains(place)
                        || std::any_of(points.cbegin(), points.cend(),
                                       [&](const QPointF &other) { return other != c && around.contains(other); })
                        || std::any_of(used.cbegin(), used.cend(), [&](const QRectF &u) { return u.intersects(place); }))
                        continue;
                    used << place;
                    text(p, place, Qt::AlignLeft | Qt::AlignVCenter, m.name, ink);
                    break;
                }
            }
        }
    }
}

void ChartView::drawRanking(QPainter &p, const QRectF &whole, QList<Hit> *hits) const
{
    const auto &marks = m_chart.groups[0].marks;
    double low = m_chart.mean, high = m_chart.mean;
    QStringList names;
    bool anyCheck = false;
    for (const auto &m : marks) {
        low = std::min(low, m.x);
        high = std::max(high, m.x);
        names << m.name;
        anyCheck = anyCheck || m.check;
    }
    const QFont font = chartFont(12);
    QRectF area = whole;
    if (anyCheck) {
        legend(p, area.left(), area.top(), {{u"Entries"_s, 0, seriesColors[0]}, {u"Checks"_s, 1, seriesColors[1]}});
        area.setTop(area.top() + 26);
    }
    area.adjust(std::min(widest(font, names), 220.0) + 12, 40, -10, -44);
    const Axis axis = makeAxis(low, high, std::max(2, int(area.width() / 100)));
    valueAxisBelow(p, area, axis, m_chart.xTitle, true);
    const auto x = [&](double v) { return area.left() + axis.at(v) * area.width(); };
    referenceLine(p, {x(m_chart.mean), area.top()}, {x(m_chart.mean), area.bottom()});
    const QString note = u"Mean of all lines "_s + shortNumber(m_chart.mean);
    const double width = textWidth(font, note);
    text(p, QRectF(std::clamp(x(m_chart.mean) - width / 2, area.left(), area.right() - width), area.top() - 38, width, 16),
         Qt::AlignLeft, note);
    const double slot = area.height() / double(marks.size());
    for (qsizetype i = 0; i < marks.size(); ++i) {
        const auto &m = marks[i];
        const double y = area.top() + (double(i) + 0.5) * slot;
        text(p, QRectF(area.left() - 230, y - 8, 220, 16), Qt::AlignRight | Qt::AlignVCenter,
             QFontMetricsF(font).elidedText(m.name, Qt::ElideMiddle, 220), ink);
        drawMarker(p, {x(m.x), y}, m.check ? 1 : 0, m.check ? seriesColors[1] : seriesColors[0], 5);
        if (hits)
            hits->append({QRectF(area.left() - 230, y - slot / 2, area.width() + 230, slot), m.details, false});
    }
}

void ChartView::drawMatrix(QPainter &p, const QRectF &whole, QList<Hit> *hits) const
{
    const qsizetype n = m_chart.names.size();
    const QFont font = chartFont(12);
    const double left = std::min(widest(font, m_chart.names), 220.0) + 12;
    const double cellWidth = std::min(110.0, (whole.width() - left) / double(n));
    const double cellHeight = std::min(56.0, (whole.height() - 60) / double(n));
    const auto shade = [](double r) { // red for negative, gray for none, blue for positive
        const QColor middle(0xef, 0xef, 0xef), end = r < 0 ? QColor(0xec, 0x46, 0x47) : QColor(0x25, 0x7d, 0xe0);
        const double x = std::abs(r);
        return QColor::fromRgbF(float(middle.redF() + (end.redF() - middle.redF()) * x),
                                float(middle.greenF() + (end.greenF() - middle.greenF()) * x),
                                float(middle.blueF() + (end.blueF() - middle.blueF()) * x));
    };
    for (qsizetype row = 0; row < n; ++row) {
        const double y = whole.top() + double(row) * cellHeight;
        p.setFont(font);
        text(p, QRectF(whole.left(), y, left - 10, cellHeight), Qt::AlignRight | Qt::AlignVCenter,
             QFontMetricsF(font).elidedText(m_chart.names[row], Qt::ElideMiddle, left - 10), ink);
        for (qsizetype column = 0; column <= row; ++column) {
            const Trend &t = m_chart.matrix[row][column];
            const QRectF cell(whole.left() + left + double(column) * cellWidth + 1, y + 1, cellWidth - 2, cellHeight - 2);
            const bool known = !std::isnan(t.r);
            const QColor fill = row == column ? QColor(0xf7, 0xf7, 0xf7) : known ? shade(t.r) : surface;
            p.setPen(Qt::NoPen);
            p.setBrush(fill);
            p.drawRoundedRect(cell, 3, 3);
            if (row == column)
                continue;
            p.setFont(chartFont(13, known && t.p < 0.05));
            text(p, cell, Qt::AlignCenter, known ? QString::number(t.r, 'f', 2) : u"–"_s,
                 known && std::abs(t.r) > 0.75 ? surface : ink);
            if (hits) {
                hits->append({cell, u"%1\nand %2\n%3"_s.arg(m_chart.names[row], m_chart.names[column],
                    known ? u"r = %1, n = %2, P %3"_s.arg(QString::number(t.r, 'f', 3)).arg(t.count)
                                .arg(t.p < 0.0001 ? u"< 0.0001"_s : u"= "_s + QString::number(t.p, 'f', 4))
                          : u"Fewer than 3 shared values, or no variation"_s), false});
            }
        }
    }
    p.setFont(font);
    for (qsizetype column = 0; column < n; ++column) {
        text(p, QRectF(whole.left() + left + double(column) * cellWidth, whole.top() + double(n) * cellHeight + 6, cellWidth, 16),
             Qt::AlignHCenter, QFontMetricsF(font).elidedText(m_chart.names[column], Qt::ElideMiddle, cellWidth - 6));
    }
    // Scale
    const QRectF scale(whole.left() + left, whole.top() + double(n) * cellHeight + 34, 180, 8);
    constexpr int steps = 60; // plain rectangles, as PDF readers do not all show Qt's gradients
    for (int i = 0; i < steps; ++i) {
        const double from = scale.left() + scale.width() * i / steps;
        p.fillRect(QRectF(QPointF(from, scale.top()), scale.bottomRight()), shade(2.0 * i / (steps - 1) - 1));
    }
    for (double r : {-1.0, 0.0, 1.0})
        text(p, QRectF(scale.left() + (r + 1) / 2 * scale.width() - 20, scale.bottom() + 2, 40, 14), Qt::AlignHCenter,
             QString::number(r));
}

void ChartView::paintEvent(QPaintEvent *)
{
    const qreal ratio = devicePixelRatioF();
    if (m_drawing.isNull() || m_drawing.size() != size() * ratio) {
        m_drawing = QPixmap(size() * ratio);
        m_drawing.setDevicePixelRatio(ratio);
        QPainter drawing(&m_drawing);
        m_hits.clear();
        draw(drawing, size(), &m_hits);
    }
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.drawPixmap(0, 0, m_drawing);
    if (m_hover >= 0 && m_hover < m_hits.size()) {
        const Hit &hit = m_hits[m_hover];
        p.setPen(QPen(ink, 1.5));
        p.setBrush(Qt::NoBrush);
        if (hit.point)
            p.drawEllipse(hit.area.center(), 6.5, 6.5);
        else if (m_chart.type == Chart::Matrix)
            p.drawRoundedRect(hit.area, 3, 3);
        else
            p.fillRect(hit.area, QColor(0, 0, 0, 14));
    }
}

void ChartView::mouseMoveEvent(QMouseEvent *event)
{
    // The nearest point within reach, or else the bar, box or cell under the pointer.
    int found = -1;
    double nearest = 12;
    for (int i = 0; i < m_hits.size(); ++i) {
        if (m_hits[i].point) {
            const QPointF d = m_hits[i].area.center() - event->position();
            if (const double distance = std::hypot(d.x(), d.y()); distance < nearest) {
                nearest = distance;
                found = i;
            }
        }
    }
    for (int i = 0; i < m_hits.size() && found < 0; ++i) {
        if (!m_hits[i].point && m_hits[i].area.contains(event->position()))
            found = i;
    }
    if (found == m_hover)
        return;
    m_hover = found;
    update();
    if (found >= 0) {
        const Hit &hit = m_hits[found];
        const QString text = !hit.mark ? hit.text : m_chart.describe ? m_chart.describe(*hit.mark) : hit.mark->details;
        QToolTip::showText(event->globalPosition().toPoint() + QPoint(10, 10), text, this);
    } else {
        QToolTip::hideText();
    }
}

void ChartView::leaveEvent(QEvent *)
{
    m_hover = -1;
    update();
}

QImage ChartView::image(double scale) const
{
    // Less if the image would become too large.
    scale = std::min(scale, 16000.0 / std::max(width(), height()));
    QImage image((QSizeF(size()) * scale).toSize(), QImage::Format_RGB32);
    image.fill(surface);
    QPainter p(&image);
    p.scale(scale, scale);
    draw(p, size(), nullptr);
    return image;
}

void ChartView::save(const QString &path) const
{
    const QString problem = u"Cannot write %1"_s.arg(path);
    if (path.endsWith(".png"_L1, Qt::CaseInsensitive)) {
        if (!image(3).save(path))
            throw Error(problem);
        return;
    }
    QPdfWriter pdf(path);
    const double points = std::min(0.75, 14000.0 / std::max(width(), height()));
    pdf.setPageSize(QPageSize(QSizeF(size()) * points, QPageSize::Point, {}, QPageSize::ExactMatch));
    pdf.setPageMargins({});
    QPainter p;
    if (!p.begin(&pdf))
        throw Error(problem);
    p.scale(double(pdf.width()) / width(), double(pdf.width()) / width());
    draw(p, size(), nullptr);
    if (!p.end())
        throw Error(problem);
}

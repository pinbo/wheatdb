#include "datacharts.h"

#include "chartpanel.h"
#include "datachooser.h"
#include "widgets.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QHash>
#include <QLocale>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

static constexpr qsizetype mostBoxes = 400, mostPanels = 12, mostColumns = 15;

static bool numberIn(const QVariant &cell, double *x) // text such as "n/a" in a column made with SQL is not one
{
    if (cell.typeId() != QMetaType::Double && cell.typeId() != QMetaType::LongLong && cell.typeId() != QMetaType::Int)
        return false;
    *x = cell.toDouble();
    return std::isfinite(*x);
}

DataChartsPage::DataChartsPage(Database &db) : Page(db)
{
    m_data = new DataChooser(db, 0);
    connect(m_data, &DataChooser::dataChanged, this, [this] {
        listColumns();
        draw();
        emit dataChosen();
    });
    connect(m_data, &DataChooser::rolesChanged, this, [this] {
        draw();
        emit dataChosen();
    });
    const auto combo = [this](const QList<std::pair<QString, int>> &items) {
        auto *box = new QComboBox;
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(16);
        for (const auto &[name, value] : items)
            box->addItem(name, value);
        connect(box, &QComboBox::currentIndexChanged, this, &DataChartsPage::draw);
        return box;
    };
    m_type = combo({{u"Box plot"_s, Chart::Box}, {u"Histogram"_s, Chart::Histogram}, {u"Scatter plot"_s, Chart::Scatter},
                    {u"Ranked means"_s, Chart::Ranking}, {u"Correlations"_s, Chart::Matrix}});
    connect(m_type, &QComboBox::currentIndexChanged, this, &DataChartsPage::updateOptions);
    m_value = new ColumnBox;
    m_x = new ColumnBox;
    m_group = new ColumnBox;
    m_name = new ColumnBox;
    for (ColumnBox *box : {m_value, m_x, m_name})
        connect(box, &ColumnBox::chosen, this, &DataChartsPage::draw);
    connect(m_group, &ColumnBox::chosen, this, [this] {
        m_db.dataChoice().group = m_group->column(); // the same in the other tabs
        draw();
        emit dataChosen();
    });
    m_order = combo({{u"Name"_s, 0}, {u"High first"_s, 1}, {u"Low first"_s, 2}});
    m_labels = combo({{u"None"_s, Chart::NoLabels}, {u"All that fit"_s, Chart::AllLabels}});
    m_bins = new QSpinBox;
    m_bins->setRange(0, 100);
    m_bins->setSpecialValueText(u"Automatic"_s);
    connect(m_bins, &QSpinBox::valueChanged, this, &DataChartsPage::draw);
    m_shown = new QSpinBox;
    m_shown->setRange(0, 5000);
    m_shown->setValue(40);
    m_shown->setSpecialValueText(u"All"_s);
    connect(m_shown, &QSpinBox::valueChanged, this, &DataChartsPage::draw);
    m_points = new QCheckBox(u"Show every value"_s);
    connect(m_points, &QCheckBox::toggled, this, &DataChartsPage::draw);
    m_trend = new QCheckBox(u"Trend line"_s);
    m_trend->setChecked(true);
    connect(m_trend, &QCheckBox::toggled, this, &DataChartsPage::draw);

    auto *options = new QWidget;
    m_form = new QFormLayout(options);
    m_form->setContentsMargins(0, 0, 0, 0);
    m_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_form->addRow(u"Chart:"_s, m_type);
    m_form->addRow(u"Column:"_s, m_value);
    m_form->addRow(u"Across (X):"_s, m_x);
    m_form->addRow(u"Group by:"_s, m_group);
    m_form->addRow(u"Order by:"_s, m_order);
    m_form->addRow(u"Bars:"_s, m_bins);
    m_form->addRow(u"Groups shown:"_s, m_shown);
    m_form->addRow(u"Names from:"_s, m_name);
    m_form->addRow(u"Show names:"_s, m_labels);
    m_form->addRow(m_points);
    m_form->addRow(m_trend);

    auto *left = new QWidget;
    auto *leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->addWidget(m_data, 1);
    leftLayout->addWidget(options);
    leftLayout->addStretch();
    m_panel = new ChartPanel(db);
    auto *splitter = new QSplitter;
    splitter->addWidget(left);
    splitter->addWidget(m_panel);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({290, 1000});
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(splitter, 1);
    updateOptions();
}

Chart::Type DataChartsPage::type() const
{
    return Chart::Type(m_type->currentData().toInt());
}

void DataChartsPage::updateOptions()
{
    const Chart::Type t = type();
    m_form->setRowVisible(m_value, t != Chart::Matrix);
    m_form->setRowVisible(m_x, t == Chart::Scatter);
    m_form->setRowVisible(m_group, t != Chart::Matrix);
    m_form->setRowVisible(m_order, t == Chart::Box || t == Chart::Ranking);
    m_form->setRowVisible(m_bins, t == Chart::Histogram);
    m_form->setRowVisible(m_shown, t == Chart::Ranking);
    m_form->setRowVisible(m_name, t == Chart::Scatter || t == Chart::Box);
    m_form->setRowVisible(m_labels, t == Chart::Scatter);
    m_form->setRowVisible(m_points, t == Chart::Box);
    m_form->setRowVisible(m_trend, t == Chart::Scatter);
    m_data->showParts(t == Chart::Matrix ? DataChooser::Values : 0);
    if (t == Chart::Ranking && m_order->currentIndex() == 0) {
        const QSignalBlocker blocker(m_order);
        m_order->setCurrentIndex(1);
    }
    draw();
}

void DataChartsPage::refresh()
{
    m_data->refresh();
    listColumns();
    draw();
}

void DataChartsPage::listColumns()
{
    m_loaded = false;
    m_rows = {};
    const QStringList numbers = m_data->numberColumns(), all = m_data->columnNames();
    const DataChoice &choice = m_data->choice();
    const QString value = numbers.contains(m_value->column()) ? m_value->column() : choice.values.value(0);
    m_value->setColumns(numbers, value);
    m_x->setColumns(numbers, numbers.contains(m_x->column()) ? m_x->column() : numbers.value(m_value->column() == numbers.value(0) ? 1 : 0));
    m_group->setColumns(all, choice.group, u"Nothing (all together)"_s);
    QString name = m_name->column();
    if (!all.contains(name)) { // what identifies the rows
        name.clear();
        for (const DataColumn &c : m_data->columns()) {
            if (!c.isNumber() && name.isEmpty())
                name = c.name;
        }
    }
    m_name->setColumns(all, name, u"(row number)"_s);
}

const UserData &DataChartsPage::load(const QStringList &columns)
{
    if (!m_loaded || std::any_of(columns.cbegin(), columns.cend(), [this](const QString &c) { return m_rows.column(c) < 0; })) {
        m_rows = {}; // before the new ones are read
        m_rows = m_db.userData(m_data->choice(), columns);
        m_loaded = true;
    }
    return m_rows;
}

Chart DataChartsPage::makeChart(QStringList *notes)
{
    Chart chart;
    const auto empty = [&](const QString &why) {
        chart = {};
        chart.subtitle = why;
        return chart;
    };
    if (m_data->isEmpty())
        return empty(u"There are no tables yet. Make or import one in the Tables tab."_s);
    const QStringList numbers = m_data->numberColumns();
    if (numbers.isEmpty())
        return empty(u"The chosen rows have no columns with numbers. Edit Table in the Tables tab changes the type of a column."_s);
    const QString where = m_data->description();
    const QString y = m_value->column(), x = m_x->column(), by = m_group->column(), names = m_name->column();
    chart.type = type();

    if (chart.type == Chart::Matrix) {
        QStringList columns = m_data->choice().values;
        if (columns.isEmpty())
            columns = numbers;
        if (columns.size() < 2)
            return empty(u"Check at least two columns on the left."_s);
        if (columns.size() > mostColumns) {
            *notes << u"Only the first %1 of %2 columns are shown. Check the ones you want on the left. The Analysis tab lists more."_s
                          .arg(mostColumns).arg(columns.size());
            columns.resize(mostColumns);
        }
        const UserData &data = load(columns);
        chart.title = u"Correlations"_s;
        chart.subtitle = where + u". Pearson r, bold where P < 0.05"_s;
        chart.groupTitle = u"Column"_s;
        chart.names = columns;
        for (qsizetype i = 0; i < columns.size(); ++i) {
            const int second = data.column(columns[i]);
            QList<Trend> row;
            for (qsizetype j = 0; j <= i; ++j) {
                const int first = data.column(columns[j]);
                QList<double> a, b;
                for (const QVariantList &cells : data.rows) {
                    double va = 0, vb = 0;
                    if (numberIn(cells[first], &va) && numberIn(cells[second], &vb)) {
                        a << va;
                        b << vb;
                    }
                }
                row << fitTrend(a, b);
            }
            chart.matrix << row;
        }
        *notes << u"Differences between groups, such as trials or years, can create or hide a correlation."_s;
        return chart;
    }

    const bool scatter = chart.type == Chart::Scatter, ranking = chart.type == Chart::Ranking;
    if (scatter && x == y)
        return empty(u"Choose two different columns."_s);
    if (ranking && by.isEmpty())
        return empty(u"Choose in Group by what to calculate means of, such as the variety."_s);
    QStringList needed{y};
    for (const QString &c : {scatter ? x : QString(), by, ranking ? QString() : names}) {
        if (!c.isEmpty())
            needed << c;
    }
    const UserData data = load(needed);
    const int yColumn = data.column(y), xColumn = scatter ? data.column(x) : -1, groupColumn = by.isEmpty() ? -1 : data.column(by),
              nameColumn = names.isEmpty() || ranking ? -1 : data.column(names);
    chart.groupTitle = by;
    QHash<QString, Chart::Group> groups;
    QList<double> xs, ys;
    const auto nameOf = [nameColumn](const UserData &d, qsizetype r) {
        return nameColumn < 0 ? u"Row %1"_s.arg(r + 1) : cellText(d.rows[r][nameColumn]);
    };
    for (qsizetype r = 0; r < data.rows.size(); ++r) {
        double a = 0, b = 0;
        if (!numberIn(data.rows[r][yColumn], &b) || (scatter && !numberIn(data.rows[r][xColumn], &a)))
            continue;
        QString group = groupColumn < 0 ? QString() : cellText(data.rows[r][groupColumn]);
        if (groupColumn >= 0 && group.isEmpty())
            group = u"(blank)"_s;
        Chart::Mark mark;
        mark.x = scatter ? a : b;
        mark.y = b;
        mark.record = r;
        if (scatter)
            mark.name = nameOf(data, r);
        Chart::Group &g = groups[group];
        g.name = group;
        g.marks << mark;
        xs << mark.x;
        ys << b;
    }
    if (ys.isEmpty())
        return empty(scatter ? u"No row has numbers in both columns."_s : u"There are no numbers in this column."_s);
    QStringList order = groups.keys();
    sortNaturally(order);
    for (const QString &name : std::as_const(order))
        chart.groups << groups[name];
    chart.describe = [data, nameOf, groupColumn, by, x, y, scatter](const Chart::Mark &m) {
        QString s = nameOf(data, m.record);
        if (groupColumn >= 0)
            s += u'\n' + by + u": "_s + cellText(data.rows[m.record][groupColumn]);
        s += u'\n' + y + u": "_s + chartNumber(m.y);
        if (scatter)
            s += u'\n' + x + u": "_s + chartNumber(m.x);
        return s;
    };
    const QString grouping = by.isEmpty() ? QString() : u" by "_s + by;
    const QString amount = QLocale(QLocale::English).toString(ys.size()) + u" values"_s;

    if (chart.type == Chart::Box) {
        chart.title = y + grouping;
        chart.subtitle = where + u" ("_s + amount + u"). Box: middle half, line: median, whiskers: up to 1.5 box heights, circles: beyond"_s;
        chart.yTitle = y;
        chart.showPoints = m_points->isChecked();
        orderByMedian(chart.groups, m_order->currentIndex());
        if (chart.groups.size() > mostBoxes) {
            *notes << u"Only the first %1 of %2 groups are drawn. Choose fewer rows to see the others."_s.arg(mostBoxes).arg(chart.groups.size());
            chart.groups.resize(mostBoxes);
        }
        if (!chart.showPoints && std::any_of(chart.groups.cbegin(), chart.groups.cend(), [](const auto &g) { return g.marks.size() < 5; }))
            *notes << u"Some boxes stand for fewer than 5 values, too few to show a distribution. Turn on Show every value."_s;
    } else if (chart.type == Chart::Histogram) {
        chart.title = u"Distribution of "_s + y + grouping;
        chart.subtitle = where + u" ("_s + amount + u')';
        chart.xTitle = y;
        chart.yTitle = u"Number of rows"_s;
        chart.bins = makeBins(ys, m_bins->value());
        if (chart.groups.size() > mostPanels) {
            *notes << u"Only the first %1 of %2 groups are drawn."_s.arg(mostPanels).arg(chart.groups.size());
            chart.groups.resize(mostPanels);
        }
    } else if (scatter) {
        chart.title = y + u" and "_s + x;
        chart.xTitle = x;
        chart.yTitle = y;
        chart.trend = fitTrend(xs, ys);
        chart.subtitle = where + u" ("_s + amount + u')';
        if (!std::isnan(chart.trend.r))
            chart.subtitle += u".  r = %1, %2.  Slope %3 per unit"_s
                                  .arg(QString::number(chart.trend.r, 'f', 2), pText(chart.trend.p), chartNumber(chart.trend.slope));
        chart.showTrend = m_trend->isChecked();
        chart.labels = Chart::Labels(m_labels->currentData().toInt());
        if (keepThreeGroups(chart.groups))
            *notes << u"The three largest groups are colored. Point at a dot to see its row."_s;
        chart.dataHeaders = QStringList{names.isEmpty() ? u"Row"_s : names} + (by.isEmpty() || by == names ? QStringList() : QStringList{by})
            + QStringList{x, y};
        const bool withGroup = !by.isEmpty() && by != names;
        chart.dataRows = [data, nameOf, xColumn, yColumn, groupColumn, withGroup](const RowSink &sink) {
            for (qsizetype r = 0; r < data.rows.size(); ++r) {
                double a = 0, b = 0;
                if (!numberIn(data.rows[r][xColumn], &a) || !numberIn(data.rows[r][yColumn], &b))
                    continue;
                QVariantList row{r + 1, nameOf(data, r)};
                if (withGroup)
                    row << data.rows[r][groupColumn];
                sink(row << a << b);
            }
        };
    } else { // ranked means
        QList<Chart::Mark> marks;
        double sum = 0;
        for (const Chart::Group &g : std::as_const(chart.groups)) {
            Chart::Mark mark;
            for (const Chart::Mark &m : g.marks)
                mark.x += m.y / double(g.marks.size());
            mark.name = g.name;
            mark.details = g.name + u'\n' + y + u": "_s + chartNumber(mark.x) + u"\nMean of %1 values"_s.arg(g.marks.size());
            sum += mark.x;
            marks << mark;
        }
        const int by = m_order->currentIndex();
        const qsizetype count = marks.size();
        if (by > 0)
            std::stable_sort(marks.begin(), marks.end(), [by](const auto &a, const auto &b) { return by == 2 ? a.x < b.x : a.x > b.x; });
        if (m_shown->value() > 0 && marks.size() > m_shown->value())
            marks.resize(m_shown->value());
        chart.mean = sum / double(count);
        chart.title = u"Means of "_s + y + grouping;
        chart.subtitle = where + u", %1 of %2 groups shown. Dashed line: mean of all groups"_s.arg(marks.size()).arg(count);
        chart.xTitle = y;
        chart.groups = {Chart::Group{{}, marks, false}};
        *notes << u"Plain means of the rows. The Analysis tab adjusts them for blocks and tests their differences."_s;
    }
    return chart;
}

void DataChartsPage::draw()
{
    QStringList notes;
    Chart chart;
    if (attempt(this, u"Chart Error"_s, [&] { chart = makeChart(&notes); }))
        m_panel->setChart(chart, notes);
}

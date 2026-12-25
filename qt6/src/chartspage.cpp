#include "chartspage.h"

#include "widgets.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace {

constexpr qsizetype mostBoxes = 400, mostPanels = 12, mostTraits = 15;

QString traitName(const Trait &t)
{
    return t.unit.isEmpty() ? t.name : u"%1 (%2)"_s.arg(t.name, t.unit);
}

QString number(double v)
{
    return QString::number(v, 'g', std::abs(v) >= 1000 ? 6 : 4);
}

QString pText(double p)
{
    return p < 0.0001 ? u"P < 0.0001"_s : u"P = "_s + QString::number(p, 'f', 4);
}

QString recordText(const ChartRecord &r)
{
    QString s = r.line + (r.check ? u" (check)"_s : QString());
    if (!r.plot.isEmpty())
        s += u"\nPlot %1, trial %2, rep %3"_s.arg(r.plot, r.trial, r.rep);
    return s;
}

} // namespace

ChartsPage::ChartsPage(Database &db) : Page(db)
{
    m_trials = new QListWidget;
    m_trials->setSelectionMode(QAbstractItemView::ExtendedSelection);
    connect(m_trials, &QListWidget::itemSelectionChanged, this, &ChartsPage::loadTrials);

    const auto combo = [this](const QList<std::pair<QString, int>> &items) {
        auto *box = new QComboBox;
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(16);
        for (const auto &[name, value] : items)
            box->addItem(name, value);
        connect(box, &QComboBox::currentIndexChanged, this, &ChartsPage::draw);
        return box;
    };
    m_type = combo({{u"Box plot"_s, Chart::Box}, {u"Histogram"_s, Chart::Histogram}, {u"Scatter plot"_s, Chart::Scatter},
                    {u"Ranked line means"_s, Chart::Ranking}, {u"Trait correlations"_s, Chart::Matrix}});
    connect(m_type, &QComboBox::currentIndexChanged, this, &ChartsPage::updateOptions);
    m_trait = combo({});
    m_xTrait = combo({});
    m_values = combo({{u"Plots"_s, 0}, {u"Line means (adjusted)"_s, 1}});
    m_values->setToolTip(u"Line means are adjusted for blocks and trials, as in Analysis & Selection."_s);
    connect(m_values, &QComboBox::currentIndexChanged, this, &ChartsPage::updateOptions);
    m_group = combo({});
    m_order = combo({{u"Name"_s, 0}, {u"Median, high first"_s, 1}, {u"Median, low first"_s, 2}});
    m_labels = combo({{u"None"_s, Chart::NoLabels}, {u"Checks"_s, Chart::CheckLabels}, {u"All that fit"_s, Chart::AllLabels}});
    m_bins = new QSpinBox;
    m_bins->setRange(0, 100);
    m_bins->setSpecialValueText(u"Automatic"_s);
    connect(m_bins, &QSpinBox::valueChanged, this, &ChartsPage::draw);
    m_shown = new QSpinBox;
    m_shown->setRange(0, 5000);
    m_shown->setValue(40);
    m_shown->setSpecialValueText(u"All"_s);
    m_shown->setToolTip(u"Checks are always shown."_s);
    connect(m_shown, &QSpinBox::valueChanged, this, &ChartsPage::draw);
    m_points = new QCheckBox(u"Show every value"_s);
    connect(m_points, &QCheckBox::toggled, this, &ChartsPage::draw);
    m_trend = new QCheckBox(u"Trend line"_s);
    m_trend->setChecked(true);
    connect(m_trend, &QCheckBox::toggled, this, &ChartsPage::draw);

    auto *options = new QWidget;
    m_form = new QFormLayout(options);
    m_form->setContentsMargins(0, 0, 0, 0);
    m_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_form->addRow(u"Chart:"_s, m_type);
    m_form->addRow(u"Trait:"_s, m_trait);
    m_form->addRow(u"Across (X):"_s, m_xTrait);
    m_form->addRow(u"Values:"_s, m_values);
    m_form->addRow(u"Group by:"_s, m_group);
    m_form->addRow(u"Order by:"_s, m_order);
    m_form->addRow(u"Bars:"_s, m_bins);
    m_form->addRow(u"Lines shown:"_s, m_shown);
    m_form->addRow(u"Names:"_s, m_labels);
    m_form->addRow(m_points);
    m_form->addRow(m_trend);

    auto *left = new QWidget;
    auto *leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    auto *hint = new QLabel(u"Trials (Cmd/Ctrl-click for several):"_s);
    hint->setWordWrap(true);
    leftLayout->addWidget(hint);
    leftLayout->addWidget(m_trials, 1);
    auto *all = new QHBoxLayout;
    addButton(all, u"Select All"_s, [this] { m_trials->selectAll(); });
    all->addStretch();
    leftLayout->addLayout(all);
    leftLayout->addWidget(options);

    m_view = new ChartView;
    m_scroll = new QScrollArea;
    m_scroll->setWidget(m_view);
    m_scroll->setWidgetResizable(true);
    m_table = new DataTable(u"chart_data"_s);
    m_stack = new QStackedWidget;
    m_stack->addWidget(m_scroll);
    m_stack->addWidget(m_table);
    auto *splitter = new QSplitter;
    splitter->addWidget(left);
    splitter->addWidget(m_stack);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({290, 1000});

    m_notes = new QLabel;
    m_notes->setWordWrap(true);
    auto *actions = new QHBoxLayout;
    auto *data = new QCheckBox(u"Show the data as a table"_s);
    QLabel *count = countLabel(m_table);
    count->hide();
    connect(data, &QCheckBox::toggled, this, [this, count](bool on) {
        count->setVisible(on);
        if (on)
            showData();
        m_stack->setCurrentIndex(on ? 1 : 0);
    });
    actions->addWidget(data);
    actions->addWidget(count);
    actions->addStretch();
    addButton(actions, u"Copy Picture"_s, [this] {
        if (!m_view->isEmpty())
            QApplication::clipboard()->setImage(m_view->image(2));
    });
    addButton(actions, u"Save Picture..."_s, [this] { exportPicture(); });
    addButton(actions, u"Export Data..."_s, [this] {
        showData();
        m_table->exportCsv(u"chart_data.csv"_s);
    });
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(splitter, 1);
    layout->addWidget(m_notes);
    layout->addLayout(actions);
    updateOptions();
}

Chart::Type ChartsPage::type() const
{
    return Chart::Type(m_type->currentData().toInt());
}

// Box plots show the spread of plots, a ranking is always of means.
bool ChartsPage::useMeans() const
{
    return type() == Chart::Ranking || (type() != Chart::Box && m_values->currentData().toInt() == 1);
}

Trait ChartsPage::trait(const QComboBox *box) const
{
    for (const Trait &t : m_traits) {
        if (t.id == box->currentData().toLongLong())
            return t;
    }
    return {};
}

void ChartsPage::updateOptions()
{
    const Chart::Type t = type();
    m_form->setRowVisible(m_trait, t != Chart::Matrix);
    m_form->setRowVisible(m_xTrait, t == Chart::Scatter);
    m_form->setRowVisible(m_values, t != Chart::Box && t != Chart::Ranking);
    m_form->setRowVisible(m_group, t == Chart::Box || t == Chart::Histogram || t == Chart::Scatter);
    m_form->setRowVisible(m_order, t == Chart::Box || t == Chart::Ranking);
    m_form->setRowVisible(m_bins, t == Chart::Histogram);
    m_form->setRowVisible(m_shown, t == Chart::Ranking);
    m_form->setRowVisible(m_labels, t == Chart::Scatter);
    m_form->setRowVisible(m_points, t == Chart::Box);
    m_form->setRowVisible(m_trend, t == Chart::Scatter);
    {
        const QSignalBlocker groupBlocker(m_group), orderBlocker(m_order);
        const bool sorted = t == Chart::Ranking;
        m_order->setItemText(0, sorted ? u"Line name"_s : u"Name"_s);
        m_order->setItemText(1, sorted ? u"Mean, high first"_s : u"Median, high first"_s);
        m_order->setItemText(2, sorted ? u"Mean, low first"_s : u"Median, low first"_s);
        if (sorted && m_order->currentIndex() == 0)
            m_order->setCurrentIndex(1);

        const QVariant current = m_group->currentData();
        m_group->clear();
        QList<std::pair<QString, GroupBy>> groups{{t == Chart::Scatter ? u"Nothing (one color)"_s : u"Nothing (all together)"_s, GroupBy::None}};
        if (!useMeans())
            groups << std::pair(u"Trial"_s, GroupBy::Trial) << std::pair(u"Location"_s, GroupBy::Location)
                   << std::pair(u"Year"_s, GroupBy::Year) << std::pair(u"Rep"_s, GroupBy::Rep)
                   << std::pair(u"Block"_s, GroupBy::Block);
        if (t == Chart::Box)
            groups << std::pair(u"Line"_s, GroupBy::Line);
        groups << std::pair(u"Checks and entries"_s, GroupBy::Check) << std::pair(u"Species"_s, GroupBy::Species)
               << std::pair(u"Stage"_s, GroupBy::Stage);
        for (const auto &[name, by] : groups)
            m_group->addItem(name, int(by));
        const int start = t == Chart::Box ? m_group->findData(int(GroupBy::Trial)) : 0;
        const int before = current.isValid() ? m_group->findData(current) : -1;
        m_group->setCurrentIndex(before >= 0 ? before : start);
    }
    draw();
}

void ChartsPage::refresh()
{
    QList<qint64> selected;
    for (const QListWidgetItem *item : m_trials->selectedItems())
        selected << item->data(Qt::UserRole).toLongLong();
    attempt(this, u"Database Error"_s, [&] {
        const QSignalBlocker blocker(m_trials);
        m_trials->clear();
        for (const QVariantList &t : m_db.trials()) {
            auto *item = new QListWidgetItem(t[1].toString(), m_trials);
            item->setData(Qt::UserRole, t[0]);
            item->setToolTip(u"%1, %2"_s.arg(t[3].toString(), t[2].toString()));
            item->setSelected(selected.contains(t[0].toLongLong()));
        }
        if (m_trials->selectedItems().isEmpty() && m_trials->count() > 0)
            m_trials->item(0)->setSelected(true);
    });
    loadTrials();
}

QList<qint64> ChartsPage::selectedTrials() const
{
    QList<qint64> ids;
    for (const QListWidgetItem *item : m_trials->selectedItems())
        ids << item->data(Qt::UserRole).toLongLong();
    return ids;
}

void ChartsPage::loadValues(const QList<qint64> &traitIds, bool means)
{
    QList<qint64> &loaded = means ? m_meanTraits : m_plotTraits;
    if (std::all_of(traitIds.cbegin(), traitIds.cend(), [&](qint64 id) { return loaded.contains(id); }))
        return;
    loaded.clear();
    if (!means) {
        m_plots.clear(); // before the new ones are read
        m_plots = m_db.chartRecords(selectedTrials(), traitIds, &m_outliers);
    } else {
        m_means.clear();
        m_analysis = m_db.analyse(selectedTrials(), traitIds);
        for (const AnalysisEntry &e : std::as_const(m_analysis.entries)) {
            ChartRecord r;
            r.germplasmId = e.germplasmId;
            r.line = e.designation;
            r.stage = e.stage;
            r.species = e.species;
            r.check = e.check;
            for (qsizetype t = 0; t < m_analysis.traits.size(); ++t) {
                if (!std::isnan(e.means[t]))
                    r.values.insert(m_analysis.traits[t].id, e.means[t]);
            }
            m_means << r;
        }
    }
    loaded = traitIds;
}

void ChartsPage::loadTrials()
{
    m_plots.clear();
    m_plotTraits.clear();
    m_means.clear();
    m_meanTraits.clear();
    m_traits.clear();
    m_analysis = {};
    m_outliers = 0;
    attempt(this, u"Database Error"_s, [this] { m_traits = m_db.measuredTraits(selectedTrials()); });
    const QSignalBlocker traitBlocker(m_trait), xBlocker(m_xTrait);
    for (QComboBox *box : {m_trait, m_xTrait}) {
        const QVariant current = box->currentData();
        box->clear();
        for (const Trait &t : std::as_const(m_traits))
            box->addItem(traitName(t), t.id);
        int place = current.isValid() ? box->findData(current) : -1;
        if (place < 0) { // yield if there is one, against another trait
            for (int i = 0; i < m_traits.size() && place < 0; ++i) {
                if (m_traits[i].name.contains("yield"_L1, Qt::CaseInsensitive) == (box == m_trait))
                    place = i;
            }
        }
        box->setCurrentIndex(std::max(0, place));
    }
    draw();
}

Chart ChartsPage::makeChart(QStringList *notes)
{
    Chart chart;
    const auto empty = [&](const QString &why) {
        chart = {};
        chart.subtitle = why;
        return chart;
    };
    if (m_trials->count() == 0)
        return empty(u"There are no trials yet. Create or import one in Trials & Plots."_s);
    if (m_trials->selectedItems().isEmpty())
        return empty(u"Select one or more trials on the left."_s);
    if (m_traits.isEmpty())
        return empty(u"The selected trials have no numeric trait values yet. Import phenotypes in Trials & Plots."_s);

    const bool means = useMeans();
    const Trait y = trait(m_trait), x = trait(m_xTrait);
    QList<qint64> needed{y.id};
    if (type() == Chart::Scatter) {
        needed << x.id;
    } else if (type() == Chart::Matrix) {
        needed.clear();
        for (const Trait &t : m_traits.first(std::min(m_traits.size(), mostTraits)))
            needed << t.id;
    }
    loadValues(needed, means);
    const QList<ChartRecord> records = means ? m_means : m_plots;
    const int outliers = means ? m_analysis.outliers : m_outliers;
    const auto by = GroupBy(m_group->currentData().toInt());
    const QList<QListWidgetItem *> selected = m_trials->selectedItems();
    const QString where = selected.size() == 1 ? selected[0]->text() : u"%1 trials"_s.arg(selected.size());
    const QString unit = means ? u"line means"_s : u"plots"_s;
    chart.type = type();
    if (outliers > 0)
        *notes << u"%1 value(s) marked as outliers are left out."_s.arg(outliers);
    if (means)
        *notes << m_analysis.notes;

    // Marks of one trait (or two), by group.
    QHash<QString, Chart::Group> groups;
    QList<double> xs, ys;
    const auto collect = [&](bool twoTraits) {
        for (const ChartRecord &r : records) {
            const double *yValue = r.values.find(y.id), *xValue = r.values.find(x.id);
            if (!yValue || (twoTraits && !xValue))
                continue;
            Chart::Mark mark;
            mark.y = *yValue;
            mark.x = twoTraits ? *xValue : *yValue;
            mark.name = r.line;
            mark.check = r.check;
            mark.record = &r - records.constData();
            const QString name = groupName(r, by);
            Chart::Group &g = groups[name];
            g.name = name;
            g.check = by == GroupBy::Check ? r.check : by == GroupBy::Line && r.check;
            g.marks << mark;
            xs << mark.x;
            ys << mark.y;
        }
    };
    chart.describe = [records, x, y, scatter = chart.type == Chart::Scatter](const Chart::Mark &m) {
        QString s = recordText(records[m.record]) + u"\n%1: %2"_s.arg(y.name, number(m.y));
        if (scatter)
            s += u"\n%1: %2"_s.arg(x.name, number(m.x));
        return s;
    };
    const auto byName = [&] {
        QStringList names = groups.keys();
        sortNaturally(names);
        if (by == GroupBy::Check) // entries first, so that they have the same color in every chart
            std::reverse(names.begin(), names.end());
        QList<Chart::Group> list;
        for (const QString &name : std::as_const(names))
            list << groups[name];
        return list;
    };
    const QString grouping = by == GroupBy::None ? QString() : u" by "_s + m_group->currentText().toLower();

    if (chart.type == Chart::Box) {
        collect(false);
        chart.title = y.name + grouping;
        chart.subtitle = u"%1, %2 plots. Box: middle half, line: median, whiskers: up to 1.5 box heights, circles: beyond"_s
                             .arg(where).arg(ys.size());
        chart.yTitle = traitName(y);
        chart.showPoints = m_points->isChecked();
        chart.groups = byName();
        if (const int order = m_order->currentIndex(); order > 0) {
            QHash<QString, double> medians;
            for (const auto &g : std::as_const(chart.groups)) {
                QList<double> values;
                for (const auto &m : g.marks)
                    values << m.y;
                medians.insert(g.name, boxStats(values).median);
            }
            std::stable_sort(chart.groups.begin(), chart.groups.end(), [&](const auto &a, const auto &b) {
                return order == 1 ? medians[a.name] > medians[b.name] : medians[a.name] < medians[b.name];
            });
        }
        if (chart.groups.size() > mostBoxes) {
            *notes << u"Only the first %1 of %2 groups are drawn. Select fewer trials to see the others."_s
                          .arg(mostBoxes).arg(chart.groups.size());
            chart.groups.resize(mostBoxes);
        }
        if (!chart.showPoints
            && std::any_of(chart.groups.cbegin(), chart.groups.cend(), [](const auto &g) { return g.marks.size() < 5; }))
            *notes << u"Some boxes stand for fewer than 5 plots, too few to show a distribution. Turn on Show every value."_s;
        if (by == GroupBy::Line && selected.size() > 1)
            *notes << u"Plots of different trials are compared as measured. Ranked line means adjusts for trials."_s;
    } else if (chart.type == Chart::Histogram) {
        collect(false);
        chart.title = u"Distribution of "_s + y.name + grouping;
        chart.subtitle = u"%1, %2 %3"_s.arg(where).arg(ys.size()).arg(unit);
        chart.xTitle = traitName(y);
        chart.yTitle = means ? u"Number of lines"_s : u"Number of plots"_s;
        chart.bins = makeBins(ys, m_bins->value());
        chart.groups = byName();
        if (chart.groups.size() > mostPanels) {
            *notes << u"Only the first %1 of %2 groups are drawn."_s.arg(mostPanels).arg(chart.groups.size());
            chart.groups.resize(mostPanels);
        }
    } else if (chart.type == Chart::Scatter) {
        if (x.id == y.id)
            return empty(u"Choose two different traits."_s);
        collect(true);
        chart.title = u"%1 and %2"_s.arg(y.name, x.name);
        chart.xTitle = traitName(x);
        chart.yTitle = traitName(y);
        chart.trend = fitTrend(xs, ys);
        chart.subtitle = u"%1, %2 %3"_s.arg(where).arg(xs.size()).arg(unit);
        if (!std::isnan(chart.trend.r))
            chart.subtitle += u".  r = %1, %2.  Slope %3 per unit"_s
                                  .arg(QString::number(chart.trend.r, 'f', 2), pText(chart.trend.p), number(chart.trend.slope));
        chart.showTrend = m_trend->isChecked();
        chart.labels = Chart::Labels(m_labels->currentData().toInt());
        chart.groups = byName();
        // Three colors can be told apart safely. The largest groups get them.
        if (chart.groups.size() > 3) {
            QList<Chart::Group> bySize = chart.groups;
            std::stable_sort(bySize.begin(), bySize.end(),
                             [](const auto &a, const auto &b) { return a.marks.size() > b.marks.size(); });
            QSet<QString> large{bySize[0].name, bySize[1].name, bySize[2].name};
            QList<Chart::Group> kept;
            Chart::Group other{u"%1 other groups"_s.arg(chart.groups.size() - 3), {}, false};
            for (const auto &g : std::as_const(chart.groups)) {
                if (large.contains(g.name))
                    kept << g;
                else
                    other.marks << g.marks;
            }
            chart.groups = kept << other;
            *notes << u"The three largest groups are colored. Point at a dot to see its plot."_s;
        }
        if (!means && selected.size() > 1)
            *notes << u"Differences between trials can create or hide a correlation. Compare with one trial, or with line means."_s;
        if (!means)
            *notes << u"Plots of the same line are not independent, so P is only a guide."_s;
    } else if (chart.type == Chart::Ranking) {
        for (const ChartRecord &r : records) {
            if (const double *value = r.values.find(y.id)) {
                xs << *value;
                Chart::Mark mark;
                mark.x = *value;
                mark.name = r.line;
                mark.check = r.check;
                groups[{}].marks << mark;
            }
        }
        if (xs.isEmpty())
            return empty(u"There are no line means for this trait."_s);
        QList<Chart::Mark> &marks = groups[{}].marks;
        const int order = m_order->currentIndex();
        std::stable_sort(marks.begin(), marks.end(), [&](const auto &a, const auto &b) {
            return order == 2 ? a.x < b.x : a.x > b.x;
        });
        const int limit = m_shown->value() ? m_shown->value() : int(marks.size());
        Chart::Group shown;
        double sum = 0;
        for (qsizetype i = 0; i < marks.size(); ++i) {
            sum += marks[i].x;
            marks[i].details = u"%1%2\n%3: %4\nRank %5 of %6"_s.arg(marks[i].name, marks[i].check ? u" (check)"_s : QString(), y.name,
                                                                  number(marks[i].x)).arg(i + 1).arg(marks.size());
            if (i < limit || marks[i].check)
                shown.marks << marks[i];
        }
        chart.mean = sum / double(marks.size());
        if (order == 0) {
            std::stable_sort(shown.marks.begin(), shown.marks.end(),
                             [](const auto &a, const auto &b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
        }
        chart.title = y.name + u": ranked line means"_s;
        chart.subtitle = u"%1, %2 of %3 lines shown, means adjusted for blocks%4"_s.arg(where).arg(shown.marks.size())
                             .arg(marks.size()).arg(selected.size() > 1 ? u" and trials"_s : QString());
        for (qsizetype t = 0; t < m_analysis.traits.size(); ++t) {
            if (m_analysis.traits[t].id == y.id && !std::isnan(m_analysis.fits[t].lsd))
                chart.subtitle += u".  LSD 0.05 = "_s + number(m_analysis.fits[t].lsd);
        }
        chart.xTitle = traitName(y);
        chart.groups = {shown};
    } else {
        QList<Trait> traits = m_traits;
        if (traits.size() < 2)
            return empty(u"The selected trials need at least two numeric traits."_s);
        if (traits.size() > mostTraits) {
            *notes << u"Only the first %1 of %2 traits are shown."_s.arg(mostTraits).arg(traits.size());
            traits.resize(mostTraits);
        }
        chart.title = u"Correlations between traits"_s;
        chart.subtitle = u"%1, %2. Pearson r, bold where P < 0.05"_s.arg(where, unit);
        for (qsizetype i = 0; i < traits.size(); ++i) {
            chart.names << traits[i].name;
            QList<Trend> row;
            for (qsizetype j = 0; j <= i; ++j) {
                QList<double> a, b;
                for (const ChartRecord &r : records) {
                    const double *va = r.values.find(traits[j].id), *vb = r.values.find(traits[i].id);
                    if (va && vb) {
                        a << *va;
                        b << *vb;
                    }
                }
                row << fitTrend(a, b);
            }
            chart.matrix << row;
        }
        if (!means && selected.size() > 1)
            *notes << u"Differences between trials can create or hide a correlation. Compare with one trial, or with line means."_s;
    }
    if (chart.type != Chart::Matrix && chart.groups.isEmpty())
        return empty(chart.type == Chart::Scatter ? u"No plot or line has values for both traits."_s
                                                  : u"There are no values for this trait."_s);
    return chart;
}

void ChartsPage::draw()
{
    QStringList notes;
    Chart chart;
    if (!attempt(this, u"Chart Error"_s, [&] { chart = makeChart(&notes); }))
        return;
    m_chart = chart;
    m_view->setChart(chart);
    m_tableFilled = false;
    if (m_stack->currentIndex() == 1)
        showData();
    m_notes->setText(notes.join(u'\n'));
}

void ChartsPage::showData()
{
    if (m_tableFilled)
        return;
    m_tableFilled = true;
    const Chart &chart = m_chart;
    QStringList headers;
    Rows rows;
    qint64 id = 0;
    if (chart.type == Chart::Box) {
        headers = {m_group->currentData().toInt() ? m_group->currentText() : u"Group"_s, u"Values"_s, u"Mean"_s, u"Lower Whisker"_s,
                   u"Quartile 1"_s, u"Median"_s, u"Quartile 3"_s, u"Upper Whisker"_s, u"Beyond Whiskers"_s};
        for (const auto &g : chart.groups) {
            QList<double> values;
            for (const auto &m : g.marks)
                values << m.y;
            const BoxStats s = boxStats(values);
            rows << QVariantList{++id, g.name.isEmpty() ? u"All"_s : g.name, s.count, number(s.mean), number(s.low),
                                 number(s.q1), number(s.median), number(s.q3), number(s.high), s.outside.size()};
        }
    } else if (chart.type == Chart::Histogram) {
        headers = {u"From"_s, u"To"_s};
        QList<QList<int>> counts;
        for (const auto &g : chart.groups) {
            headers << (g.name.isEmpty() ? chart.yTitle : g.name);
            QList<int> n(chart.bins.count, 0);
            for (const auto &m : g.marks)
                ++n[chart.bins.of(m.x)];
            counts << n;
        }
        for (int b = 0; b < chart.bins.count; ++b) {
            const double from = chart.bins.start + b * chart.bins.width;
            QVariantList row{++id, number(from), number(from + chart.bins.width)};
            for (const auto &n : std::as_const(counts))
                row << n[b];
            rows << row;
        }
    } else if (chart.type == Chart::Scatter) {
        const Trait x = trait(m_xTrait), y = trait(m_trait);
        headers = {u"Trial"_s, u"Plot"_s, u"Line"_s, u"Check"_s, chart.xTitle, chart.yTitle};
        const QList<ChartRecord> records = useMeans() ? m_means : m_plots;
        m_table->setSource(headers, [records, x, y](const RowSink &sink) {
            qint64 number = 0;
            for (const ChartRecord &r : records) {
                const double *a = r.values.find(x.id), *b = r.values.find(y.id);
                if (a && b)
                    sink({++number, r.trial, r.plot, r.line, r.check ? u"check"_s : QString(), *a, *b});
            }
        });
        return;
    } else if (chart.type == Chart::Ranking) {
        headers = {u"Line"_s, u"Check"_s, chart.xTitle};
        for (const auto &m : chart.groups[0].marks)
            rows << QVariantList{++id, m.name, m.check ? u"check"_s : QString(), number(m.x)};
    } else if (chart.type == Chart::Matrix) {
        headers = {u"Trait 1"_s, u"Trait 2"_s, u"r"_s, u"n"_s, u"P"_s};
        for (qsizetype i = 0; i < chart.names.size(); ++i) {
            for (qsizetype j = 0; j < i; ++j) {
                const Trend &t = chart.matrix[i][j];
                const bool known = !std::isnan(t.r);
                rows << QVariantList{++id, chart.names[i], chart.names[j], known ? QVariant(QString::number(t.r, 'f', 3)) : QVariant(),
                                     t.count, known ? QVariant(QString::number(t.p, 'g', 3)) : QVariant()};
            }
        }
    }
    m_table->setRows(headers, rows);
}

void ChartsPage::exportPicture()
{
    if (m_view->isEmpty())
        return;
    QString filter;
    QString path = QFileDialog::getSaveFileName(this, u"Save Picture"_s, u"chart.png"_s,
                                                u"PNG Image (*.png);;PDF (*.pdf)"_s, &filter);
    if (path.isEmpty())
        return;
    if (!path.endsWith(".png"_L1, Qt::CaseInsensitive) && !path.endsWith(".pdf"_L1, Qt::CaseInsensitive))
        path += filter.startsWith("PDF"_L1) ? u".pdf"_s : u".png"_s;
    if (attempt(this, u"Export Error"_s, [&] { m_view->save(path); }))
        showResult(this, u"Picture Saved"_s, u"Saved to:\n"_s + path);
}

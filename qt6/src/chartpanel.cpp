#include "chartpanel.h"

#include "widgets.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <cmath>

using namespace Qt::StringLiterals;

ChartPanel::ChartPanel(Database &db) : Page(db)
{
    m_view = new ChartView;
    m_scroll = new QScrollArea;
    m_scroll->setWidget(m_view);
    m_scroll->setWidgetResizable(true);
    m_table = new DataTable(u"chart_data"_s);
    m_stack = new QStackedWidget;
    m_stack->addWidget(m_scroll);
    m_stack->addWidget(m_table);
    m_notes = new QLabel;
    m_notes->setWordWrap(true);
    m_notes->setTextFormat(Qt::PlainText);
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
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_stack, 1);
    layout->addWidget(m_notes);
    layout->addLayout(actions);
}

void ChartPanel::setChart(const Chart &chart, const QStringList &notes)
{
    m_chart = chart;
    m_view->setChart(chart);
    m_tableFilled = false;
    if (m_stack->currentIndex() == 1)
        showData();
    m_notes->setText(notes.join(u'\n'));
}

void ChartPanel::showData()
{
    if (m_tableFilled)
        return;
    m_tableFilled = true;
    const Chart &chart = m_chart;
    QStringList headers;
    Rows rows;
    qint64 id = 0;
    if (chart.type == Chart::Box) {
        headers = {chart.groupTitle.isEmpty() ? u"Group"_s : chart.groupTitle, u"Values"_s, u"Mean"_s, u"Lower Whisker"_s,
                   u"Quartile 1"_s, u"Median"_s, u"Quartile 3"_s, u"Upper Whisker"_s, u"Beyond Whiskers"_s};
        for (const auto &g : chart.groups) {
            QList<double> values;
            for (const auto &m : g.marks)
                values << m.y;
            const BoxStats s = boxStats(values);
            rows << QVariantList{++id, g.name.isEmpty() ? u"All"_s : g.name, s.count, chartNumber(s.mean), chartNumber(s.low),
                                 chartNumber(s.q1), chartNumber(s.median), chartNumber(s.q3), chartNumber(s.high), s.outside.size()};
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
            QVariantList row{++id, chartNumber(from), chartNumber(from + chart.bins.width)};
            for (const auto &n : std::as_const(counts))
                row << n[b];
            rows << row;
        }
    } else if (chart.type == Chart::Scatter) {
        m_table->setSource(chart.dataHeaders, chart.dataRows);
        return;
    } else if (chart.type == Chart::Ranking) {
        headers = {chart.groupTitle, u"Check"_s, chart.xTitle};
        for (const auto &m : chart.groups[0].marks)
            rows << QVariantList{++id, m.name, m.check ? u"check"_s : QString(), chartNumber(m.x)};
    } else if (chart.type == Chart::Matrix) {
        headers = {chart.groupTitle + u" 1"_s, chart.groupTitle + u" 2"_s, u"r"_s, u"n"_s, u"P"_s};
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

void ChartPanel::exportPicture()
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

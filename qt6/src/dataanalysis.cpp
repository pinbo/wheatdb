#include "dataanalysis.h"

#include "datachooser.h"
#include "widgets.h"

#include <QComboBox>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSplitter>
#include <QTabWidget>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

DataAnalysisPage::DataAnalysisPage(Database &db) : Page(db)
{
    m_kind = new QComboBox;
    m_kind->addItems({u"Summary (mean, SD, median, ...)"_s, u"Compare groups (ANOVA, means, LSD)"_s, u"Correlations"_s});
    m_kind->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_kind->setMinimumContentsLength(16);
    connect(m_kind, &QComboBox::activated, this, &DataAnalysisPage::updateOptions);
    m_data = new DataChooser(db, DataChooser::Values | DataChooser::Groups);
    for (const auto signal : {&DataChooser::dataChanged, &DataChooser::rolesChanged}) {
        connect(m_data, signal, this, [this] {
            waitForRun();
            emit dataChosen();
        });
    }
    auto *left = new QWidget;
    auto *leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(u"Analysis:"_s, m_kind);
    leftLayout->addLayout(form);
    leftLayout->addWidget(m_data, 1);
    auto *start = new QHBoxLayout;
    addButton(start, u"Run Analysis"_s, [this] { run(); });
    leftLayout->addLayout(start);

    m_hint = new QLabel;
    m_hint->setWordWrap(true);
    m_hint->setTextFormat(Qt::PlainText);
    m_results = new QTabWidget;
    m_notes = new QLabel;
    m_notes->setWordWrap(true);
    m_notes->setTextFormat(Qt::PlainText);
    auto *actions = new QHBoxLayout;
    actions->addStretch();
    addButton(actions, u"Export CSV..."_s, [this] {
        if (auto *table = qobject_cast<DataTable *>(m_results->currentWidget()))
            table->exportCsv(m_results->tabText(m_results->currentIndex()).remove(u'&').replace(u'/', u'_') + u".csv"_s);
    });
    auto *right = new QWidget;
    auto *rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->addWidget(m_hint);
    rightLayout->addWidget(m_results, 1);
    rightLayout->addWidget(m_notes);
    rightLayout->addLayout(actions);
    auto *splitter = new QSplitter;
    splitter->addWidget(left);
    splitter->addWidget(right);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({310, 1000});
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(splitter);
    updateOptions();
}

void DataAnalysisPage::refresh()
{
    m_data->refresh();
    waitForRun();
}

void DataAnalysisPage::updateOptions()
{
    m_data->showParts(m_kind->currentIndex() == Correlations ? DataChooser::Values : DataChooser::Values | DataChooser::Groups);
    waitForRun();
}

void DataAnalysisPage::waitForRun()
{
    m_results->clear();
    m_notes->clear();
    if (m_data->isEmpty()) {
        m_hint->setText(u"There are no tables yet. Make or import one in the Tables tab."_s);
        return;
    }
    switch (m_kind->currentIndex()) {
    case Summary:
        m_hint->setText(u"Check the columns to summarize. With Compare and And, each group gets its own row. Then click Run Analysis."_s);
        break;
    case Groups:
        m_hint->setText(u"Check the columns with measurements, choose in Compare what to test, such as varieties, and choose the block if the "
                        u"experiment had one. And adds a second factor and its interaction. Then click Run Analysis."_s);
        break;
    default:
        m_hint->setText(u"Check two or more columns. Each is compared with every other. Then click Run Analysis."_s);
    }
}

void DataAnalysisPage::run()
{
    if (m_data->isEmpty())
        return;
    const DataChoice choice = m_data->choice();
    DataResult result;
    QString error;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    try {
        QStringList columns = choice.values;
        for (const QString &c : {choice.group, choice.second, choice.block}) {
            if (!c.isEmpty())
                columns << c;
        }
        const UserData data = m_db.userData(choice, columns);
        result = m_kind->currentIndex() == Summary ? summarizeData(data, choice.values, choice.group, choice.second)
            : m_kind->currentIndex() == Groups     ? compareGroups(data, choice)
                                                   : correlateData(data, choice.values);
    } catch (const Error &e) {
        error = e.message();
    }
    QGuiApplication::restoreOverrideCursor();
    if (!error.isEmpty()) {
        waitForRun();
        showResult(this, u"Analysis"_s, error);
        return;
    }
    showResults(result);
}

void DataAnalysisPage::showResults(const DataResult &result)
{
    m_results->clear();
    m_hint->setText(m_data->description());
    for (const ResultTable &t : result.tables) {
        auto *table = new DataTable(u"data_analysis"_s);
        QStringList headers; // filters need different names
        for (const QString &column : t.columns) {
            QString name = column;
            for (int i = 2; headers.contains(name); ++i)
                name = column + u" (%1)"_s.arg(i);
            headers << name;
        }
        table->setSource(headers, [rows = t.rows](const RowSink &sink) {
            qint64 number = 0;
            for (const QVariantList &row : rows)
                sink(QVariantList{++number} + row);
        });
        QString title = t.title;
        m_results->addTab(table, title.replace(u'&', u"&&"_s));
    }
    m_notes->setText(result.notes.join(u'\n'));
}

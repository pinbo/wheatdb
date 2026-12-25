#pragma once

#include "chartview.h"
#include "pages.h"

class QFormLayout;
class QListWidget;
class QScrollArea;
class QSpinBox;
class QStackedWidget;

// Box plots, histograms, scatter plots, ranked means and correlations of the selected trials.
class ChartsPage : public Page {
    Q_OBJECT
public:
    explicit ChartsPage(Database &db);
    void refresh() override;

private:
    void loadTrials(); // after a change of the selected trials
    void loadValues(const QList<qint64> &traitIds, bool means); // reads them if they are not there yet
    QList<qint64> selectedTrials() const;
    void updateOptions();
    void draw();
    Chart makeChart(QStringList *notes);
    void showData(); // fills the table with the numbers behind the chart
    void exportPicture();

    Chart::Type type() const;
    bool useMeans() const;
    Trait trait(const QComboBox *box) const;

    QListWidget *m_trials;
    QFormLayout *m_form;
    QComboBox *m_type;
    QComboBox *m_trait;
    QComboBox *m_xTrait;
    QComboBox *m_values;
    QComboBox *m_group;
    QComboBox *m_order;
    QSpinBox *m_bins;
    QSpinBox *m_shown;
    QComboBox *m_labels;
    QCheckBox *m_points;
    QCheckBox *m_trend;
    QStackedWidget *m_stack;
    ChartView *m_view;
    QScrollArea *m_scroll;
    DataTable *m_table;
    QLabel *m_notes;

    QList<Trait> m_traits; // numeric, with values in the selected trials
    // Only the traits in the chart are kept in memory.
    QList<ChartRecord> m_plots;
    QList<qint64> m_plotTraits;
    int m_outliers = 0;
    QList<ChartRecord> m_means; // adjusted line means
    QList<qint64> m_meanTraits;
    Analysis m_analysis;
    Chart m_chart;
    bool m_tableFilled = false;
};

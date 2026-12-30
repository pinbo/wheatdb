#pragma once

#include "chartview.h"
#include "pages.h"

class ChartPanel;
class ColumnBox;
class DataChooser;
class QFormLayout;
class QSpinBox;

// Charts of the tables of a generic database.
class DataChartsPage : public Page {
    Q_OBJECT
public:
    explicit DataChartsPage(Database &db);
    void refresh() override;

private:
    void listColumns();
    void updateOptions();
    void draw();
    Chart makeChart(QStringList *notes);
    const UserData &load(const QStringList &columns); // reads them if they are not there yet
    Chart::Type type() const;

    DataChooser *m_data;
    QFormLayout *m_form;
    QComboBox *m_type;
    ColumnBox *m_value, *m_x, *m_group, *m_name;
    QComboBox *m_order;
    QSpinBox *m_bins, *m_shown;
    QComboBox *m_labels;
    QCheckBox *m_points, *m_trend;
    ChartPanel *m_panel;
    UserData m_rows;
    bool m_loaded = false;
};

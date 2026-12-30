#pragma once

#include "chartview.h"
#include "pages.h"

class QScrollArea;
class QStackedWidget;

// A chart with its notes, the numbers behind it, and buttons to copy and save both.
class ChartPanel : public Page {
    Q_OBJECT
public:
    explicit ChartPanel(Database &db);
    void refresh() override {}
    void setChart(const Chart &chart, const QStringList &notes);

private:
    void showData(); // fills the table with the numbers behind the chart
    void exportPicture();

    QStackedWidget *m_stack;
    ChartView *m_view;
    QScrollArea *m_scroll;
    DataTable *m_table;
    QLabel *m_notes;
    Chart m_chart;
    bool m_tableFilled = false;
};

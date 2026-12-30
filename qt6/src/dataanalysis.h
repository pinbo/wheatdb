#pragma once

#include "pages.h"

class DataChooser;
class QTabWidget;

// Summaries, analysis of variance and correlations of the tables of a generic database.
class DataAnalysisPage : public Page {
    Q_OBJECT
public:
    explicit DataAnalysisPage(Database &db);
    void refresh() override;

private:
    enum Kind { Summary, Groups, Correlations };
    void updateOptions();
    void waitForRun(); // the results are of an earlier choice
    void run();
    void showResults(const DataResult &result);

    DataChooser *m_data;
    QComboBox *m_kind;
    QLabel *m_hint;
    QLabel *m_notes;
    QTabWidget *m_results;
};

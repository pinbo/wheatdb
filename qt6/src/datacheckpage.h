#pragma once

#include "pages.h"

class TrialChooser;

// Lists likely mistakes in the data, to be corrected or accepted.
class DataCheckPage : public Page {
    Q_OBJECT
public:
    explicit DataCheckPage(Database &db);
    void refresh() override;

signals:
    void plotRequested(qint64 trialId, qint64 plotId);

private:
    void find();
    QList<DataIssue> selected() const;
    void editValue();
    void markOutliers();
    void accept();
    void merge();

    TrialChooser *m_trials;
    DataTable *m_table;
    QLabel *m_notes;
    QPushButton *m_edit, *m_outlier, *m_accept, *m_merge, *m_show;
    QList<DataIssue> m_issues; // the row id is the position plus one
};

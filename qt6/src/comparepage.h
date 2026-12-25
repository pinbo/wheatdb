#pragma once

#include "comparison.h"
#include "pages.h"

class TrialChooser;

// Lines against the checks of the same trials, over years and locations.
class ComparePage : public Page {
    Q_OBJECT
public:
    explicit ComparePage(Database &db);
    void refresh() override;

private:
    void analyse();
    void compare();
    void showTrials(); // of the selected lines
    void chooseChecks();

    TrialChooser *m_trials;
    QComboBox *m_what;
    QLabel *m_checks;
    DataTable *m_table;
    DataTable *m_details;
    QLabel *m_notes;
    Analysis m_analysis;
    QList<qint64> m_trialIds;
    QHash<qint64, QVariantList> m_trialInfo; // as in Database::trials
    QStringList m_chosen; // names of the check lines, empty for those marked in each trial
    CheckComparison m_comparison; // of one trait
    bool m_first = true;
};

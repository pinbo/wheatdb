#pragma once

#include "pages.h"

class ConditionList;

// Finds plots or lines by any conditions, and passes them on to analysis, charts, labels and trials.
class SearchPage : public Page {
    Q_OBJECT
public:
    explicit SearchPage(Database &db);
    void refresh() override;
    void open(const Search &search); // shows and runs it

signals:
    void analysisRequested(); // of the subset
    void chartsRequested();
    void newTrialRequested(const QList<qint64> &germplasmIds);
    void pedigreeRequested(const QList<qint64> &germplasmIds);

private:
    Search currentSearch() const;
    void showSearch(const Search &search);
    void find(bool quiet = false);
    void listSaved(const QString &current);
    void saveSearch();
    void deleteSearch();
    // The rows to use: none means all found.
    bool chosenRows(QList<qint64> *ids, bool *all);
    bool makeSubset();
    void withLines(const std::function<void(const QList<qint64> &)> &action);
    void exportRows();

    QComboBox *m_kind;
    QComboBox *m_saved;
    QPushButton *m_deleteSaved;
    ConditionList *m_conditions;
    QLabel *m_summary;
    QCheckBox *m_selectedOnly;
    DataTable *m_table;
    Database::SearchResult m_found;
    bool m_searched = false;
};

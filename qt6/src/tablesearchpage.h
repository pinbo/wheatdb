#pragma once

#include "pages.h"

class ConditionList;

// Finds rows of the tables in a generic database by any conditions, and passes them on to the other tabs.
class TableSearchPage : public Page {
    Q_OBJECT
public:
    explicit TableSearchPage(Database &db);
    void refresh() override;

signals:
    void workRequested(const QString &tab); // with the rows that were chosen here

private:
    void showTable(); // the columns of the chosen one
    Search currentSearch() const;
    void find(bool quiet = false);
    void forgetResult();
    void listSaved(const QString &current);
    void openSaved();
    void saveSearch();
    void deleteSearch();
    QList<qint64> chosenRows(); // tells the user if there are none
    void editRow(int row);

    QComboBox *m_from, *m_any, *m_saved;
    QPushButton *m_deleteSaved;
    ConditionList *m_conditions;
    QLabel *m_summary;
    QCheckBox *m_selectedOnly;
    DataTable *m_table;
    Database::TableSearch m_found;
    bool m_searched = false;
};

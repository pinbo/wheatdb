#pragma once

#include "pages.h"

#include <functional>

class QListWidget;
class QMenu;
class QStackedWidget;

// The tables of a generic database.
class TablesPage : public Page {
    Q_OBJECT
public:
    explicit TablesPage(Database &db);
    void refresh() override;
    void newTable();
    void importFile(const QString &file = {}, bool intoNew = false); // asks for one if it is empty

signals:
    void workRequested(const QString &tab); // with the rows that were chosen here

private:
    void showTable();
    void editTable();
    void deleteTable();
    void editRow(qint64 id); // 0 adds a row
    void deleteRows();
    // Fills a menu with the rows that can be used: the selected ones, those that match the filters, or all.
    void offerRows(QMenu *menu, const std::function<void(const QList<qint64> &ids, bool all)> &action);
    void work(const QString &tab, const QList<qint64> &ids, bool all);
    void showRowPictures();

    UserTable m_current; // without a name if there is none
    QListWidget *m_list;
    QStackedWidget *m_stack; // the rows, or how to start
    DataTable *m_rows;
    QPushButton *m_edit, *m_delete, *m_pictures;
    QHash<qint64, int> m_pictureCounts;
};

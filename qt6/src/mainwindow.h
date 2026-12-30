#pragma once

#include "database.h"

#include <QMainWindow>
#include <QSet>

#include <functional>

class DataTable;
class GermplasmPage;
class Page;
class QAction;
class QLabel;
class QMenu;
class QTabWidget;
class TablesPage;
class TrialsPage;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(Database &db, QWidget *parent = nullptr);

private:
    void createMenus();
    void buildPages();
    void addPages(const QList<std::pair<Page *, QString>> &pages, Page *updatesItself = nullptr);
    QString tabOrderKey() const; // each kind of database has its own tabs
    void refreshCurrent();
    QList<DataTable *> currentTables() const;
    QStringList tabNames() const; // in the order shown
    void orderTabs(const QStringList &names);
    void saveTabOrder();
    void arrangeTabs();

    void newDatabase();
    void openDatabase();
    void saveAs();
    void backup();
    void undoImport();
    // Runs an action that changes the open file, then shows the new data.
    bool switchDatabase(const std::function<void()> &action);

    Database &m_db;
    QLabel *m_path;
    QMenu *m_recent;
    QTabWidget *m_tabs;
    QStringList m_standardOrder;
    GermplasmPage *m_germplasm = nullptr;
    TrialsPage *m_trials = nullptr;
    TablesPage *m_tables = nullptr;      // of a generic database
    QList<QAction *> m_breedingActions; // not used in a generic database
    QAction *m_importFile = nullptr;    // only used there
    QSet<Page *> m_stale; // pages to reload when they are next shown
};

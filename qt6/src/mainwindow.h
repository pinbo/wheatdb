#pragma once

#include "database.h"

#include <QMainWindow>
#include <QSet>

#include <functional>

class DataTable;
class GermplasmPage;
class Page;
class QLabel;
class QMenu;
class QTabWidget;
class TrialsPage;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(Database &db, QWidget *parent = nullptr);

private:
    void createMenus();
    void buildPages();
    void refreshCurrent();
    QList<DataTable *> currentTables() const;

    void newDatabase();
    void openDatabase();
    void saveAs();
    void backup();
    // Runs an action that changes the open file, then shows the new data.
    bool switchDatabase(const std::function<void()> &action);

    Database &m_db;
    QLabel *m_path;
    QMenu *m_recent;
    QTabWidget *m_tabs;
    GermplasmPage *m_germplasm = nullptr;
    TrialsPage *m_trials = nullptr;
    QSet<Page *> m_stale; // pages to reload when they are next shown
};

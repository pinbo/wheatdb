#pragma once

#include "pages.h"

class QPlainTextEdit;
class QTabWidget;
class QTreeWidget;

// The SQL commands the program runs, and a place to run others.
class SqlPage : public Page {
    Q_OBJECT
public:
    explicit SqlPage(Database &db);
    void refresh() override;

protected:
    void showEvent(QShowEvent *event) override;

private:
    void runCommands();
    void showResult(const Database::ManualRun &run);
    bool keepChanges(const Database::ManualRun &run);
    void showLog();
    void copyToEditor();

    QPlainTextEdit *m_editor;
    QTreeWidget *m_tables;
    QTabWidget *m_below;
    QLabel *m_message;
    DataTable *m_result;
    DataTable *m_log;
};

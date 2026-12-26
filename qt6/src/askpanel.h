#pragma once

#include "assistant.h"
#include "pages.h"

#include <QElapsedTimer>

class AiChooser;
class QListWidget;
class QPlainTextEdit;
class QTabWidget;
class QTextBrowser;

// Questions to the AI, with its answers and everything it looked up for them.
class AskPanel : public Page {
    Q_OBJECT
public:
    AskPanel(Database &db, AiChooser *chooser);
    void refresh() override { m_assistant->databaseChanged(); }

signals:
    void searchRequested(const Search &search);

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    struct Shown { // an entry of the list: a table of a look-up, or a look-up without one
        int step, table;
    };
    void ask();
    void showConversation(const QString &answer = {});
    void addSteps();
    void showStep(int row);
    void finished(const QString &error);
    void startAgain();
    void save();
    void exportTable();
    void openInSearch();
    void showHint();

    AiChooser *m_chooser;
    Assistant *m_assistant;
    QTextBrowser *m_conversation;
    QPlainTextEdit *m_question;
    QPushButton *m_ask, *m_stop, *m_new, *m_save, *m_export, *m_toSearch;
    QLabel *m_message;
    QListWidget *m_list;
    QTabWidget *m_views;
    DataTable *m_table;
    QTextBrowser *m_text;
    QList<Shown> m_shown;
    qsizetype m_listed = 0; // steps in the list
    QString m_markdown, m_asked, m_model;
    QElapsedTimer m_time, m_drawn;
};

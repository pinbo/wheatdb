#pragma once

#include "aiclient.h"
#include "pages.h"
#include "report.h"

#include <QElapsedTimer>

class AiChooser;
class AskPanel;
class QPlainTextEdit;
class QSpinBox;
class QTabWidget;
class QTextEdit;
class TrialChooser;

// Questions to an AI, and reports it writes on the results that WheatDB calculated.
class AssistantPage : public Page {
    Q_OBJECT
public:
    explicit AssistantPage(Database &db);
    void refresh() override;

signals:
    void searchRequested(const Search &search);

private:
    void listTraits();
    void showResults(); // calculates what would be sent
    void write();
    void showProgress();
    void finished(const QString &error);
    void showReport(const QString &markdown);
    void saveReport();
    ReportScope scope() const;

    AiClient *m_client;
    TrialChooser *m_trials;
    AiChooser *m_chooser;
    AskPanel *m_ask;
    QComboBox *m_kind;
    QPlainTextEdit *m_request;
    QComboBox *m_order;
    QSpinBox *m_lines;
    QCheckBox *m_pedigrees;
    QCheckBox *m_tables;
    QPushButton *m_write;
    QPushButton *m_stop;
    QPushButton *m_save;
    QLabel *m_message;
    QTabWidget *m_below;
    QTextEdit *m_report;
    QPlainTextEdit *m_sent;
    QLabel *m_check;
    QString m_results, m_asked, m_model; // of the report that is written
    bool m_addTables = true;
    qint64 m_size = 0;
    bool m_unsaved = false;
    QElapsedTimer m_time, m_shown;
};

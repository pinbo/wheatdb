#pragma once

#include "pages.h"

#include <QElapsedTimer>
#include <QPixmap>

class DataChooser;
class QPlainTextEdit;
class QTabWidget;
class RRunner;
struct RInput;
class TrialChooser;

// Analyses in R of the selected trials, or of a table of a generic database, with scripts to start from.
class RPage : public Page {
    Q_OBJECT
public:
    explicit RPage(Database &db);
    void refresh() override;

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    void listScripts(const QString &current);
    void loadScript();
    void saveScript();
    void deleteScript();
    void listTraits();
    void run();
    void finished(bool ok, bool stopped);
    void showPlot(int index);
    void scalePlot();
    RInput input() const; // throws an Error if nothing is selected
    void openInRStudio();
    void findR();

    RRunner *m_runner;
    TrialChooser *m_trials = nullptr; // one of these
    DataChooser *m_data = nullptr;
    QString m_savedGroup;
    QComboBox *m_trait;
    QComboBox *m_scripts;
    QPushButton *m_delete;
    QPushButton *m_run;
    QPushButton *m_stop;
    QPlainTextEdit *m_editor;
    QLabel *m_message;
    QTabWidget *m_below;
    QPlainTextEdit *m_output;
    QLabel *m_picture;
    QLabel *m_pictureNumber;
    QStringList m_plots;
    int m_plot = 0;
    QPixmap m_pixmap;
    DataTable *m_result;
    QElapsedTimer m_time;
    QString m_loaded; // text of the script before the user changed it
    int m_scriptIndex = -1;
};

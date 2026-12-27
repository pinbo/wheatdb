#pragma once

#include "pages.h"

#include <QDialog>

class FieldMap;
class QSpinBox;
class QStackedWidget;
class QTabWidget;
class QTableWidget;
class QTableWidgetItem;
class TrialChooser;

// Plans a trial: details, entries and checks, design and layout.
class TrialDesignDialog : public QDialog {
    Q_OBJECT
public:
    TrialDesignDialog(Database &db, const QList<qint64> &selected, QWidget *parent);
    TrialInfo trial() const;
    DesignSpec design() const;
    QList<qint64> entries() const;
    void accept() override;

private:
    void updateSummary();
    void filter(const QString &text);

    QLineEdit *m_code;
    QLineEdit *m_name;
    QSpinBox *m_year;
    QLineEdit *m_season;
    QComboBox *m_type;
    QComboBox *m_location;
    QComboBox *m_design;
    QSpinBox *m_reps;
    QSpinBox *m_blocks;
    QSpinBox *m_blockSize;
    QSpinBox *m_plotsPerRange;
    QCheckBox *m_serpentine;
    QSpinBox *m_seed;
    QTableWidget *m_lines;
    QLabel *m_summary;
};

class TrialsPage : public Page {
    Q_OBJECT
public:
    explicit TrialsPage(Database &db);
    void refresh() override;
    void newTrial(const QList<qint64> &germplasmIds);
    // These ask for a file if none is given.
    void importTrial(bool intoSelected, const QString &file = {});
    void importPhenotypes(const QString &file = {});
    void makeKeptTraits(); // from extra columns of the plots
    void importFieldBookApp(QString path = {});
    void importPictures(const QStringList &paths = {}); // of plots, files or folders
    void showPlot(qint64 trialId, qint64 plotId);

private:
    qint64 trialId() const;
    QString trialCode() const;
    void loadGrid();
    void drawMap();
    void saveCell(QTableWidgetItem *item);
    void showCellMenu(const QPoint &position);
    void chooseImport(const QString &file); // what a dropped file is
    void showPlotPictures(qint64 plotId);
    void addTraitColumn();
    void editTrial();
    void deleteTrial();
    void printLabels();
    void exportFieldBook();
    void exportFieldBookApp();

    QComboBox *m_trials;
    QLabel *m_info;
    QCheckBox *m_showMap;
    QComboBox *m_mapTrait;
    QStackedWidget *m_views;
    DataTable *m_table;
    FieldMap *m_map;
    QWidget *m_mapTools; // zoom and color scale
    QLabel *m_mapScale;
    TrialGrid m_grid;
    QHash<qint64, int> m_pictures; // number by plot
    QList<Trait> m_columns; // traits shown in the table
    QHash<qint64, QList<qint64>> m_extraTraits; // empty columns added by the user, per trial
};

class AnalysisPage : public Page {
    Q_OBJECT
public:
    explicit AnalysisPage(Database &db);
    void refresh() override;
    void useSubset();

signals:
    void newTrialRequested(const QList<qint64> &germplasmIds);

private:
    void analyse();
    void advance();
    AnalysisModel model(); // with a progress window for long analyses
    void showTrait();      // analysis of variance and field map
    void drawField();

    TrialChooser *m_trials;
    QLabel *m_heading;
    QComboBox *m_terms;
    QComboBox *m_correction;
    QCheckBox *m_percent;
    QTabWidget *m_below;
    QComboBox *m_trait;
    QLabel *m_traitNotes;
    DataTable *m_anova;
    DataTable *m_field;
    QComboBox *m_mapOf;
    QLabel *m_mapScale;
    FieldMap *m_fieldMap;
    TraitAnalysis m_traitAnalysis;
    DataTable *m_entries;
    DataTable *m_traits;
    QLabel *m_notes;
};

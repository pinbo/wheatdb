#pragma once

#include "trialimport.h"

#include "database.h"

#include <QDialog>

class QComboBox;
class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;

// Chooses a trial file and says what its columns mean.
class ImportTrialDialog : public QDialog {
    Q_OBJECT
public:
    // With a trial, the file adds data to it; otherwise the file holds new trials.
    ImportTrialDialog(Database &db, const TrialInfo *intoTrial, QWidget *parent);
    Table table() const;      // with WheatDB's column names
    TrialInfo trial() const;  // for what the file does not say
    QString source() const;
    bool openFile(const QString &path);

private:
    struct Row {
        ImportField field;
        QComboBox *column;
        QLabel *example = nullptr;
        QWidget *value = nullptr; // typed in when no column is chosen
    };

    void pickFile();
    void guessHeaderRow();
    bool load(); // reads the chosen sheet
    void chooseTemplate();
    void showTemplate(const ImportTemplate &t);
    ImportTemplate currentTemplate() const;
    void updateMatches();
    void saveTemplate();
    void deleteTemplate();
    void listTemplates(const QString &current);
    QList<qsizetype> rowsOfTrial() const;
    QString example(const QString &column) const;
    QString columnOf(const QString &key) const;

    Database &m_db;
    bool m_newTrial;
    QString m_intoTrial;
    QHash<QString, QString> m_trialColumns; // columns about the trial, when it exists already
    QList<Trait> m_traits;
    Table m_table;
    QHash<QString, QString> m_others; // use of the columns that are not matched to a field
    QList<Row> m_rows;

    QLineEdit *m_file;
    QComboBox *m_sheet;
    QSpinBox *m_headerRow;
    QComboBox *m_template;
    QPushButton *m_saveTemplate;
    QPushButton *m_deleteTemplate;
    QTableWidget *m_otherTable;
    QLabel *m_status;
    QDialogButtonBox *m_buttons;

    QLineEdit *m_code = nullptr;
    QLineEdit *m_name = nullptr;
    QSpinBox *m_year = nullptr;
    QLineEdit *m_season = nullptr;
    QComboBox *m_type = nullptr;
    QComboBox *m_location = nullptr;
};

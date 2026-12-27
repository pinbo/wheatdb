#pragma once

#include "trialimport.h"

#include "database.h"
#include "newtraits.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;

// Imports accession information, or trait values for plots that exist already. Each column of the file is
// listed with its use, and the days of a series on one line. The choices are remembered by column name.
// Kept does the same for the columns that were kept with the plots instead of being made traits.
class ColumnImportDialog : public QDialog {
    Q_OBJECT
public:
    enum Kind { Accessions, Phenotypes, Kept };
    ColumnImportDialog(Database &db, Kind kind, QWidget *parent);
    bool openFile(const QString &path);
    void accept() override; // imports, and stays open if that fails

private:
    void pickFile();
    bool load();
    bool check(bool always);
    void suggestUses();
    void showColumns();
    void fillUses(QComboBox *combo, const QStringList &columns);
    void chooseUse(QComboBox *combo, const QStringList &columns);
    void makeTraits(const QStringList &columns); // those there are, or else new ones
    bool isText(const QString &column) const;
    QHash<QString, QString> traitCodes() const; // by column
    void updateStatus();
    Table table() const; // with WheatDB's column names
    QList<QVariantMap> newTraits() const;
    void rememberUses();
    bool importAccessions();
    bool importPhenotypes();
    bool importKept();

    Database &m_db;
    Kind m_kind;
    QList<ImportField> m_fields;
    QString m_mainField; // must be matched
    QList<Trait> m_traits;
    QHash<QString, Database::PlotPlace> m_places;
    Table m_table;
    QHash<QString, QString> m_uses;        // by column
    NewTraits m_newTraits;
    QHash<QString, Database::KeptColumn> m_kept;

    QLineEdit *m_file;
    QComboBox *m_sheet;
    QSpinBox *m_headerRow;
    QTableWidget *m_columns;
    QCheckBox *m_everyDay;
    QLabel *m_status;
    QDialogButtonBox *m_buttons;
    QPushButton *m_check;
};

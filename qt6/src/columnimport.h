#pragma once

#include "trialimport.h"

#include "database.h"

#include <QDialog>

class QComboBox;
class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QTableWidget;

// Imports accession information, or trait values for plots that exist already. Each column of the file is
// listed with its use. The choices are remembered by column name.
class ColumnImportDialog : public QDialog {
    Q_OBJECT
public:
    enum Kind { Accessions, Phenotypes };
    ColumnImportDialog(Database &db, Kind kind, QWidget *parent);
    bool openFile(const QString &path);
    void accept() override; // imports, and stays open if that fails

private:
    void pickFile();
    bool load();
    void suggestUses();
    void showColumns();
    void fillUses(QComboBox *combo, const QString &column);
    void chooseUse(QComboBox *combo, const QString &column);
    bool editNewTrait(const QString &column);
    QVariantMap proposal(const QString &column) const;
    void updateStatus();
    Table table() const; // with WheatDB's column names
    QList<QVariantMap> newTraits() const;
    void rememberUses();
    bool importAccessions();
    bool importPhenotypes();

    Database &m_db;
    Kind m_kind;
    QList<ImportField> m_fields;
    QString m_mainField; // must be matched
    QList<Trait> m_traits;
    QHash<QString, Database::PlotPlace> m_places;
    Table m_table;
    QHash<QString, QString> m_uses;        // by column
    QHash<QString, QVariantMap> m_newTraits; // by column

    QLineEdit *m_file;
    QComboBox *m_sheet;
    QSpinBox *m_headerRow;
    QTableWidget *m_columns;
    QLabel *m_status;
    QDialogButtonBox *m_buttons;
};

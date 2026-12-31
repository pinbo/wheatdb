#pragma once

#include "database.h"

#include <QDialog>

class QComboBox;
class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QSpinBox;
class QTableWidget;

// Asks what kind of database to make.
class NewDatabaseDialog : public QDialog {
    Q_OBJECT
public:
    enum Start { Empty, DefineTable, ImportFile };
    explicit NewDatabaseDialog(QWidget *parent);
    Database::Kind kind() const;
    Start start() const; // of a generic database

private:
    QRadioButton *m_breeding, *m_generic;
    QRadioButton *m_import, *m_define;
};

// A form for a row, or for a new one if id is 0. False if nothing was saved.
bool editUserRow(Database &db, const UserTable &table, qint64 id, QWidget *parent);

// The name and columns of a new table, or of one that is changed.
class TableDialog : public QDialog {
    Q_OBJECT
public:
    TableDialog(Database &db, const QString &table, QWidget *parent); // an empty name for a new table
    QString tableName() const { return m_result; }
    void accept() override; // makes or changes it, and stays open if that fails

private:
    void addRow(const UserColumn &column);
    UserColumn columnAt(int row) const;
    void setColumn(int row, const UserColumn &column);
    void move(int step);
    UserTable table() const;

    Database &m_db;
    UserTable m_old;
    QString m_result;
    QLineEdit *m_name;
    QTableWidget *m_columns;
};

// Imports a file into a new table, or into one there is.
class TableImportDialog : public QDialog {
    Q_OBJECT
public:
    TableImportDialog(Database &db, const QString &table, QWidget *parent); // an empty name for a new table
    bool openFile(const QString &path);
    QString tableName() const { return m_result; }
    void accept() override; // imports, and stays open if that fails

private:
    static constexpr int LeaveOut = -1, NewColumn = -2;
    struct Use {
        int into = NewColumn; // a column of the table, or one of the two above
        QString name;         // of a new column
        UserColumn::Type type = UserColumn::Text;
        bool key = false;
    };
    void pickFile();
    bool load(bool again = false); // keeps the choices when the file is read again
    void chooseTarget();
    void suggestUses();
    void showColumns();
    void showUse(int row);
    void updateStatus();
    bool check(bool always);
    bool isNewTable() const { return m_target.columns.isEmpty(); }
    UserTable table() const; // with the new columns
    Table renamed() const;   // the file with the names of the table's columns

    Database &m_db;
    Table m_table;
    UserTable m_target; // without columns for a new table
    QList<Use> m_uses;  // by column of the file
    QString m_result;

    QLineEdit *m_file;
    QComboBox *m_sheet;
    QSpinBox *m_headerRow;
    QComboBox *m_into;
    QLabel *m_nameLabel;
    QLineEdit *m_name;
    QTableWidget *m_columns;
    QLabel *m_status;
    QDialogButtonBox *m_buttons;
    QPushButton *m_check;
};

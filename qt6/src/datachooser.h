#pragma once

#include "database.h"

#include <QComboBox>
#include <QWidget>

class QCheckBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;

// A list of columns in which a part of a name can be typed.
class ColumnBox : public QComboBox {
    Q_OBJECT
public:
    explicit ColumnBox(QWidget *parent = nullptr);
    // Keeps the column if it is still there. With none, the first entry stands for no column.
    void setColumns(const QStringList &names, const QString &current, const QString &none = {});
    QString column() const { return currentData().toString(); }

signals:
    void chosen(); // by the user
};

// Which table, rows and columns of a generic database to work with. The choice is shared by all tabs.
class DataChooser : public QWidget {
    Q_OBJECT
public:
    enum Part { Values = 1, Groups = 2 }; // besides the table and the rows
    DataChooser(Database &db, int parts, QWidget *parent = nullptr);
    void refresh();
    void showParts(int parts);

    bool isEmpty() const { return m_table->count() == 0; } // there are no tables yet
    const DataChoice &choice() const { return m_db.dataChoice(); }
    const QList<DataColumn> &columns() const { return m_columns; } // those with values
    QStringList numberColumns() const;
    QStringList columnNames() const;
    QString description() const; // such as "Yields, 120 chosen rows"

signals:
    void dataChanged(); // another table, or other rows
    void rolesChanged(); // other columns

private:
    void loadTable();
    void listValues();
    void countValues();
    void readRoles();

    Database &m_db;
    int m_parts;
    bool m_loading = false;
    QList<DataColumn> m_columns;
    qint64 m_rowCount = 0;
    QComboBox *m_table;
    QComboBox *m_rows;
    QWidget *m_valuePart;
    QLabel *m_valueTitle;
    QLineEdit *m_search;
    QListWidget *m_values;
    QWidget *m_groupPart;
    ColumnBox *m_group, *m_second, *m_block;
    QCheckBox *m_within;
};

#pragma once

#include "database.h"

#include <QWidget>

#include <functional>

class DataTable;
class QCheckBox;
class QComboBox;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QPushButton;

QStringList stageNames();
QStringList statusNames();

// One tab of the main window.
class Page : public QWidget {
    Q_OBJECT
public:
    explicit Page(Database &db);
    virtual void refresh() = 0;

signals:
    void changed(); // data was modified, other pages must reload
    void dataChosen(); // other data of a generic database was chosen, for all tabs that work with it

protected:
    QPushButton *addButton(QHBoxLayout *row, const QString &text, const std::function<void()> &action);
    bool confirm(const QString &title, const QString &question);
    // The single selected record, or 0 after telling the user to select one.
    qint64 oneSelected(const DataTable *table);
    QLabel *countLabel(const DataTable *table); // kept up to date

    Database &m_db;
};

class GermplasmPage : public Page {
    Q_OBJECT
public:
    explicit GermplasmPage(Database &db);
    void refresh() override;
    void importAccessions(const QString &file = {}); // asks for one if it is empty

signals:
    void newTrialRequested(const QList<qint64> &germplasmIds);
    void pedigreeRequested(const QList<qint64> &germplasmIds);

private:
    void edit(qint64 id);
    void setStage();
    void derive();
    void listLines();
    void showTrials(); // of the selected lines

    QLineEdit *m_search;
    QComboBox *m_stage;
    QComboBox *m_status;
    DataTable *m_table;
    QLabel *m_trialsLabel;
    DataTable *m_trials;
    QHash<qint64, Database::LineUse> m_use;
    QHash<qint64, int> m_pictures; // number by line
};

class CrossesPage : public Page {
    Q_OBJECT
public:
    explicit CrossesPage(Database &db);
    void refresh() override;

private:
    void record();
    void edit();

    QLineEdit *m_search;
    DataTable *m_table;
};

class SeedPage : public Page {
    Q_OBJECT
public:
    explicit SeedPage(Database &db);
    void refresh() override;

private:
    void add();
    void edit();
    void adjust(bool withdraw);
    void showLedger();

    QLineEdit *m_search;
    QCheckBox *m_hideDepleted;
    DataTable *m_table;
};

class MarkersPage : public Page {
    Q_OBJECT
public:
    explicit MarkersPage(Database &db);
    void refresh() override;

private:
    void importPlate(QString file = {});
    void paintCalls();

    QLineEdit *m_search;
    QCheckBox *m_matrix;
    DataTable *m_table;
    QStringList m_favorable; // alleles, by marker column of lines × markers
};

// Traits, locations or the marker list.
class ListPage : public Page {
    Q_OBJECT
public:
    enum Kind { Traits, Locations, Markers };
    ListPage(Database &db, Kind kind);
    void refresh() override;

private:
    void edit(qint64 id); // 0 adds a record
    void importLocations(QString file = {});

    Kind m_kind;
    QString m_tableName;
    DataTable *m_table;
};

class HistoryPage : public Page {
    Q_OBJECT
public:
    explicit HistoryPage(Database &db);
    void refresh() override;

private:
    QLineEdit *m_search;
    DataTable *m_table;
};

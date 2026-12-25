#pragma once

#include "fieldbookapp.h"

#include <QDialog>

class QCheckBox;
class QLabel;
class QListWidget;

// Chooses the traits to score with the Field Book app.
class FieldBookExportDialog : public QDialog {
    Q_OBJECT
public:
    FieldBookExportDialog(const QList<Trait> &all, const QList<Trait> &chosen, QWidget *parent);
    QList<Trait> traits() const;

private:
    QList<Trait> m_all;
    QListWidget *m_list;
};

// Shows what an export of the app holds, and imports it.
class FieldBookImportDialog : public QDialog {
    Q_OBJECT
public:
    FieldBookImportDialog(Database &db, const QString &path, QWidget *parent); // throws an Error if there is nothing to import
    void accept() override;
    const Database::PhenotypeResult &result() const { return m_result; }
    QStringList warnings() const { return m_warnings; }

private:
    void read();

    Database &m_db;
    QString m_source;
    Table m_file;
    QList<Trait> m_traits;
    QHash<QString, Database::PlotPlace> m_places;
    FieldBookResults m_read;
    QLabel *m_summary;
    QCheckBox *m_mean;
    Database::PhenotypeResult m_result;
    QStringList m_warnings;
};

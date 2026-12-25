#pragma once

#include "database.h"

#include <QWidget>

class QCheckBox;
class QListWidget;

// List of trials to select one or more from, which can be limited to the plots found in the Search tab.
class TrialChooser : public QWidget {
    Q_OBJECT
public:
    TrialChooser(Database &db, const QString &hint);
    void refresh();   // reads the trials again, without emitting changed()
    void useSubset(); // selects all trials with plots in the subset
    void selectAll(int most); // the first ones, if there are more
    QList<qint64> trials() const; // selected
    QString firstName() const;
    bool isEmpty() const; // no trials to choose from
    bool subsetOnly() const;
    QStringList subsetNotes() const; // to show with results, empty without a subset

signals:
    void changed();

private:
    Database &m_db;
    QListWidget *m_list;
    QCheckBox *m_subset;
};

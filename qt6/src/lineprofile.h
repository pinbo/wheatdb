#pragma once

#include "database.h"

#include <QDialog>

class QPushButton;
class QTextBrowser;

// The report of a line. Links lead to the reports of its parents and progeny.
class LineProfile : public QDialog {
    Q_OBJECT
public:
    LineProfile(Database &db, qint64 germplasmId, QWidget *parent);
    bool show(qint64 germplasmId); // false after an error
    void savePdf(const QString &path);

private:
    void countPictures();

    Database &m_db;
    QTextBrowser *m_text;
    QPushButton *m_back;
    QPushButton *m_pictures;
    QList<qint64> m_visited; // the last one is shown
    QString m_name;
};

void showLineProfile(Database &db, qint64 germplasmId, QWidget *parent); // nothing for an id of 0
void askForLineProfile(Database &db, QWidget *parent);                   // by name

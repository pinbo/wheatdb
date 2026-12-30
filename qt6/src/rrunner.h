#pragma once

#include "database.h"

#include <QObject>
#include <QProcess>
#include <QTemporaryDir>

#include <functional>
#include <memory>

struct RTemplate {
    QString name, file; // of the script in the program
};
const QList<RTemplate> &rTemplates(Database::Kind kind = Database::Kind::Breeding);
QString rTemplateText(const RTemplate &script);

QString findRscript();                   // the one chosen in the settings, or one in the usual places; empty if none
void setRscript(const QString &path);    // empty to search again
QString rText(const QString &text);      // as a string in R

// The data for a script. It is read again each time.
struct RInput {
    QString file;                                         // name of the CSV file
    std::function<void(const RowSink &)> rows;            // the first row has the names of the columns
    std::function<QString(const QStringList &)> begin;    // start.R, for these columns
};
RInput plotInput(Database &db, const QList<qint64> &trialIds, bool subsetOnly, const QString &trait);
RInput tableInput(Database &db, const DataChoice &choice, const QString &value); // value: the column to analyze

// Runs scripts in R, in a folder of their own. R gets a copy of the data and never opens the database.
class RRunner : public QObject {
    Q_OBJECT
public:
    explicit RRunner(QObject *parent = nullptr);
    ~RRunner() override;
    // Writes the data and the scripts into a folder. All of it can also be run in R or RStudio.
    static void write(const QString &folder, const RInput &input, const QString &script);
    void start(const RInput &input, const QString &script);
    void stop();
    bool isRunning() const { return m_process.state() != QProcess::NotRunning; }
    QStringList plots() const; // picture files of the last run
    QString resultFile() const; // empty if there is none

signals:
    void output(const QString &text);
    void finished(bool ok, bool stopped);

private:
    void end(bool ok);

    QProcess m_process;
    std::unique_ptr<QTemporaryDir> m_folder;
    bool m_stopped = false;
    bool m_ended = true;
};

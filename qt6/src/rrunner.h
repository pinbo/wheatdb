#pragma once

#include "database.h"

#include <QObject>
#include <QProcess>
#include <QTemporaryDir>

#include <memory>

struct RTemplate {
    QString name, file; // of the script in the program
};
const QList<RTemplate> &rTemplates();
QString rTemplateText(const RTemplate &script);

QString findRscript();                   // the one chosen in the settings, or one in the usual places; empty if none
void setRscript(const QString &path);    // empty to search again
QString rText(const QString &text);      // as a string in R

// Runs scripts in R, in a folder of their own. R gets a copy of the plots and never opens the database.
class RRunner : public QObject {
    Q_OBJECT
public:
    explicit RRunner(QObject *parent = nullptr);
    ~RRunner() override;
    // Writes plots.csv and the scripts into a folder. All of it can also be run in R or RStudio.
    static void write(Database &db, const QString &folder, const QList<qint64> &trialIds, bool subsetOnly,
                      const QString &trait, const QString &script);
    void start(Database &db, const QList<qint64> &trialIds, bool subsetOnly, const QString &trait, const QString &script);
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

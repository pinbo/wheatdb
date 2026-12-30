#pragma once

#include "aiclient.h"
#include "lookup.h"

#include <QElapsedTimer>

#include <atomic>
#include <memory>

class QThread;

// A conversation in which an AI model answers questions by looking things up in the database. The look-ups run in
// another thread with their own connection, so the window stays usable and the Search tab keeps its result.
class Assistant : public QObject {
    Q_OBJECT
public:
    struct Step {
        QString tool;
        QJsonObject arguments;
        LookupResult result;
        QString error;
    };
    static constexpr int mostRounds = 12; // of look-ups for one question

    explicit Assistant(const QString &databasePath, QObject *parent = nullptr, Database::Kind kind = Database::Kind::Breeding);
    ~Assistant() override;
    void ask(const AiService &service, const QString &question);
    void stop();
    void clear();                               // starts a new conversation
    void databaseChanged() { m_overview.clear(); } // it is described again with the next question
    bool isRunning() const { return m_running; }

    const QList<Step> &steps() const { return m_steps; } // of the whole conversation
    QString text() const { return m_client->text(); }    // of the answer so far
    QStringList warnings() const { return m_warnings; }  // about the last answer
    static QString instructions(Database::Kind kind = Database::Kind::Breeding);
    // Reads all rows of a step again and writes them to a file. Emits saved().
    void saveRows(const Step &step, const QString &path);

signals:
    void status(const QString &text); // what is going on
    void received();
    void stepDone();                    // a look-up was added to steps()
    void finished(const QString &error); // empty if all went well
    void saved(const QString &path, qint64 rows, const QString &error);

private:
    void inBackground(const std::function<void(Database &, const Database::KeepGoing &)> &work, const std::function<void(const QString &)> &done);
    void send();
    void answered(const QString &error);
    void nextCall();
    void finish(const QString &error);

    QString m_path;
    Database::Kind m_kind;
    AiClient *m_client;
    AiService m_service;
    QJsonArray m_messages, m_tools;
    qsizetype m_before = 0; // messages before this question
    QString m_overview, m_question, m_seen; // everything the model was given, to check its numbers
    QList<AiToolCall> m_calls;
    QList<Step> m_steps;
    QStringList m_warnings;
    qint64 m_size = 0; // of the last request
    int m_round = 0;
    bool m_running = false;
    std::shared_ptr<std::atomic_bool> m_stop;
    QList<QThread *> m_threads;
};

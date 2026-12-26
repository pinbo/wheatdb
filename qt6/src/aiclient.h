#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QStringList>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;

// Where an AI service answers. Any service or program with the chat interface of OpenAI works.
struct AiService {
    QString name;
    QString url; // base address, such as http://localhost:11434/v1
    QString model;
    QString key; // may be empty
};

// Accepts addresses with or without a slash or /chat/completions at the end. Throws an Error if data or the key
// would go over the internet without encryption.
QUrl aiAddress(const QString &baseUrl, const QString &path);
bool isThisComputer(const QUrl &url);

// The services the user has set up. Keys are not in the settings file, see keystore.h.
struct AiProfile {
    QString id; // never changes
    AiService service; // without the key
    QString agreed; // host that results of trials may be sent to without asking
    QString agreedQuestions; // the same for anything a question needs from the database
};
QList<AiProfile> aiProfiles();
void saveAiProfiles(const QList<AiProfile> &profiles);

// Something the model wants the program to look up.
struct AiToolCall {
    QString id, name;
    QJsonObject arguments;
    bool valid = true; // false if the arguments could not be read
};

// One request at a time.
class AiClient : public QObject {
    Q_OBJECT
public:
    explicit AiClient(QObject *parent = nullptr);
    void chat(const AiService &service, const QString &instructions, const QString &request);
    // With the earlier messages, and the functions the model may ask for. Then toolCalls() or text() has the answer.
    void converse(const AiService &service, const QJsonArray &messages, const QJsonArray &tools);
    void listModels(const AiService &service);
    void stop();
    bool isRunning() const { return m_reply; }

    QString text() const; // of the answer so far, without the thoughts some models write first
    QList<AiToolCall> toolCalls() const;
    QJsonObject answer() const; // to send back with the next request
    bool cutOff() const { return m_cutOff; }       // the answer reached the limit of the service
    qint64 tokensRead() const { return m_tokens; } // of the request, 0 if the service does not tell

signals:
    void received();
    void models(const QStringList &names);
    void finished(const QString &error); // empty if all went well

private:
    void send();
    void read();
    void readEvent(const QByteArray &json);
    void done();

    QNetworkAccessManager *m_network;
    QNetworkReply *m_reply = nullptr;
    AiService m_service;
    QJsonArray m_messages, m_tools;
    QList<QJsonObject> m_calls; // as they arrive
    bool m_listing = false, m_askUsage = true, m_stopped = false, m_streaming = false;
    QByteArray m_buffer, m_body;
    QString m_text, m_thoughts, m_error;
    bool m_cutOff = false;
    qint64 m_tokens = 0;
};

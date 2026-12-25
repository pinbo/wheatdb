#pragma once

#include <QJsonArray>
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
    QString agreed; // host that data may be sent to without asking
};
QList<AiProfile> aiProfiles();
void saveAiProfiles(const QList<AiProfile> &profiles);

// One request at a time.
class AiClient : public QObject {
    Q_OBJECT
public:
    explicit AiClient(QObject *parent = nullptr);
    void chat(const AiService &service, const QString &instructions, const QString &request);
    void listModels(const AiService &service);
    void stop();
    bool isRunning() const { return m_reply; }

    QString text() const; // of the answer so far, without the thoughts some models write first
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
    QJsonArray m_messages;
    bool m_listing = false, m_askUsage = true, m_stopped = false, m_streaming = false;
    QByteArray m_buffer, m_body;
    QString m_text, m_error;
    bool m_cutOff = false;
    qint64 m_tokens = 0;
};

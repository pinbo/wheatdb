#include "aiclient.h"

#include "settings.h"
#include "tablereader.h"

#include <QHostAddress>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>

using namespace Qt::StringLiterals;

static const QString profileGroup = u"aiProfiles"_s;

bool isThisComputer(const QUrl &url)
{
    return url.host() == "localhost"_L1 || QHostAddress(url.host()).isLoopback();
}

static bool isLocalNetwork(const QUrl &url)
{
    const QHostAddress address(url.host());
    return isThisComputer(url) || url.host().endsWith(".local"_L1) || (!address.isNull() && address.isPrivateUse());
}

QUrl aiAddress(const QString &baseUrl, const QString &path)
{
    QString base = baseUrl.trimmed();
    if (!base.isEmpty() && !base.contains("://"_L1))
        base.prepend(base.startsWith("localhost"_L1) || base.startsWith("127."_L1) ? "http://"_L1 : "https://"_L1);
    static const QRegularExpression ending(u"(/chat/completions)?/*$"_s);
    base.remove(ending);
    const QUrl url(base + u'/' + path);
    if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "http"_L1 && url.scheme() != "https"_L1))
        throw Error(u"The base URL is not a web address. It looks like https://.../v1 or http://localhost:11434/v1."_s);
    if (url.scheme() == "http"_L1 && !isLocalNetwork(url))
        throw Error(u"Use an address that starts with https://. With http://, others could read your data and API key on the way."_s);
    return url;
}

QList<AiProfile> aiProfiles()
{
    QList<AiProfile> profiles;
    const QJsonObject saved = savedChoices(profileGroup);
    for (auto it = saved.begin(); it != saved.end(); ++it) {
        const QJsonObject o = it->toObject();
        profiles << AiProfile{it.key(), {o["name"_L1].toString(), o["url"_L1].toString(), o["model"_L1].toString(), {}}, o["agreed"_L1].toString()};
    }
    std::sort(profiles.begin(), profiles.end(), [](const AiProfile &a, const AiProfile &b) {
        return a.service.name.compare(b.service.name, Qt::CaseInsensitive) < 0;
    });
    return profiles;
}

void saveAiProfiles(const QList<AiProfile> &profiles)
{
    QJsonObject saved;
    for (const AiProfile &p : profiles)
        saved.insert(p.id, QJsonObject{{u"name"_s, p.service.name}, {u"url"_s, p.service.url}, {u"model"_s, p.service.model}, {u"agreed"_s, p.agreed}});
    saveChoices(profileGroup, saved);
}

AiClient::AiClient(QObject *parent) : QObject(parent), m_network(new QNetworkAccessManager(this)) {}

void AiClient::chat(const AiService &service, const QString &instructions, const QString &request)
{
    if (service.model.isEmpty())
        throw Error(u"Choose a model in AI Settings."_s);
    m_messages = {QJsonObject{{u"role"_s, u"system"_s}, {u"content"_s, instructions}},
                  QJsonObject{{u"role"_s, u"user"_s}, {u"content"_s, request}}};
    m_service = service;
    m_listing = false;
    m_askUsage = true;
    send();
}

void AiClient::listModels(const AiService &service)
{
    m_service = service;
    m_listing = true;
    send();
}

void AiClient::send()
{
    if (m_reply)
        return;
    QNetworkRequest request(aiAddress(m_service.url, m_listing ? u"models"_s : u"chat/completions"_s));
    m_buffer.clear();
    m_body.clear();
    m_text.clear();
    m_error.clear();
    m_cutOff = m_stopped = m_streaming = false;
    m_tokens = 0;
    request.setHeader(QNetworkRequest::UserAgentHeader, u"WheatDB"_s);
    // The key and the data only go to the address that was entered.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    // Without a sign of life. A local model may need minutes to read a long request.
    request.setTransferTimeout(m_listing ? 20'000 : 15 * 60'000);
    if (!m_service.key.isEmpty())
        request.setRawHeader("Authorization", "Bearer " + m_service.key.toUtf8());
    if (m_listing) {
        m_reply = m_network->get(request);
    } else {
        request.setHeader(QNetworkRequest::ContentTypeHeader, u"application/json"_s);
        QJsonObject body{{u"model"_s, m_service.model}, {u"messages"_s, m_messages}, {u"stream"_s, true}};
        if (m_askUsage)
            body.insert(u"stream_options"_s, QJsonObject{{u"include_usage"_s, true}});
        m_reply = m_network->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    }
    connect(m_reply, &QNetworkReply::readyRead, this, &AiClient::read);
    connect(m_reply, &QNetworkReply::finished, this, &AiClient::done);
}

void AiClient::stop()
{
    m_stopped = true;
    if (m_reply)
        m_reply->abort();
}

QString AiClient::text() const
{
    QString text = m_text.trimmed();
    if (text.startsWith("<think>"_L1)) {
        const qsizetype end = text.indexOf("</think>"_L1);
        return end < 0 ? QString() : text.mid(end + 8).trimmed();
    }
    return text;
}

void AiClient::read()
{
    const QByteArray data = m_reply->readAll();
    if (!m_streaming && m_body.size() < 20'000'000)
        m_body += data;
    if (m_listing)
        return;
    m_buffer += data;
    qsizetype start = 0;
    for (qsizetype end; (end = m_buffer.indexOf('\n', start)) >= 0; start = end + 1) {
        const QByteArray line = m_buffer.mid(start, end - start).trimmed();
        if (line.startsWith("data:")) {
            m_streaming = true;
            readEvent(line.mid(5).trimmed());
        }
    }
    m_buffer.remove(0, start);
    emit received();
}

static QString errorIn(const QJsonObject &answer)
{
    const QJsonValue error = answer["error"_L1];
    return error.isObject() ? error["message"_L1].toString() : error.toString();
}

void AiClient::readEvent(const QByteArray &json)
{
    if (json == "[DONE]")
        return;
    const QJsonObject answer = QJsonDocument::fromJson(json).object();
    if (const QString error = errorIn(answer); !error.isEmpty())
        m_error = error;
    const QJsonObject choice = answer["choices"_L1].toArray().at(0).toObject();
    m_text += choice[choice.contains("delta"_L1) ? "delta"_L1 : "message"_L1]["content"_L1].toString();
    m_cutOff = m_cutOff || choice["finish_reason"_L1].toString() == "length"_L1;
    if (const qint64 tokens = answer["usage"_L1]["prompt_tokens"_L1].toInteger(); tokens > 0)
        m_tokens = tokens;
}

void AiClient::done()
{
    read();
    if (!m_buffer.isEmpty() && m_buffer.startsWith("data:"))
        readEvent(m_buffer.mid(5).trimmed());
    QNetworkReply *reply = std::exchange(m_reply, nullptr);
    reply->deleteLater();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QString host = reply->url().host() + (reply->url().port() > 0 ? u":%1"_s.arg(reply->url().port()) : QString());
    const QJsonObject answer = QJsonDocument::fromJson(m_body).object();
    if (m_stopped) {
        emit finished(u"Stopped."_s);
        return;
    }
    if (status == 400 && !m_listing && m_askUsage && m_body.contains("stream_options")) {
        m_askUsage = false; // not known to all services
        send();
        return;
    }
    QString error;
    if (status >= 300 && status < 400) {
        error = u"%1 refers to another address. Enter the final address as the base URL."_s.arg(host);
    } else if (status == 401 || status == 403) {
        error = (m_service.key.isEmpty() ? u"%1 needs an API key."_s : u"%1 does not accept the API key."_s).arg(host);
    } else if (status == 404) {
        error = u"%1 does not know this address or model. Check the model, and that the base URL is complete. It often ends with /v1."_s.arg(host);
    } else if (status == 429) {
        error = u"%1 has reached a limit of your account. Wait a while, or check your plan there."_s.arg(host);
    } else if (status >= 400) {
        error = u"%1 answered with error %2."_s.arg(host).arg(status);
    } else if (reply->error() == QNetworkReply::ConnectionRefusedError) {
        error = u"Nothing answers at %1. Is the AI program running?"_s.arg(host);
    } else if (reply->error() == QNetworkReply::OperationCanceledError) {
        error = u"%1 took too long to answer."_s.arg(host);
    } else if (reply->error() != QNetworkReply::NoError) {
        error = u"The connection to %1 failed: %2"_s.arg(host, reply->errorString());
    }
    if (const QString details = m_streaming ? m_error : errorIn(answer); !details.isEmpty())
        error += (error.isEmpty() ? u"%1 reports a problem."_s.arg(host) : QString()) + u"\n\n"_s + details.left(1000);
    if (error.isEmpty() && m_listing) {
        QStringList names;
        for (const QJsonValue &model : answer["data"_L1].toArray())
            names << model["id"_L1].toString();
        names.removeAll(QString());
        names.sort(Qt::CaseInsensitive);
        if (names.isEmpty())
            error = u"%1 does not list its models. Type the name of the model."_s.arg(host);
        else
            emit models(names);
    } else if (error.isEmpty()) {
        if (!m_streaming) // the service sent all at once
            readEvent(m_body);
        if (text().isEmpty())
            error = m_cutOff ? u"The model reached its limit before it wrote an answer."_s
                             : u"%1 sent no text. Check that the base URL is complete. It often ends with /v1."_s.arg(host);
    }
    emit finished(error);
}

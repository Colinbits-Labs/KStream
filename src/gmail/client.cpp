// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "client.h"

#include "mail/labels.h"

#include <KLocalizedString>

#include <QCoroNetworkReply>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>

#include <array>
#include <memory>

using namespace Qt::StringLiterals;

namespace KStream::Gmail
{

void DeleteLater::operator()(QObject *object) const
{
    object->deleteLater();
}

namespace
{

constexpr int Unauthorized = 401;
constexpr int NotFound = 404;

/// Everything list rows, the reader and replies need; the rest of the
/// message is only fetched when it is opened.
constexpr std::array metadataHeaders{"From", "To", "Cc", "Subject", "Date", "Message-ID", "In-Reply-To", "References"};

QStringList strings(const QJsonValue &array)
{
    QStringList list;
    const QJsonArray values = array.toArray();
    for (const auto &value : values) {
        list.append(value.toString());
    }
    return list;
}

/// history.list wraps each message as {"message": {...}, "labelIds": [...]}.
QList<HistoryMessage> historyMessages(const QJsonValue &records)
{
    QList<HistoryMessage> list;
    const QJsonArray array = records.toArray();
    for (const auto &record : array) {
        const QJsonObject message = record["message"_L1].toObject();
        const QJsonValue changed = record["labelIds"_L1];
        list.append({
            .id = message["id"_L1].toString(),
            .threadId = message["threadId"_L1].toString(),
            .labelIds = strings(changed.isUndefined() ? message["labelIds"_L1] : changed),
        });
    }
    return list;
}

/// Google's error bodies look like {"error": {"code": 403, "message": "..."}}.
QString apiErrorMessage(const QByteArray &body, int status)
{
    const QJsonObject error = QJsonDocument::fromJson(body).object().value("error"_L1).toObject();
    const QString message = error.value("message"_L1).toString();
    return message.isEmpty() ? i18n("Gmail returned HTTP status %1.", status) : message;
}

}

QUrl Client::defaultBaseUrl()
{
    return QUrl(u"https://gmail.googleapis.com/gmail/v1/users/me/"_s);
}

Client::Client(QNetworkAccessManager *network, TokenSource tokens, QUrl baseUrl)
    : m_network(network)
    , m_tokens(std::move(tokens))
    , m_baseUrl(std::move(baseUrl))
{
}

QCoro::Task<Result<QJsonObject>> Client::get(QString path, QUrlQuery query)
{
    QUrl url = m_baseUrl.resolved(QUrl(path));
    url.setQuery(query);

    for (const bool forceRefresh : {false, true}) {
        const Result<QString> token = co_await m_tokens(forceRefresh);
        if (!token) {
            co_return std::unexpected(token.error());
        }
        QNetworkRequest request(url);
        request.setRawHeader("Authorization", "Bearer " + token->toUtf8());
        const std::unique_ptr<QNetworkReply, DeleteLater> reply(m_network->get(request));
        co_await reply.get();

        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == Unauthorized && !forceRefresh) {
            continue;
        }
        const QByteArray body = reply->readAll();
        if (status == 0) {
            co_return std::unexpected(Error{.kind = Error::Kind::Network, .message = reply->errorString()});
        }
        if (status >= 400) {
            const auto kind = status == Unauthorized ? Error::Kind::Auth : status == NotFound ? Error::Kind::NotFound : Error::Kind::Api;
            co_return std::unexpected(Error{.kind = kind, .message = apiErrorMessage(body, status)});
        }
        co_return QJsonDocument::fromJson(body).object();
    }
    // Only reached if the refreshed token was rejected too, which returns above.
    co_return std::unexpected(Error{.kind = Error::Kind::Auth, .message = i18n("Google rejected the access token.")});
}

QCoro::Task<Result<Profile>> Client::profile()
{
    const Result<QJsonObject> json = co_await get(u"profile"_s);
    if (!json) {
        co_return std::unexpected(json.error());
    }
    // historyId is a uint64, which Gmail sends as a string to survive JSON doubles.
    co_return Profile{
        .emailAddress = (*json)["emailAddress"_L1].toString(),
        .messagesTotal = (*json)["messagesTotal"_L1].toInteger(),
        .threadsTotal = (*json)["threadsTotal"_L1].toInteger(),
        .historyId = (*json)["historyId"_L1].toString(),
    };
}

QCoro::Task<Result<QList<QJsonObject>>> Client::labels()
{
    const Result<QJsonObject> json = co_await get(u"labels"_s);
    if (!json) {
        co_return std::unexpected(json.error());
    }
    QList<QJsonObject> labels;
    const QJsonArray all = (*json)["labels"_L1].toArray();
    for (const auto &label : all) {
        labels.append(label.toObject());
    }
    co_return labels;
}

QCoro::Task<Result<Mail::LabelCounts>> Client::labelCounts(QString id)
{
    const Result<QJsonObject> json = co_await get(u"labels/"_s + id);
    if (!json) {
        co_return std::unexpected(json.error());
    }
    co_return Mail::LabelCounts{
        .threadsTotal = (*json)["threadsTotal"_L1].toInt(),
        .threadsUnread = (*json)["threadsUnread"_L1].toInt(),
    };
}

QCoro::Task<Result<ThreadPage>> Client::threads(QStringList labelIds, QString pageToken, int maxResults)
{
    QUrlQuery query;
    for (const QString &label : std::as_const(labelIds)) {
        query.addQueryItem(u"labelIds"_s, label);
    }
    // The API documents includeSpamTrash as the switch for returning spam and trash threads.
    if (labelIds.contains(Mail::Labels::Spam) || labelIds.contains(Mail::Labels::Trash)) {
        query.addQueryItem(u"includeSpamTrash"_s, u"true"_s);
    }
    query.addQueryItem(u"maxResults"_s, QString::number(maxResults));
    if (!pageToken.isEmpty()) {
        query.addQueryItem(u"pageToken"_s, pageToken);
    }
    const Result<QJsonObject> json = co_await get(u"threads"_s, query);
    if (!json) {
        co_return std::unexpected(json.error());
    }
    ThreadPage page{.threadIds = {}, .nextPageToken = (*json)["nextPageToken"_L1].toString()};
    // An empty mailbox omits the "threads" key entirely.
    const QJsonArray threads = (*json)["threads"_L1].toArray();
    for (const auto &thread : threads) {
        page.threadIds.append(thread["id"_L1].toString());
    }
    co_return page;
}

QCoro::Task<Result<QJsonObject>> Client::thread(QString id)
{
    QUrlQuery query;
    query.addQueryItem(u"format"_s, u"metadata"_s);
    for (const char *name : metadataHeaders) {
        query.addQueryItem(u"metadataHeaders"_s, QString::fromLatin1(name));
    }
    co_return co_await get(u"threads/"_s + id, query);
}

QCoro::Task<Result<HistoryPage>> Client::history(QString startHistoryId, QString pageToken)
{
    QUrlQuery query;
    query.addQueryItem(u"startHistoryId"_s, startHistoryId);
    if (!pageToken.isEmpty()) {
        query.addQueryItem(u"pageToken"_s, pageToken);
    }
    const Result<QJsonObject> json = co_await get(u"history"_s, query);
    if (!json) {
        co_return std::unexpected(json.error());
    }
    HistoryPage page{
        .messagesAdded = {},
        .messagesDeleted = {},
        .labelsAdded = {},
        .labelsRemoved = {},
        .historyId = (*json)["historyId"_L1].toString(),
        .nextPageToken = (*json)["nextPageToken"_L1].toString(),
    };
    const QJsonArray records = (*json)["history"_L1].toArray();
    for (const auto &record : records) {
        page.messagesAdded.append(historyMessages(record["messagesAdded"_L1]));
        page.messagesDeleted.append(historyMessages(record["messagesDeleted"_L1]));
        page.labelsAdded.append(historyMessages(record["labelsAdded"_L1]));
        page.labelsRemoved.append(historyMessages(record["labelsRemoved"_L1]));
    }
    co_return page;
}
}

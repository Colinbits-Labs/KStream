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
#include <QRandomGenerator>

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

using namespace std::chrono_literals;

constexpr int Unauthorized = 401;
constexpr int NotFound = 404;
constexpr int Forbidden = 403;
constexpr int TooManyRequests = 429;
constexpr int ServerError = 500;

/// Gmail's quota cost of each method used.
namespace Cost
{
constexpr int Profile = 1;
constexpr int Labels = 1;
constexpr int Label = 1;
constexpr int Threads = 10;
constexpr int Thread = 10;
constexpr int Message = 5;
constexpr int Attachment = 5;
constexpr int History = 2;
constexpr int ModifyThread = 10;
constexpr int BatchModify = 50;
constexpr int Send = 100;
}

/// messages.batchModify takes at most this many ids per request.
constexpr qsizetype MaxBatchModifyIds = 1000;

/// Five attempts wait 1, 2, 4 and 8 seconds plus jitter in between, so a
/// request gives up after about 15 seconds.
constexpr int MaxAttempts = 5;
constexpr auto FirstBackoff = 1s;
constexpr int MaxJitterMs = 1000;

/// Everything list rows, the reader and replies need; the rest of the
/// message is only fetched when it is opened.
constexpr std::array metadataHeaders{"From", "To", "Cc", "Reply-To", "Subject", "Date", "Message-ID", "In-Reply-To", "References"};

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

/// Gmail signals rate limits with 429, or with 403 and a rate limit reason
/// (https://developers.google.com/workspace/gmail/api/guides/handle-errors).
bool isRateLimited(int status, const QByteArray &body)
{
    if (status == TooManyRequests) {
        return true;
    }
    if (status != Forbidden) {
        return false;
    }
    const QJsonObject error = QJsonDocument::fromJson(body).object().value("error"_L1).toObject();
    if (error.value("status"_L1).toString() == "RESOURCE_EXHAUSTED"_L1) {
        return true;
    }
    const QJsonArray errors = error.value("errors"_L1).toArray();
    return std::ranges::any_of(errors, [](const QJsonValue &detail) {
        const QString reason = detail["reason"_L1].toString();
        return reason == "rateLimitExceeded"_L1 || reason == "userRateLimitExceeded"_L1;
    });
}

/// Retry-After when Gmail sends it, else exponential backoff with jitter so
/// parallel requests do not retry in lockstep.
std::chrono::milliseconds retryDelay(int retry, const QNetworkReply &reply)
{
    bool ok = false;
    const int seconds = reply.rawHeader("Retry-After").toInt(&ok);
    if (ok && seconds >= 0) {
        return std::chrono::seconds(seconds);
    }
    const auto jitter = std::chrono::milliseconds(QRandomGenerator::global()->bounded(MaxJitterMs));
    return std::chrono::duration_cast<std::chrono::milliseconds>(FirstBackoff * (1U << static_cast<unsigned>(retry))) + jitter;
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

Client::Client(QNetworkAccessManager *network, TokenSource tokens, QUrl baseUrl, Timing timing)
    : m_network(network)
    , m_tokens(std::move(tokens))
    , m_baseUrl(std::move(baseUrl))
    , m_timing(std::move(timing))
    , m_quota(std::make_shared<QuotaBudget>(m_timing.clock))
{
}

void Transfer::cancel()
{
    m_cancelled = true;
    Q_EMIT cancelRequested();
}

bool Transfer::isCancelled() const
{
    return m_cancelled;
}

QCoro::Task<Result<QJsonObject>> Client::get(QString path, QUrlQuery query, int cost, QPointer<Transfer> transfer)
{
    QUrl url = m_baseUrl.resolved(QUrl(path));
    url.setQuery(query);
    co_return co_await send(std::move(url), std::nullopt, cost, std::move(transfer));
}

QCoro::Task<Result<QJsonObject>> Client::post(QString path, QJsonObject body, int cost)
{
    co_return co_await send(m_baseUrl.resolved(QUrl(path)), std::move(body), cost, {});
}

QCoro::Task<Result<QJsonObject>> Client::send(QUrl url, std::optional<QJsonObject> body, int cost, QPointer<Transfer> transfer)
{
    const QByteArray payload = body ? QJsonDocument(*body).toJson(QJsonDocument::Compact) : QByteArray();

    // A destroyed transfer counts as cancelled: whoever wanted the data is gone.
    const bool tracked = transfer;
    const auto cancelled = [&] {
        return tracked && (!transfer || transfer->isCancelled());
    };
    const Error stopped{.kind = Error::Kind::Cancelled, .message = i18n("The download was cancelled.")};

    bool refreshed = false;
    int retries = 0;
    while (true) {
        if (const auto wait = m_quota->reserve(cost); wait > 0ms) {
            co_await m_timing.sleep(wait);
        }
        const Result<QString> token = co_await m_tokens(refreshed);
        if (!token) {
            co_return std::unexpected(token.error());
        }
        if (cancelled()) {
            co_return std::unexpected(stopped);
        }
        QNetworkRequest request(url);
        request.setRawHeader("Authorization", "Bearer " + token->toUtf8());
        if (body) {
            request.setHeader(QNetworkRequest::ContentTypeHeader, u"application/json"_s);
        }
        const std::unique_ptr<QNetworkReply, DeleteLater> reply(body ? m_network->post(request, payload) : m_network->get(request));
        if (transfer) {
            QObject::connect(reply.get(), &QNetworkReply::downloadProgress, transfer, &Transfer::progress);
            QObject::connect(transfer, &Transfer::cancelRequested, reply.get(), &QNetworkReply::abort);
            QObject::connect(transfer, &QObject::destroyed, reply.get(), &QNetworkReply::abort);
        }
        co_await reply.get();
        if (cancelled()) {
            co_return std::unexpected(stopped);
        }

        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == Unauthorized && !refreshed) {
            refreshed = true;
            continue;
        }
        const QByteArray body = reply->readAll();
        if (status == 0) {
            co_return std::unexpected(Error{.kind = Error::Kind::Network, .message = reply->errorString()});
        }
        const bool rateLimited = isRateLimited(status, body);
        if ((rateLimited || status >= ServerError) && retries + 1 < MaxAttempts) {
            co_await m_timing.sleep(retryDelay(retries++, *reply));
            if (cancelled()) {
                co_return std::unexpected(stopped);
            }
            continue;
        }
        if (rateLimited) {
            co_return std::unexpected(Error{
                .kind = Error::Kind::RateLimited,
                .message = i18n("Gmail is limiting how many requests KStream can make. Try again in a minute."),
            });
        }
        if (status >= 400) {
            const auto kind = status == Unauthorized ? Error::Kind::Auth : status == NotFound ? Error::Kind::NotFound : Error::Kind::Api;
            co_return std::unexpected(Error{.kind = kind, .message = apiErrorMessage(body, status)});
        }
        co_return QJsonDocument::fromJson(body).object();
    }
}

QCoro::Task<Result<Profile>> Client::profile()
{
    const Result<QJsonObject> json = co_await get(u"profile"_s, {}, Cost::Profile);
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
    const Result<QJsonObject> json = co_await get(u"labels"_s, {}, Cost::Labels);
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
    const Result<QJsonObject> json = co_await get(u"labels/"_s + id, {}, Cost::Label);
    if (!json) {
        co_return std::unexpected(json.error());
    }
    co_return Mail::LabelCounts{
        .threadsTotal = (*json)["threadsTotal"_L1].toInt(),
        .threadsUnread = (*json)["threadsUnread"_L1].toInt(),
    };
}

QCoro::Task<Result<ThreadPage>> Client::threads(QStringList labelIds, QString search, QString pageToken, int maxResults)
{
    QUrlQuery query;
    for (const QString &label : std::as_const(labelIds)) {
        query.addQueryItem(u"labelIds"_s, label);
    }
    // The API documents includeSpamTrash as the switch for returning spam and trash threads.
    if (labelIds.contains(Mail::Labels::Spam) || labelIds.contains(Mail::Labels::Trash)) {
        query.addQueryItem(u"includeSpamTrash"_s, u"true"_s);
    }
    if (!search.isEmpty()) {
        query.addQueryItem(u"q"_s, search);
    }
    query.addQueryItem(u"maxResults"_s, QString::number(maxResults));
    if (!pageToken.isEmpty()) {
        query.addQueryItem(u"pageToken"_s, pageToken);
    }
    const Result<QJsonObject> json = co_await get(u"threads"_s, query, Cost::Threads);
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
    co_return co_await get(u"threads/"_s + id, query, Cost::Thread);
}

QCoro::Task<Result<QJsonObject>> Client::message(QString id)
{
    QUrlQuery query;
    query.addQueryItem(u"format"_s, u"full"_s);
    co_return co_await get(u"messages/"_s + id, query, Cost::Message);
}

QCoro::Task<Result<QByteArray>> Client::attachment(QString messageId, QString attachmentId, QPointer<Transfer> transfer)
{
    const Result<QJsonObject> json = co_await get(u"messages/%1/attachments/%2"_s.arg(messageId, attachmentId), {}, Cost::Attachment, transfer);
    if (!json) {
        co_return std::unexpected(json.error());
    }
    co_return QByteArray::fromBase64((*json)["data"_L1].toString().toLatin1(), QByteArray::Base64UrlEncoding);
}

QCoro::Task<Result<HistoryPage>> Client::history(QString startHistoryId, QString pageToken)
{
    QUrlQuery query;
    query.addQueryItem(u"startHistoryId"_s, startHistoryId);
    if (!pageToken.isEmpty()) {
        query.addQueryItem(u"pageToken"_s, pageToken);
    }
    const Result<QJsonObject> json = co_await get(u"history"_s, query, Cost::History);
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

QCoro::Task<Result<void>> Client::modifyThread(QString id, QStringList add, QStringList remove)
{
    const QJsonObject body{{u"addLabelIds"_s, QJsonArray::fromStringList(add)}, {u"removeLabelIds"_s, QJsonArray::fromStringList(remove)}};
    const Result<QJsonObject> json = co_await post(u"threads/%1/modify"_s.arg(id), body, Cost::ModifyThread);
    if (!json) {
        co_return std::unexpected(json.error());
    }
    co_return {};
}

QCoro::Task<Result<void>> Client::modifyMessages(QStringList ids, QStringList add, QStringList remove)
{
    for (qsizetype first = 0; first < ids.size(); first += MaxBatchModifyIds) {
        const QJsonObject body{
            {u"ids"_s, QJsonArray::fromStringList(ids.mid(first, MaxBatchModifyIds))},
            {u"addLabelIds"_s, QJsonArray::fromStringList(add)},
            {u"removeLabelIds"_s, QJsonArray::fromStringList(remove)},
        };
        const Result<QJsonObject> json = co_await post(u"messages/batchModify"_s, body, Cost::BatchModify);
        if (!json) {
            co_return std::unexpected(json.error());
        }
    }
    co_return {};
}

QCoro::Task<Result<SentMessage>> Client::sendMessage(QByteArray mime, QString threadId)
{
    QJsonObject body{{u"raw"_s, QString::fromLatin1(mime.toBase64(QByteArray::Base64UrlEncoding))}};
    if (!threadId.isEmpty()) {
        body.insert(u"threadId"_s, threadId);
    }
    const Result<QJsonObject> json = co_await post(u"messages/send"_s, body, Cost::Send);
    if (!json) {
        co_return std::unexpected(json.error());
    }
    co_return SentMessage{.id = (*json)[u"id"_s].toString(), .threadId = (*json)[u"threadId"_s].toString()};
}
}

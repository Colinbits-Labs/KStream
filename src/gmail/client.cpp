// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "client.h"

#include <KLocalizedString>

#include <QCoroNetworkReply>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>

#include <algorithm>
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
            const auto kind = status == Unauthorized ? Error::Kind::Auth : Error::Kind::Api;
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

QCoro::Task<Result<QList<Mail::Label>>> Client::userLabels()
{
    const Result<QJsonObject> json = co_await get(u"labels"_s);
    if (!json) {
        co_return std::unexpected(json.error());
    }
    QList<Mail::Label> labels;
    const QJsonArray all = (*json)["labels"_L1].toArray();
    for (const auto &value : all) {
        const QJsonObject label = value.toObject();
        if (label["type"_L1].toString() == "user"_L1) {
            labels.append({.id = label["id"_L1].toString(), .name = label["name"_L1].toString()});
        }
    }
    std::ranges::sort(labels, [](const Mail::Label &a, const Mail::Label &b) {
        return QString::localeAwareCompare(a.name, b.name) < 0;
    });
    co_return labels;
}

}

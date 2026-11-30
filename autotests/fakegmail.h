// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "gmail/client.h"
#include "gmailfixtures.h"

#include <QCoroTask>
#include <QHttpServer>
#include <QHttpServerResponse>
#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QTcpServer>

/// A local stand-in for the Gmail REST API that serves the fixtures in
/// autotests/data/ and records what it was asked.
class FakeGmail : public QObject
{
public:
    /// Query strings received by the list, get and history routes, in order.
    QList<QUrlQuery> queries;
    /// Ids requested through threads.get, in order.
    QStringList threadGets;
    /// "current" or "refresh" for each token the client asked for.
    QStringList tokenRequests;

    explicit FakeGmail(QObject *parent = nullptr)
        : QObject(parent)
        , m_tcp(new QTcpServer(this))
    {
        using namespace Qt::StringLiterals;
        using Status = QHttpServerResponse::StatusCode;

        // Only the refreshed token is accepted here, to exercise the 401 retry.
        m_server.route(u"/gmail/v1/users/me/profile"_s, [](const QHttpServerRequest &request) -> QHttpServerResponse {
            if (request.value("Authorization") != "Bearer fresh") {
                return {errorBody(u"Invalid Credentials"_s), Status::Unauthorized};
            }
            return {QJsonObject{
                {u"emailAddress"_s, u"ada@example.com"_s},
                {u"messagesTotal"_s, 1234},
                {u"threadsTotal"_s, 567},
                {u"historyId"_s, u"98765"_s},
            }};
        });
        m_server.route(u"/gmail/v1/users/me/labels"_s, [] -> QHttpServerResponse {
            const QJsonArray labels{
                QJsonObject{{u"id"_s, u"INBOX"_s}, {u"name"_s, u"INBOX"_s}, {u"type"_s, u"system"_s}},
                QJsonObject{{u"id"_s, u"Label_1"_s}, {u"name"_s, u"Bills"_s}, {u"type"_s, u"user"_s}},
            };
            return {QJsonObject{{u"labels"_s, labels}}};
        });
        // Counts are derived from the id so tests can tell labels apart.
        m_server.route(u"/gmail/v1/users/me/labels/<arg>"_s, [](const QString &id) -> QHttpServerResponse {
            if (id == u"Label_gone"_s) {
                return {errorBody(u"Requested entity was not found."_s), Status::NotFound};
            }
            const auto length = static_cast<int>(id.size());
            return {QJsonObject{{u"id"_s, id}, {u"threadsTotal"_s, length * 10}, {u"threadsUnread"_s, length}}};
        });
        m_server.route(u"/gmail/v1/users/me/threads"_s, [this](const QHttpServerRequest &request) -> QHttpServerResponse {
            queries.append(request.query());
            const bool secondPage = request.query().queryItemValue(u"pageToken"_s) == u"page-2"_s;
            return {gmailFixture(secondPage ? u"threads-page2.json"_s : u"threads-page1.json"_s)};
        });
        // Every id gets the fixture thread under its own id, except "deleted".
        m_server.route(u"/gmail/v1/users/me/threads/<arg>"_s, [this](const QString &id, const QHttpServerRequest &request) -> QHttpServerResponse {
            queries.append(request.query());
            threadGets.append(id);
            if (id == u"deleted"_s) {
                return {errorBody(u"Requested entity was not found."_s), Status::NotFound};
            }
            QJsonObject thread = gmailFixture(u"thread.json"_s);
            thread.insert(u"id"_s, id);
            return {thread};
        });
        m_server.route(u"/gmail/v1/users/me/history"_s, [this](const QHttpServerRequest &request) -> QHttpServerResponse {
            queries.append(request.query());
            if (request.query().queryItemValue(u"startHistoryId"_s) == u"1"_s) {
                return {errorBody(u"Requested entity was not found."_s), Status::NotFound};
            }
            return {gmailFixture(u"history.json"_s)};
        });
        m_server.route(u"/gmail/v1/users/me/drafts"_s, [] -> QHttpServerResponse {
            return {errorBody(u"Quota exceeded for quota metric"_s), Status::Forbidden};
        });

        if (!m_tcp->listen(QHostAddress::LocalHost) || !m_server.bind(m_tcp)) {
            qFatal("fake Gmail server could not listen");
        }
    }

    [[nodiscard]] KStream::Gmail::Client client()
    {
        using namespace Qt::StringLiterals;
        const QUrl base(u"http://127.0.0.1:%1/gmail/v1/users/me/"_s.arg(m_tcp->serverPort()));
        // A plain lambda forwarding to a member coroutine, as Account does: a
        // capturing coroutine lambda would dangle once the closure is copied.
        return {&m_network,
                [this](bool forceRefresh) {
                    return token(forceRefresh);
                },
                base};
    }

    [[nodiscard]] QNetworkAccessManager *network()
    {
        return &m_network;
    }

    void clear()
    {
        queries.clear();
        threadGets.clear();
        tokenRequests.clear();
    }

private:
    QHttpServer m_server;
    QTcpServer *m_tcp;
    QNetworkAccessManager m_network;

    QCoro::Task<KStream::Gmail::Result<QString>> token(bool forceRefresh)
    {
        using namespace Qt::StringLiterals;
        tokenRequests.append(forceRefresh ? u"refresh"_s : u"current"_s);
        co_return forceRefresh ? u"fresh"_s : u"stale"_s;
    }

    static QJsonObject errorBody(const QString &message)
    {
        using namespace Qt::StringLiterals;
        return {{u"error"_s, QJsonObject{{u"message"_s, message}}}};
    }
};

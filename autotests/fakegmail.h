// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "gmail/client.h"
#include "gmailfixtures.h"

#include <QCoroTask>
#include <QHttpHeaders>
#include <QHttpServer>
#include <QHttpServerResponse>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QTcpServer>

#include <chrono>

/// A local stand-in for the Gmail REST API that serves the fixtures in
/// autotests/data/ and records what it was asked. Its clients run on a fake
/// clock that only moves when they sleep, so pacing and backoff take no real
/// time.
class FakeGmail : public QObject
{
public:
    /// The contents served for attachment @p id: a megabyte, so downloads
    /// report progress.
    [[nodiscard]] static QByteArray attachment(const QString &id)
    {
        constexpr qsizetype Megabyte = qsizetype{1024} * 1024;
        return id.toUtf8().repeated(Megabyte / id.size());
    }

    /// Attachment ids downloaded, in order.
    QStringList attachmentsServed;
    /// Query strings received by the list, get and history routes, in order.
    QList<QUrlQuery> queries;
    /// Ids requested through threads.get, in order.
    QStringList threadGets;
    /// "current" or "refresh" for each token the client asked for.
    QStringList tokenRequests;
    /// Every delay a client slept for, pacing and backoff alike, in order.
    QList<std::chrono::milliseconds> sleeps;
    /// How many more requests to flaky/<kind> fail before one succeeds.
    int failuresLeft = 0;
    /// Sent as Retry-After with flaky failures when not empty.
    QByteArray retryAfter;
    /// How many more threads.list requests for a later page fail. A 400 is
    /// never retried, so each failure is one request.
    int pageFailuresLeft = 0;

    /// A POST request, by its path below the user's API root.
    struct Post {
        QString path;
        QJsonObject body;
    };
    /// Label changes and sent messages received, in order.
    QList<Post> posts;
    /// How many more label changes or sends fail, with a 400 that is never retried.
    int modifyFailuresLeft = 0;

    explicit FakeGmail(QObject *parent = nullptr)
        : QObject(parent)
        , m_tcp(new QTcpServer(this))
    {
        using namespace Qt::StringLiterals;
        using Status = QHttpServerResponse::StatusCode;
        using Method = QHttpServerRequest::Method;

        // Before the GET routes, which take any method and would claim
        // messages/batchModify as a message id. Like the profile, only the
        // refreshed token is accepted, so POSTs go through the 401 retry too.
        const auto modify = [this](const QString &path, const QHttpServerRequest &request, QHttpServerResponse success) -> QHttpServerResponse {
            if (request.value("Authorization") != "Bearer fresh") {
                return {errorBody(u"Invalid Credentials"_s), Status::Unauthorized};
            }
            posts.append({.path = path, .body = QJsonDocument::fromJson(request.body()).object()});
            if (modifyFailuresLeft > 0) {
                --modifyFailuresLeft;
                return {errorBody(u"Invalid label: Label_gone"_s), Status::BadRequest};
            }
            return success;
        };
        m_server.route(u"/gmail/v1/users/me/threads/<arg>/modify"_s, Method::Post, [modify](const QString &id, const QHttpServerRequest &request) {
            return modify(u"threads/%1/modify"_s.arg(id), request, QHttpServerResponse(QJsonObject{{u"id"_s, id}}));
        });
        // Gmail answers batchModify with an empty body.
        m_server.route(u"/gmail/v1/users/me/messages/batchModify"_s, Method::Post, [modify](const QHttpServerRequest &request) {
            return modify(u"messages/batchModify"_s, request, QHttpServerResponse(Status::NoContent));
        });

        // Sent mail is filed in the thread it names or a new one, which
        // threads.get then serves.
        m_server.route(u"/gmail/v1/users/me/messages/send"_s, Method::Post, [modify](const QHttpServerRequest &request) {
            const QString threadId = QJsonDocument::fromJson(request.body()).object().value(u"threadId"_s).toString(u"sent-thread"_s);
            return modify(u"messages/send"_s,
                          request,
                          QHttpServerResponse(QJsonObject{{u"id"_s, u"sent-1"_s}, {u"threadId"_s, threadId}, {u"labelIds"_s, QJsonArray{u"SENT"_s}}}));
        });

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
            const QString pageToken = request.query().queryItemValue(u"pageToken"_s);
            if (!pageToken.isEmpty() && pageFailuresLeft > 0) {
                --pageFailuresLeft;
                return {errorBody(u"Invalid pageToken"_s), Status::BadRequest};
            }
            const bool secondPage = pageToken == u"page-2"_s;
            QJsonObject page = gmailFixture(secondPage ? u"threads-page2.json"_s : u"threads-page1.json"_s);
            if (!request.query().hasQueryItem(u"q"_s)) {
                return {page};
            }
            // A search finds the same pages under "found-" ids, so its results
            // are threads no mailbox has loaded.
            QJsonArray found;
            const QJsonArray threads = page[u"threads"_s].toArray();
            for (const auto &thread : threads) {
                found.append(QJsonObject{{u"id"_s, QString(u"found-"_s + thread[u"id"_s].toString())}});
            }
            page.insert(u"threads"_s, found);
            return {page};
        });
        // Every id gets the fixture thread under its own id, except "deleted".
        // Other threads' message ids start with their thread id, so that
        // message ids are unique across threads, as in Gmail.
        m_server.route(u"/gmail/v1/users/me/threads/<arg>"_s, [this](const QString &id, const QHttpServerRequest &request) -> QHttpServerResponse {
            queries.append(request.query());
            threadGets.append(id);
            if (id == u"deleted"_s) {
                return {errorBody(u"Requested entity was not found."_s), Status::NotFound};
            }
            QJsonObject thread = gmailFixture(u"thread.json"_s);
            if (id != thread[u"id"_s].toString()) {
                QJsonArray messages;
                const QJsonArray fixture = thread[u"messages"_s].toArray();
                for (const auto &value : fixture) {
                    QJsonObject message = value.toObject();
                    message.insert(u"id"_s, QString(id + u'-' + message[u"id"_s].toString()));
                    message.insert(u"threadId"_s, id);
                    messages.append(message);
                }
                thread.insert(u"messages"_s, messages);
            }
            thread.insert(u"id"_s, id);
            return {thread};
        });
        // Every id gets message-full.json.
        m_server.route(u"/gmail/v1/users/me/messages/<arg>"_s, [this](const QString &id, const QHttpServerRequest &request) -> QHttpServerResponse {
            queries.append(request.query());
            QJsonObject message = gmailFixture(u"message-full.json"_s);
            message.insert(u"id"_s, id);
            return {message};
        });
        m_server.route(u"/gmail/v1/users/me/messages/<arg>/attachments/<arg>"_s, [this](const QString &, const QString &id) -> QHttpServerResponse {
            attachmentsServed.append(id);
            const QByteArray data = attachment(id);
            return {QJsonObject{{u"size"_s, data.size()},
                                {u"data"_s, QString::fromLatin1(data.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals))}}};
        });
        // startHistoryId=1 has expired; "paged" continues on a second page,
        // where a message arrives in the "deleted" thread.
        m_server.route(u"/gmail/v1/users/me/history"_s, [this](const QHttpServerRequest &request) -> QHttpServerResponse {
            queries.append(request.query());
            const QString start = request.query().queryItemValue(u"startHistoryId"_s);
            if (start == u"1"_s) {
                return {errorBody(u"Requested entity was not found."_s), Status::NotFound};
            }
            if (request.query().queryItemValue(u"pageToken"_s) == u"hist-2"_s) {
                const QJsonObject message{{u"id"_s, u"18c0ffee0000b001"_s}, {u"threadId"_s, u"deleted"_s}, {u"labelIds"_s, QJsonArray{u"INBOX"_s}}};
                const QJsonObject record{{u"id"_s, u"98770"_s}, {u"messagesAdded"_s, QJsonArray{QJsonObject{{u"message"_s, message}}}}};
                return {QJsonObject{{u"history"_s, QJsonArray{record}}, {u"historyId"_s, u"98770"_s}}};
            }
            QJsonObject page = gmailFixture(u"history.json"_s);
            if (start == u"paged"_s) {
                page.insert(u"nextPageToken"_s, u"hist-2"_s);
            }
            return {page};
        });
        m_server.route(u"/gmail/v1/users/me/drafts"_s, [] -> QHttpServerResponse {
            return {errorBody(u"Request had insufficient authentication scopes."_s), Status::Forbidden};
        });
        // Fails the next failuresLeft requests as <kind> says: "429", "403"
        // (a rate limit reason) or "503".
        m_server.route(u"/gmail/v1/users/me/flaky/<arg>"_s, [this](const QString &kind, const QHttpServerRequest &request) -> QHttpServerResponse {
            queries.append(request.query());
            if (failuresLeft == 0) {
                return {QJsonObject{{u"ok"_s, true}}};
            }
            --failuresLeft;
            QJsonObject error{{u"message"_s, u"Quota exceeded for quota metric 'Total Query Cost'"_s}};
            auto status = Status::ServiceUnavailable;
            if (kind == u"429"_s) {
                status = Status::TooManyRequests;
            } else if (kind == u"403"_s) {
                status = Status::Forbidden;
                error.insert(u"errors"_s, QJsonArray{QJsonObject{{u"reason"_s, u"userRateLimitExceeded"_s}}});
            }
            QHttpServerResponse response(QJsonObject{{u"error"_s, error}}, status);
            if (!retryAfter.isEmpty()) {
                QHttpHeaders headers = response.headers();
                headers.append("Retry-After", retryAfter);
                response.setHeaders(headers);
            }
            return response;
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
                base,
                {.clock =
                     [this] {
                         return m_now;
                     },
                 .sleep =
                     [this](std::chrono::milliseconds delay) {
                         return sleep(delay);
                     }}};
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
        sleeps.clear();
        failuresLeft = 0;
        retryAfter.clear();
        pageFailuresLeft = 0;
        posts.clear();
        modifyFailuresLeft = 0;
    }

private:
    QHttpServer m_server;
    QTcpServer *m_tcp;
    QNetworkAccessManager m_network;
    std::chrono::steady_clock::time_point m_now;

    QCoro::Task<> sleep(std::chrono::milliseconds delay)
    {
        sleeps.append(delay);
        m_now += delay;
        co_return;
    }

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

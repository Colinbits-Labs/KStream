// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "gmail/client.h"
#include "gmail/clientcredentials.h"
#include "gmailfixtures.h"

#include <QCoroTask>
#include <QHttpServer>
#include <QHttpServerResponse>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QTcpServer>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace KStream;

namespace
{

QJsonObject errorBody(const QString &message)
{
    QJsonObject error;
    error.insert(u"message"_s, message);
    QJsonObject body;
    body.insert(u"error"_s, error);
    return body;
}

}

class GmailClientTest : public QObject
{
    Q_OBJECT

private:
    QHttpServer m_server;
    QTcpServer *m_tcp = nullptr;
    QNetworkAccessManager m_network;
    QStringList m_tokenRequests;
    /// Query strings the fake server received, in order.
    QList<QUrlQuery> m_queries;

    [[nodiscard]] Gmail::Client client()
    {
        const QUrl base(u"http://127.0.0.1:%1/gmail/v1/users/me/"_s.arg(m_tcp->serverPort()));
        // A plain lambda forwarding to a member coroutine, as Account does: a
        // capturing coroutine lambda would dangle once the closure is copied.
        return {&m_network,
                [this](bool forceRefresh) {
                    return token(forceRefresh);
                },
                base};
    }

    QCoro::Task<Gmail::Result<QString>> token(bool forceRefresh)
    {
        m_tokenRequests.append(forceRefresh ? u"refresh"_s : u"current"_s);
        co_return forceRefresh ? u"fresh"_s : u"stale"_s;
    }

private Q_SLOTS:
    void initTestCase()
    {
        // The profile endpoint only accepts the refreshed token, to exercise the 401 retry.
        m_server.route(u"/gmail/v1/users/me/profile"_s, [](const QHttpServerRequest &request) -> QHttpServerResponse {
            if (request.value("Authorization") != "Bearer fresh") {
                return {errorBody(u"Invalid Credentials"_s), QHttpServerResponse::StatusCode::Unauthorized};
            }
            QJsonObject profile;
            profile.insert(u"emailAddress"_s, u"ada@example.com"_s);
            profile.insert(u"messagesTotal"_s, 1234);
            profile.insert(u"threadsTotal"_s, 567);
            profile.insert(u"historyId"_s, u"98765"_s);
            return {profile};
        });
        m_server.route(u"/gmail/v1/users/me/labels"_s, [] -> QHttpServerResponse {
            const QJsonArray labels{
                QJsonObject{{u"id"_s, u"INBOX"_s}, {u"name"_s, u"INBOX"_s}, {u"type"_s, u"system"_s}},
                QJsonObject{{u"id"_s, u"Label_1"_s}, {u"name"_s, u"Bills"_s}, {u"type"_s, u"user"_s}},
            };
            return {QJsonObject{{u"labels"_s, labels}}};
        });
        m_server.route(u"/gmail/v1/users/me/threads"_s, [this](const QHttpServerRequest &request) -> QHttpServerResponse {
            m_queries.append(request.query());
            const bool secondPage = request.query().queryItemValue(u"pageToken"_s) == u"page-2"_s;
            return {gmailFixture(secondPage ? u"threads-page2.json"_s : u"threads-page1.json"_s)};
        });
        m_server.route(u"/gmail/v1/users/me/threads/<arg>"_s, [this](const QString &id, const QHttpServerRequest &request) -> QHttpServerResponse {
            m_queries.append(request.query());
            if (id != u"18c0ffee0000a001"_s) {
                return {errorBody(u"Requested entity was not found."_s), QHttpServerResponse::StatusCode::NotFound};
            }
            return {gmailFixture(u"thread.json"_s)};
        });
        m_server.route(u"/gmail/v1/users/me/history"_s, [this](const QHttpServerRequest &request) -> QHttpServerResponse {
            m_queries.append(request.query());
            if (request.query().queryItemValue(u"startHistoryId"_s) == u"1"_s) {
                return {errorBody(u"Requested entity was not found."_s), QHttpServerResponse::StatusCode::NotFound};
            }
            return {gmailFixture(u"history.json"_s)};
        });
        m_server.route(u"/gmail/v1/users/me/drafts"_s, [] -> QHttpServerResponse {
            return {errorBody(u"Quota exceeded for quota metric"_s), QHttpServerResponse::StatusCode::Forbidden};
        });
        m_tcp = new QTcpServer(this);
        QVERIFY(m_tcp->listen(QHostAddress::LocalHost));
        QVERIFY(m_server.bind(m_tcp));
    }

    void init()
    {
        m_tokenRequests.clear();
        m_queries.clear();
    }

    void retriesOnceWithRefreshedToken()
    {
        auto c = client();
        const auto profile = QCoro::waitFor(c.profile());
        QVERIFY(profile.has_value());
        QCOMPARE(profile->emailAddress, u"ada@example.com"_s);
        QCOMPARE(profile->threadsTotal, 567);
        QCOMPARE(profile->historyId, u"98765"_s);
        QCOMPARE(m_tokenRequests, (QStringList{u"current"_s, u"refresh"_s}));
    }

    void labelsReturnsEveryLabel()
    {
        auto c = client();
        const auto labels = QCoro::waitFor(c.labels());
        QVERIFY(labels.has_value());
        QCOMPARE(labels->size(), 2);
        QCOMPARE(labels->at(0)[u"type"_s].toString(), u"system"_s);
        QCOMPARE(labels->at(1)[u"name"_s].toString(), u"Bills"_s);
    }

    void threadsFollowsPageTokens()
    {
        auto c = client();
        const auto first = QCoro::waitFor(c.threads(u"INBOX"_s, {}, 2));
        QVERIFY(first.has_value());
        QCOMPARE(first->threadIds, (QStringList{u"18c0ffee0000a001"_s, u"18c0ffee0000a000"_s}));
        QCOMPARE(first->nextPageToken, u"page-2"_s);
        QCOMPARE(m_queries.at(0).queryItemValue(u"labelIds"_s), u"INBOX"_s);
        QCOMPARE(m_queries.at(0).queryItemValue(u"maxResults"_s), u"2"_s);
        QVERIFY(!m_queries.at(0).hasQueryItem(u"pageToken"_s));

        const auto second = QCoro::waitFor(c.threads(u"INBOX"_s, first->nextPageToken, 2));
        QVERIFY(second.has_value());
        QCOMPARE(second->threadIds, QStringList{u"18c0ffee00009fff"_s});
        QVERIFY(second->nextPageToken.isEmpty());
    }

    void threadAsksForMetadataOnly()
    {
        auto c = client();
        const auto thread = QCoro::waitFor(c.thread(u"18c0ffee0000a001"_s));
        QVERIFY(thread.has_value());
        QCOMPARE(*thread, gmailFixture(u"thread.json"_s));
        QCOMPARE(m_queries.at(0).queryItemValue(u"format"_s), u"metadata"_s);
        const QStringList headers = m_queries.at(0).allQueryItemValues(u"metadataHeaders"_s);
        for (const auto &name : {u"From"_s, u"To"_s, u"Subject"_s, u"Message-ID"_s, u"References"_s}) {
            QVERIFY2(headers.contains(name), qPrintable(name));
        }
    }

    void missingThreadIsNotFound()
    {
        auto c = client();
        const auto thread = QCoro::waitFor(c.thread(u"deleted"_s));
        QVERIFY(!thread.has_value());
        QCOMPARE(thread.error().kind, Gmail::Error::Kind::NotFound);
    }

    void historyFlattensRecords()
    {
        auto c = client();
        const auto page = QCoro::waitFor(c.history(u"98760"_s, {}));
        QVERIFY(page.has_value());
        QCOMPARE(m_queries.at(0).queryItemValue(u"startHistoryId"_s), u"98760"_s);
        QCOMPARE(page->historyId, u"98763"_s);
        QVERIFY(page->nextPageToken.isEmpty());

        QCOMPARE(page->messagesAdded.size(), 1);
        QCOMPARE(page->messagesAdded.at(0).id, u"18c0ffee0000a003"_s);
        QCOMPARE(page->messagesAdded.at(0).labelIds, (QStringList{u"INBOX"_s, u"UNREAD"_s}));
        // Label changes carry the labels that changed, not the message's full set.
        QCOMPARE(page->labelsRemoved.at(0).labelIds, QStringList{u"INBOX"_s});
        QCOMPARE(page->labelsAdded.at(0).labelIds, QStringList{u"STARRED"_s});
        QCOMPARE(page->labelsAdded.at(0).threadId, u"18c0ffee0000a001"_s);
        QCOMPARE(page->messagesDeleted.at(0).id, u"18c0ffee00009fff"_s);
    }

    void expiredHistoryIdIsNotFound()
    {
        auto c = client();
        const auto page = QCoro::waitFor(c.history(u"1"_s, {}));
        QVERIFY(!page.has_value());
        QCOMPARE(page.error().kind, Gmail::Error::Kind::NotFound);
    }

    void apiErrorCarriesGoogleMessage()
    {
        auto c = client();
        const auto result = QCoro::waitFor(c.get(u"drafts"_s));
        QVERIFY(!result.has_value());
        QCOMPARE(result.error().kind, Gmail::Error::Kind::Api);
        QCOMPARE(result.error().message, u"Quota exceeded for quota metric"_s);
    }

    void networkErrorWhenServerIsGone()
    {
        Gmail::Client c(
            &m_network,
            [](bool) -> QCoro::Task<Gmail::Result<QString>> {
                co_return u"token"_s;
            },
            QUrl(u"http://127.0.0.1:1/"_s));
        const auto result = QCoro::waitFor(c.get(u"profile"_s));
        QVERIFY(!result.has_value());
        QCOMPARE(result.error().kind, Gmail::Error::Kind::Network);
    }

    void parsesConsoleClientFile_data()
    {
        QTest::addColumn<QByteArray>("json");
        QTest::addColumn<bool>("valid");
        QTest::newRow("desktop") << R"({"installed":{"client_id":"id.apps.googleusercontent.com","client_secret":"s"}})"_ba << true;
        QTest::newRow("web") << R"({"web":{"client_id":"id","client_secret":"s"}})"_ba << true;
        QTest::newRow("no secret") << R"({"installed":{"client_id":"id"}})"_ba << false;
        QTest::newRow("not json") << "client_id=id"_ba << false;
    }

    void parsesConsoleClientFile()
    {
        QFETCH(QByteArray, json);
        QFETCH(bool, valid);
        const auto credentials = Gmail::ClientCredentials::fromJson(json);
        QCOMPARE(credentials.has_value(), valid);
        if (!valid) {
            QCOMPARE(credentials.error().kind, Gmail::Error::Kind::Configuration);
        }
    }
};

QTEST_GUILESS_MAIN(GmailClientTest)
#include "gmailclienttest.moc"

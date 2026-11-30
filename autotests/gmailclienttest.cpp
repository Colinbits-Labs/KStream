// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "gmail/client.h"
#include "gmail/clientcredentials.h"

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

QJsonObject label(const QString &id, const QString &name, const QString &type)
{
    QJsonObject label;
    label.insert(u"id"_s, id);
    label.insert(u"name"_s, name);
    label.insert(u"type"_s, type);
    return label;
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
            QJsonArray labels;
            labels.append(label(u"INBOX"_s, u"INBOX"_s, u"system"_s));
            labels.append(label(u"Label_2"_s, u"Travel"_s, u"user"_s));
            labels.append(label(u"Label_1"_s, u"Bills"_s, u"user"_s));
            QJsonObject body;
            body.insert(u"labels"_s, labels);
            return {body};
        });
        m_server.route(u"/gmail/v1/users/me/threads"_s, [] -> QHttpServerResponse {
            return {errorBody(u"Quota exceeded for quota metric"_s), QHttpServerResponse::StatusCode::Forbidden};
        });
        m_tcp = new QTcpServer(this);
        QVERIFY(m_tcp->listen(QHostAddress::LocalHost));
        QVERIFY(m_server.bind(m_tcp));
    }

    void init()
    {
        m_tokenRequests.clear();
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

    void userLabelsSkipsSystemLabelsAndSorts()
    {
        auto c = client();
        const auto labels = QCoro::waitFor(c.userLabels());
        QVERIFY(labels.has_value());
        QCOMPARE(labels->size(), 2);
        QCOMPARE(labels->at(0).name, u"Bills"_s);
        QCOMPARE(labels->at(1).id, u"Label_2"_s);
    }

    void apiErrorCarriesGoogleMessage()
    {
        auto c = client();
        const auto result = QCoro::waitFor(c.get(u"threads"_s));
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

// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fakegmail.h"
#include "gmail/client.h"
#include "gmail/clientcredentials.h"

#include <QSignalSpy>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace KStream;
using namespace std::chrono_literals;

class GmailClientTest : public QObject
{
    Q_OBJECT

private:
    FakeGmail m_gmail;

    [[nodiscard]] Gmail::Client client()
    {
        return m_gmail.client();
    }

private Q_SLOTS:
    void init()
    {
        m_gmail.clear();
    }

    void retriesOnceWithRefreshedToken()
    {
        auto c = client();
        const auto profile = QCoro::waitFor(c.profile());
        QVERIFY(profile.has_value());
        QCOMPARE(profile->emailAddress, u"ada@example.com"_s);
        QCOMPARE(profile->threadsTotal, 567);
        QCOMPARE(profile->historyId, u"98765"_s);
        QCOMPARE(m_gmail.tokenRequests, (QStringList{u"current"_s, u"refresh"_s}));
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

    void messageComesWithItsParts()
    {
        auto c = client();
        const auto message = QCoro::waitFor(c.message(u"18c0ffee0000a001"_s));
        QVERIFY(message.has_value());
        QCOMPARE((*message)[u"payload"_s][u"mimeType"_s].toString(), u"multipart/mixed"_s);
        QCOMPARE(m_gmail.queries.at(0).queryItemValue(u"format"_s), u"full"_s);
    }

    void attachmentDownloadsWithProgress()
    {
        auto c = client();
        Gmail::Transfer transfer;
        QSignalSpy progress(&transfer, &Gmail::Transfer::progress);
        const auto data = QCoro::waitFor(c.attachment(u"m"_s, u"ANGjdJ-itinerary"_s, &transfer));
        QVERIFY(data.has_value());
        QCOMPARE(*data, FakeGmail::attachment(u"ANGjdJ-itinerary"_s));
        QVERIFY(!progress.isEmpty());
        QCOMPARE(progress.constLast().at(0), progress.constLast().at(1));
    }

    void cancelledDownloadsStop()
    {
        auto c = client();
        const qsizetype served = m_gmail.attachmentsServed.size();
        Gmail::Transfer before;
        before.cancel();
        const auto early = QCoro::waitFor(c.attachment(u"m"_s, u"a"_s, &before));
        QCOMPARE(early.error().kind, Gmail::Error::Kind::Cancelled);
        QCOMPARE(m_gmail.attachmentsServed.size(), served);

        Gmail::Transfer during;
        connect(&during, &Gmail::Transfer::progress, &during, &Gmail::Transfer::cancel);
        const auto late = QCoro::waitFor(c.attachment(u"m"_s, u"a"_s, &during));
        QCOMPARE(late.error().kind, Gmail::Error::Kind::Cancelled);
    }

    void threadsFollowsPageTokens()
    {
        auto c = client();
        const auto first = QCoro::waitFor(c.threads({u"INBOX"_s}, {}, {}, 2));
        QVERIFY(first.has_value());
        QCOMPARE(first->threadIds, (QStringList{u"18c0ffee0000a001"_s, u"18c0ffee0000a000"_s}));
        QCOMPARE(first->nextPageToken, u"page-2"_s);
        QCOMPARE(m_gmail.queries.at(0).queryItemValue(u"labelIds"_s), u"INBOX"_s);
        QCOMPARE(m_gmail.queries.at(0).queryItemValue(u"maxResults"_s), u"2"_s);
        QVERIFY(!m_gmail.queries.at(0).hasQueryItem(u"pageToken"_s));
        QVERIFY(!m_gmail.queries.at(0).hasQueryItem(u"includeSpamTrash"_s));

        const auto second = QCoro::waitFor(c.threads({u"INBOX"_s}, {}, first->nextPageToken, 2));
        QVERIFY(second.has_value());
        QCOMPARE(second->threadIds, QStringList{u"18c0ffee00009fff"_s});
        QVERIFY(second->nextPageToken.isEmpty());
    }

    void threadsAsksForEveryLabel()
    {
        auto c = client();
        QVERIFY(QCoro::waitFor(c.threads({u"INBOX"_s, u"CATEGORY_SOCIAL"_s}, {}, {}, 25)).has_value());
        QCOMPARE(m_gmail.queries.at(0).allQueryItemValues(u"labelIds"_s), (QStringList{u"INBOX"_s, u"CATEGORY_SOCIAL"_s}));

        QVERIFY(QCoro::waitFor(c.threads({}, {}, {}, 25)).has_value());
        QVERIFY(!m_gmail.queries.at(1).hasQueryItem(u"labelIds"_s));
    }

    void threadsIncludesSpamAndTrashWhenAskedFor()
    {
        auto c = client();
        QVERIFY(QCoro::waitFor(c.threads({u"TRASH"_s}, {}, {}, 25)).has_value());
        QCOMPARE(m_gmail.queries.at(0).queryItemValue(u"includeSpamTrash"_s), u"true"_s);
    }

    void labelCountsReadsThreadCounts()
    {
        auto c = client();
        const auto counts = QCoro::waitFor(c.labelCounts(u"INBOX"_s));
        QVERIFY(counts.has_value());
        QCOMPARE(*counts, (Mail::LabelCounts{.threadsTotal = 50, .threadsUnread = 5}));
    }

    void threadAsksForMetadataOnly()
    {
        auto c = client();
        const auto thread = QCoro::waitFor(c.thread(u"18c0ffee0000a001"_s));
        QVERIFY(thread.has_value());
        QCOMPARE(*thread, gmailFixture(u"thread.json"_s));
        QCOMPARE(m_gmail.queries.at(0).queryItemValue(u"format"_s), u"metadata"_s);
        const QStringList headers = m_gmail.queries.at(0).allQueryItemValues(u"metadataHeaders"_s);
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
        QCOMPARE(m_gmail.queries.at(0).queryItemValue(u"startHistoryId"_s), u"98760"_s);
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

    void modifyThreadPostsLabelChanges()
    {
        auto c = client();
        QVERIFY(QCoro::waitFor(c.modifyThread(u"t1"_s, {u"STARRED"_s}, {u"INBOX"_s, u"UNREAD"_s})).has_value());
        QCOMPARE(m_gmail.posts.size(), 1);
        QCOMPARE(m_gmail.posts.at(0).path, u"threads/t1/modify"_s);
        const QJsonObject body{{u"addLabelIds"_s, QJsonArray{u"STARRED"_s}}, {u"removeLabelIds"_s, QJsonArray{u"INBOX"_s, u"UNREAD"_s}}};
        QCOMPARE(m_gmail.posts.at(0).body, body);
        // The body is sent again with the refreshed token.
        QCOMPARE(m_gmail.tokenRequests, (QStringList{u"current"_s, u"refresh"_s}));
    }

    void sendMessagePostsRawMime()
    {
        auto c = client();
        const QByteArray mime = "From: ada@example.com\r\nTo: bob@example.org\r\nSubject: ??????\r\n\r\nHi\r\n";
        const auto sent = QCoro::waitFor(c.sendMessage(mime, {}));
        QVERIFY(sent.has_value());
        QCOMPARE(sent->id, u"sent-1"_s);
        QCOMPARE(sent->threadId, u"sent-thread"_s);
        QCOMPARE(m_gmail.posts.size(), 1);
        QCOMPARE(m_gmail.posts.at(0).path, u"messages/send"_s);
        // A run of "?" encodes to "/" in standard base64, which URLs cannot carry.
        QVERIFY(mime.toBase64().contains('/'));
        const QString raw = m_gmail.posts.at(0).body[u"raw"_s].toString();
        QVERIFY(!raw.contains(u'/'));
        QCOMPARE(QByteArray::fromBase64(raw.toLatin1(), QByteArray::Base64UrlEncoding), mime);
        QVERIFY(!m_gmail.posts.at(0).body.contains(u"threadId"_s));
    }

    void sendMessageNamesItsThread()
    {
        auto c = client();
        const auto sent = QCoro::waitFor(c.sendMessage("Subject: Re: Lunch\r\n\r\nYes\r\n", u"t1"_s));
        QVERIFY(sent.has_value());
        QCOMPARE(sent->threadId, u"t1"_s);
        QCOMPARE(m_gmail.posts.at(0).body[u"threadId"_s].toString(), u"t1"_s);
    }

    void modifyMessagesTakesAThousandIdsPerRequest()
    {
        QStringList ids;
        for (int i = 0; i < 1001; ++i) {
            ids.append(u"m"_s + QString::number(i));
        }
        auto c = client();
        QVERIFY(QCoro::waitFor(c.modifyMessages(ids, {u"TRASH"_s}, {u"INBOX"_s})).has_value());
        QCOMPARE(m_gmail.posts.size(), 2);
        for (const auto &post : std::as_const(m_gmail.posts)) {
            QCOMPARE(post.path, u"messages/batchModify"_s);
            QCOMPARE(post.body[u"addLabelIds"_s].toArray(), QJsonArray{u"TRASH"_s});
            QCOMPARE(post.body[u"removeLabelIds"_s].toArray(), QJsonArray{u"INBOX"_s});
        }
        QCOMPARE(m_gmail.posts.at(0).body[u"ids"_s].toArray().size(), 1000);
        QCOMPARE(m_gmail.posts.at(1).body[u"ids"_s].toArray(), QJsonArray{u"m1000"_s});
    }

    void refusedModifyIsAnApiError()
    {
        m_gmail.modifyFailuresLeft = 1;
        auto c = client();
        const auto result = QCoro::waitFor(c.modifyMessages({u"m0"_s}, {}, {u"UNREAD"_s}));
        QVERIFY(!result.has_value());
        QCOMPARE(result.error().kind, Gmail::Error::Kind::Api);
        QCOMPARE(result.error().message, u"Invalid label: Label_gone"_s);
        QCOMPARE(m_gmail.posts.size(), 1);
    }

    void apiErrorCarriesGoogleMessage()
    {
        auto c = client();
        const auto result = QCoro::waitFor(c.get(u"drafts"_s, {}, 1));
        QVERIFY(!result.has_value());
        QCOMPARE(result.error().kind, Gmail::Error::Kind::Api);
        QCOMPARE(result.error().message, u"Request had insufficient authentication scopes."_s);
        QVERIFY(m_gmail.sleeps.isEmpty());
    }

    void rateLimitIsRetried_data()
    {
        QTest::addColumn<QString>("kind");
        QTest::newRow("429") << u"429"_s;
        QTest::newRow("403 userRateLimitExceeded") << u"403"_s;
        QTest::newRow("503") << u"503"_s;
    }

    void rateLimitIsRetried()
    {
        QFETCH(QString, kind);
        m_gmail.failuresLeft = 2;
        auto c = client();
        const auto result = QCoro::waitFor(c.get(u"flaky/"_s + kind, {}, 1));
        QVERIFY(result.has_value());
        QCOMPARE(m_gmail.queries.size(), 3);
        // Exponential: about 1 s, then about 2 s, each with under 1 s of jitter.
        QCOMPARE(m_gmail.sleeps.size(), 2);
        QVERIFY(m_gmail.sleeps.at(0) >= 1s && m_gmail.sleeps.at(0) < 2s);
        QVERIFY(m_gmail.sleeps.at(1) >= 2s && m_gmail.sleeps.at(1) < 3s);
    }

    void retryAfterOverridesBackoff()
    {
        m_gmail.failuresLeft = 1;
        m_gmail.retryAfter = "7";
        auto c = client();
        QVERIFY(QCoro::waitFor(c.get(u"flaky/429"_s, {}, 1)).has_value());
        QCOMPARE(m_gmail.sleeps, QList<std::chrono::milliseconds>{7s});
    }

    void rateLimitGivesUpAfterFiveAttempts()
    {
        m_gmail.failuresLeft = 100;
        auto c = client();
        const auto result = QCoro::waitFor(c.get(u"flaky/429"_s, {}, 1));
        QVERIFY(!result.has_value());
        QCOMPARE(result.error().kind, Gmail::Error::Kind::RateLimited);
        QCOMPARE(m_gmail.queries.size(), 5);
        QCOMPARE(m_gmail.sleeps.size(), 4);
    }

    void requestsArePacedToTheQuota()
    {
        auto c = client();
        // threads.get costs 10 units, so 25 spend the 250-unit burst and the
        // 26th waits for 10 units to refill at 250 a second.
        for (int i = 0; i < 25; ++i) {
            QVERIFY(QCoro::waitFor(c.thread(u"t"_s + QString::number(i))).has_value());
        }
        QVERIFY(m_gmail.sleeps.isEmpty());
        QVERIFY(QCoro::waitFor(c.thread(u"t25"_s)).has_value());
        QCOMPARE(m_gmail.sleeps, QList<std::chrono::milliseconds>{40ms});
    }

    void networkErrorWhenServerIsGone()
    {
        Gmail::Client c(
            m_gmail.network(),
            [](bool) -> QCoro::Task<Gmail::Result<QString>> {
                co_return u"token"_s;
            },
            QUrl(u"http://127.0.0.1:1/"_s));
        const auto result = QCoro::waitFor(c.get(u"profile"_s, {}, 1));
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

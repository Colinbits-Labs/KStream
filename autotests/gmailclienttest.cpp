// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fakegmail.h"
#include "gmail/client.h"
#include "gmail/clientcredentials.h"

#include <QTest>

using namespace Qt::StringLiterals;
using namespace KStream;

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

    void threadsFollowsPageTokens()
    {
        auto c = client();
        const auto first = QCoro::waitFor(c.threads({u"INBOX"_s}, {}, 2));
        QVERIFY(first.has_value());
        QCOMPARE(first->threadIds, (QStringList{u"18c0ffee0000a001"_s, u"18c0ffee0000a000"_s}));
        QCOMPARE(first->nextPageToken, u"page-2"_s);
        QCOMPARE(m_gmail.queries.at(0).queryItemValue(u"labelIds"_s), u"INBOX"_s);
        QCOMPARE(m_gmail.queries.at(0).queryItemValue(u"maxResults"_s), u"2"_s);
        QVERIFY(!m_gmail.queries.at(0).hasQueryItem(u"pageToken"_s));
        QVERIFY(!m_gmail.queries.at(0).hasQueryItem(u"includeSpamTrash"_s));

        const auto second = QCoro::waitFor(c.threads({u"INBOX"_s}, first->nextPageToken, 2));
        QVERIFY(second.has_value());
        QCOMPARE(second->threadIds, QStringList{u"18c0ffee00009fff"_s});
        QVERIFY(second->nextPageToken.isEmpty());
    }

    void threadsAsksForEveryLabel()
    {
        auto c = client();
        QVERIFY(QCoro::waitFor(c.threads({u"INBOX"_s, u"CATEGORY_SOCIAL"_s}, {}, 25)).has_value());
        QCOMPARE(m_gmail.queries.at(0).allQueryItemValues(u"labelIds"_s), (QStringList{u"INBOX"_s, u"CATEGORY_SOCIAL"_s}));

        QVERIFY(QCoro::waitFor(c.threads({}, {}, 25)).has_value());
        QVERIFY(!m_gmail.queries.at(1).hasQueryItem(u"labelIds"_s));
    }

    void threadsIncludesSpamAndTrashWhenAskedFor()
    {
        auto c = client();
        QVERIFY(QCoro::waitFor(c.threads({u"TRASH"_s}, {}, 25)).has_value());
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
            m_gmail.network(),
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

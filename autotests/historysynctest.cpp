// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "sync/historysync.h"
#include "fakegmail.h"
#include "mail/labels.h"

#include <QTest>

using namespace Qt::StringLiterals;
using namespace KStream;
namespace L = Mail::Labels;

namespace
{

Gmail::HistoryMessage message(const QString &threadId, const QString &id, const QStringList &labels)
{
    return {.id = id, .threadId = threadId, .labelIds = labels};
}

Gmail::HistoryPage page()
{
    return {.messagesAdded = {}, .messagesDeleted = {}, .labelsAdded = {}, .labelsRemoved = {}, .historyId = u"2"_s, .nextPageToken = {}};
}

/// Thread t1 is loaded with its one message, m1.
QHash<QString, QSet<QString>> loaded()
{
    return {{u"t1"_s, {u"m1"_s}}};
}

}

class HistorySyncTest : public QObject
{
    Q_OBJECT

private:
    FakeGmail m_gmail;

private Q_SLOTS:
    void init()
    {
        m_gmail.clear();
    }

    void labelChangeOnLoadedMessageAppliesInPlace()
    {
        auto changes = page();
        changes.labelsAdded = {message(u"t1"_s, u"m1"_s, {L::Starred})};
        changes.labelsRemoved = {message(u"t1"_s, u"m1"_s, {L::Unread})};
        const Sync::HistoryPlan plan = Sync::planHistory({changes}, loaded(), {{L::Inbox}});
        QVERIFY(plan.fetch.isEmpty());
        QCOMPARE(plan.labelChanges.size(), 1);
        QCOMPARE(plan.labelChanges.at(0).messageId, u"m1"_s);
        QCOMPARE(plan.labelChanges.at(0).add, QStringList{L::Starred});
        QCOMPARE(plan.labelChanges.at(0).remove, QStringList{L::Unread});
    }

    void labelAddedAndRemovedInOneBatchRefetches()
    {
        auto changes = page();
        changes.labelsAdded = {message(u"t1"_s, u"m1"_s, {L::Inbox})};
        changes.labelsRemoved = {message(u"t1"_s, u"m1"_s, {L::Inbox})};
        const Sync::HistoryPlan plan = Sync::planHistory({changes}, loaded(), {{L::Inbox}});
        QCOMPARE(plan.fetch, QSet<QString>{u"t1"_s});
        QVERIFY(plan.labelChanges.isEmpty());
    }

    void unknownMessageInLoadedThreadRefetches()
    {
        auto changes = page();
        changes.labelsAdded = {message(u"t1"_s, u"m9"_s, {L::Starred})};
        QCOMPARE(Sync::planHistory({changes}, loaded(), {}).fetch, QSet<QString>{u"t1"_s});
    }

    void newMailIsFetchedOnlyWhereItShows()
    {
        auto changes = page();
        changes.messagesAdded = {message(u"t2"_s, u"m2"_s, {L::Inbox, L::Unread}), message(u"t3"_s, u"m3"_s, {L::Spam})};
        const Sync::HistoryPlan inbox = Sync::planHistory({changes}, loaded(), {{L::Inbox}, {}});
        QCOMPARE(inbox.fetch, QSet<QString>{u"t2"_s});
        QCOMPARE(inbox.arrived.size(), 2);
        QVERIFY(Sync::planHistory({changes}, loaded(), {{u"Label_1"_s}}).fetch.isEmpty());
    }

    void unloadedThreadGainingAnOpenedLabelIsFetched()
    {
        auto changes = page();
        changes.labelsAdded = {message(u"t4"_s, u"m4"_s, {L::Inbox})};
        changes.labelsRemoved = {message(u"t5"_s, u"m5"_s, {L::Inbox})};
        QCOMPARE(Sync::planHistory({changes}, loaded(), {{L::Inbox}}).fetch, QSet<QString>{u"t4"_s});
    }

    void deletedMessagesAreListed()
    {
        auto changes = page();
        changes.messagesDeleted = {message(u"t1"_s, u"m1"_s, {})};
        QCOMPARE(Sync::planHistory({changes}, loaded(), {}).deletedMessages, QSet<QString>{u"m1"_s});
    }

    void changesSinceRefetchesThreadsWithNewMessages()
    {
        const QHash<QString, QSet<QString>> known{{u"18c0ffee0000a001"_s, {u"18c0ffee0000a001"_s, u"18c0ffee0000a002"_s}}};
        const auto update = QCoro::waitFor(Sync::changesSince(m_gmail.client(), u"98760"_s, known, {{L::Inbox}}));
        QVERIFY(update.has_value());
        QCOMPARE(update->historyId, u"98763"_s);
        QCOMPARE(update->plan.fetch, QSet<QString>{u"18c0ffee0000a001"_s});
        QCOMPARE(update->threads.size(), 1);
        QCOMPARE(update->threads.at(0).id, u"18c0ffee0000a001"_s);
        QCOMPARE(update->plan.deletedMessages, QSet<QString>{u"18c0ffee00009fff"_s});
        QCOMPARE(update->plan.arrived.size(), 1);
        QVERIFY(update->goneThreads.isEmpty());
    }

    void changesSinceFollowsPagesAndNotesGoneThreads()
    {
        const auto update = QCoro::waitFor(Sync::changesSince(m_gmail.client(), u"paged"_s, {}, {{L::Inbox}}));
        QVERIFY(update.has_value());
        QCOMPARE(m_gmail.queries.at(1).queryItemValue(u"pageToken"_s), u"hist-2"_s);
        QCOMPARE(update->historyId, u"98770"_s);
        QCOMPARE(update->goneThreads, QSet<QString>{u"deleted"_s});
    }

    void expiredHistoryFails()
    {
        const auto update = QCoro::waitFor(Sync::changesSince(m_gmail.client(), u"1"_s, {}, {}));
        QVERIFY(!update.has_value());
        QCOMPARE(update.error().kind, Gmail::Error::Kind::NotFound);
    }
};

QTEST_GUILESS_MAIN(HistorySyncTest)
#include "historysynctest.moc"

// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ui/threadlistmodel.h"
#include "demo/demomailbox.h"
#include "mail/labels.h"
#include "ui/threaddelegate.h"

#include <QAbstractItemModelTester>
#include <QSignalSpy>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace KStream;
namespace L = Mail::Labels;

namespace
{

Mail::Thread makeThread(const QString &id, QSet<QString> labels, const QString &subject = u"Subject"_s)
{
    Mail::Thread thread;
    thread.id = id;
    thread.subject = subject;
    thread.messages = {{.id = id + u"-m0"_s,
                        .from = {u"Ada"_s, u"ada@example.com"_s},
                        .to = {},
                        .cc = {},
                        .replyTo = {},
                        .internetMessageId = {},
                        .references = {},
                        .date = QDateTime(QDate(2026, 11, 28), QTime(9, 0)),
                        .snippet = u"snippet "_s + id,
                        .body = {},
                        .labelIds = std::move(labels)}};
    return thread;
}

}

class ThreadListModelTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void modelIsConsistent()
    {
        Ui::ThreadListModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.setThreads(Demo::generate(50, QDateTime::currentDateTime()).threads);
        QCOMPARE(model.rowCount(), 50);
        model.modifyLabels({u"thread-0"_s}, {L::Starred}, {});
    }

    void mailboxQueryHidesSpamAndTrash()
    {
        const auto inboxSpam = makeThread(u"a"_s, {L::Inbox, L::Spam});
        const auto archived = makeThread(u"b"_s, {});
        QVERIFY(!Mail::MailboxQuery{{L::Inbox}}.matches(inboxSpam));
        QVERIFY(Mail::MailboxQuery{{L::Spam}}.matches(inboxSpam));
        QVERIFY(Mail::MailboxQuery{}.matches(archived));
        QVERIFY(!Mail::MailboxQuery{}.matches(inboxSpam));
        QVERIFY(!Mail::MailboxQuery{{L::Inbox}}.matches(archived));
    }

    void archiveLeavesInboxView()
    {
        Ui::ThreadListModel model;
        model.setThreads({makeThread(u"a"_s, {L::Inbox, L::Unread}), makeThread(u"b"_s, {L::Inbox})});
        Ui::ThreadFilterModel inbox(&model);
        inbox.setQuery({{L::Inbox}});
        QCOMPARE(inbox.rowCount(), 2);
        QCOMPARE(model.unreadCount({{L::Inbox}}), 1);

        model.modifyLabels({u"a"_s}, {}, {L::Inbox});

        QCOMPARE(inbox.rowCount(), 1);
        QCOMPARE(inbox.threadId(inbox.index(0, 0)), u"b"_s);
        QCOMPARE(model.unreadCount({{L::Inbox}}), 0);
        QCOMPARE(model.count({}), 2);
    }

    void modifyLabelsChangesEveryMessage()
    {
        auto thread = makeThread(u"a"_s, {L::Inbox});
        thread.messages.append(makeThread(u"a"_s, {L::Inbox, L::Unread}).messages);
        Ui::ThreadListModel model;
        model.setThreads({thread});
        QVERIFY(model.index(0).data(Ui::ThreadListModel::UnreadRole).toBool());

        model.modifyLabels({u"a"_s}, {}, {L::Unread});
        QVERIFY(!model.index(0).data(Ui::ThreadListModel::UnreadRole).toBool());

        model.modifyLabels({u"a"_s}, {L::Unread}, {L::Inbox});
        for (const auto &message : model.thread(0).messages) {
            QCOMPARE(message.labelIds, QSet<QString>{L::Unread});
        }
    }

    void revertRestoresEachMessagesLabels()
    {
        auto thread = makeThread(u"a"_s, {L::Inbox, L::Starred});
        thread.messages.append(makeThread(u"a"_s, {L::Inbox, L::Unread}).messages);
        thread.messages[1].id = u"a-m1"_s;
        Ui::ThreadListModel model;
        model.setThreads({thread, makeThread(u"b"_s, {L::Inbox})});

        const auto edit = model.modifyLabels({u"a"_s, u"b"_s, u"missing"_s}, {L::Starred}, {L::Inbox});
        QCOMPARE(edit.threadIds, (QStringList{u"a"_s, u"b"_s}));
        QCOMPARE(edit.messageIds, (QStringList{u"a-m0"_s, u"a-m1"_s, u"b-m0"_s}));
        QVERIFY(model.hasPendingEdits());
        QCOMPARE(model.find(u"a"_s)->messages.at(1).labelIds, (QSet<QString>{L::Starred, L::Unread}));

        // Not the inverse change: the message that was starred stays starred.
        model.revertEdit(edit.id);
        QCOMPARE(model.find(u"a"_s)->messages.at(0).labelIds, (QSet<QString>{L::Inbox, L::Starred}));
        QCOMPARE(model.find(u"a"_s)->messages.at(1).labelIds, (QSet<QString>{L::Inbox, L::Unread}));
        QCOMPARE(model.find(u"b"_s)->messages.at(0).labelIds, QSet<QString>{L::Inbox});
        QVERIFY(!model.hasPendingEdits());
    }

    void revertKeepsWhatALaterEditSet()
    {
        Ui::ThreadListModel model;
        model.setThreads({makeThread(u"a"_s, {L::Inbox})});
        const auto archive = model.modifyLabels({u"a"_s}, {}, {L::Inbox});
        const auto trash = model.modifyLabels({u"a"_s}, {L::Trash}, {L::Inbox});
        model.confirmEdit(trash.id);
        QVERIFY(model.hasPendingEdits());

        // Gmail applied the trash request, which removed INBOX itself.
        model.revertEdit(archive.id);
        QCOMPARE(model.find(u"a"_s)->messages.at(0).labelIds, QSet<QString>{L::Trash});
        QVERIFY(!model.hasPendingEdits());
    }

    void revertingOverlappingEditsInAnyOrderRestoresTheStart_data()
    {
        QTest::addColumn<bool>("olderFirst");
        QTest::newRow("older first") << true;
        QTest::newRow("younger first") << false;
    }

    void revertingOverlappingEditsInAnyOrderRestoresTheStart()
    {
        QFETCH(bool, olderFirst);
        Ui::ThreadListModel model;
        model.setThreads({makeThread(u"a"_s, {L::Inbox, L::Starred})});
        const auto unstar = model.modifyLabels({u"a"_s}, {}, {L::Starred});
        const auto star = model.modifyLabels({u"a"_s}, {L::Starred}, {});
        model.revertEdit(olderFirst ? unstar.id : star.id);
        model.revertEdit(olderFirst ? star.id : unstar.id);
        QCOMPARE(model.find(u"a"_s)->messages.at(0).labelIds, (QSet<QString>{L::Inbox, L::Starred}));
        QVERIFY(!model.hasPendingEdits());
    }

    void trashedMessageOnlyHidesItself()
    {
        auto thread = makeThread(u"a"_s, {L::Inbox});
        thread.messages.append(makeThread(u"a"_s, {L::Trash}).messages);
        QVERIFY(Mail::MailboxQuery{{L::Inbox}}.matches(thread));
        QVERIFY(Mail::MailboxQuery{{L::Trash}}.matches(thread));
        QVERIFY(!Mail::MailboxQuery{{L::Inbox}}.matches(makeThread(u"b"_s, {L::Inbox, L::Trash})));
    }

    void labelChangesTouchOnlyTheirMessage()
    {
        Ui::ThreadListModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        auto thread = makeThread(u"a"_s, {L::Inbox, L::Unread});
        thread.messages.append(makeThread(u"a"_s, {L::Inbox, L::Unread}).messages);
        thread.messages[1].id = u"a-m1"_s;
        model.setThreads({thread});

        model.applyLabelChanges({{.threadId = u"a"_s, .messageId = u"a-m1"_s, .add = {L::Starred}, .remove = {L::Unread}},
                                 {.threadId = u"a"_s, .messageId = u"gone"_s, .add = {L::Trash}, .remove = {}}});
        const Mail::Thread *changed = model.find(u"a"_s);
        QCOMPARE(changed->messages.at(0).labelIds, (QSet<QString>{L::Inbox, L::Unread}));
        QCOMPARE(changed->messages.at(1).labelIds, (QSet<QString>{L::Inbox, L::Starred}));
    }

    void removingTheLastMessageRemovesTheThread()
    {
        Ui::ThreadListModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        auto thread = makeThread(u"a"_s, {L::Inbox});
        thread.messages.append(makeThread(u"a"_s, {L::Inbox}).messages);
        thread.messages[1].id = u"a-m1"_s;
        model.setThreads({thread, makeThread(u"b"_s, {L::Inbox}), makeThread(u"c"_s, {L::Inbox})});
        QCOMPARE(model.messageIds().value(u"a"_s), (QSet<QString>{u"a-m0"_s, u"a-m1"_s}));

        model.removeMessages({u"a-m1"_s, u"b-m0"_s});
        QCOMPARE(model.threadIds(), (QSet<QString>{u"a"_s, u"c"_s}));
        QCOMPARE(model.find(u"a"_s)->messages.size(), 1);

        model.removeThreads({u"c"_s});
        QCOMPARE(model.threadIds(), QSet<QString>{u"a"_s});
    }

    void mergeReplacesLoadedThreadsAndAppendsNewOnes()
    {
        Ui::ThreadListModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.setThreads({makeThread(u"a"_s, {L::Inbox})});
        model.mergeThreads({makeThread(u"a"_s, {L::Inbox, L::Starred}), makeThread(u"b"_s, {L::Inbox})});
        QCOMPARE(model.rowCount(), 2);
        QVERIFY(model.find(u"a"_s)->hasLabel(L::Starred));
        QCOMPARE(model.threadIds(), (QSet<QString>{u"a"_s, u"b"_s}));
    }

    void filterSortsNewestFirst()
    {
        auto older = makeThread(u"older"_s, {L::Inbox});
        auto newer = makeThread(u"newer"_s, {L::Inbox});
        newer.messages.first().date = older.lastDate().addDays(1);
        Ui::ThreadListModel model;
        model.setThreads({older});
        Ui::ThreadFilterModel inbox(&model);
        inbox.setQuery({{L::Inbox}});
        model.mergeThreads({newer});
        QCOMPARE(inbox.threadId(inbox.index(0, 0)), u"newer"_s);
        QCOMPARE(inbox.threadId(inbox.index(1, 0)), u"older"_s);
    }

    void searchMatchesSubjectSnippetAndSender()
    {
        Ui::ThreadListModel model;
        model.setThreads({makeThread(u"a"_s, {L::Inbox}, u"Lisbon trip"_s), makeThread(u"b"_s, {L::Inbox}, u"Lunch"_s)});
        Ui::ThreadFilterModel filter(&model);
        filter.setQuery({{L::Inbox}});

        filter.setSearchText(u"lisbon"_s);
        QCOMPARE(filter.rowCount(), 1);
        filter.setSearchText(u"snippet b"_s);
        QCOMPARE(filter.threadId(filter.index(0, 0)), u"b"_s);
        filter.setSearchText(u"ADA"_s);
        QCOMPARE(filter.rowCount(), 2);
        filter.setSearchText(u"  "_s);
        QCOMPARE(filter.rowCount(), 2);
    }

    void fetchMoreOnlyRequestsWhenAllowed()
    {
        Ui::ThreadListModel model;
        Ui::ThreadFilterModel filter(&model);
        QSignalSpy requested(&filter, &Ui::ThreadFilterModel::moreRequested);

        QVERIFY(!filter.canFetchMore({}));
        filter.fetchMore({});
        QCOMPARE(requested.count(), 0);

        filter.setCanFetchMore(true);
        QVERIFY(filter.canFetchMore({}));
        filter.fetchMore({});
        QCOMPARE(requested.count(), 1);
    }

    void demoMailboxIsDeterministic()
    {
        const QDateTime now = QDateTime::currentDateTime();
        const auto first = Demo::generate(100, now);
        const auto second = Demo::generate(100, now);
        QCOMPARE(first.threads.size(), 100);
        for (qsizetype i = 0; i < first.threads.size(); ++i) {
            QCOMPARE(first.threads.at(i).subject, second.threads.at(i).subject);
            QCOMPARE(first.threads.at(i).labelIds(), second.threads.at(i).labelIds());
        }
    }

    void formatDate_data()
    {
        QTest::addColumn<QDateTime>("date");
        QTest::addColumn<QString>("expected");
        const QLocale locale;
        const QDateTime today(QDate(2026, 11, 28), QTime(14, 5));
        QTest::newRow("today") << today << locale.toString(today.time(), QLocale::ShortFormat);
        QTest::newRow("this year") << QDateTime(QDate(2026, 3, 9), QTime(8, 0)) << locale.toString(QDate(2026, 3, 9), u"MMM d"_s);
        QTest::newRow("older") << QDateTime(QDate(2024, 3, 9), QTime(8, 0)) << locale.toString(QDate(2024, 3, 9), QLocale::ShortFormat);
    }

    void formatDate()
    {
        QFETCH(QDateTime, date);
        QFETCH(QString, expected);
        QCOMPARE(Ui::ThreadDelegate::formatDate(date, QDateTime(QDate(2026, 11, 28), QTime(18, 0))), expected);
    }
};

QTEST_GUILESS_MAIN(ThreadListModelTest)
#include "threadlistmodeltest.moc"

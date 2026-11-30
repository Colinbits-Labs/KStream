// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "sync/mailboxloader.h"
#include "fakegmail.h"

#include <QTest>

using namespace Qt::StringLiterals;
using namespace KStream;

namespace
{

QStringList ids(const QList<Mail::Thread> &threads)
{
    QStringList list;
    for (const auto &thread : threads) {
        list.append(thread.id);
    }
    return list;
}

}

class MailboxLoaderTest : public QObject
{
    Q_OBJECT

private:
    FakeGmail m_gmail;

private Q_SLOTS:
    void init()
    {
        m_gmail.clear();
    }

    void newestThreadsKeepsGmailsOrder()
    {
        const auto threads = QCoro::waitFor(Sync::newestThreads(m_gmail.client(), {u"INBOX"_s}, 25, {}));
        QVERIFY(threads.has_value());
        QCOMPARE(ids(*threads), (QStringList{u"18c0ffee0000a001"_s, u"18c0ffee0000a000"_s}));
        QCOMPARE(m_gmail.queries.at(0).queryItemValue(u"labelIds"_s), u"INBOX"_s);
        QCOMPARE(m_gmail.queries.at(0).queryItemValue(u"maxResults"_s), u"25"_s);
        QCOMPARE(threads->at(0).subject, u"Design review: sync engine"_s);
    }

    void newestThreadsSkipsLoadedThreads()
    {
        const auto threads = QCoro::waitFor(Sync::newestThreads(m_gmail.client(), {u"INBOX"_s}, 25, {u"18c0ffee0000a001"_s}));
        QVERIFY(threads.has_value());
        QCOMPARE(ids(*threads), QStringList{u"18c0ffee0000a000"_s});
        QCOMPARE(m_gmail.threadGets, QStringList{u"18c0ffee0000a000"_s});
    }

    void labelCountsByLabel()
    {
        const auto counts = QCoro::waitFor(Sync::labelCounts(m_gmail.client(), {u"INBOX"_s, u"CATEGORY_SOCIAL"_s, u"Label_1"_s}));
        QVERIFY(counts.has_value());
        QCOMPARE(counts->size(), 3);
        QCOMPARE(counts->value(u"INBOX"_s).threadsUnread, 5);
        QCOMPARE(counts->value(u"CATEGORY_SOCIAL"_s).threadsTotal, 150);
        QCOMPARE(counts->value(u"Label_1"_s).threadsUnread, 7);
    }

    void labelCountsFailsWhenALabelFails()
    {
        const auto counts = QCoro::waitFor(Sync::labelCounts(m_gmail.client(), {u"INBOX"_s, u"Label_gone"_s}));
        QVERIFY(!counts.has_value());
        QCOMPARE(counts.error().kind, Gmail::Error::Kind::NotFound);
    }
};

QTEST_GUILESS_MAIN(MailboxLoaderTest)
#include "mailboxloadertest.moc"

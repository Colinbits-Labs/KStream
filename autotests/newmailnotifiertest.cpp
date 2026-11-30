// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ui/newmailnotifier.h"
#include "mail/labels.h"
#include "ui/threadlistmodel.h"

#include <QTest>

using namespace Qt::StringLiterals;
using namespace KStream;
namespace L = Mail::Labels;

namespace
{

Gmail::HistoryMessage arrived(const QString &threadId, const QStringList &labels)
{
    return {.id = threadId + u"-m"_s, .threadId = threadId, .labelIds = labels};
}

/// A loaded thread whose one message, <id>-m, is from @p sender.
Mail::Thread loadedThread(const QString &id, const QString &sender, const QString &subject)
{
    Mail::Message message;
    message.id = id + u"-m"_s;
    message.from = {.name = sender, .address = u"someone@example.com"_s};
    Mail::Thread thread;
    thread.id = id;
    thread.subject = subject;
    thread.messages = {message};
    return thread;
}

QStringList threadIds(const QList<Gmail::HistoryMessage> &messages)
{
    QStringList ids;
    for (const auto &message : messages) {
        ids.append(message.threadId);
    }
    return ids;
}

}

class NewMailNotifierTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void onlyUnreadPrimaryInboxMailFromOthers()
    {
        const QList<Gmail::HistoryMessage> messages{
            arrived(u"primary"_s, {L::Inbox, L::Unread, L::CategoryPersonal}),
            arrived(u"uncategorised"_s, {L::Inbox, L::Unread}),
            arrived(u"read"_s, {L::Inbox}),
            arrived(u"sent"_s, {L::Inbox, L::Unread, L::Sent}),
            arrived(u"updates"_s, {L::Inbox, L::Unread, L::CategoryUpdates}),
            arrived(u"archived"_s, {L::Unread}),
            arrived(u"spam"_s, {L::Spam, L::Unread}),
        };
        QCOMPARE(threadIds(Ui::notifiable(messages)), (QStringList{u"primary"_s, u"uncategorised"_s}));
    }

    void oneMessageShowsSenderAndSubject()
    {
        Ui::ThreadListModel threads;
        threads.setThreads({loadedThread(u"t1"_s, u"Priya Raman"_s, u"Design review"_s)});
        const Ui::NewMailSummary summary = Ui::summarize({arrived(u"t1"_s, {L::Inbox})}, threads);
        QCOMPARE(summary.title, u"Priya Raman"_s);
        QCOMPARE(summary.text, u"Design review"_s);
        QCOMPARE(summary.threadId, u"t1"_s);
    }

    void unloadedThreadStillNotifies()
    {
        const Ui::ThreadListModel threads;
        const Ui::NewMailSummary summary = Ui::summarize({arrived(u"t9"_s, {L::Inbox})}, threads);
        QCOMPARE(summary.title, u"New message"_s);
        QCOMPARE(summary.threadId, u"t9"_s);
    }

    void severalMessagesMakeOneSummary()
    {
        Ui::ThreadListModel threads;
        QList<Mail::Thread> loaded;
        QList<Gmail::HistoryMessage> messages;
        for (int i = 0; i < 7; ++i) {
            const QString id = u"t"_s + QString::number(i);
            loaded.append(loadedThread(id, u"Sender "_s + QString::number(i), u"Subject "_s + QString::number(i)));
            messages.append(arrived(id, {L::Inbox}));
        }
        threads.setThreads(loaded);
        const Ui::NewMailSummary summary = Ui::summarize(messages, threads);
        QCOMPARE(summary.title, u"7 new messages"_s);
        const QStringList lines = summary.text.split(u'\n');
        QCOMPARE(lines.size(), 6);
        QCOMPARE(lines.at(0), u"Sender 0: Subject 0"_s);
        QCOMPARE(lines.at(5), u"and 2 more"_s);
        QVERIFY(summary.threadId.isEmpty());
    }
};

QTEST_GUILESS_MAIN(NewMailNotifierTest)
#include "newmailnotifiertest.moc"

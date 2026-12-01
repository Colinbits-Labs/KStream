// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "gmail/parse.h"
#include "gmailfixtures.h"
#include "mail/labels.h"

#include <QTest>

using namespace Qt::StringLiterals;
using namespace KStream;
namespace L = Mail::Labels;

class GmailParseTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void parsesThreadMetadata()
    {
        const Mail::Thread thread = Gmail::parseThread(gmailFixture(u"thread.json"_s));
        QCOMPARE(thread.id, u"18c0ffee0000a001"_s);
        QCOMPARE(thread.subject, u"Design review: sync engine"_s);
        QCOMPARE(thread.messages.size(), 2);

        const Mail::Message &first = thread.messages.at(0);
        QCOMPARE(first.from.name, u"Raman, Priya"_s);
        QCOMPARE(first.from.address, u"priya@example.com"_s);
        QCOMPARE(first.to.size(), 2);
        QCOMPARE(first.to.at(0).address, u"me@example.com"_s);
        QCOMPARE(first.to.at(1).name, u"Feld, Marcus"_s);
        QCOMPARE(first.date, QDateTime(QDate(2026, 11, 29), QTime(8, 0), QTimeZone::UTC));
        QCOMPARE(first.snippet, u"Let's go over the history.list proposal & the backoff plan"_s);
        QVERIFY(first.hasAttachment);

        // Header names are matched case-insensitively.
        const Mail::Message &reply = thread.messages.at(1);
        QCOMPARE(reply.from.displayName(), u"Me"_s);
        QCOMPARE(reply.to.at(0).address, u"priya@example.com"_s);
        QVERIFY(!reply.hasAttachment);
    }

    void threadLabelsAreTheUnionOfMessageLabels()
    {
        const Mail::Thread thread = Gmail::parseThread(gmailFixture(u"thread.json"_s));
        QCOMPARE(thread.messages.at(0).labelIds, (QSet<QString>{L::Inbox, L::CategoryPersonal, u"Label_1"_s}));
        QCOMPARE(thread.labelIds(), (QSet<QString>{L::Inbox, L::CategoryPersonal, u"Label_1"_s, L::Sent, L::Unread}));
        QVERIFY(thread.hasLabel(L::Unread));
        QVERIFY(!thread.messages.at(0).hasLabel(L::Unread));
        QVERIFY(thread.hasAttachment());
    }

    void userLabelsSkipSystemLabelsAndSortByName()
    {
        const auto label = [](const QString &id, const QString &name, const QString &type) {
            return QJsonObject{{u"id"_s, id}, {u"name"_s, name}, {u"type"_s, type}};
        };
        const QList<Mail::Label> labels = Gmail::parseUserLabels({
            label(u"INBOX"_s, u"INBOX"_s, u"system"_s),
            label(u"Label_2"_s, u"Travel"_s, u"user"_s),
            label(u"Label_1"_s, u"Bills"_s, u"user"_s),
        });
        QCOMPARE(labels.size(), 2);
        QCOMPARE(labels.at(0).name, u"Bills"_s);
        QCOMPARE(labels.at(1).id, u"Label_2"_s);
        QVERIFY(!labels.at(0).color.isValid());
    }

    void userLabelsCarryTheirBackgroundColour()
    {
        const QList<Mail::Label> labels = Gmail::parseUserLabels({QJsonObject{
            {u"id"_s, u"Label_1"_s},
            {u"name"_s, u"Bills"_s},
            {u"type"_s, u"user"_s},
            {u"color"_s, QJsonObject{{u"textColor"_s, u"#ffffff"_s}, {u"backgroundColor"_s, u"#16a766"_s}}},
        }});
        QCOMPARE(labels.at(0).color, QColor(u"#16a766"_s));
    }
};

QTEST_GUILESS_MAIN(GmailParseTest)
#include "gmailparsetest.moc"

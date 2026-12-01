// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "gmail/parse.h"
#include "gmailfixtures.h"
#include "mail/labels.h"

#include <QJsonArray>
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

    void bodyHasTextHtmlAndAttachments()
    {
        const Mail::Body body = Gmail::parseBody(gmailFixture(u"message-full.json"_s));
        QCOMPARE(body.text, u"Grüße from Lisbon\n"_s);
        QVERIFY(body.html.contains(u"Grüße from <b>Lisbon</b>"_s));
        // The HTML shows the map in place by its Content-ID, so it is not
        // listed. The floor plan has a Content-ID too, as Apple Mail sends
        // files, but nothing refers to it.
        QCOMPARE(body.attachments.size(), 2);
        const Mail::Attachment &itinerary = body.attachments.at(0);
        QCOMPARE(itinerary.id, u"ANGjdJ-itinerary"_s);
        QCOMPARE(itinerary.name, u"Itinerary.pdf"_s);
        QCOMPARE(itinerary.mimeType, u"application/pdf"_s);
        QCOMPARE(itinerary.size, 48213);
        QCOMPARE(body.attachments.at(1).name, u"Floor plan.pdf"_s);
    }

    void unnamedFilesAreAttachments()
    {
        const QJsonObject message{{u"payload"_s,
                                   QJsonObject{
                                       {u"mimeType"_s, u"application/octet-stream"_s},
                                       {u"filename"_s, QString()},
                                       {u"headers"_s, QJsonArray()},
                                       {u"body"_s, QJsonObject{{u"attachmentId"_s, u"ANGjdJ-blob"_s}, {u"size"_s, 10}}},
                                   }}};
        const Mail::Body body = Gmail::parseBody(message);
        QCOMPARE(body.attachments.size(), 1);
        QCOMPARE(body.attachments.at(0).id, u"ANGjdJ-blob"_s);
        QVERIFY(body.text.isEmpty());
    }

    void bodyTextFollowsItsCharset_data()
    {
        QTest::addColumn<QString>("contentType");
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<QString>("text");
        QTest::newRow("latin-1") << u"text/plain; charset=ISO-8859-1"_s << QByteArray("Caf\xe9") << u"Café"_s;
        QTest::newRow("undeclared") << QString() << QByteArray("Caf\xc3\xa9") << u"Café"_s;
        QTest::newRow("unknown charset") << u"text/plain; charset=x-made-up"_s << QByteArray("Caf\xc3\xa9") << u"Café"_s;
    }

    void bodyTextFollowsItsCharset()
    {
        QFETCH(QString, contentType);
        QFETCH(QByteArray, bytes);
        QFETCH(QString, text);
        QJsonArray headers;
        if (!contentType.isEmpty()) {
            headers.append(QJsonObject{{u"name"_s, u"Content-Type"_s}, {u"value"_s, contentType}});
        }
        const QJsonObject message{{u"payload"_s,
                                   QJsonObject{
                                       {u"mimeType"_s, contentType.isEmpty() ? QString() : u"text/plain"_s},
                                       {u"filename"_s, QString()},
                                       {u"headers"_s, headers},
                                       {u"body"_s, QJsonObject{{u"data"_s, QString::fromLatin1(bytes.toBase64(QByteArray::Base64UrlEncoding))}}},
                                   }}};
        QCOMPARE(Gmail::parseBody(message).text, text);
    }
};

QTEST_GUILESS_MAIN(GmailParseTest)
#include "gmailparsetest.moc"

// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mail/outgoing.h"
#include "gmailfixtures.h"

#include <QTest>

using namespace Qt::StringLiterals;
using namespace KStream;

class OutgoingTest : public QObject
{
    Q_OBJECT

private:
    [[nodiscard]] static Mail::OutgoingMessage message()
    {
        return {
            .from = {.name = u"Ada Lovelace"_s, .address = u"ada@example.com"_s},
            .to = {{.name = u"Zoë Müller"_s, .address = u"zoe@example.org"_s}},
            .cc = {},
            .bcc = {},
            .subject = u"Grüße aus dem Labor"_s,
            .text = u"Hallo Zoë,\nbis bald."_s,
            .html = {},
            .attachments = {},
            .threadId = {},
            .inReplyTo = {},
            .references = {},
        };
    }

private Q_SLOTS:
    void parsesNamedAndBareAddresses()
    {
        const auto contacts = Mail::parseAddresses(u"\"Lovelace, Ada\" <ada@example.com>, bob@example.org, "_s);
        QVERIFY(contacts.has_value());
        QCOMPARE(contacts->size(), 2);
        QCOMPARE(contacts->at(0).name, u"Lovelace, Ada"_s);
        QCOMPARE(contacts->at(0).address, u"ada@example.com"_s);
        QCOMPARE(contacts->at(1).name, QString());
        QCOMPARE(contacts->at(1).address, u"bob@example.org"_s);
    }

    void formattedAddressesParseBack()
    {
        const QList<Mail::Contact> contacts{{.name = u"Lovelace, Ada"_s, .address = u"ada@example.com"_s}, {.name = {}, .address = u"bob@example.org"_s}};
        const QString text = Mail::formatAddresses(contacts);
        QCOMPARE(text, u"\"Lovelace, Ada\" <ada@example.com>, bob@example.org"_s);
        const auto parsed = Mail::parseAddresses(text);
        QCOMPARE(parsed->size(), 2);
        QCOMPARE(parsed->at(0).name, u"Lovelace, Ada"_s);
    }

    void rejectsWhatIsNotAnAddress()
    {
        const auto contacts = Mail::parseAddresses(u"ada@example.com, bob"_s);
        QVERIFY(!contacts.has_value());
        QCOMPARE(contacts.error().address, u"bob"_s);
        QVERIFY(!contacts.error().reason.isEmpty());
    }

    void plainTextIsOnePart()
    {
        const auto mime = parseMime(Mail::toMime(message()));
        QCOMPARE(mime->contentType()->mimeType(), "text/plain");
        QCOMPARE(mime->contentType()->charset(), "utf-8");
        QCOMPARE(mime->decodedText(), u"Hallo Zoë,\nbis bald."_s);
        QCOMPARE(mime->subject()->asUnicodeString(), u"Grüße aus dem Labor"_s);
        QCOMPARE(mime->from()->asUnicodeString(), u"Ada Lovelace <ada@example.com>"_s);
        QCOMPARE(mime->to()->mailboxes().constFirst().name(), u"Zoë Müller"_s);
        QVERIFY(!mime->cc());
    }

    void fromIsLeftToGmailWhenEmpty()
    {
        Mail::OutgoingMessage anonymous = message();
        anonymous.from = {};
        QVERIFY(!parseMime(Mail::toMime(anonymous))->from());
    }

    void repliesCiteWhatTheyAnswer()
    {
        Mail::OutgoingMessage reply = message();
        reply.inReplyTo = u"<m2@example.org>"_s;
        reply.references = {u"<m1@example.org>"_s, u"<m2@example.org>"_s};
        const auto mime = parseMime(Mail::toMime(reply));
        QCOMPARE(mime->inReplyTo()->identifiers(), QList<QByteArray>{"m2@example.org"});
        QCOMPARE(mime->references()->identifiers(), (QList<QByteArray>{"m1@example.org", "m2@example.org"}));
    }

    void attachmentsMakeItMixed()
    {
        Mail::OutgoingMessage forward = message();
        forward.html = u"<p>See attached</p>"_s;
        forward.attachments = {{.name = u"Plän.pdf"_s, .mimeType = u"application/pdf"_s, .data = QByteArray("%PDF\x00\xff", 6)}};
        const auto mime = parseMime(Mail::toMime(forward));
        QCOMPARE(mime->contentType()->mimeType(), "multipart/mixed");
        const auto parts = mime->contents();
        QCOMPARE(parts.size(), 2);
        QCOMPARE(parts[0]->contentType()->mimeType(), "multipart/alternative");
        QCOMPARE(parts[1]->contentType()->mimeType(), "application/pdf");
        QCOMPARE(parts[1]->contentDisposition()->filename(), u"Plän.pdf"_s);
        QCOMPARE(parts[1]->decodedBody(), QByteArray("%PDF\x00\xff", 6));
    }

    void headersAreSevenBit()
    {
        const QByteArray bytes = Mail::toMime(message());
        QVERIFY(std::ranges::all_of(bytes, [](char c) {
            return static_cast<unsigned char>(c) < 0x80;
        }));
        QVERIFY(bytes.contains("\r\n"));
    }

    void richTextIsAlternative()
    {
        Mail::OutgoingMessage rich = message();
        rich.html = u"<p>Hallo <b>Zoë</b></p>"_s;
        rich.cc = {{.name = {}, .address = u"cc@example.org"_s}};
        rich.bcc = {{.name = {}, .address = u"bcc@example.org"_s}};
        const auto mime = parseMime(Mail::toMime(rich));
        QCOMPARE(mime->contentType()->mimeType(), "multipart/alternative");
        const auto parts = mime->contents();
        QCOMPARE(parts.size(), 2);
        QCOMPARE(parts[0]->contentType()->mimeType(), "text/plain");
        QCOMPARE(parts[1]->contentType()->mimeType(), "text/html");
        QCOMPARE(parts[1]->decodedText(), u"<p>Hallo <b>Zoë</b></p>"_s);
        QCOMPARE(mime->cc()->asUnicodeString(), u"cc@example.org"_s);
        QCOMPARE(mime->bcc()->asUnicodeString(), u"bcc@example.org"_s);
    }
};

QTEST_GUILESS_MAIN(OutgoingTest)
#include "outgoingtest.moc"

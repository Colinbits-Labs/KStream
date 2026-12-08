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

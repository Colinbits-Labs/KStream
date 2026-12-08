// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mail/quote.h"

#include <QTest>

using namespace Qt::StringLiterals;
using namespace KStream;

class QuoteTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void splitsTheTrailingQuote()
    {
        const auto split = Mail::splitQuote(u"Noon works.\n\nAda\n\nOn Mon, 7 Dec 2026, Bob <bob@example.org> wrote:\n> Lunch?\n>\n> Bob\n"_s);
        QCOMPARE(split.text, u"Noon works.\n\nAda"_s);
        QCOMPARE(split.quote, u"On Mon, 7 Dec 2026, Bob <bob@example.org> wrote:\n> Lunch?\n>\n> Bob\n"_s);
    }

    void includesAWrappedAttribution()
    {
        const auto split = Mail::splitQuote(u"Yes.\n\nOn Mon, 7 Dec 2026 at 12:00, Bob Example <bob@example.org>\nwrote:\n> Lunch?"_s);
        QCOMPARE(split.text, u"Yes."_s);
        QVERIFY(split.quote.startsWith(u"On Mon"_s));
    }

    void keepsInlineReplies()
    {
        const QString text = u"> Lunch?\nYes.\n> Where?\nThe usual place."_s;
        QCOMPARE(Mail::splitQuote(text).text, text);
        QVERIFY(Mail::splitQuote(text).quote.isEmpty());
    }

    void keepsAMessageThatIsOnlyAQuote()
    {
        const QString text = u"> Lunch?\n> Bob"_s;
        QCOMPARE(Mail::splitQuote(text).text, text);
        QVERIFY(Mail::splitQuote(text).quote.isEmpty());
    }

    void findsMailClientQuotes_data()
    {
        QTest::addColumn<QString>("html");
        QTest::addColumn<QString>("marker");
        QTest::newRow("gmail")
            << u"<div dir=\"ltr\">Noon.</div><br><div class=\"gmail_quote gmail_quote_container\"><div class=\"gmail_attr\">On Mon, Bob wrote:</div><blockquote class=\"gmail_quote\">Lunch?</blockquote></div>"_s
            << u"<div class=\"gmail_quote"_s;
        QTest::newRow("apple") << u"<html><head><style>p{margin:0}</style></head><body>Noon.<br><blockquote type=\"cite\">Lunch?</blockquote></body></html>"_s
                               << u"<blockquote type=\"cite\""_s;
        QTest::newRow("outlook") << u"<p>Noon.</p><div id=\"appendonsend\"></div><hr><div id=\"divRplyFwdMsg\">From: Bob</div><div>Lunch?</div>"_s
                                 << u"<div id=\"appendonsend\""_s;
    }

    void findsMailClientQuotes()
    {
        QFETCH(QString, html);
        QFETCH(QString, marker);
        QCOMPARE(Mail::quoteStart(html), html.indexOf(marker));
    }

    void leavesOtherMailAlone_data()
    {
        QTest::addColumn<QString>("html");
        QTest::newRow("no quote") << u"<p>Lunch?</p><blockquote>A quotation worth keeping</blockquote>"_s;
        QTest::newRow("forward") << u"<div>FYI</div><div class=\"gmail_quote\">---------- Forwarded message ---------<br>From: Bob</div>"_s;
        QTest::newRow("only a quote") << u"<html><head><style>.x{}</style></head><body><div class=\"gmail_quote\">On Mon, Bob wrote:</div></body>"_s;
    }

    void leavesOtherMailAlone()
    {
        QFETCH(QString, html);
        QCOMPARE(Mail::quoteStart(html), -1);
    }
};

QTEST_GUILESS_MAIN(QuoteTest)
#include "quotetest.moc"
